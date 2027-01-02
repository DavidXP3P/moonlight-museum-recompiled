// On-screen buttons for touch screens (phones, tablets): a D-pad, A and B, and small buttons for
// the menu, Start, rewind and fast forward.  Landscape puts them beside the picture, portrait
// below it.  Pure layout and hit testing; Sdl2Platform draws them and feeds the fingers in.
#pragma once

#include <cstdint>
#include <map>
#include <string>

namespace mmr {

enum class TouchButton { Up, Down, Left, Right, A, B, Start, Menu, Rewind, Fast, Count };
constexpr unsigned touch_bit(TouchButton b) { return 1u << unsigned(b); }

class TouchControls {
public:
    struct Circle {
        float x = 0, y = 0, r = 0;
    };
    struct Pill {
        float x = 0, y = 0, w = 0, h = 0;
        const char* label = "";
        TouchButton button = TouchButton::Menu;
    };

    /// The screen is `w` x `h` pixels; the picture's bottom edge is at `picture_bottom`.
    /// `size` scales the buttons, in % (80-130).
    void layout(int w, int h, int picture_bottom, int size);

    /// A finger went down, moved or went up at (x, y) pixels.  Returns the buttons it newly pressed.
    unsigned finger_down(std::int64_t id, float x, float y);
    unsigned finger_move(std::int64_t id, float x, float y);
    void finger_up(std::int64_t id);
    void release_all() { fingers_.clear(); }

    /// Buttons held by any finger.
    unsigned held() const;
    /// Whether (x, y) is on one of the buttons (taps there are no menu clicks).
    bool on_button(float x, float y) const;

    const Circle& dpad() const { return dpad_; }
    const Circle& a() const { return a_; }
    const Circle& b() const { return b_; }
    static constexpr int kPills = 4;
    const Pill& pill(int i) const { return pills_[i]; }

private:
    enum class Zone { None, Dpad, Face, Pill };
    struct Finger {
        Zone zone = Zone::None;
        int pill = 0;
        unsigned buttons = 0;
    };
    unsigned buttons_at(Finger& f, float x, float y) const;

    Circle dpad_, a_, b_;
    Pill pills_[kPills];
    std::map<std::int64_t, Finger> fingers_;
};

}  // namespace mmr
