// Placement lists, the spawn scanner, exits, the interaction matrix and enemy scripts.
#pragma once

#include <optional>
#include <vector>

#include "../formats/objects.hpp"
#include "rom.hpp"

namespace mmr {

struct PlacementList {
    int world = 0, stage = 0, room = 0;
    std::uint16_t segment = 0, offset = 0;
    std::uint16_t start_x = 0, start_y = 0;       // the two words before the list
    std::vector<fmt::PlacementRecord> records;
    std::uint32_t addr() const { return fmt::lin(segment, offset); }
    std::uint32_t end() const { return addr() + std::uint32_t(records.size()) * 16; }
};

/// Lookup of 4000:B3A0 (all arguments 1-based).
PlacementList placement_list(const Rom& rom, int world, int stage, int room, std::size_t cap = 64);

/// Per-frame activation scan of 4000:B3A0: a quarter of the list per frame.
class SpawnScanner {
public:
    explicit SpawnScanner(std::vector<fmt::PlacementRecord> records) : records_(std::move(records)) {}
    /// Records that spawn on this frame for a player at pixel (px, py).
    std::vector<fmt::PlacementRecord> frame(unsigned frame, int px, int py);
    /// Enemy despawn (4000:61F8) clears the live bit so the record can spawn again.
    void despawn(const fmt::PlacementRecord& r) { live_ &= ~(1u << r.id); }
    std::uint32_t live() const { return live_; }
    std::uint32_t once() const { return once_; }

private:
    std::vector<fmt::PlacementRecord> records_;
    std::uint32_t live_ = 0, once_ = 0;
};

bool in_activation_box(const fmt::PlacementRecord& r, int px, int py);

struct ExitList {
    std::uint32_t addr = 0;
    std::vector<fmt::ExitRecord> exits;
};
ExitList exits(const Rom& rom, int world, int stage);

/// Exit trigger test (4000:B326 handlers): room match, 12 px Manhattan, input bits.
bool exit_triggered(const fmt::ExitRecord& e, int room, int px, int py, std::uint16_t held, std::uint16_t pressed);

struct Interaction {
    int actor, target;
    std::uint16_t handler;   // bank-4 offset, 0 = none
    std::uint16_t reach;     // 1/16 px Manhattan, 0xFFFF = always
};
/// All nonzero cells of the 64x64 matrices.
std::vector<Interaction> interaction_matrix(const Rom& rom);

/// One step of an enemy movement script.
struct ScriptStep {
    std::uint16_t link;
    fmt::PatrolStep raw;
};
/// Follow +0x0E links from a spawn record (at most `limit` steps, stops on a loop,
/// a command above 4 or a link off the 16-byte grid).
std::vector<ScriptStep> script_chain(const Rom& rom, std::uint32_t list_addr, std::uint16_t first_link, int limit = 8);

}  // namespace mmr
