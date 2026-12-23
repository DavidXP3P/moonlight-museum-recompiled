// Runtime enemy script interpreter (4000:6670).
//
// Scripted enemies carry a chain of PatrolStep records (formats/objects.hpp).
// The object's +0x16 (script) points at the current step; +0x0E (link) gives
// the next.  Each step has an enter routine (6375) and a per-frame routine
// (636B).
//
// Call order per frame for a scripted enemy:
//   1. enter() on the first frame of a step (or when re-entering after follow)
//   2. update() every frame — returns whether to follow the link or break leash
//   3. ObjectSystem::step_motion() unless the result says follow_link/leash_break
//   4. wall_probe() after motion if a CollisionMap is available
//
// Slot fields used by the interpreter:
//   +0x06/+0x07  vx/ax    set by enter, applied by step_motion
//   +0x08/+0x09  vy/ay    same, vertical axis
//   +0x0A        scratch   0 = patrolling, nonzero = paused at bound (turning)
//   +0x0B        scratch   post-turn velocity stored during the turn pause
//   +0x1A        aux_y     16-bit wait / patrol duration countdown
//   +0x1C        counter   turn pause countdown
#pragma once

#include <cstdint>

#include "../formats/objects.hpp"
#include "object_system.hpp"
#include "stage.hpp"

namespace mmr {

class EnemyScript {
public:
    struct Result {
        bool follow_link = false;   // advance to the next step via the +0E link
        bool leash_break = false;   // Manhattan to player > leash; become respawner 0x3E
        bool wall_hit = false;      // wall probe reversed the enemy (set by wall_probe)
    };

    /// Enter a new script step (6375 dispatch).
    /// Sets velocity and direction in the slot; resets turning state and timers.
    /// `player_x` and `frame` determine the random start direction for PatrolX
    /// when fixed_dir is 0.
    static void enter(fmt::ObjectSlot& slot, const fmt::PatrolStep& step,
                     int player_x, unsigned frame);

    /// Per-frame update (636B dispatch).
    /// Checks bounds, leash, duration, and manages turning pauses.
    /// Does NOT call step_motion — the caller does that when follow_link and
    /// leash_break are both false.
    static Result update(fmt::ObjectSlot& slot, const fmt::PatrolStep& step,
                        int player_x, int player_y);

    /// Wall probe (6146): test 12 px ahead for a solid tile.
    /// On a hit, reverses vx and snaps x to the 8 px grid.  Returns true if
    /// a wall was found.  Call after step_motion().
    static bool wall_probe(fmt::ObjectSlot& slot, const CollisionMap& coll);

    /// Manhattan distance to player exceeds leash (79A6 condition).
    static bool leash_exceeded(const fmt::ObjectSlot& slot,
                              int player_x, int player_y, int leash);

    static constexpr int kWallProbeDistance = 12;
    static constexpr int kSnapGrid = 8;
};

}  // namespace mmr
