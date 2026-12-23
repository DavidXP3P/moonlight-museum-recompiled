// A small PNG reader for achievement badges: 8-bit grey, RGB, palette (1-8 bit) and alpha images
// without interlacing.  Pixels come out as RGBA bytes.
#pragma once

#include <cstdint>
#include <vector>

namespace mmr {

struct Image {
    int width = 0, height = 0;
    std::vector<std::uint8_t> rgba;      // width * height * 4
};

/// False (and an empty image) if `data` is no PNG this reads, or is damaged.
bool read_png(const std::vector<std::uint8_t>& data, Image& out);

}  // namespace mmr
