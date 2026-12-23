// Stage progression, room loading, and HUD state tracking.
//
// Handles the runtime side of:
//   - Stage/room loading (states 3, 4, 5, 6 — StageEntry, ReloadRoom,
//     ExitOrDoor, RestartRoom in game_state.hpp)
//   - HUD counters: HP, lives, dream stones, keys, pieces
//   - Checkpoint save/restore (RAM 0x13E0-0x13FF block)
//   - Exit-door resolution from the per-room exit table
//
// References: docs/gameplay_logic.md §2, §5; formats/game_state.hpp RAM map.
#pragma once

#include <cstdint>
#include <vector>

#include "../formats/game_state.hpp"
#include "../formats/objects.hpp"
#include "player.hpp"
#include "stage.hpp"

namespace mmr {

struct HudState {
    int hp = player::kStartHp;
    int lives = 2;
    int dream_stones = 0;
    int dream_stones_shown = 0;
    int keys = 0;
    int pieces = 0;
    bool gate_open = false;
    std::uint32_t live_mask = 0xFFFFFFFF;
    std::uint32_t once_mask = 0;
    std::uint32_t collected_mask = 0;
};

struct Checkpoint {
    int hp = player::kStartHp;
    int lives = 2;
    int dream_stones = 0;
    std::uint32_t live_mask = 0xFFFFFFFF;
    std::uint32_t once_mask = 0;
    int room_number = 1;
};

class StageManager {
public:
    StageManager() = default;

    const HudState& hud() const { return hud_; }
    HudState& hud() { return hud_; }

    int current_stage() const { return current_stage_; }
    int current_room() const { return current_room_; }
    std::uint16_t stage_id() const;

    void load_stage(const Rom& rom, const std::vector<Stage>& stages,
                    int stage_index, int room_number = 1);

    const Stage* stage() const { return stage_; }
    const Room* room() const { return room_; }
    const CollisionMap& collision() const { return collision_; }

    void save_checkpoint();
    void restore_checkpoint();

    void collect_dream_stone();
    void collect_key();
    void collect_piece();
    bool lose_life();
    void heal(int amount = 1);

    struct ExitResult {
        int next_room = -1;
        int spawn_x = 0;
        int spawn_y = 0;
    };

    static ExitResult resolve_exit(const fmt::ExitRecord& exit);

    void enter_room(const Rom& rom, int room_number);

private:
    const Stage* stage_ = nullptr;
    const Room* room_ = nullptr;
    CollisionMap collision_{1, 1};

    int current_stage_ = 0;
    int current_room_ = 1;

    HudState hud_;
    Checkpoint checkpoint_;
};

}  // namespace mmr
