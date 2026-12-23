#include "game_data.hpp"

#include <cstdio>
#include <map>
#include <set>

#include "../formats/game_state.hpp"

namespace mmr {

std::string hex(unsigned v, int width) {
    char b[16];
    std::snprintf(b, sizeof b, "%0*X", width, v);
    return b;
}

GameData::GameData(const Rom& rom) : rom_(rom), footer_(rom.footer()) {
    if (!footer_.checksum_ok()) issue(Issue::Error, "footer", "checksum mismatch");
    for (std::uint32_t b = 0; b < rom.size() / fmt::kBankSize; ++b) {
        auto s = bpe::scan(rom.bytes(), b << 16, (b + 1) << 16);
        streams_.insert(streams_.end(), std::make_move_iterator(s.begin()), std::make_move_iterator(s.end()));
    }
    for (auto& st : load_stages(rom)) {
        StageData sd;
        sd.stage = std::move(st);
        sd.tiles = sd.stage.tiles(rom);
        sd.metatile_count = sd.stage.metatile_count(rom);
        sd.background = background_screen(rom, sd.stage.index);
        sd.exits = exits(rom, sd.stage.world(), sd.stage.stage());
        stages_.push_back(std::move(sd));
    }
    // Rooms reference their Stage, so fill them after the vector has stopped moving.
    for (auto& sd : stages_)
        for (auto& r : sd.stage.rooms) {
            RoomData rd;
            rd.room = &r;
            rd.placement = placement_list(rom, sd.stage.world(), sd.stage.stage(), r.number);
            rd.collision = CollisionMap::build(rom, sd.stage, r);
            sd.rooms.push_back(std::move(rd));
        }
    scripts_ = mmr::scripts(rom);
    triggers_ = mmr::triggers(rom);
    sounds_ = sound_table(rom);
    samples_ = mmr::samples(rom);
    interactions_ = interaction_matrix(rom);
    resolve();
}

int GameData::error_count() const {
    int n = 0;
    for (auto& i : issues_) n += i.level == Issue::Error;
    return n;
}

const StageData* GameData::find_stage(int world, int stage) const {
    for (auto& s : stages_)
        if (s.stage.world() == world && s.stage.stage() == stage) return &s;
    return nullptr;
}

void GameData::resolve() {
    const std::uint32_t size = std::uint32_t(rom_.size());
    for (auto& sd : stages_) {
        const auto& st = sd.stage;
        const std::string sw = std::to_string(st.world()) + "-" + std::to_string(st.stage());
        if (sd.tiles.size() != std::size_t(st.header.tile_count) * 16)
            issue(Issue::Error, sw, "tile stream size differs from header tile count");
        if (st.rooms.empty()) issue(Issue::Error, sw, "stage has no rooms");
        if (sd.metatile_count > st.stored_metatile_count())
            issue(Issue::Error, sw, "a map uses a metatile beyond the stored count (header +1)");
        if (sd.metatile_count < st.stored_metatile_count())
            issue(Issue::Info, sw, std::to_string(st.stored_metatile_count() - sd.metatile_count) + " trailing metatiles unused");
        if (st.metatile_addr() + std::uint32_t(st.stored_metatile_count()) * 32 > size)
            issue(Issue::Error, sw, "metatile array out of range");

        // Exits: the scan (4000:B33C) takes the first record in list order whose
        // handler fires, so a record is reachable only if its room exists, its
        // point lies inside the room and no earlier record has the same room,
        // point and handler.  Destinations are checked for reachable records only.
        const auto& ex = sd.exits.exits;
        auto inside = [&](const fmt::ExitRecord& e) {
            const Room* r = st.room(e.room);
            return r && e.x.get() < r->pixel_width() && e.y.get() < r->pixel_height();
        };
        int goals = 0;
        for (std::size_t i = 0; i < ex.size(); ++i) {
            const auto& e = ex[i];
            const std::string w = sw + " exit " + std::to_string(i);
            if (e.handler.get() > 5) issue(Issue::Error, w, "unknown handler");
            if (e.handler.get() == 4) ++goals;
            if (!inside(e)) {
                issue(Issue::Info, w, "unreachable: room " + std::to_string(e.room) + " missing or point outside it");
                continue;
            }
            bool shadowed = false;
            for (std::size_t k = 0; k < i; ++k)
                shadowed |= ex[k].room == e.room && ex[k].x.get() == e.x.get() && ex[k].y.get() == e.y.get() &&
                            ex[k].handler.get() == e.handler.get();
            if (shadowed) { issue(Issue::Info, w, "unreachable: shadowed by an earlier identical trigger"); continue; }
            if (e.handler.get() == 4) continue;  // goal: partner byte is 0xFF
            if (e.partner >= ex.size()) { issue(Issue::Error, w, "partner out of range"); continue; }
            const auto& p = ex[e.partner];
            if (p.partner != i) issue(Issue::Info, w, "one-way exit (partner links elsewhere)");
            if (!inside(p)) issue(Issue::Error, w, "reachable exit leads outside its destination room");
        }
        if (goals != 1) issue(Issue::Error, sw, "expected exactly one goal exit, found " + std::to_string(goals));

        for (auto& rd : sd.rooms) {
            const Room& r = *rd.room;
            const std::string w = sw + " room " + std::to_string(r.number);
            if (r.width < 1 || r.height < 1) issue(Issue::Error, w, "empty room");
            if (std::size_t(r.width) * r.height * 256 > fmt::kCollisionRamLimit - fmt::kCollisionRam)
                issue(Issue::Error, w, "room exceeds the collision buffer");
            if (r.layer && *r.layer + std::uint32_t(r.width * r.height * 64) > size)
                issue(Issue::Error, w, "camera layer out of range");
            const auto& pl = rd.placement;
            if (pl.start_x >= r.pixel_width() || pl.start_y >= r.pixel_height())
                issue(Issue::Error, w, "player start outside the room");
            std::map<int, const fmt::PlacementRecord*> first_with_id;
            for (auto& rec : pl.records) {
                if (rec.spawn_type() > 42) issue(Issue::Error, w, "spawn type " + std::to_string(rec.spawn_type()) + " out of range");
                if (rec.id >= 32) issue(Issue::Error, w, "placement id beyond the 32-bit masks");
                // Shared IDs are normal (several activation boxes for one object); only
                // groups that also differ in spawn type or position are worth noting.
                auto [it, fresh] = first_with_id.emplace(rec.id, &rec);
                if (!fresh && (it->second->spawn != rec.spawn || it->second->x.get() != rec.x.get() ||
                               it->second->y.get() != rec.y.get()))
                    issue(Issue::Info, w, "id " + std::to_string(rec.id) + " shared by records at different positions");
                if (fmt::kSpawnObject[rec.spawn_type() % 43].first == fmt::kDelayedSpawner) {
                    auto chain = script_chain(rom_, pl.addr(), rec.link.get());
                    const auto& last = chain.back().raw;
                    if (last.command > 4 || chain.back().link % 16)
                        issue(Issue::Info, w, "enemy script link " + hex(rec.link.get()) + " does not resolve to a step");
                }
            }
        }
    }

    // Story: triggers -> scripts -> panels, next states.
    for (std::size_t i = 0; i < triggers_.size(); ++i) {
        const auto& t = triggers_[i];
        const std::string w = "trigger " + std::to_string(i);
        if (t.script.get() >= fmt::kScriptCount) issue(Issue::Error, w, "script index out of range");
        if (t.next_state.get() >= fmt::kGameStateCount) issue(Issue::Error, w, "next state out of range");
        const unsigned id = t.room_id.get();
        if (id != 0x0000 && id != 0xFFFF && (id & 0xFF) != 0 && !find_stage(id >> 12, (id >> 8) & 0xF))
            issue(Issue::Error, w, "room id " + hex(id) + " names no stage");
    }
    for (auto& s : scripts_)
        for (auto& t : s.tokens) {
            if (t.op != 0xF4) continue;
            const auto pt = fmt::panel_target(t.args[0]);
            if (pt.raw_screen ? (pt.id < 0x7101 || pt.id > 0x710B) : pt.id >= unsigned(fmt::kPanelCount))
                issue(Issue::Error, "script " + std::to_string(s.index), "panel argument " + std::to_string(t.args[0]) + " resolves to nothing");
        }

    // Audio: streams inside the command area, samples inside bank 5.
    for (auto& e : sounds_)
        if (e.stream < 0x0630 || e.stream >= 0x3770)
            issue(Issue::Error, "sound " + std::to_string(e.index), "stream offset outside 0x0630-0x376F");
    for (auto& s : samples_)
        if (s.addr < fmt::kAudioBank || s.addr + s.size > fmt::kAudioBank + fmt::kBankSize)
            issue(Issue::Error, "sample " + std::to_string(s.index), "outside bank 5");

    for (auto& c : interactions_)
        if (c.handler && c.handler < 0x0100)
            issue(Issue::Warning, "interaction " + hex(c.actor, 2) + "x" + hex(c.target, 2), "handler offset implausibly low");
}

}  // namespace mmr
