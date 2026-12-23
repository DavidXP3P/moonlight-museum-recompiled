// Unified per-frame game tick (state 1 = Gameplay, 4000:2A4B).
//
// Wires together every subsystem in the documented frame order:
//   1. Input remap           (game_loop.hpp: remap_input)
//   2. Player controller     (player_controller.hpp)
//   3. Object update + motion (object_system.hpp: step_motion)
//   4. Enemy scripts          (enemy_script.hpp)
//   5. Wind bullet checks     (wind_bullet.hpp)
//   6. Interaction passes     (object_system.hpp: check_interactions)
//   7. Camera update          (camera.hpp)
//   8. Health / tile damage   (player.hpp: Health)
//   9. HUD state              (stage_manager.hpp)
//  10. Sound driver tick      (sound_driver.hpp)
//  11. Mode-flag exit check   (game_loop.hpp: gameplay_exit)
//
// This is a pure logic tick with no rendering; a platform layer reads
// the results (camera position, visible objects, channel output) to
// produce video and audio.
#pragma once

#include "camera.hpp"
#include "enemy_script.hpp"
#include "game_loop.hpp"
#include "object_system.hpp"
#include "player.hpp"
#include "player_controller.hpp"
#include "sound_driver.hpp"
#include "stage_manager.hpp"
#include "wind_bullet.hpp"

namespace mmr {

struct TickResult {
    fmt::GameState next_state = fmt::GameState::Gameplay;
    bool player_hurt = false;
    bool player_died = false;
    unsigned tile_class = 0;
};

class GameTick {
public:
    GameTick(const Rom& rom, ObjectSystem& objects, Camera& camera,
             StageManager& stage_mgr, SoundDriver& sound,
             GameLoop& loop);

    unsigned frame() const { return frame_; }
    const PlayerController& player_ctrl() const { return pc_; }
    const player::Health& health() const { return health_; }

    TickResult update(std::uint16_t raw_held, std::uint16_t raw_pressed,
                      bool vertical = false);

    void reset_for_room();

private:
    const Rom& rom_;
    ObjectSystem& objects_;
    Camera& camera_;
    StageManager& stage_mgr_;
    SoundDriver& sound_;
    GameLoop& loop_;

    PlayerController pc_;
    player::Health health_;
    unsigned frame_ = 0;
    std::uint8_t mode_flags_ = 0;
};

}  // namespace mmr
