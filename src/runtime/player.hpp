// Player kinematics reference (object type 1, 4000:516A).  Units: 1/16 px.
// Reproduces the frames traced in re/output/runtime_physics.txt; input
// handling, collision response and animation are documented in
// docs/gameplay_logic.md but not modelled here.
#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

namespace mmr::player {

constexpr int kGravity = 1;             // +0x09 while airborne       [code 51A4]
constexpr int kJumpVelocity = -34;      // B on ground, sound 4       [code 50FA]
constexpr int kFallClamp = 28;          // clamp before the step      [code 5479]
constexpr int kRiseClamp = -40;
constexpr int kWalkGround = 17, kWalkAir = 14, kWalkHover = 5;  // [code 53E6]
constexpr int kFriction = 1;            // a = -sign(v) each frame    [code 5412]
constexpr int kSkidAfter = 20;          // run frames before skidding [code 5408]
constexpr int kHoverFrames = 64;        // [code 52D1]
constexpr int kHoverStartVelocity = 16; // [code 5146]
constexpr int kLadderSpeed = 16;        // [code 509B]
constexpr int kEnemyJumpVelocity = -28, kLiftJumpVelocity = -36;  // [code 5372-53A3, 4539C]
constexpr int kInvulnerableFrames = 100;
constexpr int kStartHp = 3;

constexpr int s8(int v) { v &= 0xFF; return v >= 128 ? v - 256 : v; }

/// One frame of the Y axis: clamp, accelerate (8-bit wrap), move.
inline void step_y(int& y, int& vy, int ay) {
    vy = s8(std::clamp(vy, kRiseClamp, kFallClamp) + ay);
    y += vy;
}

/// Y positions after a standing jump until landing back on `ground`.
inline std::vector<int> jump_arc(int y0, int frames = 200) {
    std::vector<int> ys;
    int y = y0, vy = kJumpVelocity;
    for (int i = 0; i < frames; ++i) {
        step_y(y, vy, kGravity);
        if (y >= y0 && vy > 0) { ys.push_back(y0); break; }
        ys.push_back(y);
    }
    return ys;
}

/// Y velocity on each of the 63 hover frames.
inline std::vector<int> hover_velocities() {
    std::vector<int> out;
    int vy = kHoverStartVelocity;
    for (int n = 1; n < kHoverFrames; ++n) { vy += (n & 1) ? 0 : -1; out.push_back(vy); }
    return out;
}

constexpr int walk_speed(bool on_ground = true, bool hovering = false) {
    return (hovering ? kWalkHover : on_ground ? kWalkGround : kWalkAir) - kFriction;
}

inline std::vector<int> skid(int v) {
    std::vector<int> out;
    while (v) { v -= v > 0 ? kFriction : -kFriction; out.push_back(v); }
    return out;
}

/// Tile damage (4000:4E60): class 2 costs 1 HP and grants 100 frames, class 3 kills.
struct Health {
    int hp = kStartHp;
    int invulnerable = 0;
    void touch_tile(unsigned cls) {
        if (invulnerable) return;
        if (cls == 2) { hp = std::max(0, hp - 1); invulnerable = kInvulnerableFrames; }
        else if (cls == 3) hp = 0;
    }
    void tick() { if (invulnerable) --invulnerable; }
};

}  // namespace mmr::player
