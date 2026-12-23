// Pseudo-random generator of 4000:2BA3 (state word RAM 0x1394).
//
// The routine is a chain of ROR/ROL/RCL instructions; emulating it
// instruction by instruction for all 32,767 states gives exactly
//     next = (x >> 1) ^ (x & 1 ? 0x4080 : 0)          (15 bits)
// i.e. a maximal-length Galois LFSR (period 32,767).  State 1 seeds it with
// 0x01FF on entry (4000:2A68).  Its only caller is 4000:3F18, which draws
// random numbers below 0x400 to scatter 12 map words 0x11D3 over screen 2.
#pragma once

#include <cstdint>

namespace mmr {

struct Rng {
    std::uint16_t state = 0x01FF;
    std::uint16_t next() {
        state = std::uint16_t((state >> 1) ^ ((state & 1) ? 0x4080 : 0));
        return state;
    }
};

}  // namespace mmr
