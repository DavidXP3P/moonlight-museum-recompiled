// ROM patches applied in memory (translations): IPS, BPS and UPS.  The ROM file on disk is never
// changed.  BPS and UPS carry CRC32s of the ROM they were made for, so a patch for another
// version of the game is refused rather than applied to the wrong data.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace mmr {

struct PatchResult {
    bool ok = false;
    std::string format;                  // "IPS", "BPS", "UPS", or what was recognised
    std::string error;                   // why it failed
    std::vector<std::uint8_t> data;      // the patched ROM
};

PatchResult apply_patch(const std::vector<std::uint8_t>& rom, const std::vector<std::uint8_t>& patch);

std::uint32_t crc32(const std::uint8_t* data, std::size_t size);

}  // namespace mmr
