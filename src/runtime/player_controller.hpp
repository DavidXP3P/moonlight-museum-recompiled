// Player state machine and collision response (object 1, 4000:516A).
//
// Drives the player slot's velocity from input and collision probes.  The
// kinematic constants live in player.hpp; this module adds:
//   - State machine: Ground / Air / Hover (Climb is deferred)
//   - Collision probes: floor, ceiling, walls against a CollisionMap
//   - Walk / friction / jump / hover transitions from held/pressed input
//
// Call order per frame:
//   controller.update(slot, input, coll)
//     → apply_input   (state transitions, velocity overrides)
//     → hover logic    (oscillating ay pattern)
//     → step_y         (clamp + accel + move Y)
//     → friction       (vx += ax toward zero when not pressing a direction)
//     → move X         (x += vx)
//     → probe_floor, probe_ceiling, probe_walls
//
// Probe constants derived from the emulator trace (output/runtime_physics.txt):
//   kFootOffset = 12 px below the slot position (top of sprite).
//   Landing at trace y = 3648 (228 px), feet at 240 px = tile 30 boundary.
#pragma once

#include <cstdint>

#include "../formats/objects.hpp"
#include "object_system.hpp"
#include "player.hpp"
#include "stage.hpp"

namespace mmr {

class PlayerController {
public:
    enum class State : std::uint8_t { Ground, Air, Hover };

    struct Input {
        bool left = false, right = false;
        bool jump_pressed = false;
        bool jump_held = false;
        bool action_pressed = false;
    };

    State state() const { return state_; }
    int hover_frames() const { return hover_frames_; }

    void update(fmt::ObjectSlot& slot, const Input& input,
                const CollisionMap& coll);

    void reset();

    static constexpr int kFootOffset = 12;
    static constexpr int kHeadOffset = 0;
    static constexpr int kHalfWidth = 4;
    static constexpr int kSubpixel = 16;
    static constexpr int kMaxHoverFrames = 63;

private:
    State state_ = State::Ground;
    int hover_frames_ = 0;
    bool can_hover_ = true;

    void apply_input(fmt::ObjectSlot& slot, const Input& input);
    void probe_floor(fmt::ObjectSlot& slot, const CollisionMap& coll);
    void probe_ceiling(fmt::ObjectSlot& slot, const CollisionMap& coll);
    void probe_walls(fmt::ObjectSlot& slot, const CollisionMap& coll);
};

}  // namespace mmr
