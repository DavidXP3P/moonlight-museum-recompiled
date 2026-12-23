// Mono WonderSwan graphics: 2bpp planar tiles, tile-map words, palettes,
// story panels, uncompressed screens, sprite layouts.
#pragma once

#include "common.hpp"

namespace mmr::fmt {

/// 8x8 tile, 2 bits per pixel, planar per row.
/// Row y = bytes 2y (plane 0) and 2y+1 (plane 1); bit 7 is the leftmost pixel.
/// [doc] hardware format; [data] stage tile streams unpack to exactly
/// tile_count * 16 bytes and render coherent pictures.
struct Tile2bpp {
    std::uint8_t rows[8][2];
    constexpr int pixel(int x, int y) const {
        return ((rows[y][0] >> (7 - x)) & 1) | (((rows[y][1] >> (7 - x)) & 1) << 1);
    }
};
static_assert(sizeof(Tile2bpp) == 16);

/// Tile-map word [doc]: bits 0-8 tile, 9-12 palette, 13 bank (Color only),
/// 14 hflip, 15 vflip.  [data] no stage metatile sets bit 13.
struct MapWord {
    std::uint16_t raw;
    constexpr unsigned tile() const { return raw & 0x1FF; }
    constexpr unsigned palette() const { return (raw >> 9) & 0xF; }
    constexpr bool bank() const { return raw & 0x2000; }
    constexpr bool hflip() const { return raw & 0x4000; }
    constexpr bool vflip() const { return raw & 0x8000; }
};

/// One mono palette (ports 0x20+2p): four 3-bit shade indices.
/// byte 0: colour 0 low nibble, colour 1 high nibble; byte 1: colours 2, 3 [doc].
struct MonoPalette {
    std::uint8_t b[2];
    constexpr unsigned shade(int colour) const {
        return (b[colour >> 1] >> ((colour & 1) * 4)) & 7;
    }
};
static_assert(sizeof(MonoPalette) == 2);

/// 16-byte palette block written to ports 0x20-0x2F (palettes 0-7).
struct PaletteBlock {
    MonoPalette pal[8];
};
static_assert(sizeof(PaletteBlock) == 16);

/// LCD shade LUT written once at boot [code 4000:013C: out 0x1C,0x6420; out 0x1E,0xFCA8]
/// [runtime: Mesen ppu.bwShades0-7 identical in states 19, 2, 3].  0 = lightest.
constexpr std::uint8_t kShadeLut[8] = {0x0, 0x2, 0x4, 0x6, 0x8, 0xA, 0xC, 0xF};

/// Story panel (bank F), the unpacked layout of each of the 27 streams.
/// [code] the panel loader copies 0xDC0 bytes to tile memory and builds a
/// 20x11 map from the attribute bytes; [data] all 27 unpack to 0xEAC bytes.
struct StoryPanel {
    Tile2bpp tiles[220];          // 0x000  20 x 11 tiles, row-major
    std::uint8_t attr[220];       // 0xDC0  high byte of each map word (palette, flips)
    PaletteBlock palette;         // 0xE9C
};
static_assert(sizeof(StoryPanel) == 0xEAC);
constexpr int kPanelTilesW = 20, kPanelTilesH = 11, kPanelCount = 27;

/// Uncompressed screen (ID 0x71RR) header, at 9000:01B4[RR-1] (far pointers).
/// [code] loader under the 0x71xx branch of the screen routine; [data] all 11 parse
/// with every tile/metatile reference in range.
struct RawScreenHeader {
    le16 tile_count;             // +0
    le16 metatile_count_flag;    // +2  bits 0-14 count; bit 15 is 0 in all 11 [data]
    le16 screen_count_flag;      // +4  bits 0-14 count (1 in all 11); bit 15 set in all 11 [data].
                                 //     The loader 4000:4793 masks both words with 0x7FFF, so bit 15
                                 //     has no effect in the game [code]; a tool-side marker [spec]
    le16 constant_0101;          // +6  always 0x0101; skipped by the loader (DX = BX + 8) [data, code].
                                 //     Reads like the 1x1 width/height of a room header [spec]
    // followed by: tiles (16 B each), metatiles (32 B each), screens (64 B each), PaletteBlock
};
static_assert(sizeof(RawScreenHeader) == 8);

/// Menu sprite layout (9000:FA50 -> 25 near pointers) drawn by 4000:F56A (and records 0-5 by EE9B).
struct SpriteLayoutHead {
    std::uint8_t width_px;       // +0 [code F56A divides by 8 for the column count]
    std::uint8_t height_px;      // +1
    le16 tile_base;              // +2 added to BP, tiles laid out row by row [code F532]
    // +4 u16 only in records 0-5: sprite position for the museum picture of the stage-select
    //       screen (state 11), low byte Y, high byte X.  Read by 4000:EE9B, which draws records
    //       0-5 as one sprite group per world [code]; runtime (emu/check_map_layout.lua): the
    //       first sprite of worlds 1-5 lands exactly at +4 [runtime].  F56A ignores +4.
};
static_assert(sizeof(SpriteLayoutHead) == 4);

/// Title / ending figure record for object 0x38 (3000:00DC, 76 records, FFFF FFFF end).
/// [code 4000:C009 spawns when the spawner's +0x1C equals `time`; C062 sets up; C1D0 fades]
struct TitleScriptRecord {
    le16 time;      // +0  spawn frame
    le16 x;         // +2  px
    le16 y;         // +4  px
    le16 kind;      // +6  0-5 title figures; 6-60 ending entry (kind-6 -> table 3000:9D0C)
    le16 channel;   // +8  0-7: sprite palette, palette port, tile slot
    le16 duration;  // +A  frames before fade-out
    le16 unused_c;  // +C  not read by C009 [code]
    le16 unused_e;  // +E  not read by C009 [code]; 2 or 7 in some records [data]
};
static_assert(sizeof(TitleScriptRecord) == 16);

}  // namespace mmr::fmt
