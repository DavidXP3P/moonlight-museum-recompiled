// Byte Pair Encoding decoder (format in src/formats/bpe.hpp) and stream scanner.
#pragma once

#include <vector>

#include "rom.hpp"

namespace mmr::bpe {

struct Stream {
    std::uint32_t offset = 0;     // offset of the header in the source buffer
    std::uint16_t total = 0;
    std::uint16_t unpacked_size = 0;
    int blocks = 0;
    /// CPU cycles the original's decoder (4000:C760) spends on this stream, interrupts not counted.
    /// Linear in what the stream holds; the costs per path come from Mesen's cycle counts over the
    /// 64 sign pictures of the original and a translation (within 15 cycles of each):
    ///   per block 2079 (the 256-entry table reset), per pair-table run 20, per table entry 19
    ///   (literal) or 21 (pair), per output byte 50, per packed byte -21 (fewer pairs to expand).
    std::uint32_t cycles = 0;
    Bytes data;
    std::uint32_t end() const { return offset + total; }
};

/// Decode the stream at `offset`.  With `strict` the checks of the whole-ROM
/// scan apply: zero reserved words, blocks ending exactly at `total`, output
/// length equal to the header's unpacked size.  Throws FormatError otherwise.
Stream decode(ByteView src, std::uint32_t offset, bool strict = true);

/// Every strictly valid, non-overlapping stream in [start, stop).
std::vector<Stream> scan(ByteView src, std::uint32_t start, std::uint32_t stop);

}  // namespace mmr::bpe
