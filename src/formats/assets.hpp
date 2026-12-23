// Remaining asset tables: world graphics, animation tables, player sprites,
// title/ending script, menu layouts, bank 3 UI.  docs/file_formats.md §3, §8.
#pragma once

#include "common.hpp"

namespace mmr::fmt {

// ---- world graphics (bank 0) [code 4000:1D1C] ------------------------------
constexpr std::uint32_t kWorldGfxDir = 0x00000;       // 6 words: BPE stream offsets in bank 0
constexpr std::uint32_t kWorldPalettePtrs = 0x05A48;  // word per (world & 7): palette record in bank 0
constexpr std::uint16_t kWorldGfxTile = 0x1C;         // unpacked to RAM 0x21C0
constexpr std::uint32_t kWorldGfxSize = 0x17E8;       // 382 tiles + 8 bytes [data 6/6]

/// World palette record: +0 word 0x7777 not sent to a port; +2..+0xB -> ports 0x22-0x2B.
struct WorldPaletteRecord {
    le16 unused;                 // [code: not output]
    std::uint8_t ports[10];
};
static_assert(sizeof(WorldPaletteRecord) == 12);

// ---- animated tiles (bank 7) [code 4000:6274, 62E1] ------------------------
constexpr std::uint32_t kAnimIconTable = 0x4626F;     // 2 words: horizontal / vertical set offset in seg 7
constexpr std::uint32_t kAnimEnemyTable = 0x462B1;    // 7 x AnimEnemyEntry; the 7th is the default
constexpr std::uint16_t kAnimIconTile = 0x1B3;        // HUD/item icons, frame = (t >> 4) & 7
constexpr std::uint16_t kAnimEnemyTile = 0x1C3;       // held enemy, frame = (t >> 3) & 7
constexpr int kAnimFrames = 8;
constexpr int kAnimFrameBytes = 0x100;

struct AnimEnemyEntry {
    le16 key;          // original type of the caught enemy (RAM 0x3DE)
    le16 horizontal;   // offset in segment 0x7000
    le16 vertical;
};
static_assert(sizeof(AnimEnemyEntry) == 6);

// ---- player sprites [code 4000:5DA6] ---------------------------------------
constexpr int kSpriteAnims = 64;                      // 0-31 horizontal, 32-63 vertical
constexpr std::uint16_t kSpriteRegionEnd = 0xC240;    // story scripts follow in bank 2
constexpr int kSpriteFrameBytes = 0x100;              // 16 tiles, drawn 4x4 from tile 0x1F0

// ---- title / ending script (bank 3) [code 4000:C009] -----------------------
constexpr std::uint32_t kTitleScriptRecords = 0x300DC;  // TitleScriptRecord[] until FFFF FFFF
constexpr std::uint32_t kTitleChannelPalette = 0x30000; // 8 words
constexpr std::uint32_t kTitleChannelPort = 0x30010;    // 8 words
constexpr std::uint32_t kTitleKindTileBase = 0x30020;   // 6 words
constexpr std::uint32_t kTitleChannelSlot = 0x3002C;    // 8 words
constexpr std::uint32_t kTitleKindDraw = 0x3003C;       // 80 words, bank-4 offsets

// ---- menu sprite layouts (bank 9) [code 4000:F56A, EE9B] -------------------
constexpr std::uint32_t kSpritePalettes = 0x9FA30;      // 32 bytes -> ports 0x30-0x3F
constexpr std::uint32_t kSpriteLayouts = 0x9FA50;       // 25 near pointers
constexpr int kSpriteLayoutCount = 25;
constexpr std::uint16_t kSpriteLayoutEnd = 0xFAF2;

// ---- bank 3 UI blocks [code 4000:6244 copies] ------------------------------
// Two block layouts: plain (N tiles of 16 bytes) and attributed (N tiles, then
// N attribute bytes = high byte of the map word).  Offsets in segment 0x3000.
constexpr std::uint16_t kUiStart = 0x7B69, kUiEnd = 0xD07A;
struct UiPlainBlock { std::uint16_t offset; std::uint16_t tiles; };
constexpr UiPlainBlock kUiPlain[] = {{0x7B69, 22}, {0x7CC9, 60}, {0x8089, 9}, {0x8119, 9}};
struct UiTable { std::uint16_t offset; std::uint16_t pointers; std::uint16_t extra_words; };
constexpr UiTable kUiTables[] = {
    {0x81A9, 18, 0},   // stage number glyphs '-', 1-6, E, X (+9 rotated, unread)  [code 2232]
    {0x884F, 20, 0},   // lost-life ones digits (+10 vertical)                      [code 1D8E]
    {0x8877, 20, 0},   // lost-life tens digits                                       [code 1D8E]
    {0x8D97, 8, 8},    // title screen parts / menu items (0 = none)                  [code 1541]
    {0x9737, 4, 2},    // game over menu                                               [code 26CF]
    {0x9D0C, 55, 0},   // ending pictures (24 tiles) and text strips (12 tiles)        [runtime]
};
constexpr std::uint16_t kUiDirectAttr = 0x8CCB;          // stage entry strip [code 2349]
constexpr std::uint16_t kUiMapStart = 0x9A2B, kUiMapEnd = 0x9D0C;  // tile-map words

}  // namespace mmr::fmt
