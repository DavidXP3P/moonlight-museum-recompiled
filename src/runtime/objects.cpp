#include "objects.hpp"

#include <cstdlib>
#include <set>

namespace mmr {

PlacementList placement_list(const Rom& rom, int world, int stage, int room, std::size_t cap) {
    PlacementList pl;
    pl.world = world;
    pl.stage = stage;
    pl.room = room;
    pl.segment = rom.u16(fmt::kPlacementSegments + 2 * world);
    const std::uint16_t st = rom.u16(fmt::kPlacementLookup + 2 * world);
    const std::uint16_t rt = rom.u16(0x80000 + st + 2 * stage);
    pl.offset = rom.u16(0x80000 + rt + 2 * room);
    const std::uint32_t a = pl.addr();
    pl.start_x = rom.u16(a - 4);
    pl.start_y = rom.u16(a - 2);
    for (std::uint32_t q = a; rom.u8(q + 1) == 0 && pl.records.size() < cap; q += 16)
        pl.records.push_back(rom.get<fmt::PlacementRecord>(q));
    return pl;
}

bool in_activation_box(const fmt::PlacementRecord& r, int px, int py) {
    return std::abs(px - int(r.act_x.get())) <= r.radius_x && std::abs(py - int(r.act_y.get())) <= r.radius_y;
}

std::vector<fmt::PlacementRecord> SpawnScanner::frame(unsigned frame, int px, int py) {
    std::vector<fmt::PlacementRecord> spawned;
    for (std::size_t i = frame & 3; i < records_.size(); i += 4) {
        const auto& r = records_[i];
        const std::uint32_t bit = 1u << r.id;
        if (((live_ | once_) & bit) || !in_activation_box(r, px, py)) continue;
        live_ |= bit;
        if (r.once()) once_ |= bit;
        spawned.push_back(r);
    }
    return spawned;
}

ExitList exits(const Rom& rom, int world, int stage) {
    ExitList el;
    el.addr = 0x80000 + rom.u16(fmt::kExitTable + 2 * (((world - 1) << 3) | stage));
    for (std::uint32_t a = el.addr; rom.u16(a) != 0xFFFF && el.exits.size() < 36; a += 8)
        el.exits.push_back(rom.get<fmt::ExitRecord>(a));
    return el;
}

bool exit_triggered(const fmt::ExitRecord& e, int room, int px, int py, std::uint16_t held, std::uint16_t pressed) {
    if (room != e.room || std::abs(px - int(e.x.get())) + std::abs(py - int(e.y.get())) > fmt::kExitTriggerDistance)
        return false;
    switch (fmt::ExitHandler(e.handler.get())) {
        case fmt::ExitHandler::HeldUp: return held & 0x10;
        case fmt::ExitHandler::HeldDown: return held & 0x40;
        case fmt::ExitHandler::HeldLeft: return held & 0x80;
        case fmt::ExitHandler::HeldRight: return held & 0x20;
        case fmt::ExitHandler::Goal:
        case fmt::ExitHandler::Door: return pressed & 0x10;
    }
    return false;
}

std::vector<Interaction> interaction_matrix(const Rom& rom) {
    std::vector<Interaction> out;
    for (int a = 0; a < fmt::kObjectTypes; ++a)
        for (int b = 0; b < fmt::kObjectTypes; ++b) {
            const auto h = rom.u16(fmt::interaction_cell(fmt::kInteractionHandler, a, b));
            const auto r = rom.u16(fmt::interaction_cell(fmt::kInteractionReach, a, b));
            if (h || r) out.push_back({a, b, h, r});
        }
    return out;
}

std::vector<ScriptStep> script_chain(const Rom& rom, std::uint32_t list_addr, std::uint16_t first_link, int limit) {
    std::vector<ScriptStep> steps;
    std::set<std::uint16_t> seen;
    std::uint16_t link = first_link;
    while (!seen.count(link) && int(steps.size()) < limit) {
        seen.insert(link);
        const auto raw = rom.get<fmt::PatrolStep>(list_addr + link);
        steps.push_back({link, raw});
        if (raw.command > 4 || link % 16) break;
        link = raw.link;
    }
    return steps;
}

}  // namespace mmr
