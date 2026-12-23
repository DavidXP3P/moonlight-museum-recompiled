#include "player_controller.hpp"

#include <algorithm>
#include <cstdlib>

namespace mmr {

void PlayerController::reset() {
    state_ = State::Ground;
    hover_frames_ = 0;
    can_hover_ = true;
}

void PlayerController::update(fmt::ObjectSlot& slot, const Input& input,
                              const CollisionMap& coll) {
    // 1. Hover end check (before input processing).
    if (state_ == State::Hover) {
        if (hover_frames_ >= kMaxHoverFrames || !input.jump_held) {
            state_ = State::Air;
            slot.vy = 0;
            slot.ay = std::int8_t(player::kGravity);
        } else if (hover_frames_ > 0) {
            slot.ay = std::int8_t((hover_frames_ & 1) ? -1 : 0);
        }
    }

    // 2. Input → state transitions, velocity overrides.
    apply_input(slot, input);

    // 3. Y kinematics (player::step_y: clamp, accel, move).
    int y = int(slot.y.get());
    int vy = int(slot.vy);
    int ay = int(slot.ay);
    player::step_y(y, vy, ay);
    slot.vy = std::int8_t(vy);
    set16(slot.y, std::uint16_t(y));

    // 4. X motion: friction when not pressing, then position update.
    if (state_ == State::Ground && !input.left && !input.right) {
        int old_vx = int(slot.vx);
        int new_vx = old_vx + int(slot.ax);
        if (old_vx > 0 && new_vx < 0) new_vx = 0;
        if (old_vx < 0 && new_vx > 0) new_vx = 0;
        slot.vx = std::int8_t(new_vx);
        if (new_vx == 0) slot.ax = 0;
    }
    int x = int(slot.x.get()) + int(slot.vx);
    set16(slot.x, std::uint16_t(x));

    // 5. Collision probes (order: floor, ceiling, walls).
    probe_floor(slot, coll);
    probe_ceiling(slot, coll);
    probe_walls(slot, coll);

    // 6. Advance hover counter.
    if (state_ == State::Hover)
        ++hover_frames_;
}

// ---------------------------------------------------------------------------
// Input processing
// ---------------------------------------------------------------------------

void PlayerController::apply_input(fmt::ObjectSlot& slot, const Input& input) {
    int speed = 0;
    switch (state_) {
    case State::Ground:
        speed = player::walk_speed(true, false);

        if (input.jump_pressed) {
            state_ = State::Air;
            can_hover_ = true;
            slot.vy = std::int8_t(player::kJumpVelocity);
            slot.ay = std::int8_t(player::kGravity);
        }

        if (input.right) {
            slot.vx = std::int8_t(speed);
            slot.ax = std::int8_t(-player::kFriction);
        } else if (input.left) {
            slot.vx = std::int8_t(-speed);
            slot.ax = std::int8_t(player::kFriction);
        }
        break;

    case State::Air:
        speed = player::walk_speed(false, false);

        if (input.jump_pressed && can_hover_) {
            state_ = State::Hover;
            hover_frames_ = 0;
            can_hover_ = false;
            slot.vy = std::int8_t(player::kHoverStartVelocity);
            slot.ay = 0;
        }

        if (input.right) slot.vx = std::int8_t(speed);
        else if (input.left) slot.vx = std::int8_t(-speed);
        break;

    case State::Hover:
        speed = player::walk_speed(false, true);
        if (input.right) slot.vx = std::int8_t(speed);
        else if (input.left) slot.vx = std::int8_t(-speed);
        break;
    }
}

// ---------------------------------------------------------------------------
// Floor probe: derived from runtime_physics.txt landing at y = 3648.
// Feet = y_px + kFootOffset.  If feet are in a solid tile and vy >= 0,
// snap feet to the tile top and land.
// ---------------------------------------------------------------------------

void PlayerController::probe_floor(fmt::ObjectSlot& slot,
                                   const CollisionMap& coll) {
    int y_px = int(slot.y.get()) / kSubpixel;
    int x_px = int(slot.x.get()) / kSubpixel;
    int feet = y_px + kFootOffset;

    unsigned cls = coll.query(x_px, feet);

    if (cls >= unsigned(fmt::TileClass::Solid) && slot.vy >= 0) {
        int tile_y = feet / 8;
        int snapped = (tile_y * 8 - kFootOffset) * kSubpixel;
        set16(slot.y, std::uint16_t(snapped));
        slot.vy = 0;
        slot.ay = std::int8_t(player::kGravity);
        if (state_ != State::Ground) {
            state_ = State::Ground;
            can_hover_ = true;
            hover_frames_ = 0;
        }
    } else if (state_ == State::Ground &&
               cls < unsigned(fmt::TileClass::Solid)) {
        state_ = State::Air;
        slot.ay = std::int8_t(player::kGravity);
    }
}

// ---------------------------------------------------------------------------
// Ceiling probe: head at y_px + kHeadOffset.  If rising into a solid tile,
// snap to the tile bottom and zero vy.
// ---------------------------------------------------------------------------

void PlayerController::probe_ceiling(fmt::ObjectSlot& slot,
                                     const CollisionMap& coll) {
    if (slot.vy >= 0) return;

    int y_px = int(slot.y.get()) / kSubpixel;
    int x_px = int(slot.x.get()) / kSubpixel;
    int head = y_px + kHeadOffset;

    if (coll.query(x_px, head) >= unsigned(fmt::TileClass::Solid)) {
        int tile_y = head / 8;
        int snapped = ((tile_y + 1) * 8 - kHeadOffset) * kSubpixel;
        set16(slot.y, std::uint16_t(snapped));
        slot.vy = 0;
    }
}

// ---------------------------------------------------------------------------
// Wall probes: left and right at player center height.
// ---------------------------------------------------------------------------

void PlayerController::probe_walls(fmt::ObjectSlot& slot,
                                   const CollisionMap& coll) {
    int y_px = int(slot.y.get()) / kSubpixel;
    int x_px = int(slot.x.get()) / kSubpixel;
    int center_y = y_px + kFootOffset / 2;

    if (slot.vx > 0) {
        int right = x_px + kHalfWidth;
        if (coll.query(right, center_y) >= unsigned(fmt::TileClass::Solid)) {
            int tile_x = right / 8;
            int snapped = (tile_x * 8 - kHalfWidth) * kSubpixel;
            set16(slot.x, std::uint16_t(snapped));
            slot.vx = 0;
        }
    } else if (slot.vx < 0) {
        int left = x_px - kHalfWidth;
        if (left >= 0 &&
            coll.query(left, center_y) >= unsigned(fmt::TileClass::Solid)) {
            int tile_x = left / 8;
            int snapped = ((tile_x + 1) * 8 + kHalfWidth) * kSubpixel;
            set16(slot.x, std::uint16_t(snapped));
            slot.vx = 0;
        }
    }
}

}  // namespace mmr
