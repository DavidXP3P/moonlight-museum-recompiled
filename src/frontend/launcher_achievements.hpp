// Recomp Achievements: RecompLauncher's own achievements (third_party/rl_achievements).  The list
// is in recomplauncher.json; the game fires its events by name, and the launcher shows the unlocks.
// Started outside RecompLauncher (no RL_SESSION), the library does nothing.
//
// Most events come from the progress block the game keeps in RAM (0x1480, saved with the file):
// stages and visions cleared, dream stones, the EX stages.  A new one seen after a stage clear is
// fired live; one that was already in a file the player loads is passed on as earlier.
#pragma once

#include <cstdint>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace mmr {

class GameDriver;

/// The events the progress block in `ram` (the game's 16 KB) already earns.
std::vector<std::string> progress_events(std::span<const std::uint8_t> ram);

class LauncherAchievements {
public:
    explicit LauncherAchievements(const char* version);
    ~LauncherAchievements();
    LauncherAchievements(const LauncherAchievements&) = delete;
    LauncherAchievements& operator=(const LauncherAchievements&) = delete;

    /// After each game frame: new events, the stage cleared without a hit, the status line.
    void frame(const GameDriver& game);
    /// While the game is paused (the menu): keeps the connection served.
    void idle();
    /// From now on unlocks count as Casual (cheats, warps, save states, rewind); once per reason.
    void casual(const char* reason);
    bool connected() const;

private:
    std::set<std::string> known_;            // events fired or passed on this session
    std::vector<std::uint8_t> block_;        // the progress block as last seen
    std::set<std::string> casual_;
    int state_ = -1;                         // the game state last frame
    int stage_ = -1;                         // the stage being played (0x13FF), -1 outside one
    bool hit_ = false;                       // health went down in this stage
    int health_ = 0;
};

}  // namespace mmr
