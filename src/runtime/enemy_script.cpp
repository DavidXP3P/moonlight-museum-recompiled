#include "enemy_script.hpp"

#include <cstdlib>

namespace mmr {

// ---------------------------------------------------------------------------
// Enter (6375)
// ---------------------------------------------------------------------------

void EnemyScript::enter(fmt::ObjectSlot& slot, const fmt::PatrolStep& step,
                       int player_x, unsigned frame) {
    slot.scratch_0a[0] = 0;
    slot.scratch_0a[1] = 0;
    slot.counter = 0;
    set16(slot.aux_y, 0);

    switch (static_cast<fmt::ScriptCommand>(step.command)) {
    case fmt::ScriptCommand::Wait:
        slot.vx = 0;
        slot.ax = 0;
        set16(slot.aux_y, std::uint16_t(unsigned(step.low.b[1]) * 4));
        break;

    case fmt::ScriptCommand::PatrolX: {
        int speed = step.speed;
        if (step.fixed_dir == 0 && ((player_x + int(frame)) & 1))
            speed = -speed;
        slot.vx = std::int8_t(speed);
        slot.ax = 0;
        set16(slot.aux_y, step.duration.get());
        break;
    }

    case fmt::ScriptCommand::PatrolY:
        slot.vy = step.speed;
        slot.ay = 0;
        set16(slot.aux_y, step.duration.get());
        break;

    case fmt::ScriptCommand::Fire:
        break;

    case fmt::ScriptCommand::SetHome:
        set16(slot.aux_x, step.high.get());
        break;
    }
}

// ---------------------------------------------------------------------------
// Per-frame patrol logic shared between PatrolX and PatrolY
// ---------------------------------------------------------------------------

static EnemyScript::Result patrol_update(
        fmt::ObjectSlot& slot, const fmt::PatrolStep& step,
        int player_x, int player_y,
        std::int8_t& vel, int pos) {
    EnemyScript::Result r;

    if (step.leash.get() > 0 &&
        EnemyScript::leash_exceeded(slot, player_x, player_y, step.leash.get())) {
        r.leash_break = true;
        return r;
    }

    // Turn pause: stopped at a bound, counting down.
    if (slot.scratch_0a[0]) {
        if (slot.counter > 0)
            --slot.counter;
        if (slot.counter == 0) {
            slot.scratch_0a[0] = 0;
            vel = std::int8_t(slot.scratch_0a[1]);
        }
        return r;
    }

    // Bounds: only trigger when moving toward the bound.
    bool at_low  = (vel < 0) && (pos <= int(step.low.get()));
    bool at_high = (vel > 0) && (pos >= int(step.high.get()));
    if (at_low || at_high) {
        int reversed = at_low ? std::abs(int(step.speed))
                              : -std::abs(int(step.speed));
        if (step.turn_pause == 0) {
            vel = std::int8_t(reversed);
        } else {
            slot.scratch_0a[1] = std::uint8_t(reversed);
            vel = 0;
            slot.scratch_0a[0] = 1;
            slot.counter = step.turn_pause;
        }
        return r;
    }

    // Duration countdown.
    auto dur = slot.aux_y.get();
    if (dur > 0) {
        dur--;
        set16(slot.aux_y, dur);
        if (dur == 0)
            r.follow_link = true;
    }

    return r;
}

// ---------------------------------------------------------------------------
// Per-frame update (636B)
// ---------------------------------------------------------------------------

EnemyScript::Result EnemyScript::update(fmt::ObjectSlot& slot,
                                        const fmt::PatrolStep& step,
                                        int player_x, int player_y) {
    Result r;

    switch (static_cast<fmt::ScriptCommand>(step.command)) {
    case fmt::ScriptCommand::Wait: {
        auto t = slot.aux_y.get();
        if (t > 0) {
            t--;
            set16(slot.aux_y, t);
        }
        if (t == 0)
            r.follow_link = true;
        break;
    }

    case fmt::ScriptCommand::PatrolX:
        r = patrol_update(slot, step, player_x, player_y,
                         slot.vx, int(slot.x.get()));
        break;

    case fmt::ScriptCommand::PatrolY:
        r = patrol_update(slot, step, player_x, player_y,
                         slot.vy, int(slot.y.get()));
        break;

    case fmt::ScriptCommand::Fire:
        r.follow_link = true;
        break;

    case fmt::ScriptCommand::SetHome:
        r.follow_link = true;
        break;
    }

    return r;
}

// ---------------------------------------------------------------------------
// Wall probe (6146)
// ---------------------------------------------------------------------------

bool EnemyScript::wall_probe(fmt::ObjectSlot& slot, const CollisionMap& coll) {
    if (slot.vx == 0) return false;

    int ahead = (slot.vx > 0) ? kWallProbeDistance : -kWallProbeDistance;
    int probe_x = int(slot.x.get()) + ahead;
    int probe_y = int(slot.y.get());

    if (coll.query(probe_x, probe_y) != 0) {
        slot.vx = std::int8_t(-int(slot.vx));
        int x = (int(slot.x.get()) / kSnapGrid) * kSnapGrid;
        set16(slot.x, std::uint16_t(x));
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Leash (79A6 condition)
// ---------------------------------------------------------------------------

bool EnemyScript::leash_exceeded(const fmt::ObjectSlot& slot,
                                 int player_x, int player_y, int leash) {
    int dx = std::abs(int(slot.x.get()) - player_x);
    int dy = std::abs(int(slot.y.get()) - player_y);
    return (dx + dy) > leash;
}

}  // namespace mmr
