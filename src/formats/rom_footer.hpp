// Cartridge footer: the last 16 bytes of the image (file offset 0xFFFF0).
//
// A WonderSwan ROM has no leading header (file(1) reports "data"); the CPU
// starts at FFFF:0000, which is the footer.  See docs/file_formats.md §1 and
// the generated hexdump in §10.
#pragma once

#include "common.hpp"

namespace mmr::fmt {

struct RomFooter {
    std::uint8_t jmp_opcode;      // +0  0xEA = JMP FAR [data: objdump decodes "ljmp $0x4000,$0x1d9"]
    le16 reset_offset;            // +1  0x01D9
    le16 reset_segment;           // +3  0x4000 -> bank 4 holds the program code
    std::uint8_t maintenance;     // +5  0x00 [doc]
    std::uint8_t publisher_id;    // +6  0x01 = Bandai [doc]
    std::uint8_t color;           // +7  0 = mono WonderSwan [doc]; consistent with mono palettes [code 4000:013C]
    std::uint8_t game_id;         // +8  0x08 [doc]
    std::uint8_t version;         // +9  0 [doc]
    std::uint8_t rom_size;        // +A  0x03 = 8 Mbit; matches the 1,048,576-byte file [data]
    std::uint8_t save_type;       // +B  0x01 = SRAM 64 Kbit; the game uses SRAM segment 0x1000 [code 4000:F2BE]
    std::uint8_t flags;           // +C  bit0 vertical default, bit2 bus width [doc]
    std::uint8_t rtc;             // +D  0 = none [doc]
    le16 checksum;                // +E  16-bit sum of all bytes except these two [data: matches 0x78CD]
};
static_assert(sizeof(RomFooter) == 16);

constexpr std::uint32_t kFooterOffset = 0xFFFF0;
constexpr std::uint8_t kFarJmpOpcode = 0xEA;

}  // namespace mmr::fmt
