#include "game_tick.hpp"

namespace mmr {

GameTick::GameTick(const Rom& rom, ObjectSystem& objects, Camera& camera,
                   StageManager& stage_mgr, SoundDriver& sound,
                   GameLoop& loop)
    : rom_(rom), objects_(objects), camera_(camera),
      stage_mgr_(stage_mgr), sound_(sound), loop_(loop) {}

void GameTick::reset_for_room() {
    pc_.reset();
    health_ = player::Health{};
    health_.hp = stage_mgr_.hud().hp;
    frame_ = 0;
    mode_flags_ = 0;
    camera_.reset();
}

TickResult GameTick::update(std::uint16_t raw_held, std::uint16_t raw_pressed,
                            bool vertical) {
    TickResult result;

    // 1. Input remap.
    InputState input = remap_input(raw_held, raw_pressed, vertical);

    // 2. Player controller: build input, update state machine + collision.
    PlayerController::Input pc_in;
    pc_in.left = input.left();
    pc_in.right = input.right();
    pc_in.jump_pressed = input.b_pressed();
    pc_in.jump_held = (input.held & fmt::input::B) != 0;
    pc_in.action_pressed = input.a_pressed();

    auto& player_slot = objects_.player();
    pc_.update(player_slot, pc_in, stage_mgr_.collision());

    // 3. Object motion for non-player objects.
    for (int i = ObjectSystem::kFirstObjectIndex; i < ObjectSystem::kSlotCount; ++i) {
        if (ObjectSystem::is_updatable(objects_.slot(i)))
            ObjectSystem::step_motion(objects_.slot(i));
    }

    // 4. Contact flag latch.
    objects_.latch_contacts();

    // 5. Interaction passes.
    objects_.check_interactions(frame_);

    // 6. Camera update.
    const Room* room = stage_mgr_.room();
    std::uint8_t layer_byte = 0x88;
    if (room) {
        int px = int(player_slot.x.get()) / PlayerController::kSubpixel;
        int py = int(player_slot.y.get()) / PlayerController::kSubpixel;
        layer_byte = camera_byte(rom_, *room, px, py);
    }
    int room_w = room ? room->pixel_width() : 256;
    int room_h = room ? room->pixel_height() : 256;
    camera_.update(
        int(player_slot.x.get()) / PlayerController::kSubpixel,
        int(player_slot.y.get()) / PlayerController::kSubpixel,
        room_w, room_h, layer_byte);

    // 7. Tile damage check under player feet.
    {
        int px = int(player_slot.x.get()) / PlayerController::kSubpixel;
        int feet = int(player_slot.y.get()) / PlayerController::kSubpixel
                   + PlayerController::kFootOffset;
        result.tile_class = stage_mgr_.collision().query(px, feet);

        int old_hp = health_.hp;
        health_.touch_tile(result.tile_class);
        health_.tick();
        if (health_.hp < old_hp) result.player_hurt = true;
        if (health_.hp == 0) result.player_died = true;

        stage_mgr_.hud().hp = health_.hp;
    }

    // 8. Sound driver tick.
    sound_.tick();

    // 9. Frame advance.
    ++frame_;
    loop_.tick();

    // 10. Exit check.
    result.next_state = GameLoop::gameplay_exit(
        mode_flags_, std::uint8_t(health_.hp),
        std::uint16_t(health_.invulnerable));

    return result;
}

}  // namespace mmr
