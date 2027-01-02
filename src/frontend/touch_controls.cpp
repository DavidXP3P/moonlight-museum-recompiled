#include "touch_controls.hpp"

#include <algorithm>
#include <cmath>

namespace mmr {

namespace {
constexpr float kReach = 1.35f;          // a finger counts a bit outside a button's circle
bool in_circle(const TouchControls::Circle& c, float x, float y, float reach) {
    const float dx = x - c.x, dy = y - c.y;
    return dx * dx + dy * dy <= c.r * c.r * reach * reach;
}
bool in_pill(const TouchControls::Pill& p, float x, float y) {
    const float mx = p.w * 0.15f, my = p.h * 0.3f;
    return x >= p.x - mx && x < p.x + p.w + mx && y >= p.y - my && y < p.y + p.h + my;
}
}  // namespace

void TouchControls::layout(int w, int h, int picture_bottom, int size) {
    const float u = float(std::min(w, h)), s = float(std::clamp(size, 50, 150)) / 100.0f;
    const float m = 0.05f * u;
    const bool portrait = h > w;
    const float r = (portrait ? 0.19f : 0.15f) * u * s;           // the D-pad
    const float rb = (portrait ? 0.095f : 0.075f) * u * s;        // A and B
    const float lift = portrait ? 0.04f * float(h) : 0.0f;        // off the phone's bottom edge
    dpad_ = {m + r, float(h) - m - r - lift, r};
    a_ = {float(w) - m - rb, float(h) - m - 2.5f * rb - lift, rb};
    b_ = {float(w) - m - 3.3f * rb, float(h) - m - rb - lift, rb};
    static constexpr const char* kLabels[kPills] = {"MENU", "<<", ">>", "START"};
    static constexpr TouchButton kButtons[kPills] = {TouchButton::Menu, TouchButton::Rewind, TouchButton::Fast, TouchButton::Start};
    if (portrait) {
        // One row under the picture, between it and the D-pad.
        const float pw = std::min((float(w) - 5 * m) / 4, 0.2f * u * s), ph = 0.08f * u * s;
        const float gap = (float(w) - 4 * pw) / 5;
        const float y = std::min(float(picture_bottom) + m, dpad_.y - r - ph - m);
        for (int i = 0; i < kPills; ++i) pills_[i] = {gap + float(i) * (pw + gap), y, pw, ph, kLabels[i], kButtons[i]};
    } else {
        // The top corners: MENU and << on the left, START and >> on the right.
        const float pw = 0.15f * u * s, ph = 0.075f * u * s;
        pills_[0] = {m, m, pw, ph, kLabels[0], kButtons[0]};
        pills_[1] = {m, m + 1.7f * ph, pw, ph, kLabels[1], kButtons[1]};
        pills_[2] = {float(w) - m - pw, m + 1.7f * ph, pw, ph, kLabels[2], kButtons[2]};
        pills_[3] = {float(w) - m - pw, m, pw, ph, kLabels[3], kButtons[3]};
    }
}

unsigned TouchControls::buttons_at(Finger& f, float x, float y) const {
    if (f.zone == Zone::None) {
        if (in_circle(dpad_, x, y, kReach)) f.zone = Zone::Dpad;
        else if (in_circle(a_, x, y, kReach) || in_circle(b_, x, y, kReach)) f.zone = Zone::Face;
        else
            for (int i = 0; i < kPills; ++i)
                if (in_pill(pills_[i], x, y)) {
                    f.zone = Zone::Pill;
                    f.pill = i;
                    break;
                }
    }
    switch (f.zone) {
        case Zone::Dpad: {
            // A finger that started on the D-pad steers from its middle wherever it slides.
            const float dx = x - dpad_.x, dy = y - dpad_.y, d = std::sqrt(dx * dx + dy * dy);
            if (d < 0.2f * dpad_.r) return 0;
            unsigned out = 0;
            if (std::abs(dx) > 0.4f * d) out |= touch_bit(dx < 0 ? TouchButton::Left : TouchButton::Right);
            if (std::abs(dy) > 0.4f * d) out |= touch_bit(dy < 0 ? TouchButton::Up : TouchButton::Down);
            return out;
        }
        case Zone::Face: {
            // Rolling the thumb between A and B works; between them, both are down.
            unsigned out = 0;
            if (in_circle(a_, x, y, kReach)) out |= touch_bit(TouchButton::A);
            if (in_circle(b_, x, y, kReach)) out |= touch_bit(TouchButton::B);
            return out;
        }
        case Zone::Pill: return touch_bit(pills_[f.pill].button);
        default: return 0;
    }
}

unsigned TouchControls::finger_down(std::int64_t id, float x, float y) {
    const unsigned before = held();
    Finger f;
    f.buttons = buttons_at(f, x, y);
    fingers_[id] = f;
    return held() & ~before;
}

unsigned TouchControls::finger_move(std::int64_t id, float x, float y) {
    const auto it = fingers_.find(id);
    if (it == fingers_.end()) return 0;
    const unsigned before = held();
    it->second.buttons = buttons_at(it->second, x, y);
    return held() & ~before;
}

void TouchControls::finger_up(std::int64_t id) { fingers_.erase(id); }

unsigned TouchControls::held() const {
    unsigned out = 0;
    for (const auto& [id, f] : fingers_) out |= f.buttons;
    return out;
}

bool TouchControls::on_button(float x, float y) const {
    if (in_circle(dpad_, x, y, kReach) || in_circle(a_, x, y, kReach) || in_circle(b_, x, y, kReach)) return true;
    for (const auto& p : pills_)
        if (in_pill(p, x, y)) return true;
    return false;
}

}  // namespace mmr
