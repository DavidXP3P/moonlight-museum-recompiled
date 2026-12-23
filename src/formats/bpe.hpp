// Byte Pair Encoding stream (decompressor at 4000:C760).
//
// The only compression in the ROM.  No magic number: a stream is recognised
// by both reserved words being zero, its blocks ending exactly at `total`
// and the output length equalling `unpacked_size` [data: 129 streams pass].
// The encoder that made them is Philip Gage's 1994 BPE with THRESHOLD = 5
// [data: scripts reproduce all 129 streams byte for byte, see bpe.encode_exact].
#pragma once

#include "common.hpp"

namespace mmr::fmt {

struct BpeHeader {
    le16 total;          // +0  stream length including this header [code C760 uses it as the end]
    le16 reserved0;      // +2  always 0 [data: 129/129]
    le16 unpacked_size;  // +4  output length [data: equals decoded length for 129/129]
    le16 reserved1;      // +6  always 0 [data]
};
static_assert(sizeof(BpeHeader) == 8);

// After the header, blocks follow until `total` bytes are consumed:
//   pair table   run-length coded over codes 0..255:
//                  count c; if c > 0x7F: skip (c - 0x7F) literal codes, c = 0
//                  then c+1 entries: left[b], and right[b] only if left[b] != b
//   be16         packed length n                [code: C760 reads it as XCHG AH,AL]
//   n bytes      packed data; code x with left[x]==x is literal, else expands
//                left[x] then right[x] recursively (explicit stack in C760)
constexpr std::uint8_t kBpeSkipBase = 0x7F;

// Gage's compressor parameters as observed in the data.
constexpr int kGageMaxChars = 200;   // every non-final block has exactly 200 distinct bytes [data]
constexpr int kGageThreshold = 5;    // kept pairs occur >= 5 times, first dropped 3-4 [data]

}  // namespace mmr::fmt
