#include "save.hpp"

#include <cstring>
#include <stdexcept>

namespace mmr {

Progress Progress::unpack(const std::uint8_t* b) {
    Progress p;
    for (int w = 0; w < 6; ++w) {
        for (int s = 0; s < 6; ++s) p.best[w][s] = b[8 * w + s];
        p.totals[w] = b[8 * w + 6];
    }
    p.file_number = b[7]; p.furthest = b[15]; p.total180_bits = b[23];
    p.lives = b[31]; p.postgame_bits = b[39]; p.last_cleared = b[47];
    auto w16 = [&](int o) { return std::uint32_t(b[o] | (b[o + 1] << 8)); };
    p.best_time_61 = w16(0x30) << 16 | w16(0x32);   // high word first
    p.best_time_62 = w16(0x34) << 16 | w16(0x36);
    p.mode_bits = b[0x38];
    for (int i = 0; i < 3; ++i) p.unused[i] = b[0x39 + i];
    return p;
}

std::array<std::uint8_t, 60> Progress::pack() const {
    std::array<std::uint8_t, 60> b{};
    for (int w = 0; w < 6; ++w) {
        for (int s = 0; s < 6; ++s) b[8 * w + s] = best[w][s];
        b[8 * w + 6] = totals[w];
    }
    b[7] = file_number; b[15] = furthest; b[23] = total180_bits;
    b[31] = lives; b[39] = postgame_bits; b[47] = last_cleared;
    auto put = [&](int o, std::uint16_t v) { b[o] = std::uint8_t(v); b[o + 1] = std::uint8_t(v >> 8); };
    put(0x30, std::uint16_t(best_time_61 >> 16)); put(0x32, std::uint16_t(best_time_61));
    put(0x34, std::uint16_t(best_time_62 >> 16)); put(0x36, std::uint16_t(best_time_62));
    b[0x38] = mode_bits;
    for (int i = 0; i < 3; ++i) b[0x39 + i] = unused[i];
    return b;
}

Sram::Sram(std::vector<std::uint8_t> d) : data_(std::move(d)) {
    if (data_.size() != fmt::kSramSize) throw std::invalid_argument("SRAM image must be 8 KB");
}

Sram Sram::blank() {
    Sram s;
    std::memcpy(s.data_.data(), fmt::kSramMagic, 8);
    return s;
}

bool Sram::valid() const { return std::memcmp(data_.data(), fmt::kSramMagic, 8) == 0; }

bool Sram::used(int n) const {
    const auto o = slot_offset(n);
    return (data_[o] | (data_[o + 1] << 8)) == fmt::kSlotMarker;
}

Progress Sram::load(int n) const { return Progress::unpack(data_.data() + slot_offset(n) + 2); }

void Sram::save(int n, const Progress& p) {
    const auto o = slot_offset(n);
    data_[o] = std::uint8_t(fmt::kSlotMarker);
    data_[o + 1] = std::uint8_t(fmt::kSlotMarker >> 8);
    const auto b = p.pack();
    std::memcpy(data_.data() + o + 2, b.data(), b.size());
}

void Sram::clear(int n) {
    const auto o = slot_offset(n);
    data_[o] = data_[o + 1] = 0;
}

}  // namespace mmr
