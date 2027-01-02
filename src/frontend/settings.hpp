// Frontend settings, kept in an INI file ($XDG_CONFIG_HOME or ~/.config)/moonlight-museum-recompiled/settings.ini
// (Windows: %APPDATA%\Moonlight Museum Recompiled\settings.ini).
#pragma once

#include <SDL.h>

#include <array>
#include <filesystem>
#include <string>

namespace mmr {

// Buttons the player can bind; the menu key opens the overlay, then the quick save state, and
// rewind and fast forward (held, or fast forward pressed once to switch).
enum class Action { Up, Down, Left, Right, A, B, Start, Menu, SaveState, LoadState, Rewind, FastForward, Count };
constexpr int kActionCount = int(Action::Count);
const char* action_name(Action a);
constexpr int kRewindChoices[] = {0, 10, 20, 30, 60};
constexpr int kFastChoices[] = {2, 3, 4, 6, 8};

// How a controller names its buttons (the menu's button pictures and the binding page).
enum class PadStyle { Xbox, PlayStation, Nintendo };
PadStyle pad_style(SDL_GameController* pad);            // Xbox for none or unknown
/// "A", "Cross", "LB", "L1", "Plus" ...; "Not set" for no button.
std::string pad_button_name(SDL_GameControllerButton b, PadStyle style);

enum class ScaleMode { Fit, Integer, Stretch };
constexpr int kScaleModeCount = 3;
const char* scale_mode_name(ScaleMode m);

// 0 = as the console (2 frames from a press to the picture), 1 = 1 frame, 2 = none.
constexpr int kLatencyLevels = 3;
const char* latency_name(int level);

// Window shape in windowed mode; fullscreen takes the screen's.
constexpr int kAspectCount = 4;
const char* aspect_name(int a);
double aspect_ratio(int a);                  // 0 for the picture's own

// What fills the space beside the picture.
// Saved by number: new ones go at the end; the menu shows them in kBackgroundMenuOrder.
enum class Background { Black, Blur, Image, Stars, Stones, Clouds, Sea, Museum };
constexpr int kBackgroundCount = 8;
constexpr Background kBackgroundMenuOrder[kBackgroundCount] = {
    Background::Black, Background::Blur, Background::Stars, Background::Stones,
    Background::Clouds, Background::Sea, Background::Museum, Background::Image};
/// The ones that move (backdrop.hpp).
constexpr bool background_moves(Background b) { return b >= Background::Stars; }
const char* background_name(Background b);

// LCD colours.
constexpr int kPaletteCount = 3;
const char* palette_name(int p);

// Sound: how the output is shaped after the console's mix.
enum class AudioFilter { Headphones, Speaker, Soft };
constexpr int kAudioFilterCount = 3;
const char* audio_filter_name(AudioFilter f);
constexpr int kBufferCount = 3;
const char* buffer_name(int b);
double buffer_seconds(int b);
int buffer_samples(int b, int rate);         // the device's callback size

// Frame pacing: a timer at the console's 75.47 Hz, the same with VSync (frames shown on the
// display's refresh), or one game frame per N refreshes (the speed follows the display).
enum class Sync { Timer, VSync, Lock };
constexpr int kSyncCount = 3;
const char* sync_name(Sync s);

struct Settings {
    // Video
    bool fullscreen = false;
    ScaleMode scale = ScaleMode::Fit;
    int window_scale = 4;                // 1-8, windowed size in LCD pixels
    bool show_fps = false;
    int aspect = 0;
    Background background = Background::Black;
    std::string background_image;        // a BMP file for Background::Image
    int background_light = 100;          // 20-100 %, any background but black
    bool background_motion = true;       // false: the moving ones stand still
    int palette = 0;
    int grid = 0;                        // LCD pixel grid, 0-100 %
    int ghosting = 0;                    // LCD afterglow, 0-100 %
    int shader = 0;                      // lcd_filter.hpp Shader
    int shader_strength = 60;            // 0-100 %
    Sync sync = Sync::Timer;
    bool wide_view = false;              // more of the stage beside the console's screen
    bool wide_activation = false;        // objects wake as far out as the wide view reaches
    // Audio
    int volume = 100;                    // 0-100
    bool mute = false;
    int music_volume = 100, effects_volume = 100;
    bool stereo = true;
    AudioFilter audio_filter = AudioFilter::Headphones;
    bool band_limited = true;            // false: the older per-sample averaging
    bool wahoo = false;                  // Extras: every sound is sample 1
    int sample_rate = 48000;             // 44100 or 48000
    int audio_buffer = 1;
    unsigned channel_mute = 0;           // bits 0-3 channels 1-4, bit 4 the PCM voice
    // Input
    int latency = 2;
    bool rumble = true;
    int rumble_strength = 70;            // 0-100
    int stick_dead_zone = 35;            // 10-80 % of the way (stick.hpp)
    bool menu_swap = false;              // this program's menus: the right button (B) selects, the lower one (A) goes back
    int rewind_seconds = 20;             // how far back rewind reaches: 0 (off), 10, 20, 30 or 60
    int fast_speed = 3;                  // fast forward: times the game's speed, 2-8
    bool fast_toggle = false;            // false: fast while the button is held; true: a press switches it
    bool touch_controls = true;          // on-screen buttons once the screen is touched (phones, tablets)
    int touch_size = 100;                // their size, 80-130 %
    std::array<std::array<SDL_Scancode, 2>, kActionCount> keys{};
    std::array<SDL_GameControllerButton, kActionCount> pad{};
    // Achievements (RetroAchievements, softcore).  The token stands in for the password, which is
    // never saved.
    bool achievements = false;
    std::string ra_user, ra_token;
    bool ra_popups = true;
    // Game: the ROM picked on the setup screen, and a translation patch (IPS/BPS/UPS, raw or
    // zipped) applied to the ROM in memory at start.  With the translation on, an empty path uses
    // a patch beside the ROM (see find_patch_beside); none found plays in Japanese.
    std::string rom_path;
    bool translation = true;
    std::string translation_patch;
    bool discord = false;                // Discord Rich Presence (discord.hpp)
    // Cheats
    bool infinite_health = false, infinite_lives = false, freeze_timer = false, moon_jump = false;
    bool any_cheat() const { return infinite_health || infinite_lives || freeze_timer || moon_jump; }
    // Debug (not saved)
    int speed = 100;                     // % of the console's speed
    bool show_bg = true, show_fg = true, show_sprites = true, show_info = false;
    int warp_stage = 0;                  // 0-35

    Settings();                          // the defaults
    void reset_keys();
    void reset_pad();

    static std::filesystem::path default_path();
    /// Missing or unreadable files leave the defaults; unknown keys are ignored.
    void load(const std::filesystem::path& path);
    /// Returns false if the file could not be written.
    bool save(const std::filesystem::path& path) const;
};

}  // namespace mmr
