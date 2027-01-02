// SDL2 backend: scaled window, audio callback fed from a ring buffer, keyboard and game controller,
// and the overlay menu (src/frontend/menu.hpp).  Buttons come from the settings' bindings:
//
//   Arrows / WASD, D-pad        X pad (move, Up = doors)
//   X / K, controller B         A button: jump, hold in the air to hover
//   Z / Space, controller A     B button: wind bullet, throw
//   Enter, controller Start     Start (pause)
//   Esc / F10, controller Back  the menu: arrows / D-pad / stick, Enter / A, Esc / B, Q E or
//                               LB RB switch tabs, Start resumes; the mouse works too
//   F5 / F9 save and load the quick save state (any controller button can be bound to them)
//   F1 collision view, F2 pause, F3 one frame while paused, F11 fullscreen
//
// Upright stages are shown turned the right way up in a 144 x 224 picture; buttons stay the same.
#pragma once

#include <SDL.h>

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "../frontend/backdrop.hpp"
#include "../frontend/lcd_filter.hpp"
#include "../frontend/menu.hpp"
#include "../frontend/png.hpp"
#include "../frontend/settings.hpp"
#include "../frontend/stick.hpp"
#include "../frontend/touch_controls.hpp"
#include "platform.hpp"
#include "stage.hpp"

namespace mmr {

class GameSession;

/// The first-start screen (src/frontend/setup_screen.cpp): lines of text, and what the player did.
struct SetupLine {
    std::string text;
    SDL_Color color{255, 255, 255, 255};
};
enum class SetupKey { None, Quit, Drop, Enter, Space, Escape, Tap };
struct SetupEvent {
    SetupKey key = SetupKey::None;
    std::string path;                    // SetupKey::Drop: the file dropped on the window
    int line = -1;                       // SetupKey::Tap: the line tapped (-1 between lines)
};

class Sdl2Platform : public Platform {
public:
    /// Throws std::runtime_error if the window cannot be created; audio is optional.
    explicit Sdl2Platform(Settings& settings);
    ~Sdl2Platform() override;
    Sdl2Platform(const Sdl2Platform&) = delete;
    Sdl2Platform& operator=(const Sdl2Platform&) = delete;

    PlatformInput poll_input() override;
    void present(const LcdFrame& frame) override;
    /// A wide-view picture: `width` LCD columns (224 + 2 margins) of `height` lines (144, or
    /// 144 + 2 margins on upright stages).
    void present_wide(const std::vector<std::uint8_t>& shades, int width, int height);
    /// LCD columns (upright: lines) the window has room for beside the screen (0 stretched).
    int wide_margin() const;
    /// Console held upright (the LCD's right edge is up) or sideways.
    void set_upright(bool upright);
    /// Collision classes and object boxes instead of the game picture.
    void present_debug(const GameSession& game);
    /// Draw the last picture again with the overlay (while the menu pauses the game).
    void redraw();
    void queue_audio(std::span<const std::int16_t> samples) override;
    bool should_quit() const override { return quit_; }

    bool debug_view() const { return debug_; }
    bool menu_open() const { return menu_.is_open(); }
    /// The settings changed in the menu since the last call (the caller saves them).
    bool take_settings_changed();
    void set_fps(double fps) { fps_ = fps; }
    /// A short note in the picture's top right corner ("<< Rewind", ">> 3x"); empty for none.
    void set_mark(std::string mark) { mark_ = std::move(mark); }
    /// Fast forward switched off (a load, a warp, the menu).
    void stop_fast() { fast_on_ = false; }
    bool has_audio() const { return audio_ != 0; }
    /// The rate the device was opened with (settings.sample_rate, or what the device accepted).
    int sample_rate() const { return rate_; }
    /// Open the device again with the settings' rate and buffer.
    void reopen_audio();
    /// Stereo frames waiting for the audio device, and how often the callback ran dry.
    std::size_t queued_audio();
    int underruns() const { return underruns_; }
    /// Save what the renderer shows (BMP); call before the next present().
    bool screenshot(const std::string& path);
    /// Window mode and size from the settings.
    void apply_video();
    void set_vsync(bool on);
    /// The display's refresh rate in Hz (0 if unknown).
    int display_refresh() const;
    /// Controller rumble, both motors 0..1, for `ms` milliseconds.
    void rumble(float low, float high, int ms);
    /// Lines shown at the top left (debug info).
    void set_info(std::vector<std::string> lines) { info_ = std::move(lines); }
    /// A menu command for the game (warp, save states), once.
    Menu::Command take_command() {
        const auto c = pending_;
        pending_ = Menu::Command::None;
        return c;
    }
    void set_menu_status(std::string text) { menu_.set_status(std::move(text)); }
    /// Testing: a key held down as if pressed (the game reads the keyboard state, which pushed
    /// events do not change).
    void set_test_key(SDL_Scancode code, bool down) { if (code > SDL_SCANCODE_UNKNOWN && code < SDL_NUM_SCANCODES) test_down_[std::size_t(code)] = down; }
    void set_patch_info(std::string text) { menu_.set_patch_info(std::move(text)); }
    void set_discord_status(std::string text) { menu_.set_discord_status(std::move(text)); }
    void set_achievement_info(Menu::AchievementInfo info) { menu_.set_achievement_info(std::move(info)); }
    /// An achievement's icon, used by the list and the pop-ups that name it.
    void set_badge(const std::string& name, const Image& image);
    std::string take_password() { return menu_.take_password(); }
    /// A pop-up at the top of the window for a few seconds (achievement unlocks).
    void toast(std::string title, std::string text, std::string badge = {});
    /// F2 holds the game; F3 lets one frame through.
    bool paused() const { return paused_; }
    bool take_step() {
        if (steps_ == 0) return false;
        --steps_;
        return true;
    }
    void reset_afterglow() { filter_.reset(); }
    /// Draws the setup screen's lines and waits up to 50 ms for one thing the player did.
    SetupEvent setup_frame(const std::vector<SetupLine>& lines);

private:
    static void audio_callback(void* self, std::uint8_t* stream, int bytes);
    void open_audio();
    void open_controllers();
    void controller_event(const SDL_Event& e);
    void show();
    void ensure_texture(int w, int h);
    void draw_background(const SDL_Rect& picture, const std::vector<std::uint32_t>& src, int sw, int sh);
    void create_font();
    void menu_event(const SDL_Event& e);
    void menu_mouse(const SDL_Event& e);
    /// Up, down, left, right (0..3) in the menu or on the on-screen keyboard.
    void menu_direction(int dir);
    /// The D-pad and left stick in the menu, with repeat while held.
    void menu_pad_repeat();
    void begin_typing();
    /// A controller button as the menus take it: A selects and B goes back, or swapped.
    std::uint8_t menu_button(std::uint8_t b) const {
        if (!settings_.menu_swap || b > SDL_CONTROLLER_BUTTON_B) return b;
        return b == SDL_CONTROLLER_BUTTON_A ? SDL_CONTROLLER_BUTTON_B : SDL_CONTROLLER_BUTTON_A;
    }
    void run(Menu::Command c);
    void draw_text(const std::string& text, int x, int y, int scale, SDL_Color color);
    /// Text with a soft shadow below it.
    void draw_label(const std::string& text, int x, int y, int scale, SDL_Color color);
    void draw_overlay(const SDL_Rect& picture);
    // The menu's look (night sky of the Moonlight Museum, dream-stone cursor).
    void draw_menu(int w, int h);
    void draw_look_bar(int w, int cols, int s);
    void draw_tabs(const SDL_Rect& panel, int y, int s, bool narrow);
    void draw_hints(const SDL_Rect& panel, int y, int s);
    /// The name at the top of the pause page: moon, "Moonlight Museum", "RECOMPILED" below it.
    void draw_logo(const SDL_Rect& area, SDL_Color behind, int s);
    void draw_achievement(const Menu::Line& line, const SDL_Rect& row, int s);
    /// The icon, or a dream stone while it has not arrived; grey until unlocked.
    void draw_badge(const std::string& name, bool unlocked, const SDL_Rect& r, int s);
    void draw_menu_line(const Menu::Line& line, const SDL_Rect& row, int s);
    void draw_keyboard(const SDL_Rect& area, const std::string& field, int s);
    void draw_night(const SDL_Rect& r, int radius, int stars, int s);
    void fill_round(const SDL_Rect& r, int radius, SDL_Color top, SDL_Color bottom);
    void fill_circle(int cx, int cy, int radius, SDL_Color c);
    void draw_gem(int cx, int cy, int size);
    void draw_moon(int cx, int cy, int radius, SDL_Color behind);
    /// A button or key as the player sees it, then `label`; returns the width (draws nothing if !draw).
    int draw_hint(Menu::Hint hint, const std::string& label, int x, int y, int s, bool draw);
    int draw_key_cap(const std::string& text, int x, int y, int s, bool draw);
    int draw_face_button(int which, int x, int y, int s, bool draw);
    SDL_Rect picture_rect() const;
    /// The museum wall: the game hangs in a frame, with wall around it (not while the wide view fills the window).
    bool framed() const;
    int picture_width() const { return upright_ ? lcd_h_ : lcd_w_; }
    int picture_height() const { return upright_ ? lcd_w_ : lcd_h_; }
    /// Index into pixels_ of LCD pixel (x, y).
    std::size_t at(int x, int y) const {
        return upright_ ? std::size_t(kLcdWidth - 1 - x) * kLcdHeight + y : std::size_t(y) * kLcdWidth + x;
    }

    Settings& settings_;
    Menu menu_;
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* texture_ = nullptr;
    SDL_Texture* font_ = nullptr;
    SDL_Texture* bg_small_ = nullptr;
    SDL_Texture* bg_image_ = nullptr;
    std::string bg_image_path_;
    int tex_w_ = 0, tex_h_ = 0;
    std::optional<Backdrop> backdrop_;   // the moving backgrounds; gone before the renderer
    double backdrop_clock_ = 40;         // seconds they have moved
    std::uint32_t backdrop_ticks_ = 0;
    LcdFilter filter_;
    std::vector<std::uint8_t> shades_ = std::vector<std::uint8_t>(std::size_t(kLcdWidth) * kLcdHeight);
    int lcd_w_ = kLcdWidth;              // LCD columns of the picture shown
    int lcd_h_ = kLcdHeight;             // and lines
    std::vector<std::uint32_t> filtered_;
    bool showing_debug_ = false;
    std::vector<std::string> info_;
    struct ToastLine {
        std::string title, text, badge;
        std::uint32_t until = 0;         // SDL_GetTicks()
    };
    std::vector<ToastLine> toasts_;
    struct Badge {
        SDL_Texture* colour = nullptr;
        SDL_Texture* grey = nullptr;
    };
    std::map<std::string, Badge> badges_;
    std::array<bool, SDL_NUM_SCANCODES> test_down_{};
    Menu::Command pending_ = Menu::Command::None;
    bool paused_ = false;
    int steps_ = 0;
    std::vector<SDL_GameController*> pads_;  // every controller plugged in
    SDL_GameController* pad_ = nullptr;      // the one last used: read, shown and rumbled
    Stick stick_;
    bool pad_mode_ = false;              // the menu was last used with a controller
    int menu_dir_ = -1;                  // direction held in the menu
    std::uint32_t menu_next_ = 0;        // when it repeats (SDL_GetTicks)
    struct MenuHit {
        SDL_Rect r;
        int kind;                        // 0 item, 1 tab, 2 on-screen key (row * 100 + col), 3 the item before / after
        int index;
    };
    std::vector<MenuHit> menu_hits_;     // where the last menu drawn put things, for the mouse
    SDL_AudioDeviceID audio_ = 0;

    std::array<std::uint32_t, std::size_t(kLcdWidth) * kLcdHeight> pixels_{};
    std::vector<std::int16_t> ring_;      // guarded by SDL_LockAudioDevice
    std::size_t ring_read_ = 0, ring_count_ = 0;
    std::int16_t last_[2] = {0, 0};
    bool primed_ = false;
    int rate_ = 48000;
    std::size_t prime_ = 0;              // samples queued before playback starts
    int underruns_ = 0;
    std::uint16_t previous_ = 0;
    TouchControls touch_;
    bool touch_mode_ = false;            // the on-screen buttons show (the screen was touched last)
    bool touch_mouse_blocked_ = false;
    int setup_top_ = 0, setup_line_h_ = 0;   // where setup_frame drew its lines (taps)   // the finger the mouse follows went down on a button
    void touch_event(const SDL_Event& e);
    void draw_touch();
    bool fast_on_ = false;               // fast forward switched on (Settings::fast_toggle)
    std::string mark_;                   // ">> 3x" or "<<" in the corner while it runs
    bool debug_ = false, quit_ = false, upright_ = false, settings_changed_ = false;
    double fps_ = 0;
    std::string screenshot_;
};

}  // namespace mmr
