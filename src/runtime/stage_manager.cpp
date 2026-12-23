#include "stage_manager.hpp"

#include <algorithm>

namespace mmr {

std::uint16_t StageManager::stage_id() const {
    if (!stage_) return 0;
    return std::uint16_t(stage_->id() | current_room_);
}

void StageManager::load_stage(const Rom& rom,
                              const std::vector<Stage>& stages,
                              int stage_index, int room_number) {
    if (stage_index < 0 || stage_index >= int(stages.size())) return;
    stage_ = &stages[stage_index];
    current_stage_ = stage_index;
    enter_room(rom, room_number);
    save_checkpoint();
}

void StageManager::enter_room(const Rom& rom, int room_number) {
    if (!stage_) return;
    room_ = stage_->room(room_number);
    current_room_ = room_number;
    if (room_)
        collision_ = CollisionMap::build(rom, *stage_, *room_);
    hud_.live_mask = 0xFFFFFFFF;
}

void StageManager::save_checkpoint() {
    checkpoint_.hp = hud_.hp;
    checkpoint_.lives = hud_.lives;
    checkpoint_.dream_stones = hud_.dream_stones;
    checkpoint_.live_mask = hud_.live_mask;
    checkpoint_.once_mask = hud_.once_mask;
    checkpoint_.room_number = current_room_;
}

void StageManager::restore_checkpoint() {
    hud_.hp = checkpoint_.hp;
    hud_.lives = checkpoint_.lives;
    hud_.dream_stones = checkpoint_.dream_stones;
    hud_.live_mask = checkpoint_.live_mask;
    hud_.once_mask = checkpoint_.once_mask;
}

void StageManager::collect_dream_stone() {
    ++hud_.dream_stones;
}

void StageManager::collect_key() {
    ++hud_.keys;
}

void StageManager::collect_piece() {
    ++hud_.pieces;
    if (hud_.pieces >= 3) hud_.gate_open = true;
}

bool StageManager::lose_life() {
    --hud_.lives;
    return hud_.lives >= 0;
}

void StageManager::heal(int amount) {
    hud_.hp = std::min(hud_.hp + amount, int(player::kStartHp));
}

StageManager::ExitResult StageManager::resolve_exit(const fmt::ExitRecord& e) {
    ExitResult r;
    r.next_room = e.room;
    r.spawn_x = int(e.x.get()) * 16;
    r.spawn_y = int(e.y.get()) * 16;
    return r;
}

}  // namespace mmr
