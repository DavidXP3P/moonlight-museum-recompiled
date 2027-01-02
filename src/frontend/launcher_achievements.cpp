#include "launcher_achievements.hpp"

#include <rl_achievements.h>

#include <algorithm>

#include "formats/game_state.hpp"
#include "runtime/game_driver.hpp"

namespace mmr {

namespace {
// The progress block (formats/save.hpp ProgressBlock), RAM 0x1480-0x14BB.
constexpr unsigned kBlock = fmt::ram::Progress, kBlockSize = 60;
constexpr unsigned kFurthest = 0x148F;       // next stage (world << 4 | stage); 0xFF: the game is cleared
constexpr unsigned kExCleared = 0x14A7;      // bits 0-5: EX stages 6-1 to 6-6 cleared
constexpr unsigned kHealth = 0x13E0;
constexpr unsigned kStageId = 0x13FF;        // world << 4 | stage of the stage being played
constexpr int kAllStones = 30, kVisionStones = 180;

bool stage_state(fmt::GameState s) {
    using S = fmt::GameState;
    return s == S::Gameplay || s == S::ReloadRoom || s == S::ExitOrDoor || s == S::RestartRoom || s == S::LostLife;
}

// States where the player picks or loads a file: progress that shows up here came from the save.
bool loading_state(fmt::GameState s) {
    using S = fmt::GameState;
    return s == S::Title || s == S::TitleIntro || s == S::TitleMenu || s == S::Continue;
}
}  // namespace

std::vector<std::string> progress_events(std::span<const std::uint8_t> ram) {
    std::vector<std::string> out;
    if (ram.size() < kBlock + kBlockSize) return out;
    const unsigned furthest = ram[kFurthest];
    const bool cleared = furthest == 0xFF;
    if (cleared || furthest > 0x11) out.emplace_back("clear_1_1");
    for (unsigned w = 1; w <= 5; ++w)
        if (cleared || furthest >= ((w + 1) << 4 | 1)) out.push_back("vision_" + std::to_string(w) + "_done");
    bool stage_stones = false;
    for (unsigned w = 1; w <= 6; ++w) {
        const unsigned row = kBlock + (w - 1) * 8;
        for (unsigned s = 0; s < 6; ++s) stage_stones |= ram[row + s] == kAllStones;
        if (w <= 5 && ram[row + 6] >= kVisionStones) out.push_back("stones_vision_" + std::to_string(w));
    }
    if (stage_stones) out.emplace_back("stones_stage");
    const unsigned ex = cleared ? ram[kExCleared] : 0;
    if (ex & 0x1F) out.emplace_back("ex_stage");
    if ((ex & 0x1F) == 0x1F) out.emplace_back("ex_all");
    if (ex & 0x20) out.emplace_back("ex_6_6");
    return out;
}

LauncherAchievements::LauncherAchievements(const char* version) {
    rl_ach_set_info(nullptr, version);
    rl_ach_init("", nullptr, nullptr);       // events only: no memory rules for this console
}

LauncherAchievements::~LauncherAchievements() { rl_ach_shutdown(); }

bool LauncherAchievements::connected() const { return rl_ach_connected() != 0; }

void LauncherAchievements::casual(const char* reason) {
    if (casual_.insert(reason).second) rl_ach_casual(reason);
}

void LauncherAchievements::idle() { rl_ach_frame(); }

void LauncherAchievements::frame(const GameDriver& game) {
    const auto ram = game.ram();
    const auto state = game.state();

    // A stage cleared without losing a heart.
    if (state == fmt::GameState::StageEntry) {
        stage_ = ram[kStageId];
        hit_ = false;
        health_ = ram[kHealth];
    } else if (stage_state(state)) {
        if (ram[kStageId] != stage_) { stage_ = ram[kStageId]; hit_ = false; health_ = ram[kHealth]; }
        if (ram[kHealth] < health_) hit_ = true;
        health_ = ram[kHealth];
    }
    if (state == fmt::GameState::StageClear && state_ != int(state)) {
        if (stage_ >= 0 && !hit_ && known_.insert("no_damage_stage").second) rl_ach_event("no_damage_stage");
        stage_ = -1;
    }

    // The progress block: look again only when it changed.
    const auto block = ram.subspan(kBlock, kBlockSize);
    if (!std::equal(block.begin(), block.end(), block_.begin(), block_.end())) {
        const bool loaded = loading_state(state);
        if (loaded && !block_.empty()) rl_ach_save_loaded();
        block_.assign(block.begin(), block.end());
        for (const auto& e : progress_events(ram))
            if (known_.insert(e).second) loaded ? rl_ach_event_earlier(e.c_str()) : rl_ach_event(e.c_str());
    }

    // What the player is doing, for their profile.
    if (stage_state(state)) {
        const int world = ram[kStageId] >> 4, stage = ram[kStageId] & 15;
        std::string line = "Vision " + (world == 6 ? std::string("EX") : std::to_string(world)) + "-" + std::to_string(stage);
        if (world != 6) line += ", " + std::to_string(ram[fmt::ram::CollectCount]) + " of 30 dream stones";
        rl_ach_presence(line.c_str());
    } else if (state == fmt::GameState::Ending) {
        rl_ach_presence("Watching the ending");
    } else if (loading_state(state)) {
        rl_ach_presence("On the title screen");
    } else {
        rl_ach_presence("In the museum");
    }
    state_ = int(state);
    rl_ach_frame();
}

}  // namespace mmr
