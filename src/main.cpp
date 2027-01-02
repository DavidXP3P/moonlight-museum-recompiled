// Moonlight Museum Recompiled: Kaze no Klonoa (WonderSwan) rebuilt for PC, SDL2 frontend.
//
//   moonlight-museum-recompiled [ROM | --game ROM] [--patch PATCH] [--setup] [WORLD-STAGE]
//                               [--room N X Y] [--frames N] [--screenshot FILE.bmp] [--wav FILE.wav]
//
// Without a ROM the program asks for one (and for an optional translation patch) and remembers
// them.  ROMs and patches may be zipped.  Esc or F10 opens the menu.
//
// Where files go: with RECOMPLAUNCHER_DATA set (RecompLauncher), settings.ini and saves/ there;
// with portable.txt beside the program, beside the program; otherwise the settings in
// ~/.config/moonlight-museum-recompiled and the save beside the ROM.
// --frames stops after N game frames; --screenshot saves the last one; --wav records the sound.
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <deque>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "frontend/achievements.hpp"
#include "frontend/audio_post.hpp"
#include "frontend/discord.hpp"
#include "frontend/extras.hpp"
#include "frontend/game_files.hpp"
#include "frontend/launcher_achievements.hpp"
#include "frontend/setup_screen.hpp"
#include "formats/game_state.hpp"
#include "frontend/settings.hpp"
#include "runtime/apu.hpp"
#include "runtime/game_driver.hpp"
#include "runtime/rom_patch.hpp"
#include "runtime/sdl2_platform.hpp"

namespace {

using Clock = std::chrono::steady_clock;

constexpr int kStageTotal = 36;
constexpr int kMaxCatchUp = 4;               // frames run back to back after a stall

struct Options {
    std::filesystem::path rom;               // empty: the remembered one, one beside the program, or ask
    bool setup = false;                      // --setup: ask for the ROM and patch again
    int stage = 0;
    bool have_stage = false;
    int room = 0, x = 0, y = 0;
    long frames = -1;
    std::string screenshot, wav;
    std::string patch;                       // --patch FILE: a translation patch, whatever the settings say
    // Testing: keys pressed and screenshots taken at main-loop ticks (they count while the menu
    // pauses the game too), and a tick limit.
    std::vector<std::pair<long, std::string>> keys, shots, pokes;   // --key TICK:NAME[:HOLD], --poke TICK:ADDR=VALUE
    std::vector<std::pair<long, std::string>> touches;              // --touch TICK:X,Y[:HOLD] (0-1 of the window)
    long ticks = -1;
};

Options parse(int argc, char** argv) {
    Options o;
    bool have_rom = false;
    auto need = [&](int& i) -> std::string {
        if (i + 1 >= argc) throw std::runtime_error(std::string("missing value after ") + argv[i]);
        return argv[++i];
    };
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--frames") o.frames = std::stol(need(i));
        else if (a == "--screenshot") o.screenshot = need(i);
        else if (a == "--wav") o.wav = need(i);
        else if (a == "--key" || a == "--shot" || a == "--poke" || a == "--touch") {
            const std::string v = need(i);
            const auto c = v.find(':');
            if (c == std::string::npos) throw std::runtime_error(a + " wants TICK:VALUE");
            (a == "--key" ? o.keys : a == "--shot" ? o.shots : a == "--poke" ? o.pokes : o.touches).emplace_back(std::stol(v.substr(0, c)), v.substr(c + 1));
        }
        else if (a == "--patch") o.patch = need(i);
        else if (a.rfind("--patch=", 0) == 0) o.patch = a.substr(8);
        else if (a == "--game") { o.rom = mmr::utf8_path(need(i)); have_rom = true; }
        else if (a.rfind("--game=", 0) == 0) { o.rom = mmr::utf8_path(a.substr(7)); have_rom = true; }
        else if (a == "--setup") o.setup = true;
        else if (a == "--ticks") o.ticks = std::stol(need(i));
        else if (a == "--room") { o.room = std::stoi(need(i)); o.x = std::stoi(need(i)); o.y = std::stoi(need(i)); }
        else if (a.size() == 3 && a[1] == '-' && a[0] >= '1' && a[0] <= '6' && a[2] >= '1' && a[2] <= '6') {
            o.stage = (a[0] - '1') * 6 + (a[2] - '1');
            o.have_stage = true;
        }
        else if (!have_rom && a[0] != '-') { o.rom = mmr::utf8_path(a); have_rom = true; }
        else throw std::runtime_error("unknown argument " + a);
    }
    return o;
}

void write_wav(const std::string& path, const std::vector<std::int16_t>& pcm, int rate) {
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](std::uint32_t v) { for (int i = 0; i < 4; ++i) f.put(char(v >> (8 * i))); };
    auto u16 = [&](std::uint32_t v) { for (int i = 0; i < 2; ++i) f.put(char(v >> (8 * i))); };
    const std::uint32_t bytes = std::uint32_t(pcm.size() * 2);
    f << "RIFF"; u32(36 + bytes); f << "WAVEfmt "; u32(16); u16(1); u16(2);
    u32(std::uint32_t(rate)); u32(std::uint32_t(rate) * 4); u16(4); u16(16);
    f << "data"; u32(bytes);
    for (const std::int16_t s : pcm) u16(std::uint16_t(s));
}

// Exit codes RecompLauncher explains (recomplauncher.json, exit_codes).
constexpr int kExitBadRom = 3;

// Where the settings and saves go (see the top of this file).
struct Places {
    std::filesystem::path settings;
    std::filesystem::path saves;             // empty: beside the ROM
};

std::filesystem::path program_dir() {
    std::filesystem::path dir;
    if (char* base = SDL_GetBasePath()) {
        dir = std::filesystem::path(reinterpret_cast<const char8_t*>(base));
        SDL_free(base);
    }
    return dir;
}

Places find_places() {
#ifdef __ANDROID__
    // The app's own folder (RecompLauncher's save door reaches {files}/saves there).
    if (const char* files = SDL_AndroidGetInternalStoragePath(); files && *files) {
        const std::filesystem::path d(files);
        return {d / "settings.ini", d / "saves"};
    }
#endif
    if (const char* data = std::getenv("RECOMPLAUNCHER_DATA"); data && *data) {
        const std::filesystem::path d(data);
        return {d / "settings.ini", d / "saves"};
    }
    std::error_code ec;
    if (const auto dir = program_dir(); !dir.empty() && std::filesystem::exists(dir / "portable.txt", ec))
        return {dir / "settings.ini", dir / "saves"};
    // Settings from before the rename move over once.
    const auto path = mmr::Settings::default_path();
    const auto old = path.parent_path().parent_path() / "klonoa-port" / "settings.ini";
    if (!std::filesystem::exists(path, ec) && std::filesystem::exists(old, ec)) {
        std::filesystem::create_directories(path.parent_path(), ec);
        std::filesystem::copy_file(old, path, ec);
    }
    return {path, {}};
}

// A ROM nobody named: Kaze no Klonoa.ws (or .wsc, .zip) beside the program or in the current
// folder, else the only .ws file there.
std::filesystem::path rom_nearby() {
#ifdef __ANDROID__
    return {};                                   // nothing lies beside an app
#endif
    for (const auto& dir : {program_dir(), std::filesystem::current_path()}) {
        std::error_code ec;
        if (dir.empty()) continue;
        for (const char* name : {"Kaze no Klonoa.ws", "Kaze no Klonoa.wsc", "Kaze no Klonoa.zip"})
            if (std::filesystem::is_regular_file(dir / name, ec)) return dir / name;
        std::filesystem::path only;
        int count = 0;
        for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
            auto ext = mmr::utf8_string(e.path().extension());
            for (char& ch : ext) ch = char(std::tolower(static_cast<unsigned char>(ch)));
            if (ext == ".ws" || ext == ".wsc") { only = e.path(); ++count; }
        }
        if (count == 1) return only;
    }
    return {};
}

// The translation patch to use: --patch, else (translation on) the settings' file, else one
// beside the ROM (see find_patch_beside).  Empty when the translation is off or none is found.
// RecompLauncher passes the patch the player picked every time; its Language setting (the
// translation switch) can still turn it off.
std::filesystem::path find_patch(const Options& o, const mmr::Settings& s, const std::filesystem::path& rom, bool launcher) {
    if (!o.patch.empty()) return launcher && !s.translation ? std::filesystem::path() : mmr::utf8_path(o.patch);
    if (!s.translation) return {};
    if (!s.translation_patch.empty()) return mmr::utf8_path(s.translation_patch);
    return mmr::find_patch_beside(rom);
}

// Messages go to a log file beside the settings where nobody sees a terminal: on Windows (a
// window program) and under RecompLauncher, which shows the newest .log in crash reports.
void open_log(const std::filesystem::path& dir, [[maybe_unused]] bool launcher) {
#if defined(_WIN32) || defined(__ANDROID__)
    const bool want = true;
#else
    const bool want = launcher;
#endif
    if (!want) return;
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const auto path = dir / "moonlight-museum-recompiled.log";
#ifdef _WIN32
    if (!_wfreopen(path.c_str(), L"w", stderr)) return;
    (void)_wfreopen((dir / "moonlight-museum-recompiled.out.log").c_str(), L"w", stdout);
#else
    if (!std::freopen(path.c_str(), "w", stderr)) return;
#endif
    std::setvbuf(stderr, nullptr, _IONBF, 0);
}

int run(Options o) {
    const bool launcher = std::getenv("RECOMPLAUNCHER") != nullptr;
    const Places places = find_places();
    const auto& settings_path = places.settings;
    open_log(settings_path.parent_path(), launcher);
    mmr::Settings settings;
    settings.load(settings_path);
    mmr::Sdl2Platform platform(settings);

    // The ROM: named, remembered, nearby, or asked for.  A ROM that can't be used is asked for
    // again, except under RecompLauncher, which picks the files itself and shows the exit code.
    std::error_code ec;
    if (o.rom.empty() && !o.setup && !settings.rom_path.empty() && std::filesystem::is_regular_file(mmr::utf8_path(settings.rom_path), ec))
        o.rom = mmr::utf8_path(settings.rom_path);
    if (o.rom.empty() && !o.setup) o.rom = rom_nearby();
    std::vector<std::uint8_t> rom_file;
    std::string problem;
    for (bool ask = o.rom.empty() || o.setup;;) {
        if (ask) {
            const auto choice = mmr::run_setup(platform, problem, settings.menu_swap);
            if (!choice.done) return 0;
            o.rom = choice.rom;
            o.patch.clear();
            settings.rom_path = mmr::utf8_string(std::filesystem::absolute(choice.rom, ec));
            settings.translation = !choice.patch.empty();
            settings.translation_patch = choice.patch.empty() ? std::string() : mmr::utf8_string(std::filesystem::absolute(choice.patch, ec));
            settings.save(settings_path);
        }
        try {
            rom_file = mmr::read_game_file(o.rom, mmr::kRomExtensions);
            if (!mmr::rom_size_ok(rom_file)) problem = mmr::check_rom(rom_file);
            else problem.clear();
        } catch (const std::exception& e) {
            problem = e.what();
        }
        if (problem.empty()) break;
        std::fprintf(stderr, "moonlight-museum-recompiled: %s: %s\n", mmr::utf8_string(o.rom).c_str(), problem.c_str());
        if (launcher || o.frames >= 0 || o.ticks >= 0) return kExitBadRom;
        ask = true;
    }
    if (const auto note = mmr::check_rom(rom_file); !note.empty()) std::fprintf(stderr, "note: %s\n", note.c_str());
    // A ROM opened from the command line (or dropped on the program) is remembered like one picked
    // on the setup screen, unless one is already; RecompLauncher passes its own each time.
    if (!launcher && o.frames < 0 && o.ticks < 0 && settings.rom_path.empty()) {
        settings.rom_path = mmr::utf8_string(std::filesystem::absolute(o.rom, ec));
        settings.save(settings_path);
    }

    // The ROM the game runs: patched in memory when a translation is on.  Achievements hash the
    // ROM as dumped.  A patch that fails leaves the game in Japanese.
    std::vector<std::uint8_t> rom_bytes = rom_file;
    std::string patch_info, patch_error;
    if (const auto patch_path = find_patch(o, settings, o.rom, launcher); !patch_path.empty()) {
        try {
            auto result = mmr::apply_patch(rom_file, mmr::read_game_file(patch_path, mmr::kPatchExtensions));
            if (result.ok && (result.data.empty() || result.data.size() % 0x10000)) {
                result.ok = false;
                result.error = "the patched ROM is not a whole number of 64 KB banks";
            }
            if (result.ok) {
                rom_bytes = std::move(result.data);
                patch_info = "English (" + result.format + ")";
                std::fprintf(stderr, "translation: %s applied from %s\n", result.format.c_str(), mmr::utf8_string(patch_path).c_str());
            } else {
                patch_error = result.error;
            }
        } catch (const std::exception& e) {
            patch_error = e.what();
        }
        if (!patch_error.empty()) std::fprintf(stderr, "translation: %s: %s\n", mmr::utf8_string(patch_path).c_str(), patch_error.c_str());
    }
    const mmr::Rom rom{mmr::Bytes(rom_bytes)};
    mmr::SoundDriver sound(rom);

    auto save_path = o.rom;
    if (!places.saves.empty()) {
        // In a saves folder (RecompLauncher, Android, portable) the save has one name, whatever the
        // ROM file is called, so the phone and the PC share it through the launcher's cloud saves.
        // Versions before 1.1 named it after the ROM: that file is taken over once.
        std::filesystem::create_directories(places.saves, ec);
        save_path = places.saves / "Kaze no Klonoa.sav";
        if (!std::filesystem::exists(save_path, ec)) {
            // The save named after this ROM, or else the newest .sav there (the ROM was renamed).
            auto old_path = (places.saves / o.rom.filename()).replace_extension(".sav");
            if (!std::filesystem::is_regular_file(old_path, ec)) {
                old_path.clear();
                std::filesystem::file_time_type newest{};
                for (const auto& f : std::filesystem::directory_iterator(places.saves, ec)) {
                    std::error_code fe;
                    if (f.path().extension() != ".sav" || !f.is_regular_file(fe)) continue;
                    const auto t = f.last_write_time(fe);
                    if (old_path.empty() || t > newest) old_path = f.path(), newest = t;
                }
            }
            if (!old_path.empty()) {
                // Copied, not moved: the old file stays as it was, in case of a step back to 1.0.
                std::filesystem::copy_file(old_path, save_path, ec);
                std::fprintf(stderr, "save: %s taken over as %s\n", mmr::utf8_string(old_path.filename()).c_str(),
                             mmr::utf8_string(save_path.filename()).c_str());
            }
        }
    } else {
        save_path.replace_extension(".sav");
    }
    mmr::GameDriver game(rom, sound, save_path);

    if (o.have_stage) {
        game.start_stage(o.stage);
        if (o.room) game.session().warp(o.room, o.x, o.y);
    }

    platform.set_patch_info(!patch_info.empty() ? patch_info : patch_error.empty() ? "Japanese" : "Japanese (patch failed)");
    if (!patch_error.empty()) platform.toast("Translation not applied", patch_error);
    // The console's sound at the device's rate; rebuilt when the menu changes the rate.
    auto apu = std::make_unique<mmr::Apu>(rom, platform.sample_rate());
    mmr::AudioPost post;
    std::vector<std::int16_t> pcm, recorded;
    mmr::LcdFrame lcd{};
    mmr::RumbleWatch rumble;
    std::optional<mmr::GameDriver> saved_game;          // the debug menu's save state
    std::optional<mmr::SoundDriver> saved_sound;
    std::vector<std::uint8_t> saved_progress;               // achievement progress with the state
    // Rewind: the game after each of the last frames, newest at the back (about 20 KB each; the
    // stages are shared).  The back is always the game as it is now.
    struct Moment {
        mmr::GameDriver game;
        mmr::SoundDriver sound;
    };
    std::deque<Moment> history;
    bool rewound = false;                                   // rewind was used this session
    // RetroAchievements: reads the game's RAM and save RAM as the console's memory map.
    mmr::Achievements achievements(settings, [&] { return game.ram(); },
                                      [&]() -> const std::vector<std::uint8_t>& { return game.save_ram(); });
    achievements.set_cache(settings_path.parent_path() / "cache");
    achievements.start(rom_file, mmr::utf8_string(o.rom));
    mmr::Discord discord;
    // RecompLauncher's own achievements (recomplauncher.json); nothing without the launcher.
    mmr::LauncherAchievements launcher_achievements(MMR_VERSION);
    bool cheat_notice = false;
    double sample_debt = 0;
    long frames = 0;

    // One game frame: input, the game, cheats and rumble, then its sound at `rate` frames a second.
    // The wide view runs while a stage plays upright-held (sideways) and the window is wider than
    // the console's screen; it shows this frame's camera and sprites throughout.
    auto stage_state = [&] {
        using S = mmr::fmt::GameState;
        const auto st = game.state();
        return st == S::Gameplay || st == S::ExitOrDoor || st == S::ReloadRoom || st == S::RestartRoom;
    };
    auto wide_margin = [&] {
        return settings.wide_view && stage_state() ? platform.wide_margin() : 0;
    };
    std::vector<std::uint8_t> wide_lcd;
    auto step = [&](const mmr::PlatformInput& in, double rate) {
        const int margin = wide_margin();
        game.session().set_wide_margin(margin > 0 ? margin : -1);
        game.session().set_activation_margin(margin > 0 && settings.wide_activation ? margin : 0);
        game.set_latency(settings.latency, margin > 0);
        game.frame(in.held, in.pressed);
        mmr::apply_cheats(game, settings, in.held);
        if (settings.any_cheat()) launcher_achievements.casual("cheats");
        launcher_achievements.frame(game);
        // Achievements check the frame's memory; they wait while cheats are on.
        if (settings.achievements && settings.any_cheat()) {
            if (!cheat_notice && achievements.game_loaded())
                platform.toast("Achievements paused", "Turn the cheats off to earn them");
            cheat_notice = true;
            achievements.idle();
        } else {
            cheat_notice = false;
            if (settings.achievements) achievements.frame();
        }
        if (settings.rumble) {
            const auto kick = rumble.update(game);
            const float k = float(settings.rumble_strength) / 100.0f;
            if (kick.ms) platform.rumble(kick.low * k, kick.high * k, kick.ms);
        } else {
            rumble.update(game);
        }
        ++frames;
        if (settings.rewind_seconds > 0) {
            const auto keep = std::size_t(std::lround(settings.rewind_seconds * mmr::Platform::kFrameRate));
            history.push_back({game, sound});
            while (history.size() > keep) history.pop_front();
        } else if (!history.empty()) {
            history.clear();
        }
        const int sample_rate = platform.sample_rate();
        if (apu->sample_rate() != sample_rate) apu = std::make_unique<mmr::Apu>(rom, sample_rate);
        // Keep the device's queue near its target by stretching the frame's sound by up to 1 %.
        double ratio = 1.0;
        if (platform.has_audio()) {
            const double error = mmr::buffer_seconds(settings.audio_buffer) - double(platform.queued_audio()) / sample_rate;
            ratio += std::clamp(error * 0.2, -0.01, 0.01);
        }
        sample_debt += sample_rate / rate * ratio;
        const int n = int(sample_debt);
        sample_debt -= n;
        // Music plays in sound slot 3; effects take channels from it in slots 0-2.
        mmr::ApuMix mix;
        for (int c = 0; c < 4; ++c) {
            const int slot = sound.channel_slot(c);
            const int volume = slot == 3 || slot < 0 ? settings.music_volume : settings.effects_volume;
            mix.channel[std::size_t(c)] = (settings.channel_mute >> c) & 1 ? 0.0f : float(volume) / 100.0f;
        }
        mix.voice = (settings.channel_mute >> 4) & 1 ? 0.0f : mix.channel[1];
        pcm.clear();
        apu->set_band_limited(settings.band_limited);
        apu->set_wahoo(settings.wahoo);
        apu->set_mix(mix);
        apu->set_regs(sound.regs());
        apu->render(n, pcm);
        post.process(pcm, sample_rate, settings);
        if (apu->take_pcm_finished()) sound.pcm_finished();
        platform.queue_audio(pcm);
        if (!o.wav.empty()) recorded.insert(recorded.end(), pcm.begin(), pcm.end());
    };
    auto render = [&] {
        if (frames == o.frames && !o.screenshot.empty()) platform.screenshot(o.screenshot);
        platform.set_upright(game.vertical());
        platform.set_info(settings.show_info ? mmr::debug_info(game) : std::vector<std::string>{});
        if (platform.debug_view()) {
            platform.present_debug(game.session());
            return;
        }
        auto regs = game.display_video();
        if (!settings.show_bg) regs.control &= ~0x01u;
        if (!settings.show_fg) regs.control &= ~0x02u;
        if (!settings.show_sprites) regs.control &= ~0x04u;
        if (const int margin = wide_margin(); margin > 0) {
            const auto ram = game.ram();
            mmr::WideSource src;
            src.margin = margin;
            src.camera_x = (ram[0x13A0] | ram[0x13A1] << 8) >> 4;
            src.camera_y = (ram[0x13A2] | ram[0x13A3] << 8) >> 4;
            // The pause menu and the signs are sprites in the console's table, drawn over the
            // middle; the objects' wide list would show tiles the menu has overwritten.
            src.sprites = game.menu_sprites() ? nullptr : &game.session().wide_sprite_list();
            if (game.vertical()) {
                // The game reads the camera's x signed here (refresh_map2): it starts left of 0.
                src.camera_x = std::int16_t(ram[0x13A0] | ram[0x13A1] << 8) >> 4;
                src.rows = true;                              // the picture widens along LCD lines
                src.hud_columns = 16;                         // the hearts, gems and lives strip
                if (ram[0x13FF] == 0x61 || ram[0x13FF] == 0x62) src.hud_right_columns = 16;   // the EX timer
            } else {
                src.hud_bottom = mmr::kLcdHeight - 8;          // the hearts, gems and lives strip
                src.hud_top = ram[0x13FF] == 0x61 || ram[0x13FF] == 0x62 ? 8 : 0;   // the EX timer strip
            }
            // Doors and the death effect draw over the console's screen only: beside it, just the
            // background then.
            // The goal iris keeps the stage beside the screen too (its circle goes on there).
            const bool plain = (game.state() != mmr::fmt::GameState::Gameplay && !game.iris_running()) ||
                               game.session().dying();
            const auto& session = game.session();
            // Upright rooms end where the screen does: past an end the wall goes on (no backdrop
            // to show there, screen 1 holds only the HUD).
            const bool up = src.rows;
            if (!plain) src.map2 = [&session, up](int tx, int ty) { return session.room_word(tx, ty, up); };
            mmr::render_wide(ram, regs, src, wide_lcd);
            if (src.rows) platform.present_wide(wide_lcd, mmr::kLcdWidth, mmr::kLcdHeight + 2 * margin);
            else platform.present_wide(wide_lcd, mmr::kLcdWidth + 2 * margin, mmr::kLcdHeight);
            return;
        }
        mmr::render_lcd(game.ram(), regs, lcd);
        platform.present(lcd);
    };
    // Puts the game back to a copy.  The driver refers to this sound driver; both are rebuilt in
    // place from the copies.
    auto restore = [&](const mmr::GameDriver& g, const mmr::SoundDriver& snd) {
        std::destroy_at(&sound);
        std::construct_at(&sound, snd);
        std::destroy_at(&game);
        std::construct_at(&game, g);
        game.session().rebase_room(g.session());
    };
    // One rewind step: drop the newest moment and go back to the one before.
    auto rewind_step = [&] {
        if (history.size() < 2) return;
        history.pop_back();
        restore(history.back().game, history.back().sound);
        if (!rewound) {
            rewound = true;
            launcher_achievements.casual("rewind");
        }
    };
    // The debug menu's commands.
    // Answers to a command: in the menu under its items, in the game as a pop-up.
    auto tell = [&](const std::string& title, const std::string& text) {
        if (platform.menu_open()) platform.set_menu_status(text);
        else platform.toast(title, text);
    };
    auto command = [&](mmr::Menu::Command c) {
        using C = mmr::Menu::Command;
        if (c == C::Warp && settings.achievements && achievements.game_loaded()) {
            platform.set_menu_status("Warp is off while achievements are on");
        } else if (c == C::Warp) {
            game.start_stage(settings.warp_stage);
            launcher_achievements.casual("warp");
            history.clear();
            platform.stop_fast();
            platform.reset_afterglow();
            platform.set_menu_status("Warped to " + std::to_string(settings.warp_stage / 6 + 1) + "-" +
                                     std::to_string(settings.warp_stage % 6 + 1));
        } else if (c == C::SaveState) {
            saved_game.emplace(game);
            saved_game->session().rebase_room(game.session());
            saved_sound.emplace(sound);
            saved_progress = achievements.save_progress();
            tell("Save state", "State saved");
        } else if (c == C::LoadState) {
            if (!saved_game) {
                tell("Save state", "No state saved yet");
                return;
            }
            restore(*saved_game, *saved_sound);
            launcher_achievements.casual("save_state");
            history.clear();
            platform.stop_fast();
            achievements.load_progress(saved_progress);
            platform.reset_afterglow();
            tell("Save state", "State loaded");
        } else if (c == C::Login) {
            settings.achievements = true;
            achievements.login(settings.ra_user, platform.take_password());
            platform.set_menu_status("Logging in...");
        } else if (c == C::Logout) {
            achievements.logout();
            platform.set_menu_status("Logged out");
        } else if (c == C::AchievementsToggle && settings.achievements && !achievements.logged_in()) {
            achievements.reconnect();                                    // a saved token logs in again
        }
    };

    Clock::time_point next = Clock::now(), last = next;
    const auto begin = next;
    double owed = 0;                                       // game frames due (VSync pacing)
    long refreshes = 0;
    Clock::time_point presented = Clock::now();
    mmr::Sync sync = mmr::Sync::Timer;
    auto fps_since = Clock::now();
    long fps_base = 0;
    long tick = 0;
    while (!platform.should_quit() && frames != o.frames && tick != o.ticks) {
        ++tick;
        for (const auto& [t, spec] : o.keys) {
            // NAME or NAME:HOLD (ticks the key stays down)
            const auto c = spec.find(':');
            const std::string name = spec.substr(0, c);
            const long hold = c == std::string::npos ? 0 : std::stol(spec.substr(c + 1));
            SDL_Event e{};
            e.key.keysym.scancode = SDL_GetScancodeFromName(name.c_str());
            if (t == tick) { e.type = SDL_KEYDOWN; SDL_PushEvent(&e); platform.set_test_key(e.key.keysym.scancode, true); }
            if (t + std::max(hold, 2L) == tick) { e.type = SDL_KEYUP; SDL_PushEvent(&e); platform.set_test_key(e.key.keysym.scancode, false); }
        }
        for (std::size_t n = 0; n < o.touches.size(); ++n) {
            // X,Y or X,Y:HOLD: a finger down at that place of the window, up HOLD ticks later
            const auto& [t, spec] = o.touches[n];
            const auto comma = spec.find(','), c = spec.find(':');
            const long hold = c == std::string::npos ? 2 : std::stol(spec.substr(c + 1));
            SDL_Event e{};
            e.tfinger.touchId = 1;
            e.tfinger.fingerId = SDL_FingerID(n + 1);
            e.tfinger.x = std::stof(spec.substr(0, comma));
            e.tfinger.y = std::stof(spec.substr(comma + 1, c == std::string::npos ? std::string::npos : c - comma - 1));
            if (t == tick) { e.type = SDL_FINGERDOWN; SDL_PushEvent(&e); }
            if (t + std::max(hold, 2L) == tick) { e.type = SDL_FINGERUP; SDL_PushEvent(&e); }
        }
        for (const auto& [t, spec] : o.pokes)
            if (t == tick) {
                const auto eq = spec.find('=');
                game.session().poke(unsigned(std::stoul(spec.substr(0, eq), nullptr, 16)),
                                    std::uint8_t(std::stoul(spec.substr(eq + 1), nullptr, 16)));
            }
        for (const auto& [t, file] : o.shots)
            if (t == tick) platform.screenshot(file);
        // Network answers, pop-ups and the menu's achievement page.
        achievements.pump();
        for (mmr::Achievements::Toast t; achievements.take_toast(t);) platform.toast(t.title, t.text, t.badge);
        {
            std::string name;
            for (mmr::Image badge; achievements.take_badge(name, badge);) platform.set_badge(name, badge);
        }
        if (achievements.take_settings_changed()) settings.save(settings_path);
        discord.set_enabled(settings.discord);
        if (settings.discord) discord.show(mmr::presence(game, platform.menu_open()));
        if (platform.menu_open()) {
            platform.set_discord_status(discord.status());
            mmr::Menu::AchievementInfo info{achievements.status(), achievements.game_title(), {}, achievements.hardcore_warning()};
            for (auto& e : achievements.entries())
                info.list.push_back({e.title, e.description, e.badge, e.group, e.progress, e.unlocked_on, e.points, e.unlocked, e.rarity});
            platform.set_achievement_info(std::move(info));
            if (settings.achievements) achievements.idle();
            launcher_achievements.idle();
        }
        if (platform.take_settings_changed()) settings.save(settings_path);
        if (!platform.menu_open()) command(platform.take_command());       // save state buttons
        if (settings.sync != sync) {
            sync = settings.sync;
            platform.set_vsync(sync != mmr::Sync::Timer);
            next = last = Clock::now();
            owed = 0;
        }
        if (const double dt = std::chrono::duration<double>(Clock::now() - fps_since).count(); dt >= 0.5) {
            platform.set_fps(double(frames - fps_base) / dt);
            fps_base = frames;
            fps_since = Clock::now();
        }
        if (platform.menu_open()) {                        // the game is paused under the menu
            platform.poll_input();
            command(platform.take_command());
            render();
            if (sync == mmr::Sync::Timer) std::this_thread::sleep_for(std::chrono::milliseconds(8));
            next = last = Clock::now();
            owed = 0;
            continue;
        }
        const double speed = std::clamp(settings.speed, 25, 200) / 100.0;
        const double rate = mmr::Platform::kFrameRate * speed;
        const auto period = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / rate));
        // Fast forward runs several game frames per frame shown, each with its share of the sound;
        // rewind goes back one moment per frame shown, without sound.
        auto run_frames = [&](const mmr::PlatformInput& in, int due, double run_rate) {
            platform.set_mark(in.rewind ? "<< Rewind" : in.fast ? ">> " + std::to_string(settings.fast_speed) + "x" : "");
            if (in.rewind) {
                for (int i = 0; i < due; ++i) rewind_step();
                return;
            }
            const int times = in.fast ? settings.fast_speed : 1;
            for (int i = 0; i < due * times && frames != o.frames; ++i)
                step(i == 0 ? in : mmr::PlatformInput{in.held, 0}, run_rate * times);
        };

        if (sync == mmr::Sync::Timer) {
            const auto now = Clock::now();
            if (now < next) {
                std::this_thread::sleep_until(next);
                continue;
            }
            if (now - next > period * kMaxCatchUp) next = now;
            const auto in = platform.poll_input();
            if (platform.menu_open()) continue;
            const bool hold = platform.paused() && !platform.take_step();
            if (!hold) run_frames(in, 1, rate);
            next += period;
            if (Clock::now() < next || frames == o.frames || hold) render();
            continue;
        }
        // VSync: present blocks until the display's next refresh.  The game frames due since the
        // last refresh run first (VSync), or one every N refreshes (Lock).
        const auto in = platform.poll_input();
        if (platform.menu_open()) continue;
        int due = 0;
        double run_rate = rate;
        if (sync == mmr::Sync::VSync) {
            const auto now = Clock::now();
            owed += std::chrono::duration<double>(now - last).count() * rate;
            last = now;
            owed = std::min(owed, double(kMaxCatchUp));
            due = int(owed);
            owed -= due;
        } else {
            const int hz = platform.display_refresh() > 0 ? platform.display_refresh() : 60;
            const int every = std::max(1, int(std::lround(hz / mmr::Platform::kFrameRate)));
            run_rate = double(hz) / every;
            due = ++refreshes % every == 0 ? 1 : 0;
        }
        if (platform.paused()) due = platform.take_step() ? 1 : 0;
        run_frames(in, due, run_rate);
        render();
        // If the driver ignores VSync, presenting returns at once: wait out the refresh ourselves.
        const int hz = platform.display_refresh() > 0 ? platform.display_refresh() : 60;
        const auto refresh = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(0.95 / hz));
        if (const auto now = Clock::now(); now - presented < refresh) std::this_thread::sleep_until(presented + refresh);
        presented = Clock::now();
    }
    settings.save(settings_path);
    const double seconds = std::chrono::duration<double>(Clock::now() - begin).count();
    std::printf("%ld frames in %.2f s (%.2f Hz), %d audio underruns, %d objects without a port\n",
                frames, seconds, double(frames) / seconds, platform.underruns(), game.skipped_spawns());
    if (!o.wav.empty()) write_wav(o.wav, recorded, platform.sample_rate());
    return 0;
}

}  // namespace

int main(int argc, char* argv[]) {
    try {
        return run(parse(argc, argv));
    } catch (const std::exception& e) {
        std::fprintf(stderr, "moonlight-museum-recompiled: %s\n", e.what());
        return 1;
    }
}
