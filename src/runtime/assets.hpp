// Loaders for the remaining graphics assets and tables (formats in
// src/formats/assets.hpp and graphics.hpp).
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "../formats/assets.hpp"
#include "../formats/graphics.hpp"
#include "rom.hpp"

namespace mmr {

struct StoryPanelData {
    int index = 0;                 // stream index 0-26 (script argument n shows index n-1)
    std::uint32_t addr = 0;
    Bytes data;                    // 0xEAC bytes, layout fmt::StoryPanel
    fmt::StoryPanel view() const { return mmr::view<fmt::StoryPanel>(data, 0); }
};
std::vector<StoryPanelData> story_panels(const Rom& rom);

struct RawScreen {
    int index = 0;                 // 1-based: ID 0x7100 + index
    std::uint32_t addr = 0;
    fmt::RawScreenHeader header{};
    Bytes tiles, metatiles, screens;
    fmt::PaletteBlock palette{};
    std::size_t size() const { return 8 + tiles.size() + metatiles.size() + screens.size() + 16; }
};
std::vector<RawScreen> raw_screens(const Rom& rom);

struct WorldGraphics {
    int world = 0;
    std::uint32_t addr = 0;
    Bytes data;                    // 0x17E8 bytes from tile 0x1C; tiles 0-359 = 20x18 picture
    std::uint32_t palette_addr = 0;
    fmt::WorldPaletteRecord palette{};
};
std::vector<WorldGraphics> world_graphics(const Rom& rom);

struct SpriteAnim {
    int index = 0;
    std::uint16_t offset = 0;      // in bank 2
    int frames = 0;                // from the gap to the next distinct start
    std::optional<int> shared_with;
    std::uint32_t addr() const { return 0x20000u + offset; }
};
std::vector<SpriteAnim> sprite_anims(const Rom& rom);

struct AnimSet {
    std::string name;              // "hud_icons" or "object_XX"
    std::optional<int> key;        // enemy type for held-enemy sets
    bool vertical = false;
    std::uint32_t addr = 0;        // 8 frames x 256 bytes
    std::uint16_t dest_tile = 0;
};
std::vector<AnimSet> anim_sets(const Rom& rom);

struct TitleScript {
    std::vector<fmt::TitleScriptRecord> records;
    std::uint32_t end = 0;         // address after the FFFF FFFF terminator
};
TitleScript title_script(const Rom& rom);

struct SpriteLayout {
    std::uint32_t addr = 0;
    std::uint32_t size = 0;        // 4, or 6 with the map position word
    fmt::SpriteLayoutHead head{};
    std::optional<std::uint16_t> map_position;   // records 0-5 (4000:EE9B): low Y, high X
};
struct SpriteLayouts {
    std::vector<std::uint16_t> pointers;          // 25, in table order
    std::vector<SpriteLayout> records;            // distinct records by address
};
SpriteLayouts sprite_layouts(const Rom& rom);

struct UiBlock {
    std::uint32_t addr = 0;
    int tiles = 0;
    bool attributed = false;       // tiles followed by one attribute byte each
    std::size_t size() const { return std::size_t(tiles) * (attributed ? 17 : 16); }
};
/// The 109 UI blocks of bank 3, in address order.
std::vector<UiBlock> ui_blocks(const Rom& rom);

}  // namespace mmr
