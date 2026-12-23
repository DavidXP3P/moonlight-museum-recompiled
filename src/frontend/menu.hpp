// The overlay menu: pages of items the player moves through while the game is paused.  This is
// only the model; Sdl2Platform draws it and feeds it keys, buttons and clicks, and the main loop
// carries out the commands that reach the game (warps, save states, achievements).
//
// The pause page leads to two groups of tabbed pages (Options: Display, Look, Sound, Controls,
// Game; Extras: Cheats, Debug) and to the achievements.  Text is typed on the keyboard or,
// with a controller, on an on-screen keyboard.
#pragma once

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "settings.hpp"

namespace mmr {

class Menu {
public:
    enum class Page { Main, Display, Look, Audio, Controls, Game, Keys, Pad, Achievements, AchievementList,
                      Cheats, Debug };
    enum class Command { None, Close, Quit, ApplyVideo, ApplyAudio, Warp, SaveState, LoadState, ToggleCollision,
                         Login, Logout, AchievementsToggle };
    /// How an item's value is shown.
    enum class Kind { Action, Page, Toggle, Choice, Slider, Text, Info, Header, Achievement };
    /// One row of the achievement list.
    struct Achievement {
        std::string title, description, badge;
        std::string group;               // rows with the same group share a header
        std::string progress, unlocked_on;
        unsigned points = 0;
        bool unlocked = false;
        float rarity = 0;                // % of players who have it (0 unknown)
    };
    struct AchievementInfo {
        std::string status, game;
        std::vector<Achievement> list;
        bool hardcore_warning = false;   // the server allows no hardcore unlocks here
    };
    struct Line {
        std::string label, value;
        Kind kind = Kind::Action;
        bool selected = false;
        bool on = false;                 // Toggle
        float fill = 0;                  // Slider, 0..1
        int index = 0;                   // the item's number on its page (for clicks)
        const Achievement* achievement = nullptr;   // Kind::Achievement; valid until the next set_achievement_info
    };
    /// One entry of a page, with what Left / Right and Enter do.
    struct Item {
        std::string label, value;
        Kind kind = Kind::Action;
        std::string help;
        std::function<Command(Settings&, int)> change;   // left / right; also Enter unless `enter`
        std::function<Command(Settings&)> enter;
        bool on = false;
        float fill = 0;
        const Achievement* achievement = nullptr;
    };
    struct Tabs {
        std::vector<std::string> names;
        int active = -1;                 // -1: no tabs on this page
    };
    /// The buttons the footer explains; the platform draws them for the keyboard or the controller.
    enum class Hint { Select, Back, Change, Tabs, Resume, Type, Delete, Shift, Space, Done, Cancel, Bind, Confirm, Skip };
    /// The on-screen keyboard, while typing with a controller.
    struct Keyboard {
        bool shown = false;
        std::vector<std::string> rows;   // the last row holds the special keys, one char each: ^ _ < !
        int row = 0, col = 0;
        bool shift = false;
    };

    bool is_open() const { return open_; }
    void open();
    void close();

    Command up(const Settings& s) { return move(s, -1); }
    Command down(const Settings& s) { return move(s, +1); }
    Command left(Settings& s) { return change(s, -1); }
    Command right(Settings& s) { return change(s, +1); }
    Command accept(Settings& s);
    Command back();
    /// The next or previous tab of a tabbed page (shoulder buttons, Q / E).
    void tab(int dir);
    /// A click on item `index` of the page (selects it; a second click on it accepts).
    Command click(Settings& s, int index);
    void select_tab(int index);
    /// Puts the cursor on item `index` if it can be selected (mouse hover).
    void hover(const Settings& s, int index);

    /// Waiting for a key (keyboard page) or button (controller page) to bind.
    bool capturing() const { return capture_ >= 0; }
    bool capturing_keys() const { return capture_ >= 0 && page_ == Page::Keys; }
    void capture_key(SDL_Scancode code, Settings& s);
    void capture_pad(SDL_GameControllerButton button, Settings& s);
    void cancel_capture() { capture_ = -1; }

    Page page() const { return page_; }
    std::string title() const;
    Tabs tabs() const;
    std::vector<Line> lines(const Settings& s) const;
    int cursor() const { return cursor_; }
    /// What the selected item does, a sentence or two (the platform wraps it).
    std::string help(const Settings& s) const;
    /// The buttons that do something now.
    std::vector<std::pair<Hint, std::string>> hints(const Settings& s) const;
    /// A message from the game (state saved ...) or a warning; shown above the help.
    std::string note(const Settings& s) const;
    void set_status(std::string text) { status_ = std::move(text); }
    /// What the achievement pages show.
    void set_achievement_info(AchievementInfo info) { ra_ = std::move(info); }
    const AchievementInfo& achievement_info() const { return ra_; }
    /// How the connected controller names its buttons.
    void set_pad_style(PadStyle style) { pad_style_ = style; }
    /// What the language page says about the patch the game started with.
    void set_patch_info(std::string text) { patch_info_ = std::move(text); }
    void set_discord_status(std::string text) { discord_status_ = std::move(text); }

    /// Typing into a text item (user name, password, patch path).
    bool editing() const { return editing_ != 0; }
    /// Shows the on-screen keyboard for the text being typed (a controller started it).
    void show_keyboard() { keyboard_.shown = editing_ != 0; }
    const Keyboard& keyboard() const { return keyboard_; }
    void keyboard_move(int dx, int dy);
    void keyboard_press(Settings& s);
    void keyboard_shift() { keyboard_.shift = !keyboard_.shift; }
    /// A click on a key of the on-screen keyboard.
    void keyboard_click(Settings& s, int row, int col) {
        keyboard_.row = row;
        keyboard_.col = col;
        keyboard_press(s);
    }
    void text_input(const char* utf8);
    void edit_key(SDL_Scancode code, Settings& s);
    void edit_done(Settings& s);
    void edit_cancel();
    void edit_backspace() { if (!edit_buffer_.empty()) edit_buffer_.pop_back(); }
    /// The password typed for a login; it is forgotten once taken.
    std::string take_password() { return std::exchange(password_, std::string()); }

private:
    std::vector<Item> items(const Settings& s) const;
    Command change(Settings& s, int dir);
    Command move(const Settings& s, int dir);
    void go(Page p, int cursor = -1);
    void start_edit(int field, std::string text);
    int first_selectable(const std::vector<Item>& list) const;

    bool open_ = false;
    Page page_ = Page::Main;
    mutable int cursor_ = 0;             // kept on a selectable item by lines()
    int cursors_[12] = {};               // the cursor each page had, by Page
    Page last_options_ = Page::Display, last_extras_ = Page::Cheats;
    int capture_ = -1;                   // action being rebound
    bool quit_armed_ = false;            // Quit pressed once
    std::string status_;
    AchievementInfo ra_;
    std::string discord_status_;
    std::string patch_info_;
    PadStyle pad_style_ = PadStyle::Xbox;
    int editing_ = 0;                    // 1 user name, 2 password, 3 patch path
    std::string edit_buffer_, password_;
    Keyboard keyboard_;
};

}  // namespace mmr
