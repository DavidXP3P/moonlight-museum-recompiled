// Kaze no Klonoa (WonderSwan): shared primitives for the on-disk format structures.
//
// Every structure in src/formats/ describes bytes exactly as they sit in the
// ROM image (or in SRAM).  The CPU is a NEC V30MZ (8086-compatible), so all
// multi-byte values are little endian; the one big-endian field in the whole
// ROM (the BPE packed-block length) uses `be16`.
//
// The structures are made only of byte arrays, so they have alignment 1 and
// no padding on any compiler; `static_assert(sizeof...)` in each header pins
// the documented size.  Use `view<T>(bytes, offset)` from
// src/runtime/rom.hpp to read them with bounds checking; never cast a raw
// pointer into a larger struct without that check.
//
// Evidence tags used in the comments:
//   [code]     read from the bank-4 disassembly (address given)
//   [runtime]  observed in Mesen 2.1.1 (script in re/emu/, log in re/output/)
//   [data]     follows from consistency checks over all instances in the ROM
//   [doc]      public WonderSwan hardware documentation
//   [spec]     SPECULATION: plausible but not proven; treat as an open question
#pragma once

#include <cstddef>
#include <cstdint>

namespace mmr::fmt {

/// Little-endian 16-bit value stored as two bytes (alignment 1).
struct le16 {
    std::uint8_t b[2];
    constexpr std::uint16_t get() const { return std::uint16_t(b[0] | (b[1] << 8)); }
    constexpr operator std::uint16_t() const { return get(); }
};
static_assert(sizeof(le16) == 2 && alignof(le16) == 1);

/// Big-endian 16-bit value (used only for the BPE packed-block length).
struct be16 {
    std::uint8_t b[2];
    constexpr std::uint16_t get() const { return std::uint16_t((b[0] << 8) | b[1]); }
    constexpr operator std::uint16_t() const { return get(); }
};
static_assert(sizeof(be16) == 2 && alignof(be16) == 1);

/// Far pointer as the game stores it: segment word first, then offset word.
/// [code] e.g. 4000:4335 loads stage records with LES/LDS from such pairs.
struct FarPtr {
    le16 segment;
    le16 offset;
    /// Linear (file) address under the default bank mapping:
    /// segment 0x4000-0xF000 shows bank 4-F unchanged, so SEG:OFF = SEG*16+OFF.
    constexpr std::uint32_t linear() const {
        return ((std::uint32_t(segment.get()) << 4) + offset.get()) & 0xFFFFF;
    }
    constexpr bool empty() const { return segment.get() == 0xFFFF && offset.get() == 0xFFFF; }
};
static_assert(sizeof(FarPtr) == 4);

/// Linear address of SEG:OFF in the default mapping.
constexpr std::uint32_t lin(std::uint16_t seg, std::uint16_t off) {
    return ((std::uint32_t(seg) << 4) + off) & 0xFFFFF;
}

constexpr std::size_t kBankSize = 0x10000;
constexpr std::size_t kRomSize = 0x100000;  // 16 banks; footer byte +A = 0x03 (8 Mbit)

}  // namespace mmr::fmt
