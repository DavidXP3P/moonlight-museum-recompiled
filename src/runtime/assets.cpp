#include "assets.hpp"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>

#include "../formats/objects.hpp"
#include "../formats/stage.hpp"
#include "bpe.hpp"

namespace mmr {

std::vector<StoryPanelData> story_panels(const Rom& rom) {
    std::vector<StoryPanelData> out;
    for (int i = 0; i < fmt::kPanelCount; ++i) {
        StoryPanelData p;
        p.index = i;
        p.addr = 0xF0000 + rom.u16(0xF0002 + 2 * i);   // directory word F000:[2(i+1)]
        p.data = bpe::decode(rom.bytes(), p.addr).data;
        if (p.data.size() != sizeof(fmt::StoryPanel)) throw FormatError("story panel has the wrong size");
        out.push_back(std::move(p));
    }
    return out;
}

std::vector<RawScreen> raw_screens(const Rom& rom) {
    std::vector<RawScreen> out;
    for (int i = 0; i < 11; ++i) {
        RawScreen s;
        s.index = i + 1;
        s.addr = rom.far(fmt::kRawScreenList + 4 * i);
        s.header = rom.get<fmt::RawScreenHeader>(s.addr);
        // The loader (4793) masks bit 15 of both counts.
        const std::size_t t = s.header.tile_count.get(), m = s.header.metatile_count_flag.get() & 0x7FFF,
                          n = s.header.screen_count_flag.get() & 0x7FFF;
        std::uint32_t a = s.addr + 8;
        auto take = [&](std::size_t len) { auto v = rom.slice(a, len); a += std::uint32_t(len); return Bytes(v.begin(), v.end()); };
        s.tiles = take(16 * t);
        s.metatiles = take(32 * m);
        s.screens = take(64 * n);
        s.palette = rom.get<fmt::PaletteBlock>(a);
        out.push_back(std::move(s));
    }
    return out;
}

std::vector<WorldGraphics> world_graphics(const Rom& rom) {
    std::vector<WorldGraphics> out;
    for (int w = 1; w <= 6; ++w) {
        WorldGraphics g;
        g.world = w;
        g.addr = rom.u16(fmt::kWorldGfxDir + 2 * (w - 1));
        g.data = bpe::decode(rom.bytes(), g.addr).data;
        g.palette_addr = rom.u16(fmt::kWorldPalettePtrs + 2 * (w & 7));
        g.palette = rom.get<fmt::WorldPaletteRecord>(g.palette_addr);
        out.push_back(std::move(g));
    }
    return out;
}

std::vector<SpriteAnim> sprite_anims(const Rom& rom) {
    std::vector<std::uint16_t> offs;
    for (int i = 0; i < fmt::kSpriteAnims; ++i) offs.push_back(rom.u16(fmt::kSpriteTable + 2 * i));
    std::set<std::uint16_t> starts(offs.begin(), offs.end());
    starts.insert(fmt::kSpriteRegionEnd);
    std::map<std::uint16_t, int> first;
    std::vector<SpriteAnim> out;
    for (int i = 0; i < fmt::kSpriteAnims; ++i) {
        SpriteAnim a;
        a.index = i;
        a.offset = offs[i];
        a.frames = (*starts.upper_bound(offs[i]) - offs[i]) / fmt::kSpriteFrameBytes;
        if (auto it = first.find(offs[i]); it != first.end()) a.shared_with = it->second;
        else first[offs[i]] = i;
        out.push_back(a);
    }
    return out;
}

std::vector<AnimSet> anim_sets(const Rom& rom) {
    std::vector<AnimSet> out;
    for (int i = 0; i < 2; ++i)
        out.push_back({"hud_icons", std::nullopt, i == 1, 0x70000u + rom.u16(fmt::kAnimIconTable + 2 * i), fmt::kAnimIconTile});
    std::set<std::pair<int, int>> seen;
    for (int k = 0; k < 7; ++k) {
        const auto e = rom.get<fmt::AnimEnemyEntry>(fmt::kAnimEnemyTable + 6 * k);
        if (!seen.insert({e.key.get(), e.horizontal.get()}).second) continue;
        char name[16];
        std::snprintf(name, sizeof name, "object_%02X", e.key.get());
        out.push_back({name, int(e.key.get()), false, 0x70000u + e.horizontal.get(), fmt::kAnimEnemyTile});
        out.push_back({name, int(e.key.get()), true, 0x70000u + e.vertical.get(), fmt::kAnimEnemyTile});
    }
    return out;
}

TitleScript title_script(const Rom& rom) {
    TitleScript ts;
    std::uint32_t a = fmt::kTitleScriptRecords;
    while (!(rom.u16(a) == 0xFFFF && rom.u16(a + 2) == 0xFFFF)) {
        ts.records.push_back(rom.get<fmt::TitleScriptRecord>(a));
        a += sizeof(fmt::TitleScriptRecord);
        if (ts.records.size() > 1000) throw FormatError("title script does not end");
    }
    ts.end = a + 4;
    return ts;
}

SpriteLayouts sprite_layouts(const Rom& rom) {
    SpriteLayouts sl;
    for (int i = 0; i < fmt::kSpriteLayoutCount; ++i) sl.pointers.push_back(rom.u16(fmt::kSpriteLayouts + 2 * i));
    std::set<std::uint16_t> starts(sl.pointers.begin(), sl.pointers.end());
    starts.insert(fmt::kSpriteLayoutEnd);
    for (auto p : std::set<std::uint16_t>(sl.pointers.begin(), sl.pointers.end())) {
        SpriteLayout r;
        r.addr = 0x90000u + p;
        r.size = *starts.upper_bound(p) - p;
        r.head = rom.get<fmt::SpriteLayoutHead>(r.addr);
        if (r.size > 4) r.map_position = rom.u16(r.addr + 4);
        sl.records.push_back(r);
    }
    return sl;
}

std::vector<UiBlock> ui_blocks(const Rom& rom) {
    constexpr std::uint32_t B = 0x30000;
    std::set<std::uint16_t> starts;
    for (auto& t : fmt::kUiTables)
        for (int i = 0; i < t.pointers; ++i) {
            const auto w = rom.u16(B + t.offset + 2 * i);
            if (w >= fmt::kUiStart && w < fmt::kUiEnd) starts.insert(w);
        }
    starts.insert(fmt::kUiDirectAttr);
    std::set<std::uint16_t> bounds(starts);
    for (auto& t : fmt::kUiTables) bounds.insert(t.offset);
    for (auto& p : fmt::kUiPlain) bounds.insert(p.offset);
    bounds.insert({fmt::kUiMapStart, fmt::kUiMapEnd, fmt::kUiEnd});
    std::vector<UiBlock> out;
    for (auto& p : fmt::kUiPlain) out.push_back({B + p.offset, p.tiles, false});
    for (auto o : starts) {
        const int gap = *bounds.upper_bound(o) - o;
        if (gap % 17 == 0) out.push_back({B + o, gap / 17, true});
        else if (gap % 16 == 0) out.push_back({B + o, gap / 16, false});
        else throw FormatError("UI block of irregular size");
    }
    std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.addr < b.addr; });
    return out;
}

}  // namespace mmr
