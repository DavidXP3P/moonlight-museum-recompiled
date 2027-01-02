#include "settings.hpp"

#include "lcd_filter.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>

namespace mmr {

namespace {
constexpr const char* kActionKeys[kActionCount] = {"up", "down", "left", "right", "a", "b", "start", "menu",
                                                         "save_state", "load_state", "rewind", "fast_forward"};

std::string trim(std::string s) {
    const auto b = s.find_first_not_of(" \t\r");
    const auto e = s.find_last_not_of(" \t\r");
    return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
}

int to_int(const std::string& v, int lo, int hi, int fallback) {
    char* end = nullptr;
    const long n = std::strtol(v.c_str(), &end, 10);
    if (end == v.c_str()) return fallback;
    return int(std::clamp<long>(n, lo, hi));
}

bool to_bool(const std::string& v) { return v == "1" || v == "true" || v == "on" || v == "yes"; }
}  // namespace

const char* action_name(Action a) {
    static constexpr const char* kNames[kActionCount] = {"Up", "Down", "Left", "Right", "Jump (A)", "Wind (B)", "Start",
                                                         "Menu", "Save state", "Load state", "Rewind", "Fast forward"};
    return kNames[int(a)];
}

PadStyle pad_style(SDL_GameController* pad) {
    if (!pad) return PadStyle::Xbox;
    switch (SDL_GameControllerGetType(pad)) {
        case SDL_CONTROLLER_TYPE_PS3:
        case SDL_CONTROLLER_TYPE_PS4:
        case SDL_CONTROLLER_TYPE_PS5: return PadStyle::PlayStation;
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO:
#if SDL_VERSION_ATLEAST(2, 24, 0)
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
#endif
            return PadStyle::Nintendo;
        default: return PadStyle::Xbox;
    }
}

std::string pad_button_name(SDL_GameControllerButton b, PadStyle style) {
    const bool ps = style == PadStyle::PlayStation, nin = style == PadStyle::Nintendo;
    switch (b) {
        case SDL_CONTROLLER_BUTTON_A: return ps ? "Cross" : "A";
        case SDL_CONTROLLER_BUTTON_B: return ps ? "Circle" : "B";
        case SDL_CONTROLLER_BUTTON_X: return ps ? "Square" : "X";
        case SDL_CONTROLLER_BUTTON_Y: return ps ? "Triangle" : "Y";
        case SDL_CONTROLLER_BUTTON_BACK: return ps ? "Share" : nin ? "Minus" : "Back";
        case SDL_CONTROLLER_BUTTON_GUIDE: return ps ? "PS" : nin ? "Home" : "Guide";
        case SDL_CONTROLLER_BUTTON_START: return ps ? "Options" : nin ? "Plus" : "Start";
        case SDL_CONTROLLER_BUTTON_LEFTSTICK: return ps ? "L3" : "Left stick";
        case SDL_CONTROLLER_BUTTON_RIGHTSTICK: return ps ? "R3" : "Right stick";
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return ps ? "L1" : nin ? "L" : "LB";
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return ps ? "R1" : nin ? "R" : "RB";
        case SDL_CONTROLLER_BUTTON_DPAD_UP: return "D-pad up";
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return "D-pad down";
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return "D-pad left";
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return "D-pad right";
        case SDL_CONTROLLER_BUTTON_MISC1: return ps ? "Mute" : nin ? "Capture" : "Share";
        case SDL_CONTROLLER_BUTTON_PADDLE1: return "Paddle 1";
        case SDL_CONTROLLER_BUTTON_PADDLE2: return "Paddle 2";
        case SDL_CONTROLLER_BUTTON_PADDLE3: return "Paddle 3";
        case SDL_CONTROLLER_BUTTON_PADDLE4: return "Paddle 4";
        case SDL_CONTROLLER_BUTTON_TOUCHPAD: return "Touchpad";
        default: return "Not set";
    }
}

const char* scale_mode_name(ScaleMode m) {
    static constexpr const char* kNames[kScaleModeCount] = {"Fit", "Integer", "Stretch"};
    return kNames[int(m)];
}

const char* latency_name(int level) {
    static constexpr const char* kNames[kLatencyLevels] = {"Original (2 frames)", "Reduced (1 frame)",
                                                           "Minimal (none)"};
    return kNames[std::clamp(level, 0, kLatencyLevels - 1)];
}

const char* aspect_name(int a) {
    static constexpr const char* kNames[kAspectCount] = {"Original", "16:9", "21:9", "32:9"};
    return kNames[std::clamp(a, 0, kAspectCount - 1)];
}

double aspect_ratio(int a) {
    static constexpr double kRatios[kAspectCount] = {0, 16.0 / 9, 21.0 / 9, 32.0 / 9};
    return kRatios[std::clamp(a, 0, kAspectCount - 1)];
}

const char* background_name(Background b) {
    static constexpr const char* kNames[kBackgroundCount] = {"Black", "Blur", "Image", "Night sky", "Dream stones",
                                                             "Sea of clouds", "Moonlit sea", "Museum wall"};
    return kNames[int(b)];
}

const char* palette_name(int p) {
    static constexpr const char* kNames[kPaletteCount] = {"Grey", "LCD green", "Backlit blue"};
    return kNames[std::clamp(p, 0, kPaletteCount - 1)];
}

const char* audio_filter_name(AudioFilter f) {
    static constexpr const char* kNames[kAudioFilterCount] = {"Headphones", "Console speaker", "Soft"};
    return kNames[int(f)];
}

const char* buffer_name(int b) {
    static constexpr const char* kNames[kBufferCount] = {"Low (30 ms)", "Normal (60 ms)", "Safe (100 ms)"};
    return kNames[std::clamp(b, 0, kBufferCount - 1)];
}

double buffer_seconds(int b) {
    static constexpr double kSeconds[kBufferCount] = {0.030, 0.060, 0.100};
    return kSeconds[std::clamp(b, 0, kBufferCount - 1)];
}

int buffer_samples(int b, int rate) {
    // Whole milliseconds per callback (5, 10, 20 ms) keep every audio backend's timing exact.
    static constexpr int kMs[kBufferCount] = {5, 10, 20};
    return rate * kMs[std::clamp(b, 0, kBufferCount - 1)] / 1000;
}

const char* sync_name(Sync s) {
    static constexpr const char* kNames[kSyncCount] = {"Timer", "VSync", "Lock to display"};
    return kNames[int(s)];
}

Settings::Settings() {
    reset_keys();
    reset_pad();
}

void Settings::reset_keys() {
    keys[int(Action::Up)] = {SDL_SCANCODE_UP, SDL_SCANCODE_W};
    keys[int(Action::Down)] = {SDL_SCANCODE_DOWN, SDL_SCANCODE_S};
    keys[int(Action::Left)] = {SDL_SCANCODE_LEFT, SDL_SCANCODE_A};
    keys[int(Action::Right)] = {SDL_SCANCODE_RIGHT, SDL_SCANCODE_D};
    keys[int(Action::A)] = {SDL_SCANCODE_X, SDL_SCANCODE_K};
    keys[int(Action::B)] = {SDL_SCANCODE_Z, SDL_SCANCODE_SPACE};
    keys[int(Action::Start)] = {SDL_SCANCODE_RETURN, SDL_SCANCODE_UNKNOWN};
    keys[int(Action::Menu)] = {SDL_SCANCODE_ESCAPE, SDL_SCANCODE_F10};
    keys[int(Action::SaveState)] = {SDL_SCANCODE_F5, SDL_SCANCODE_UNKNOWN};
    keys[int(Action::LoadState)] = {SDL_SCANCODE_F9, SDL_SCANCODE_UNKNOWN};
    keys[int(Action::Rewind)] = {SDL_SCANCODE_BACKSPACE, SDL_SCANCODE_UNKNOWN};
    keys[int(Action::FastForward)] = {SDL_SCANCODE_TAB, SDL_SCANCODE_UNKNOWN};
}

void Settings::reset_pad() {
    pad[int(Action::Up)] = SDL_CONTROLLER_BUTTON_DPAD_UP;
    pad[int(Action::Down)] = SDL_CONTROLLER_BUTTON_DPAD_DOWN;
    pad[int(Action::Left)] = SDL_CONTROLLER_BUTTON_DPAD_LEFT;
    pad[int(Action::Right)] = SDL_CONTROLLER_BUTTON_DPAD_RIGHT;
    pad[int(Action::A)] = SDL_CONTROLLER_BUTTON_B;
    pad[int(Action::B)] = SDL_CONTROLLER_BUTTON_A;
    pad[int(Action::Start)] = SDL_CONTROLLER_BUTTON_START;
    pad[int(Action::Menu)] = SDL_CONTROLLER_BUTTON_BACK;
    pad[int(Action::SaveState)] = SDL_CONTROLLER_BUTTON_INVALID;     // free for the player to pick
    pad[int(Action::LoadState)] = SDL_CONTROLLER_BUTTON_INVALID;
    pad[int(Action::Rewind)] = SDL_CONTROLLER_BUTTON_LEFTSHOULDER;
    pad[int(Action::FastForward)] = SDL_CONTROLLER_BUTTON_RIGHTSHOULDER;
}

std::filesystem::path Settings::default_path() {
    std::filesystem::path base;
#ifdef _WIN32
    if (const wchar_t* a = _wgetenv(L"APPDATA"); a && *a) return std::filesystem::path(a) / "Moonlight Museum Recompiled" / "settings.ini";
#endif
    if (const char* x = std::getenv("XDG_CONFIG_HOME"); x && *x) base = x;
    else if (const char* h = std::getenv("HOME"); h && *h) base = std::filesystem::path(h) / ".config";
    else base = ".";
    return base / "moonlight-museum-recompiled" / "settings.ini";
}

void Settings::load(const std::filesystem::path& path) {
    std::ifstream f(path);
    if (!f) return;
    std::map<std::string, std::string> kv;   // "section.key" -> value
    std::string section;
    for (std::string line; std::getline(f, line);) {
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        if (line.front() == '[' && line.back() == ']') { section = trim(line.substr(1, line.size() - 2)); continue; }
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        kv[section + "." + trim(line.substr(0, eq))] = trim(line.substr(eq + 1));
    }
    auto get = [&](const char* k) -> const std::string* {
        const auto it = kv.find(k);
        return it == kv.end() ? nullptr : &it->second;
    };
    if (auto v = get("video.fullscreen")) fullscreen = to_bool(*v);
    if (auto v = get("video.scale"))
        for (int m = 0; m < kScaleModeCount; ++m)
            if (*v == scale_mode_name(ScaleMode(m))) scale = ScaleMode(m);
    if (auto v = get("video.window_scale")) window_scale = to_int(*v, 1, 8, window_scale);
    if (auto v = get("video.show_fps")) show_fps = to_bool(*v);
    if (auto v = get("video.aspect")) aspect = to_int(*v, 0, kAspectCount - 1, aspect);
    if (auto v = get("video.background")) background = Background(to_int(*v, 0, kBackgroundCount - 1, int(background)));
    if (auto v = get("video.background_image")) background_image = *v;
    if (auto v = get("video.background_light")) background_light = to_int(*v, 20, 100, background_light);
    if (auto v = get("video.background_motion")) background_motion = to_bool(*v);
    if (auto v = get("video.palette")) palette = to_int(*v, 0, kPaletteCount - 1, palette);
    if (auto v = get("video.grid")) grid = to_int(*v, 0, 100, grid);
    if (auto v = get("video.ghosting")) ghosting = to_int(*v, 0, 100, ghosting);
    if (auto v = get("video.shader")) shader = to_int(*v, 0, kShaderCount - 1, shader);
    if (auto v = get("video.shader_strength")) shader_strength = to_int(*v, 0, 100, shader_strength);
    if (auto v = get("video.sync")) sync = Sync(to_int(*v, 0, kSyncCount - 1, int(sync)));
    if (auto v = get("video.wide_view")) wide_view = to_bool(*v);
    if (auto v = get("video.wide_activation")) wide_activation = to_bool(*v);
    if (auto v = get("input.rumble")) rumble = to_bool(*v);
    if (auto v = get("input.rumble_strength")) rumble_strength = to_int(*v, 0, 100, rumble_strength);
    if (auto v = get("achievements.enabled")) achievements = to_bool(*v);
    if (auto v = get("achievements.user")) ra_user = *v;
    if (auto v = get("achievements.token")) ra_token = *v;
    if (auto v = get("achievements.popups")) ra_popups = to_bool(*v);
    if (auto v = get("game.rom")) rom_path = *v;
    // "use_patch" replaced "translation", which was off by default and hid patches beside the ROM.
    if (auto v = get("game.use_patch")) translation = to_bool(*v);
    if (auto v = get("game.patch")) translation_patch = *v;
    if (auto v = get("game.discord")) discord = to_bool(*v);
    if (auto v = get("cheats.infinite_health")) infinite_health = to_bool(*v);
    if (auto v = get("cheats.infinite_lives")) infinite_lives = to_bool(*v);
    if (auto v = get("cheats.freeze_timer")) freeze_timer = to_bool(*v);
    if (auto v = get("cheats.moon_jump")) moon_jump = to_bool(*v);
    if (auto v = get("audio.volume")) volume = to_int(*v, 0, 100, volume);
    if (auto v = get("audio.mute")) mute = to_bool(*v);
    if (auto v = get("audio.music_volume")) music_volume = to_int(*v, 0, 100, music_volume);
    if (auto v = get("audio.effects_volume")) effects_volume = to_int(*v, 0, 100, effects_volume);
    if (auto v = get("audio.stereo")) stereo = to_bool(*v);
    if (auto v = get("audio.filter")) audio_filter = AudioFilter(to_int(*v, 0, kAudioFilterCount - 1, int(audio_filter)));
    if (auto v = get("audio.band_limited")) band_limited = to_bool(*v);
    if (auto v = get("audio.wahoo")) wahoo = to_bool(*v);
    if (auto v = get("audio.sample_rate")) sample_rate = to_int(*v, 0, 1000000, sample_rate) == 44100 ? 44100 : 48000;
    if (auto v = get("audio.buffer")) audio_buffer = to_int(*v, 0, kBufferCount - 1, audio_buffer);
    if (auto v = get("audio.channel_mute")) channel_mute = unsigned(to_int(*v, 0, 31, int(channel_mute)));
    if (auto v = get("input.stick_dead_zone")) stick_dead_zone = to_int(*v, 10, 80, stick_dead_zone);
    if (auto v = get("input.menu_swap")) menu_swap = to_bool(*v);
    if (auto v = get("input.latency")) latency = to_int(*v, 0, kLatencyLevels - 1, latency);
    if (auto v = get("input.rewind_seconds")) rewind_seconds = to_int(*v, 0, 60, rewind_seconds);
    if (auto v = get("input.fast_speed")) fast_speed = to_int(*v, 2, 8, fast_speed);
    if (auto v = get("input.fast_toggle")) fast_toggle = to_bool(*v);
    if (auto v = get("input.touch_controls")) touch_controls = to_bool(*v);
    if (auto v = get("input.touch_size")) touch_size = to_int(*v, 80, 130, touch_size);
    for (int a = 0; a < kActionCount; ++a) {
        if (auto v = get((std::string("keys.") + kActionKeys[a]).c_str())) {
            std::array<SDL_Scancode, 2> codes{SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN};
            std::istringstream in(*v);
            std::string name;
            for (int i = 0; i < 2 && std::getline(in, name, ','); ++i) codes[std::size_t(i)] = SDL_GetScancodeFromName(trim(name).c_str());
            keys[std::size_t(a)] = codes;
        }
        if (auto v = get((std::string("pad.") + kActionKeys[a]).c_str()))
            pad[std::size_t(a)] = SDL_GameControllerGetButtonFromString(v->c_str());
    }
}

bool Settings::save(const std::filesystem::path& path) const {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream f(path);
    if (!f) return false;
    f << "# Moonlight Museum Recompiled settings (written by the game; edit while it is closed)\n";
    f << "[video]\nfullscreen=" << int(fullscreen) << "\nscale=" << scale_mode_name(scale)
      << "\nwindow_scale=" << window_scale << "\nshow_fps=" << int(show_fps) << "\naspect=" << aspect
      << "\nbackground=" << int(background) << "\nbackground_image=" << background_image
      << "\nbackground_light=" << background_light << "\nbackground_motion=" << int(background_motion) << "\npalette=" << palette
      << "\ngrid=" << grid << "\nghosting=" << ghosting << "\nshader=" << shader
      << "\nshader_strength=" << shader_strength << "\nsync=" << int(sync)
      << "\nwide_view=" << int(wide_view) << "\nwide_activation=" << int(wide_activation) << "\n\n";
    f << "[audio]\nvolume=" << volume << "\nmute=" << int(mute) << "\nmusic_volume=" << music_volume
      << "\neffects_volume=" << effects_volume << "\nstereo=" << int(stereo) << "\nfilter=" << int(audio_filter)
      << "\nband_limited=" << int(band_limited) << "\nwahoo=" << int(wahoo) << "\nsample_rate=" << sample_rate << "\nbuffer=" << audio_buffer
      << "\nchannel_mute=" << channel_mute << "\n\n";
    f << "[input]\nlatency=" << latency << "\nrumble=" << int(rumble) << "\nrumble_strength=" << rumble_strength << "\nstick_dead_zone=" << stick_dead_zone
      << "\nmenu_swap=" << int(menu_swap) << "\nrewind_seconds=" << rewind_seconds << "\nfast_speed=" << fast_speed
      << "\nfast_toggle=" << int(fast_toggle) << "\ntouch_controls=" << int(touch_controls) << "\ntouch_size=" << touch_size
      << "\n\n[achievements]\nenabled=" << int(achievements) << "\nuser=" << ra_user << "\ntoken=" << ra_token
      << "\npopups=" << int(ra_popups)
      << "\n\n[game]\nrom=" << rom_path << "\nuse_patch=" << int(translation) << "\npatch=" << translation_patch
      << "\ndiscord=" << int(discord)
      << "\n\n[cheats]\ninfinite_health=" << int(infinite_health) << "\ninfinite_lives=" << int(infinite_lives)
      << "\nfreeze_timer=" << int(freeze_timer) << "\nmoon_jump=" << int(moon_jump) << "\n\n[keys]\n";
    for (int a = 0; a < kActionCount; ++a) {
        f << kActionKeys[a] << '=';
        bool first = true;
        for (const SDL_Scancode c : keys[std::size_t(a)]) {
            if (c == SDL_SCANCODE_UNKNOWN) continue;
            f << (first ? "" : ",") << SDL_GetScancodeName(c);
            first = false;
        }
        f << '\n';
    }
    f << "\n[pad]\n";
    for (int a = 0; a < kActionCount; ++a) {
        const char* name = SDL_GameControllerGetStringForButton(pad[std::size_t(a)]);
        f << kActionKeys[a] << '=' << (name ? name : "") << '\n';
    }
    return bool(f);
}

}  // namespace mmr
