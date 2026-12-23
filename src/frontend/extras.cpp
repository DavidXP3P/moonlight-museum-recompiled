#include "extras.hpp"

#include <cstdio>

#include "../formats/game_state.hpp"
#include "../runtime/game_driver.hpp"

namespace mmr {

namespace {
constexpr unsigned kHealth = 0x13E0, kLives = 0x13E1, kFlags = 0x1398, kHeldSlot = 0x3D6, kTimer = 0x1440;
constexpr unsigned kPlayerY = 0x3C4, kPlayerX = 0x3C2, kPlayerVy = 0x3C8;

unsigned word(std::span<const std::uint8_t> ram, unsigned a) { return ram[a] | ram[a + 1] << 8; }
}  // namespace

RumbleKick RumbleWatch::update(const GameDriver& game) {
    const auto ram = game.ram();
    const bool playing = game.state() == fmt::GameState::Gameplay;
    const std::uint8_t health = ram[kHealth], flags = ram[kFlags];
    const std::uint16_t held = std::uint16_t(word(ram, kHeldSlot));
    const bool dying = game.session().dying();
    RumbleKick kick;
    auto pick = [&](RumbleKick k) {
        if (k.low + k.high > kick.low + kick.high) kick = k;
    };
    if (primed_ && playing) {
        if (dying && !dying_) pick({1.0f, 1.0f, 450});
        else if (health < health_ && health > 0) pick({0.7f, 0.9f, 220});
        if ((flags & 0x20) && !(flags_ & 0x20)) pick({0.5f, 0.4f, 300});
        if ((flags & 0x10) && !(flags_ & 0x10)) pick({0.25f, 0.2f, 120});
        if (held && !held_) pick({0.15f, 0.35f, 70});
        if (!held && held_ && !dying) pick({0.3f, 0.5f, 110});
    }
    primed_ = true;
    health_ = health;
    flags_ = flags;
    held_ = held;
    dying_ = dying;
    return kick;
}

void apply_cheats(GameDriver& game, const Settings& s, std::uint16_t held) {
    if (game.state() != fmt::GameState::Gameplay) return;
    auto& session = game.session();
    const auto ram = session.ram();
    // A health of 0 is already a lost life: leave that to run its course.
    if (s.infinite_health && ram[kHealth] > 0 && ram[kHealth] < 3) session.poke(kHealth, 3);
    if (s.infinite_lives && std::int8_t(ram[kLives]) < 3) session.poke(kLives, 3);
    if (s.freeze_timer)
        for (unsigned a = kTimer; a < kTimer + 4; ++a) session.poke(a, 0);
    if (s.moon_jump && (held & fmt::input::A) && !session.dying()) session.poke(kPlayerVy, 0xF0);
}

Presence presence(const GameDriver& game, bool paused) {
    using S = fmt::GameState;
    const auto ram = game.ram();
    const int world = ram[0x13FF] >> 4, stage = ram[0x13FF] & 15;
    const std::string vision = "Vision " + (world == 6 ? std::string("EX") : std::to_string(world)) + "-" + std::to_string(stage);
    switch (game.state()) {
        case S::Gameplay:
        case S::ReloadRoom:
        case S::ExitOrDoor:
        case S::RestartRoom:
        case S::LostLife:
            if (paused) return {vision, "Paused"};
            if (world == 6) return {vision, ""};      // EX stages show no stone count
            return {vision, std::to_string(ram[fmt::ram::CollectCount]) + " of 30 dream stones"};
        case S::StageEntry: return {vision, "Just starting"};
        case S::StageClear: return {vision, "Cleared!"};
        case S::StoryTrigger: return {"Watching the story", ""};
        case S::Ending: return {"Watching the ending", ""};
        case S::Title:
        case S::TitleIntro:
        case S::TitleMenu: return {"On the title screen", ""};
        default: return {"In the museum", ""};
    }
}

std::vector<std::string> debug_info(const GameDriver& game) {
    const auto ram = game.ram();
    char buf[96];
    std::vector<std::string> out;
    std::snprintf(buf, sizeof buf, "STAGE %X-%X ROOM %u  STATE %d", ram[0x13FF] >> 4, ram[0x13FF] & 15, ram[0x13FE],
                  int(game.state()));
    out.emplace_back(buf);
    std::snprintf(buf, sizeof buf, "KLONOA X %u Y %u  VY %d", word(ram, kPlayerX) >> 4, word(ram, kPlayerY) >> 4,
                  int(std::int8_t(ram[kPlayerVy])));
    out.emplace_back(buf);
    std::snprintf(buf, sizeof buf, "HEALTH %u LIVES %d  FRAME %u", ram[kHealth], int(std::int8_t(ram[kLives])),
                  word(ram, 0x138E));
    out.emplace_back(buf);
    return out;
}

}  // namespace mmr
