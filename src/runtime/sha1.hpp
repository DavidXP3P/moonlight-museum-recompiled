// Minimal SHA-1 (FIPS 180-4) used only to compare data with recorded hashes.
#pragma once

#include <cstdint>
#include <span>
#include <string>

namespace mmr {

std::string sha1_hex(std::span<const std::uint8_t> data);

}  // namespace mmr
