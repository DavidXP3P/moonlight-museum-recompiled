#include "png.hpp"

#include <zlib.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace mmr {

bool read_png(const std::vector<std::uint8_t>& d, Image& out) {
    out = {};
    static constexpr std::uint8_t kMagic[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    constexpr std::uint32_t kMaxSide = 1024;
    if (d.size() < 33 || std::memcmp(d.data(), kMagic, 8) != 0) return false;
    auto be32 = [&](std::size_t a) {
        return std::uint32_t(d[a]) << 24 | std::uint32_t(d[a + 1]) << 16 | std::uint32_t(d[a + 2]) << 8 | d[a + 3];
    };
    std::uint32_t w = 0, h = 0;
    int depth = 0, type = -1;
    std::vector<std::uint8_t> packed, palette, alpha;
    for (std::size_t at = 8; at + 12 <= d.size();) {
        const std::size_t size = be32(at);
        if (size > d.size() - at - 12) return false;
        const char* name = reinterpret_cast<const char*>(&d[at + 4]);
        const auto body = d.begin() + std::ptrdiff_t(at + 8), end = body + std::ptrdiff_t(size);
        if (!std::memcmp(name, "IHDR", 4)) {
            if (size < 13) return false;
            w = be32(at + 8);
            h = be32(at + 12);
            depth = d[at + 16];
            type = d[at + 17];
            if (d[at + 20] != 0) return false;                  // interlaced
        } else if (!std::memcmp(name, "PLTE", 4)) {
            palette.assign(body, end);
        } else if (!std::memcmp(name, "tRNS", 4)) {
            alpha.assign(body, end);
        } else if (!std::memcmp(name, "IDAT", 4)) {
            packed.insert(packed.end(), body, end);
        } else if (!std::memcmp(name, "IEND", 4)) {
            break;
        }
        at += size + 12;
    }
    const int channels = type == 0 || type == 3 ? 1 : type == 2 ? 3 : type == 4 ? 2 : type == 6 ? 4 : 0;
    if (!channels || !w || !h || w > kMaxSide || h > kMaxSide) return false;
    if (type == 3 ? depth != 1 && depth != 2 && depth != 4 && depth != 8 : depth != 8) return false;

    const std::size_t stride = (std::size_t(w) * std::size_t(channels * depth) + 7) / 8, bpp = std::size_t(channels);
    std::vector<std::uint8_t> raw((stride + 1) * h);
    uLongf got = uLongf(raw.size());
    if (uncompress(raw.data(), &got, packed.data(), uLong(packed.size())) != Z_OK || got != raw.size()) return false;

    Image image{int(w), int(h), std::vector<std::uint8_t>(std::size_t(w) * h * 4)};
    std::vector<std::uint8_t> above(stride, 0);
    for (std::uint32_t y = 0; y < h; ++y) {
        const std::uint8_t filter = raw[y * (stride + 1)];
        std::uint8_t* line = &raw[y * (stride + 1) + 1];
        if (filter > 4) return false;
        for (std::size_t i = 0; i < stride; ++i) {
            const int a = i >= bpp ? line[i - bpp] : 0, b = above[i], c = i >= bpp ? above[i - bpp] : 0;
            int add = 0;
            if (filter == 1) add = a;
            else if (filter == 2) add = b;
            else if (filter == 3) add = (a + b) / 2;
            else if (filter == 4) {
                const int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
                add = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
            }
            line[i] = std::uint8_t(line[i] + add);
        }
        std::copy_n(line, stride, above.begin());
        for (std::uint32_t x = 0; x < w; ++x) {
            std::uint8_t* px = &image.rgba[(std::size_t(y) * w + x) * 4];
            const std::uint8_t* s = line + std::size_t(x) * bpp;
            px[3] = 255;
            if (type == 3) {
                const unsigned bit = x * unsigned(depth);
                const unsigned i = unsigned(line[bit / 8] >> (8 - depth - int(bit % 8))) & ((1u << depth) - 1);
                if (i * 3 + 2 >= palette.size()) return false;
                std::copy_n(&palette[i * 3], 3, px);
                if (i < alpha.size()) px[3] = alpha[i];
            } else if (type == 0 || type == 4) {
                px[0] = px[1] = px[2] = s[0];
                if (type == 4) px[3] = s[1];
            } else {
                std::copy_n(s, channels, px);
            }
        }
    }
    out = std::move(image);
    return true;
}

}  // namespace mmr
