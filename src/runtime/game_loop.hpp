// Game state machine (4000:0229 through table at 4000:B5A2) and input
// processing (4000:BFD6).  This models the top-level dispatch loop and the
// documented state transition graph.  Individual state handlers are stubs
// that call into the existing subsystems as they're implemented.
#pragma once

#include <array>
#include <cstdint>

#include "../formats/game_state.hpp"
#include "rom.hpp"

namespace mmr {

// ---------------------------------------------------------------------------
// Input processing (4000:BFD6)
// ---------------------------------------------------------------------------

struct InputState {
    std::uint16_t held = 0;     // RAM 0x1390 (after orientation remap)
    std::uint16_t pressed = 0;  // RAM 0x1392 (newly pressed this frame)

    bool up()    const { return held & fmt::input::Up; }
    bool down()  const { return held & fmt::input::Down; }
    bool left()  const { return held & fmt::input::Left; }
    bool right() const { return held & fmt::input::Right; }
    bool a_pressed()     const { return pressed & fmt::input::A; }
    bool b_pressed()     const { return pressed & fmt::input::B; }
    bool start_pressed() const { return pressed & fmt::input::Start; }
};

/// Remap raw hardware buttons for the current play orientation.
/// In vertical mode (bit 0 of 0x1398) the console is rotated 90° clockwise,
/// so physical right becomes logical up, physical down becomes logical right,
/// etc.  Action buttons and Start are unchanged.
InputState remap_input(std::uint16_t raw_held, std::uint16_t raw_pressed,
                       bool vertical);

// ---------------------------------------------------------------------------
// Mode/event flag bits (RAM 0x1398 / 0x1399)
// ---------------------------------------------------------------------------

namespace mode {
constexpr std::uint8_t kVertical   = 0x01;  // console held sideways
constexpr std::uint8_t kPaused     = 0x08;  // pause menu active
constexpr std::uint8_t kExitDoor   = 0x10;  // player touched an exit
constexpr std::uint8_t kGoal       = 0x20;  // goal reached (stage clear)
constexpr std::uint8_t kRestart    = 0x40;  // restart room (pause item 2)
constexpr std::uint8_t kEventMask  = 0x70;  // the three bits checked at frame end
}

namespace event {
constexpr std::uint8_t kEndingDone = 0x02;  // bit 1
constexpr std::uint8_t kScriptEnd  = 0x04;  // bit 2
constexpr std::uint8_t kCleared    = 0x20;  // bit 5: game cleared
constexpr std::uint8_t kNewRecord  = 0x80;  // bit 7: time-attack record
}

// ---------------------------------------------------------------------------
// Game state machine
// ---------------------------------------------------------------------------

class GameLoop {
public:
    explicit GameLoop(const Rom& rom);

    fmt::GameState state() const { return state_; }
    void set_state(fmt::GameState s);

    /// Handler address in the 4000: segment, read from the ROM table.
    std::uint16_t handler_address(fmt::GameState s) const;
    std::uint16_t handler_address() const { return handler_address(state_); }

    /// Frames since the last state change.
    int state_counter() const { return state_counter_; }

    /// Advance the frame counter (call once per frame).
    void tick() { ++state_counter_; }

    /// Determine what state 1 (gameplay) transitions to at the end of one
    /// frame, based on mode flags, HP and the player's invulnerability
    /// counter (RAM 0x3D9).  Returns GameState::Gameplay if no transition.
    static fmt::GameState gameplay_exit(std::uint8_t mode_flags,
                                        std::uint8_t hp,
                                        std::uint16_t invulnerable);

    /// State 13 (lost life / game over) outcome.  `lives` is the value
    /// AFTER decrement; `choice` is 0 (continue) or non-zero (quit).
    static fmt::GameState lost_life_exit(int lives, int choice);

    /// State 7 (stage clear) transition: goes to state 9 after 2000 frames.
    static fmt::GameState stage_clear_exit(int counter);

    /// State 17 (quit after game over): returns to title after 2250 frames.
    static fmt::GameState quit_exit(int counter);

private:
    fmt::GameState state_ = fmt::GameState::TitleIntro;
    int state_counter_ = 0;
    std::array<std::uint16_t, fmt::kGameStateCount> handlers_{};
};

}  // namespace mmr
