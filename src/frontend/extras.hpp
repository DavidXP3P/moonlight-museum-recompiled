// Frontend extras that read or nudge the game's RAM between frames: rumble from game events,
// the cheats, and the debug info lines.  The game itself knows nothing of them.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "discord.hpp"
#include "settings.hpp"

namespace mmr {

class GameDriver;

struct RumbleKick {
    float low = 0, high = 0;             // motor levels 0..1
    int ms = 0;                          // 0 = nothing this frame
};

// Watches the RAM after each frame and names the strongest event (RAM as in docs/gameplay_logic.md):
// damage (0x13E0 falls), a lost life (the death effect starts), catching and throwing (the held
// slot 0x3D6), doors (0x1398 bit 4) and the goal (0x1398 bit 5).
class RumbleWatch {
public:
    RumbleKick update(const GameDriver& game);

private:
    bool primed_ = false;
    std::uint8_t health_ = 0, flags_ = 0;
    std::uint16_t held_ = 0;
    bool dying_ = false;
};

/// Applies the switched-on cheats after a gameplay frame.  `held` is the player's buttons.
void apply_cheats(GameDriver& game, const Settings& s, std::uint16_t held);

/// What Discord shows: the stage and its dream stones, or where else the player is.
Presence presence(const GameDriver& game, bool paused);

/// Stage, room, Klonoa's position and the counters, for the debug overlay.
std::vector<std::string> debug_info(const GameDriver& game);

}  // namespace mmr
