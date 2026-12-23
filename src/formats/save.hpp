// SRAM layout (8 KB, segment 0x1000).  Code 4000:F2BE-F40F; docs/file_formats.md §7a.
#pragma once

#include "common.hpp"

namespace mmr::fmt {

constexpr std::size_t kSramSize = 0x2000;          // footer +B = 0x01 (SRAM 64 Kbit)
constexpr char kSramMagic[9] = "KLONOA  ";          // [code 4000:F2FA; ROM 0x4F2FA]
constexpr std::size_t kSlotBase = 0x40;
constexpr std::size_t kSlotSize = 64;
constexpr std::uint16_t kSlotMarker = 0xFEFE;
constexpr int kSaveSlotCount = 5;  // 0 checkpoint, 1-3 files, 4 working copy [code+runtime]
constexpr std::uint32_t kTimeStart = 270'000;      // 60 min at 75 Hz [code 4000:AD39]

/// Per-world 8 bytes of the progress block.
struct WorldProgress {
    std::uint8_t best[6];   // best collectible count per stage [code 4000:ADC0]
    std::uint8_t total;     // world total
    std::uint8_t global;    // spare byte reused for a global field (see ProgressBlock)
};
static_assert(sizeof(WorldProgress) == 8);

/// RAM 0x1480-0x14BB, copied 1:1 to slots 1-4 [code F332 save, F302 load].
struct ProgressBlock {
    WorldProgress world[6];   // +0x00..0x2F; world[w].global holds:
                              //   w0 +07 file number 0-2        (0x1487)
                              //   w1 +0F furthest stage, 0xFF = cleared (0x148F)
                              //   w2 +17 world-total-180 bits   (0x1497)
                              //   w3 +1F lives on loading, 3 new (0x149F)
                              //   w4 +27 post-game stage bits   (0x14A7)
                              //   w5 +2F last cleared stage     (0x14AF) [code AED9]
    le16 best_61_hi, best_61_lo;  // +0x30 time 6-1, frames, HIGH word first [code AD5F]
    le16 best_62_hi, best_62_lo;  // +0x34 time 6-2
    std::uint8_t mode_bits;       // +0x38 bits 0-2 of 0x1398 at stage clear [code AEC8, AFF7]
    std::uint8_t unused[3];       // +0x39 no code touches them except block copies [code]
};
static_assert(sizeof(ProgressBlock) == 60);

/// One SRAM slot.
struct SaveSlot {
    le16 marker;              // 0xFEFE when used
    std::uint8_t data[62];    // slot 0: 32 bytes of RAM 0x13E0-0x13FF; slots 1-4: ProgressBlock
};
static_assert(sizeof(SaveSlot) == kSlotSize);

struct SramImage {
    char magic[8];
    std::uint8_t cleared[0x38];   // 0x08-0x3F, cleared with 0x008-0x1FF on first boot
    SaveSlot slot[kSaveSlotCount];    // 0x40
    // 0x180-0x1FFF: not addressed by the save routines F2BE-F40F [code]; 0x180-0x1FF
    // is still cleared on first boot.  [spec] unused by the rest of the game too.
};
static_assert(sizeof(SramImage) == 0x180);

}  // namespace mmr::fmt
