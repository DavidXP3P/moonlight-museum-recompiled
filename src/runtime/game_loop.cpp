#include "game_loop.hpp"

namespace mmr {

// ---------------------------------------------------------------------------
// Input remapping (4000:BFD6)
// ---------------------------------------------------------------------------
// In vertical mode the console is rotated 90° clockwise.  Physical right
// becomes logical up, physical down becomes logical right, etc.  Confirmed
// by runtime observation: "Sign 32 in room 2502 (vertical), the game's Up
// is the Y pad's right button."

namespace {
std::uint16_t rotate_dpad(std::uint16_t bits) {
    std::uint16_t out = bits & 0xF00;  // action buttons unchanged

    // X pad: Up=0x10, Right=0x20, Down=0x40, Left=0x80
    if (bits & 0x10) out |= 0x80;  // Up    → Left
    if (bits & 0x20) out |= 0x10;  // Right → Up
    if (bits & 0x40) out |= 0x20;  // Down  → Right
    if (bits & 0x80) out |= 0x40;  // Left  → Down

    // Y pad: Up=0x01, Right=0x02, Down=0x04, Left=0x08
    if (bits & 0x01) out |= 0x08;  // Up    → Left
    if (bits & 0x02) out |= 0x01;  // Right → Up
    if (bits & 0x04) out |= 0x02;  // Down  → Right
    if (bits & 0x08) out |= 0x04;  // Left  → Down

    return out;
}
}  // namespace

InputState remap_input(std::uint16_t raw_held, std::uint16_t raw_pressed,
                       bool vertical) {
    if (vertical)
        return {rotate_dpad(raw_held), rotate_dpad(raw_pressed)};
    return {raw_held, raw_pressed};
}

// ---------------------------------------------------------------------------
// Game loop
// ---------------------------------------------------------------------------

GameLoop::GameLoop(const Rom& rom) {
    for (int i = 0; i < fmt::kGameStateCount; ++i)
        handlers_[i] = rom.u16(fmt::kStateHandlerTable + 2 * i);
}

void GameLoop::set_state(fmt::GameState s) {
    state_ = s;
    state_counter_ = 0;
}

std::uint16_t GameLoop::handler_address(fmt::GameState s) const {
    auto idx = static_cast<int>(s);
    if (idx < 0 || idx >= fmt::kGameStateCount) return 0;
    return handlers_[idx];
}

// ---------------------------------------------------------------------------
// State transition logic
// ---------------------------------------------------------------------------

// State 1 exit (4000:2B17-2BA0): event bits are checked in priority order,
// then the death condition.
fmt::GameState GameLoop::gameplay_exit(std::uint8_t mode_flags,
                                       std::uint8_t hp,
                                       std::uint16_t invulnerable) {
    if (mode_flags & mode::kExitDoor)  return fmt::GameState::ExitOrDoor;
    if (mode_flags & mode::kGoal)      return fmt::GameState::StageClear;
    if (mode_flags & mode::kRestart)   return fmt::GameState::RestartRoom;
    if (hp == 0 && invulnerable < 0x3C) return fmt::GameState::LostLife;
    return fmt::GameState::Gameplay;
}

// State 13 (4000:27A4): decrement lives, branch on the result.
fmt::GameState GameLoop::lost_life_exit(int lives, int choice) {
    if (lives >= 0) return fmt::GameState::RestartRoom;
    if (choice == 0) return fmt::GameState::LoadStory;
    return fmt::GameState::QuitAfterGameOver;
}

// State 7 (4000:208E → frame loop 20F2): wobble at frame 0x50, state 9
// after 2000 frames.
fmt::GameState GameLoop::stage_clear_exit(int counter) {
    return counter >= 2000 ? fmt::GameState::StoryTrigger
                           : fmt::GameState::StageClear;
}

// State 17 (4000:2960 → loop 2A20): wobble at 2000, title after 2250.
fmt::GameState GameLoop::quit_exit(int counter) {
    return counter >= 2250 ? fmt::GameState::Title
                           : fmt::GameState::QuitAfterGameOver;
}

}  // namespace mmr
