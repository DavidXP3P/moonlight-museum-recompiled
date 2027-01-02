#include "menu.hpp"
#include "setup_screen.hpp"
#include "game_files.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <iterator>

#include "lcd_filter.hpp"

namespace mmr {

namespace {
using Command = Menu::Command;
using Kind = Menu::Kind;
using Page = Menu::Page;

constexpr Page kOptions[] = {Page::Display, Page::Look, Page::Audio, Page::Controls, Page::Game};
constexpr const char* kOptionNames[] = {"Display", "Look", "Sound", "Controls", "Game"};
constexpr Page kExtras[] = {Page::Cheats, Page::Debug};
constexpr const char* kExtraNames[] = {"Cheats", "Debug"};

template <std::size_t N>
int find(const Page (&group)[N], Page p) {
    for (std::size_t i = 0; i < N; ++i)
        if (group[i] == p) return int(i);
    return -1;
}

std::string key_names(const std::array<SDL_Scancode, 2>& codes) {
    std::string out;
    for (const SDL_Scancode c : codes) {
        if (c == SDL_SCANCODE_UNKNOWN) continue;
        if (!out.empty()) out += ", ";
        out += SDL_GetScancodeName(c);
    }
    return out.empty() ? "-" : out;
}


std::string percent(int v) { return std::to_string(v) + "%"; }

std::string stage_name(int index) { return std::to_string(index / 6 + 1) + "-" + std::to_string(index % 6 + 1); }

bool selectable(Kind k) { return k != Kind::Info && k != Kind::Header; }

// Item builders.
Menu::Item header(std::string label) { return {std::move(label), "", Kind::Header, "", {}, {}}; }
Menu::Item info(std::string label, std::string value, std::string help = {}) {
    return {std::move(label), std::move(value), Kind::Info, std::move(help), {}, {}};
}
Menu::Item toggle(std::string label, const Settings& s, bool Settings::*field, std::string help,
                  Command c = Command::None, const char* on = "On", const char* off = "Off") {
    Menu::Item it{std::move(label), s.*field ? on : off, Kind::Toggle, std::move(help),
                  [field, c](Settings& x, int) { x.*field = !(x.*field); return c; }, {}};
    it.on = s.*field;
    return it;
}
template <typename F>
Menu::Item choice(std::string label, std::string value, std::string help, F&& change) {
    return {std::move(label), std::move(value), Kind::Choice, std::move(help), std::forward<F>(change), {}};
}
template <typename F>
Menu::Item cycle(std::string label, std::string value, std::string help, F get_set, int count, Command c = Command::None) {
    return choice(std::move(label), std::move(value), std::move(help), [get_set, count, c](Settings& s, int dir) {
        int& v = get_set(s);
        v = (v + dir + count) % count;
        return c;
    });
}
// A `lo`..`hi` value in steps; 0 reads `zero` when given ("Off").
Menu::Item slider(std::string label, const Settings& s, int Settings::*field, std::string help, int step = 10,
                  const char* zero = nullptr, int hi = 100, int lo = 0) {
    const int v = s.*field;
    Menu::Item it{std::move(label), v == 0 && zero ? std::string(zero) : percent(v), Kind::Slider, std::move(help),
                  [field, step, hi, lo](Settings& x, int dir) {
                      x.*field = std::clamp(x.*field + step * dir, lo, hi);
                      return Command::None;
                  }, {}};
    it.fill = float(std::clamp(v, 0, hi)) / float(hi);
    return it;
}

// The help of a choice explains the value that is set.
const char* scale_help(ScaleMode m) {
    switch (m) {
        case ScaleMode::Integer: return "All pixels the same size: sharpest, with a border";
        case ScaleMode::Stretch: return "Fills the window, even if it distorts the picture";
        default: return "As big as the window allows, in its own shape";
    }
}
/// The next (d = 1) or previous choice in the menu's order.
template <class T, std::size_t N>
T in_order(const T (&order)[N], T now, int d) {
    std::size_t at = 0;
    while (at < N && order[at] != now) ++at;
    return order[(at % N + N + std::size_t(d + int(N))) % N];
}
const char* background_help(Background b) {
    switch (b) {
        case Background::Blur: return "A blurred copy of the game beside the picture";
        case Background::Image: return "Your own BMP picture (path in settings.ini)";
        case Background::Stars: return "Twinkling stars, the moon, a rare shooting star";
        case Background::Stones: return "Dream stones turn and drift in the deep";
        case Background::Clouds: return "Banks of cloud drift by under the moon";
        case Background::Sea: return "The moon over a calm sea";
        case Background::Museum: return "The game hangs on the wall in a gold frame";
        default: return "The space beside the picture stays dark";
    }
}
const char* sync_help(Sync s) {
    switch (s) {
        case Sync::VSync: return "No tearing, but a little more delay";
        case Sync::Lock: return "Smoothest, but the speed follows your display";
        default: return "The console's exact speed; scrolling may tear";
    }
}
const char* shader_help(Shader s) {
    switch (s) {
        case Shader::None: return "Plain, sharp pixels";
        case Shader::LcdShadow: return "Dark pixels cast a faint shadow, as on the handheld";
        case Shader::DotMatrix: return "Every pixel is a round dot";
        case Shader::Crt: return "Scanlines and a glow, like an old TV";
        case Shader::Soft: return "Blurs the pixel edges a little";
        case Shader::Xbr: return "Turns stair steps into smooth diagonals";
        case Shader::Vhs: return "Colour bleeds and lines wobble, like a video tape";
        case Shader::Tube: return "A TV with a bulging tube and round corners";
        case Shader::Film: return "Sepia, grain and scratches, like a silent film";
        case Shader::Moonlight: return "Indigo shadows and a soft moon-coloured shine";
        case Shader::Comic: return "Printed in dots of ink on yellowed paper";
        case Shader::Pencil: return "Hatched by hand on drawing paper";
        case Shader::Mosaic: return "Every pixel is a small glazed tile";
        case Shader::Stitch: return "Every pixel is a cross of thread on cloth";
        default: return "Redraws the pixel art with finer edges";
    }
}
const char* filter_help(AudioFilter f) {
    switch (f) {
        case AudioFilter::Speaker: return "Thin and bright, like the handheld's speaker";
        case AudioFilter::Soft: return "Takes the sharp edge off the high notes";
        default: return "The full sound of the handheld's headphone jack";
    }
}
const char* latency_help(int level) {
    switch (level) {
        case 0: return "A press shows two frames later, like the console";
        case 1: return "A press shows one frame later";
        default: return "A press shows at once: feels the most direct";
    }
}

constexpr const char* kKeyboardRows[] = {"1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm_.@", "^ <!"};
}  // namespace

// ------------------------------------------------------------------ pages --

void Menu::open() {
    open_ = true;
    capture_ = -1;
    status_.clear();
    quit_armed_ = false;
    page_ = Page::Main;
    cursor_ = 0;
}

void Menu::close() {
    open_ = false;
    capture_ = -1;
    edit_cancel();
}

void Menu::go(Page p, int cursor) {
    cursors_[int(page_)] = cursor_;
    page_ = p;
    cursor_ = cursor >= 0 ? cursor : cursors_[int(p)];
    status_.clear();
    quit_armed_ = false;
    capture_ = -1;
    edit_cancel();
    if (find(kOptions, p) >= 0) last_options_ = p;
    if (find(kExtras, p) >= 0) last_extras_ = p;
}

void Menu::tab(int dir) {
    if (const int i = find(kOptions, page_); i >= 0) go(kOptions[(i + dir + 5) % 5]);
    else if (const int j = find(kExtras, page_); j >= 0) go(kExtras[(j + dir + 2) % 2]);
}

void Menu::select_tab(int index) {
    if (find(kOptions, page_) >= 0 && index >= 0 && index < 5) go(kOptions[index]);
    else if (find(kExtras, page_) >= 0 && index >= 0 && index < 2) go(kExtras[index]);
}

Menu::Tabs Menu::tabs() const {
    Tabs t;
    if (const int i = find(kOptions, page_); i >= 0) {
        t.names.assign(std::begin(kOptionNames), std::end(kOptionNames));
        t.active = i;
    } else if (const int j = find(kExtras, page_); j >= 0) {
        t.names.assign(std::begin(kExtraNames), std::end(kExtraNames));
        t.active = j;
    }
    return t;
}

std::string Menu::title() const {
    if (find(kOptions, page_) >= 0) return "Options";
    if (find(kExtras, page_) >= 0) return "Extras";
    switch (page_) {
        case Page::Main: return "Moonlight Museum";
        case Page::Keys: return "Keyboard keys";
        case Page::Pad: return "Controller buttons";
        case Page::Achievements: return "Achievements";
        case Page::AchievementList: return "Achievement list";
        default: return "";
    }
}

std::vector<Menu::Item> Menu::items(const Settings& s) const {
    std::vector<Item> out;
    auto* self = const_cast<Menu*>(this);
    auto page = [self](Page p) { return [self, p](Settings&) { self->go(p); return Command::None; }; };
    auto action = [](std::string label, std::string help, std::function<Command(Settings&)> f, std::string value = {}) {
        return Item{std::move(label), std::move(value), Kind::Action, std::move(help), {}, std::move(f)};
    };
    auto link = [&](std::string label, Page p, std::string help, std::string value = {}) {
        return Item{std::move(label), std::move(value), Kind::Page, std::move(help), {}, page(p)};
    };
    switch (page_) {
        case Page::Main:
            out.push_back(action("Resume", "Back to the game", [self](Settings&) { self->close(); return Command::Close; }));
            out.push_back(link("Options", last_options_, "Display, look, sound, controls, language, Discord"));
            out.push_back(link("Achievements", Page::Achievements, "RetroAchievements: log in and see your progress",
                               s.achievements ? (s.ra_token.empty() ? "Not logged in" : "On") : "Off"));
            out.push_back(link("Extras", last_extras_, "Cheats, wahoo mode, save states and more",
                               s.any_cheat() ? "Cheats on" : ""));
            out.push_back(action(quit_armed_ ? "Quit game? Press again" : "Quit game", "Close the game (your save is kept)",
                                 [self](Settings&) {
                                     if (!self->quit_armed_) {
                                         self->quit_armed_ = true;
                                         return Command::None;
                                     }
                                     return Command::Quit;
                                 }));
            break;

        case Page::Display:
#ifndef __ANDROID__
            out.push_back(toggle("Fullscreen", s, &Settings::fullscreen, "Fill the whole screen (also F11)", Command::ApplyVideo));
            out.push_back(choice("Window size", std::to_string(s.window_scale) + "x", "Times the handheld's 224 x 144 pixels",
                                 [](Settings& x, int d) { x.window_scale = std::clamp(x.window_scale + d, 1, 8); return Command::ApplyVideo; }));
            out.push_back(cycle("Window shape", aspect_name(s.aspect), "From the handheld's shape up to 32:9",
                                [](Settings& x) -> int& { return x.aspect; }, kAspectCount, Command::ApplyVideo));
#endif
            out.push_back(choice("Scaling", scale_mode_name(s.scale), scale_help(s.scale),
                                 [](Settings& x, int d) {
                                     x.scale = ScaleMode((int(x.scale) + d + kScaleModeCount) % kScaleModeCount);
                                     return Command::None;
                                 }));
            out.push_back(choice("Beside the picture",
                                 s.background == Background::Image && s.background_image.empty() ? "Image (none set)"
                                                                                                  : background_name(s.background),
                                 background_help(s.background),
                                 [](Settings& x, int d) {
                                     x.background = in_order(kBackgroundMenuOrder, x.background, d);
                                     return Command::None;
                                 }));
            if (s.background != Background::Black)
                out.push_back(slider("Its brightness", s, &Settings::background_light, "How bright the space beside the picture is", 10,
                                     nullptr, 100, 20));
            if (background_moves(s.background))
                out.push_back(toggle("It moves", s, &Settings::background_motion, "Off: it stands still"));
            out.push_back(header("Wide view"));
            out.push_back(toggle("Wide stage view", s, &Settings::wide_view, "More of the stage at the sides of a wide window"));
            out.push_back(toggle("Enemies wake up", s, &Settings::wide_activation,
                                 s.wide_activation ? "Enemies move once you see them; plays differently"
                                                   : "Enemies start moving where they do on the console", Command::None, "Early", "As original"));
            out.push_back(header("Timing"));
            out.push_back(choice("Frame pacing", sync_name(s.sync), sync_help(s.sync),
                                 [](Settings& x, int d) {
                                     x.sync = Sync((int(x.sync) + d + kSyncCount) % kSyncCount);
                                     return Command::None;
                                 }));
            out.push_back(toggle("Show FPS", s, &Settings::show_fps, "Frames per second in the corner (original: 75.47)"));
            break;

        case Page::Look:
            out.push_back(cycle("LCD colours", palette_name(s.palette), "The tint of the screen",
                                [](Settings& x) -> int& { return x.palette; }, kPaletteCount));
            out.push_back(slider("LCD grid", s, &Settings::grid, "Thin lines between the pixels, as on a real LCD", 25, "Off"));
            out.push_back(slider("LCD afterglow", s, &Settings::ghosting, "Moving things leave a short trail; softens flicker", 25, "Off"));
            out.push_back(header("Shader"));
            out.push_back(choice("Shader", shader_name(Shader(s.shader)), shader_help(Shader(s.shader)),
                                 [](Settings& x, int d) {
                                     x.shader = int(in_order(kShaderMenuOrder, Shader(x.shader), d));
                                     return Command::None;
                                 }));
            out.push_back(slider("Strength", s, &Settings::shader_strength, "How strongly the shader shows", 10));
            break;

        case Page::Audio: {
            out.push_back(slider("Volume", s, &Settings::volume, "How loud the whole game is"));
            out.push_back(slider("Music", s, &Settings::music_volume, "How loud the music is"));
            out.push_back(slider("Effects", s, &Settings::effects_volume, "How loud jumps, hits and voices are"));
            out.push_back(toggle("Mute", s, &Settings::mute, "All sound off"));
            out.push_back(header("Sound"));
            out.push_back(choice("Sound like", audio_filter_name(s.audio_filter), filter_help(s.audio_filter),
                                 [](Settings& x, int d) {
                                     x.audio_filter = AudioFilter((int(x.audio_filter) + d + kAudioFilterCount) % kAudioFilterCount);
                                     return Command::None;
                                 }));
            out.push_back(toggle("Output", s, &Settings::stereo, "Stereo, or the same sound in both ears", Command::None, "Stereo", "Mono"));
            out.push_back(toggle("Synthesis", s, &Settings::band_limited, s.band_limited ? "High notes and noise come out clean"
                                                : "Rawer, with some hiss",
                                 Command::None, "Band-limited", "Classic"));
            out.push_back(header("Device"));
            out.push_back(choice("Sample rate", std::to_string(s.sample_rate) + " Hz", "48000 Hz fits almost every PC",
                                 [](Settings& x, int) { x.sample_rate = x.sample_rate == 48000 ? 44100 : 48000; return Command::ApplyAudio; }));
            out.push_back(choice("Buffer", buffer_name(s.audio_buffer), "Low reacts faster; pick Safe if the sound crackles",
                                 [](Settings& x, int d) { x.audio_buffer = std::clamp(x.audio_buffer + d, 0, kBufferCount - 1); return Command::ApplyAudio; }));
            out.push_back(header("Channels"));
            static constexpr const char* kChannels[5] = {"Channel 1", "Channel 2", "Channel 3", "Channel 4 (noise)", "Voice samples"};
            for (unsigned c = 0; c < 5; ++c) {
                Item it{kChannels[c], (s.channel_mute >> c) & 1 ? "Off" : "On", Kind::Toggle,
                        "One of the sound chip's voices on or off",
                        [c](Settings& x, int) { x.channel_mute ^= 1u << c; return Command::None; }, {}};
                it.on = !((s.channel_mute >> c) & 1);
                out.push_back(std::move(it));
            }
            break;
        }

        case Page::Controls:
            out.push_back(cycle("Input lag", latency_name(s.latency), latency_help(s.latency),
                                [](Settings& x) -> int& { return x.latency; }, kLatencyLevels));
            out.push_back(toggle("Rumble", s, &Settings::rumble, "The controller shakes on hits, doors and goals"));
            out.push_back(slider("Rumble strength", s, &Settings::rumble_strength, "How strongly the controller shakes"));
            out.push_back(slider("Stick dead zone", s, &Settings::stick_dead_zone, "How far to push the stick before Klonoa moves", 5,
                                 nullptr, 80, 10));
            out.push_back(header("Rewind and fast forward"));
        {
            // The buttons, as bound: "Backspace / LB".
            auto bound = [&](Action a) {
                std::string k = key_names(s.keys[std::size_t(a)]);
                if (s.pad[std::size_t(a)] != SDL_CONTROLLER_BUTTON_INVALID) k += " / " + pad_button_name(s.pad[std::size_t(a)], pad_style_);
                return k;
            };
            out.push_back(choice("Rewind", s.rewind_seconds ? "Up to " + std::to_string(s.rewind_seconds) + " s" : "Off",
                                 s.rewind_seconds ? "Hold " + bound(Action::Rewind) + " to go back in time" : "Rewind is off",
                                 [](Settings& x, int d) {
                                     int i = 0;
                                     while (i < 4 && kRewindChoices[i] < x.rewind_seconds) ++i;
                                     x.rewind_seconds = kRewindChoices[std::clamp(i + d, 0, 4)];
                                     return Command::None;
                                 }));
            out.push_back(choice("Fast forward", std::to_string(s.fast_speed) + "x",
                                 (s.fast_toggle ? "Press " : "Hold ") + bound(Action::FastForward) + " to play this much faster",
                                 [](Settings& x, int d) {
                                     int i = 0;
                                     while (i < 4 && kFastChoices[i] < x.fast_speed) ++i;
                                     x.fast_speed = kFastChoices[std::clamp(i + d, 0, 4)];
                                     return Command::None;
                                 }));
            out.push_back(toggle("Fast forward button", s, &Settings::fast_toggle,
                                 s.fast_toggle ? "One press on, the next one off" : "Fast only while you hold it", Command::None,
                                 "Switches", "Hold"));
        }
            if (SDL_GetNumTouchDevices() > 0) {
                out.push_back(header("Touch screen"));
                out.push_back(toggle("On-screen buttons", s, &Settings::touch_controls, "Shown while you play by touch"));
                out.push_back(slider("Button size", s, &Settings::touch_size, "How big the on-screen buttons are", 10, nullptr, 130, 80));
            }
            out.push_back(header("Buttons"));
            out.push_back(link("Keyboard keys", Page::Keys, "Your own keys, two for each action"));
            out.push_back(link("Controller buttons", Page::Pad, "Your own buttons, also for rewind and save states"));
            out.push_back(choice("Select in menus with", pad_button_name(s.menu_swap ? SDL_CONTROLLER_BUTTON_B : SDL_CONTROLLER_BUTTON_A, pad_style_),
                                 "The other button goes back; the game stays as it is",
                                 [](Settings& x, int) { x.menu_swap = !x.menu_swap; return Command::None; }));
            break;

        case Page::Keys:
        case Page::Pad:
            for (int a = 0; a < kActionCount; ++a) {
                std::string value = page_ == Page::Keys ? key_names(s.keys[std::size_t(a)]) : pad_button_name(s.pad[std::size_t(a)], pad_style_);
                if (capture_ == a) value = page_ == Page::Keys ? "Press a key..." : "Press a button...";
                out.push_back(action(action_name(Action(a)),
                                     page_ == Page::Keys ? "Select, then press a key (twice for a second key)"
                                                         : "Select, then press a button",
                                     [self, a](Settings&) { self->capture_ = a; return Command::None; }, value));
            }
            out.push_back(header(""));
            out.push_back(action("Reset to defaults", "Back to the standard layout", [self](Settings& x) {
                self->page_ == Page::Keys ? x.reset_keys() : x.reset_pad();
                self->status_ = "Back to the standard layout";
                return Command::None;
            }));
            break;

        case Page::Game: {
            std::string file = s.translation_patch.empty() ? "Beside the ROM"
                                                           : utf8_string(utf8_path(s.translation_patch).filename());
            if (editing_ == 3) file = edit_buffer_ + "_";
            if (file.size() > 22) file = ".." + file.substr(file.size() - 20);
            out.push_back(toggle("English translation", s, &Settings::translation,
                                 "The fan translation. Off: Japanese"));
            out.push_back({"Patch file", file, Kind::Text, "Found by itself if it lies beside the ROM", {},
                           [self](Settings& x) { self->start_edit(3, x.translation_patch); return Command::None; }});
            out.push_back(action("Choose patch file...", "Pick the patch with a file dialog", [](Settings& x) {
                const auto p = browse_for_file("Translation patch", "Patch", {".ips", ".bps", ".ups", ".zip"});
                if (!p.empty()) {
                    x.translation_patch = utf8_string(p);
                    x.translation = true;
                }
                return Command::None;
            }));
            out.push_back(info("Running now", patch_info_.empty() ? "Japanese" : patch_info_));
#ifndef __ANDROID__
            out.push_back(header("Discord"));
            out.push_back(toggle("Show on Discord", s, &Settings::discord, "Your profile shows the stage you are playing"));
            out.push_back(info("Status", discord_status_));
#endif
            break;
        }

        case Page::Achievements: {
            const bool logged = !s.ra_token.empty();
            out.push_back(toggle("Achievements", s, &Settings::achievements, "Earn RetroAchievements while you play (softcore)",
                                 Command::AchievementsToggle));
            out.push_back(info("Status", ra_.status));
            if (ra_.hardcore_warning) out.push_back(info("Hardcore unlocks", "Not with this emulator"));
            out.push_back(header("Account"));
            if (logged) {
                out.push_back(info("Logged in as", s.ra_user));
                out.push_back(action("Log out", "Forget the login here; your unlocks stay", [](Settings&) { return Command::Logout; }));
            } else {
                const std::string user = editing_ == 1 ? edit_buffer_ + "_" : (s.ra_user.empty() ? "-" : s.ra_user);
                const std::string pass = editing_ == 2 ? std::string(edit_buffer_.size(), '*') + "_"
                                                       : (password_.empty() ? "-" : std::string(password_.size(), '*'));
                out.push_back({"User name", user, Kind::Text, "Your retroachievements.org user name", {},
                               [self](Settings& x) { self->start_edit(1, x.ra_user); return Command::None; }});
                out.push_back({"Password", pass, Kind::Text, "Only sent to RetroAchievements, never saved", {},
                               [self](Settings&) { self->start_edit(2, {}); return Command::None; }});
                out.push_back(action("Log in", "Log in and load this game's achievements", [](Settings&) { return Command::Login; }));
            }
            out.push_back(header(""));
            out.push_back(toggle("Pop-ups", s, &Settings::ra_popups, "A message at the top when you unlock something"));
            out.push_back(link("Achievement list", Page::AchievementList, "Every achievement and whether you have it",
                               ra_.list.empty() ? "" : std::to_string(ra_.list.size())));
            break;
        }

        case Page::AchievementList:
            for (std::size_t i = 0; i < ra_.list.size(); ++i) {
                const auto& a = ra_.list[i];
                if (i == 0 || a.group != ra_.list[i - 1].group) out.push_back(header(a.group));
                std::string more = a.description;
                if (!a.unlocked_on.empty()) more += "\nUnlocked on " + a.unlocked_on + ".";
                else if (!a.progress.empty()) more += "\nSo far: " + a.progress + ".";
                if (a.rarity > 0) {
                    char line[48];
                    std::snprintf(line, sizeof line, "%s%.1f%% of players.", a.unlocked_on.empty() && a.progress.empty() ? "\n" : " ", double(a.rarity));
                    more += line;
                }
                Item it{a.title, "", Kind::Achievement, std::move(more), {}, {}};
                it.achievement = &a;
                it.on = a.unlocked;
                out.push_back(std::move(it));
            }
            if (ra_.list.empty()) out.push_back(info(s.ra_token.empty() ? "Log in to see the achievements" : "No achievements loaded", ""));
            break;

        case Page::Cheats:
            out.push_back(toggle("Infinite health", s, &Settings::infinite_health, "Klonoa gets his hearts back after every hit"));
            out.push_back(toggle("Infinite lives", s, &Settings::infinite_lives, "Fail as often as you like without a game over"));
            out.push_back(toggle("Freeze EX timer", s, &Settings::freeze_timer, "Stops the clock in the EX stages"));
            out.push_back(toggle("Moon jump", s, &Settings::moon_jump, "Hold jump to float upwards"));
            out.push_back(header("Just for fun"));
            out.push_back(toggle("Wahoo mode", s, &Settings::wahoo, "Every sound and every instrument: wahoo!"));
            break;

        case Page::Debug:
            out.push_back({"Warp to stage", stage_name(s.warp_stage), Kind::Choice, "Pick a stage, then select to go there",
                           [](Settings& x, int d) { x.warp_stage = (x.warp_stage + d + 36) % 36; return Command::None; },
                           [](Settings&) { return Command::Warp; }});
        {
            // The quick buttons, as bound: "F5", "F5 / LB".
            auto quick = [&](Action a) {
                std::string k = key_names(s.keys[std::size_t(a)]);
                if (s.pad[std::size_t(a)] != SDL_CONTROLLER_BUTTON_INVALID) k += " / " + pad_button_name(s.pad[std::size_t(a)], pad_style_);
                return k;
            };
            out.push_back(action("Save state", "Remember this moment until you quit",
                                 [](Settings&) { return Command::SaveState; }, quick(Action::SaveState)));
            out.push_back(action("Load state", "Go back to the saved moment",
                                 [](Settings&) { return Command::LoadState; }, quick(Action::LoadState)));
        }
            out.push_back(choice("Game speed", percent(s.speed), "Slower or faster than the original",
                                 [](Settings& x, int d) {
                                     static constexpr int kSpeeds[] = {25, 50, 100, 150, 200};
                                     int i = 0;
                                     while (i < 4 && kSpeeds[i] < x.speed) ++i;
                                     x.speed = kSpeeds[std::clamp(i + d, 0, 4)];
                                     return Command::None;
                                 }));
            out.push_back(header("Layers"));
            out.push_back(toggle("Background", s, &Settings::show_bg, "The far picture layer"));
            out.push_back(toggle("Foreground", s, &Settings::show_fg, "The near picture layer"));
            out.push_back(toggle("Sprites", s, &Settings::show_sprites, "Klonoa, enemies and items"));
            out.push_back(header("Tools"));
            out.push_back(action("Collision view", "Walls and objects as boxes (also F1)", [](Settings&) { return Command::ToggleCollision; }));
            out.push_back(toggle("Info overlay", s, &Settings::show_info, "Stage, position and object numbers"));
            break;
    }
    return out;
}

int Menu::first_selectable(const std::vector<Item>& list) const {
    for (int i = 0; i < int(list.size()); ++i)
        if (selectable(list[std::size_t(i)].kind)) return i;
    return 0;
}

std::vector<Menu::Line> Menu::lines(const Settings& s) const {
    const auto list = items(s);
    if (cursor_ < 0 || cursor_ >= int(list.size()) || !selectable(list[std::size_t(cursor_)].kind))
        cursor_ = first_selectable(list);
    std::vector<Line> out;
    for (int i = 0; i < int(list.size()); ++i) {
        const auto& it = list[std::size_t(i)];
        out.push_back({it.label, it.value, it.kind, i == cursor_, it.on, it.fill, i, it.achievement});
    }
    return out;
}

// ----------------------------------------------------------------- moving --

Command Menu::move(const Settings& s, int dir) {
    const auto list = items(s);
    const int n = int(list.size());
    if (n == 0) return Command::None;
    int c = cursor_;
    for (int tries = 0; tries < n; ++tries) {
        c = (c + dir + n) % n;
        if (selectable(list[std::size_t(c)].kind)) break;
    }
    cursor_ = c;
    status_.clear();
    quit_armed_ = false;
    return Command::None;
}

void Menu::hover(const Settings& s, int index) {
    const auto list = items(s);
    if (index < 0 || index >= int(list.size()) || !selectable(list[std::size_t(index)].kind) || index == cursor_) return;
    cursor_ = index;
    quit_armed_ = false;
}

Command Menu::click(Settings& s, int index) {
    const auto list = items(s);
    if (index < 0 || index >= int(list.size()) || !selectable(list[std::size_t(index)].kind)) return Command::None;
    if (index != cursor_) hover(s, index);
    return accept(s);
}

Command Menu::back() {
    status_.clear();
    switch (page_) {
        case Page::Main: close(); return Command::Close;
        case Page::Keys:
        case Page::Pad: go(Page::Controls); return Command::None;
        case Page::AchievementList: go(Page::Achievements); return Command::None;
        default: go(Page::Main); return Command::None;
    }
}

Command Menu::change(Settings& s, int dir) {
    auto list = items(s);
    if (cursor_ >= int(list.size())) return Command::None;
    const auto& item = list[std::size_t(cursor_)];
    if (item.kind == Kind::Achievement) {                // left / right skip through the long list
        int c = std::clamp(cursor_ + 5 * dir, 0, int(list.size()) - 1);
        while (c > 0 && c < int(list.size()) - 1 && !selectable(list[std::size_t(c)].kind)) c += dir;
        cursor_ = selectable(list[std::size_t(c)].kind) ? c : first_selectable(list);
        return Command::None;
    }
    // Left / right only change values; Toggles switch either way.
    if (item.kind == Kind::Page || item.kind == Kind::Action || item.kind == Kind::Text) return Command::None;
    return item.change ? item.change(s, dir) : Command::None;
}

Command Menu::accept(Settings& s) {
    auto list = items(s);
    if (cursor_ >= int(list.size())) return Command::None;
    const auto& item = list[std::size_t(cursor_)];
    if (item.enter) return item.enter(s);
    return item.change ? item.change(s, +1) : Command::None;
}

void Menu::capture_key(SDL_Scancode code, Settings& s) {
    if (capture_ < 0) return;
    auto& keys = s.keys[std::size_t(capture_)];
    // A second key for the same action keeps the first; a third replaces the pair.
    if (keys[0] != SDL_SCANCODE_UNKNOWN && keys[1] == SDL_SCANCODE_UNKNOWN && keys[0] != code) keys[1] = code;
    else keys = {code, SDL_SCANCODE_UNKNOWN};
    capture_ = -1;
}

void Menu::capture_pad(SDL_GameControllerButton button, Settings& s) {
    if (capture_ < 0) return;
    s.pad[std::size_t(capture_)] = button;
    capture_ = -1;
}

// ------------------------------------------------------------------- text --

void Menu::start_edit(int field, std::string text) {
    editing_ = field;
    edit_buffer_ = std::move(text);
    keyboard_ = {};
    keyboard_.rows.assign(std::begin(kKeyboardRows), std::end(kKeyboardRows));
    keyboard_.row = 1;
}

void Menu::text_input(const char* utf8) {
    if (!editing_) return;
    for (const char* c = utf8; *c; ++c)
        if (*c >= 32 && *c < 127 && edit_buffer_.size() < (editing_ == 3 ? 400u : 40u)) edit_buffer_ += *c;
}

void Menu::edit_done(Settings& s) {
    if (editing_ == 1) s.ra_user = edit_buffer_;
    else if (editing_ == 3) s.translation_patch = edit_buffer_;
    else if (editing_ == 2) password_ = edit_buffer_;
    edit_cancel();
}

void Menu::edit_cancel() {
    editing_ = 0;
    edit_buffer_.clear();
    keyboard_.shown = false;
}

void Menu::edit_key(SDL_Scancode code, Settings& s) {
    if (!editing_) return;
    if (code == SDL_SCANCODE_BACKSPACE) edit_backspace();
    else if (code == SDL_SCANCODE_ESCAPE) edit_cancel();
    else if (code == SDL_SCANCODE_RETURN || code == SDL_SCANCODE_KP_ENTER) edit_done(s);
}

void Menu::keyboard_move(int dx, int dy) {
    auto& k = keyboard_;
    const int rows = int(k.rows.size());
    if (rows == 0) return;
    auto width = [&](int r) { return int(k.rows[std::size_t(r)].size()); };
    if (dy) {
        const int from = width(k.row);
        k.row = (k.row + dy + rows) % rows;
        const int to = width(k.row);
        if (from != to) k.col = from > to ? k.col * to / from : k.col * to / from + to / from / 2;
    }
    k.col = (k.col + dx + width(k.row)) % width(k.row);
}

void Menu::keyboard_press(Settings& s) {
    auto& k = keyboard_;
    if (!editing_ || k.rows.empty()) return;
    const char c = k.rows[std::size_t(k.row)][std::size_t(k.col)];
    if (k.row == int(k.rows.size()) - 1) {
        if (c == '^') k.shift = !k.shift;
        else if (c == ' ') text_input(" ");
        else if (c == '<') edit_backspace();
        else if (c == '!') edit_done(s);
        return;
    }
    const char typed[2] = {k.shift ? char(std::toupper(static_cast<unsigned char>(c))) : c, 0};
    text_input(typed);
    k.shift = false;
}

// ---------------------------------------------------------------- footers --

std::string Menu::help(const Settings& s) const {
    if (capture_ >= 0) return capturing_keys() ? "Press the new key" : "Press the new button";
    if (editing_ == 2) return "Your password is never saved";
    const auto list = items(s);
    if (cursor_ >= 0 && cursor_ < int(list.size())) return list[std::size_t(cursor_)].help;
    return "";
}

std::vector<std::pair<Menu::Hint, std::string>> Menu::hints(const Settings& s) const {
    using H = Hint;
    if (editing_) {
        if (keyboard_.shown)
            return {{H::Type, "Type"}, {H::Delete, "Delete"}, {H::Shift, "Shift"}, {H::Space, "Space"}, {H::Done, "Done"}};
        return {{H::Done, "Done"}, {H::Cancel, "Cancel"}};
    }
    if (capture_ >= 0) return {{H::Cancel, "Cancel"}};
    std::vector<std::pair<Hint, std::string>> out;
    const auto list = items(s);
    const Kind k = cursor_ >= 0 && cursor_ < int(list.size()) ? list[std::size_t(cursor_)].kind : Kind::Action;
    if (k == Kind::Choice || k == Kind::Slider) out.push_back({H::Change, "Change"});
    else if (k == Kind::Toggle) out.push_back({H::Select, "Switch"});
    else if (k == Kind::Text) out.push_back({H::Select, "Type"});
    else if (page_ == Page::Main && quit_armed_ && cursor_ == 4) out.push_back({H::Confirm, "Quit"});
    else if (k == Kind::Achievement) out.push_back({H::Skip, "Skip 5"});
    else if (k != Kind::Info) out.push_back({H::Select, "Select"});
    if (page_ == Page::Debug && cursor_ == 0) out.push_back({H::Select, "Warp"});
    if (!tabs().names.empty()) out.push_back({H::Tabs, "Tabs"});
    out.push_back({H::Back, page_ == Page::Main ? "Resume" : "Back"});
    if (page_ != Page::Main) out.push_back({H::Resume, "Resume"});
    return out;
}

std::string Menu::note(const Settings& s) const {
    if (!status_.empty()) return status_;
    if (page_ == Page::Main && quit_armed_) return "Press again to quit";
    if (page_ == Page::Cheats && s.any_cheat() && s.achievements) return "Achievements wait while cheats are on";
    if (page_ == Page::Game && cursor_ < 3) return "Changes take effect when the game starts again";
    return "";
}

}  // namespace mmr
