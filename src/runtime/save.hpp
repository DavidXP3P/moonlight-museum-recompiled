// SRAM model (layout in src/formats/save.hpp), mirroring 4000:F2BE-F40F.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "../formats/save.hpp"

namespace mmr {

struct Progress {
    std::array<std::array<std::uint8_t, 6>, 6> best{};
    std::array<std::uint8_t, 6> totals{};
    std::uint8_t file_number = 0, furthest = 0x11, total180_bits = 0, lives = 3, postgame_bits = 0, last_cleared = 0;
    std::uint32_t best_time_61 = fmt::kTimeStart, best_time_62 = fmt::kTimeStart;
    std::uint8_t mode_bits = 0;
    std::array<std::uint8_t, 3> unused{};

    static Progress unpack(const std::uint8_t* b);   // 60 bytes
    std::array<std::uint8_t, 60> pack() const;
    bool game_cleared() const { return furthest == 0xFF; }
};

class Sram {
public:
    Sram() : data_(fmt::kSramSize, 0) {}
    explicit Sram(std::vector<std::uint8_t> d);
    /// State after the first-boot initialisation (magic written, rest zero).
    static Sram blank();

    bool valid() const;
    bool used(int slot) const;
    Progress load(int slot) const;
    void save(int slot, const Progress& p);
    void clear(int slot);
    const std::vector<std::uint8_t>& data() const { return data_; }

private:
    std::size_t slot_offset(int n) const { return fmt::kSlotBase + fmt::kSlotSize * std::size_t(n); }
    std::vector<std::uint8_t> data_;
};

}  // namespace mmr
