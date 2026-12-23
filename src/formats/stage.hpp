// Stages, rooms, metatiles and camera layers (banks 9-E).  docs/file_formats.md §4.
//
// Stage ID word (RAM 0x12D8 / 0x13FE): nibbles world/stage/room, e.g. 0x1101.
// Table index = (world-1)*6 + (stage-1), 36 stages.
#pragma once

#include "common.hpp"
#include "graphics.hpp"

namespace mmr::fmt {

constexpr std::uint32_t kStageTable = 0x90000;       // 9000:0000, 36 FarPtr -> StageRecordHead
constexpr std::uint32_t kBackgroundTable = 0x90090;  // 9000:0090, FarPtr -> FarPtr -> RoomHeader (1x1)
constexpr std::uint32_t kRawScreenList = 0x901B4;    // 9000:01B4, 11 FarPtr -> RawScreenHeader
constexpr std::uint32_t kLayerTable = 0x901E0;       // 9000:01E0, 36 FarPtr -> FarPtr[room slot]
constexpr int kStageCount = 36;
constexpr int kMaxRoomSlots = 16;                    // room nibble of the stage ID
constexpr int kScreenCells = 64;                     // 8x8 metatiles of 32 px per 256x256 screen

/// First 8 bytes of a stage record; FarPtr room slots follow at +8.
/// [code 4000:4335 and the stage loader read +2/+4/+6]; [data] all 36 decode.
struct StageRecordHead {
    le16 unused;          // +0  0xFFFF in all 36 [data]; no reader found [code]
    le16 segment;         // +2  segment of the tile stream and header
    le16 tiles_offset;    // +4  BPE stream, unpacked to RAM 0x2000 (tile 0)
    le16 header_offset;   // +6  StageHeader
    // +8  FarPtr rooms[]: indexed by room nibble - 1.  FFFF:FFFF = empty slot
    //     (not end) [data: rooms 2505, 2605, 2607 follow empty slots and exits
    //     lead to them].  The list ends at the first entry that is neither a
    //     room pointer into banks 9-E nor an empty slot.
};
static_assert(sizeof(StageRecordHead) == 8);

/// Stage header, followed directly by the metatile array.
struct StageHeader {
    std::uint8_t tile_count;     // +0  = unpacked tile stream size / 16 [data 36/36]
    std::uint8_t metatile_count; // +1  number of metatiles in the array at +0x14 [data: equals the highest
                                 //     index used + 1 in 35/36 stages; 2-5 stores 167 = 156 used + 11 trailing
                                 //     unused].  The game never reads it: the loader 4000:4669/46AF takes +0 as
                                 //     a byte and +2 as a word [code]; runtime read probe: see verification.md
    std::uint8_t solid_first;    // +2  first solid tile number [code 4000:4335 compares tile >= +2]
    std::uint8_t solid_count;    // +3  number of solid tiles   [code: tile < +2 + +3 -> class 1]
    PaletteBlock palette;        // +4  ports 0x20-0x2F [code: REP OUTSW from +4]
    // +0x14 Metatile metatiles[metatile_count]
};
static_assert(sizeof(StageHeader) == 0x14);

/// 32x32-px metatile: 4x4 tile-map words, row-major.
struct Metatile {
    le16 cell[16];
    constexpr MapWord at(int x, int y) const { return MapWord{cell[y * 4 + x].get()}; }
};
static_assert(sizeof(Metatile) == 32);

/// Room header; width*height*64 metatile indices follow, screens row-major,
/// each screen 8x8 cells row-major.  [code 4000:4335 walks it in this order;
/// runtime: collision built from this layout matches Mesen for 216/216 rooms]
struct RoomHeader {
    std::uint8_t width_screens;
    std::uint8_t height_screens;
};
static_assert(sizeof(RoomHeader) == 2);

/// Camera bias layer: one byte per room cell (same shape as the room).
/// Low nibble * 0x80 is the target of RAM 0x13AE, high nibble * 0x80 of 0x13AC;
/// both approach their target by 4 per frame [code 4000:42A4, 4000:4C96].
/// 0x88 is neutral (0x400).  Rooms without a layer have offset 0xFFFF in the list.
constexpr std::uint8_t kCameraNeutralByte = 0x88;
constexpr int kCameraNeutral = 0x400;
constexpr int kCameraStep = 4;

/// Collision classes built into RAM 0xC80 by 4000:4335 (2 bits per 8x8 tile).
enum class TileClass : std::uint8_t {
    Passable = 0,   // tile < solid_first
    Solid = 1,      // solid_first <= tile < solid_first + solid_count
    Hurt = 2,       // above the solid range: -1 HP, 100 invulnerable frames [code 4000:4E60]
    Lethal = 3,     // above the solid range in stages 0x61xx / 0x64xx only: HP = 0
};

/// Collision map RAM layout [code 4000:4335; runtime dump identical for 216 rooms].
constexpr std::uint16_t kCollisionRam = 0x0C80;
constexpr std::uint16_t kCollisionRamLimit = 0x1280;  // 6 screens of 256 bytes
constexpr int kCollisionBytesPerScreen = 256;         // 32 rows x 8 bytes, 4 tiles per byte, LSB = left

}  // namespace mmr::fmt
