// Read-only ROM image with bounds-checked typed access.
#pragma once

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include "../formats/common.hpp"
#include "../formats/rom_footer.hpp"

namespace mmr {

/// Thrown for any structural problem: out-of-range reads, bad headers, broken references.
struct FormatError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

using Bytes = std::vector<std::uint8_t>;
using ByteView = std::span<const std::uint8_t>;

/// Copy a format struct out of `data` at `offset`, checking the bounds.
template <class T>
T view(ByteView data, std::size_t offset) {
    static_assert(alignof(T) == 1 || std::is_trivially_copyable_v<T>);
    if (offset > data.size() || data.size() - offset < sizeof(T))
        throw FormatError("read of " + std::to_string(sizeof(T)) + " bytes at " +
                          std::to_string(offset) + " is out of range");
    T out;
    std::memcpy(&out, data.data() + offset, sizeof(T));
    return out;
}

struct FooterInfo {
    fmt::RomFooter raw;
    std::uint16_t checksum_computed;
    bool checksum_ok() const { return raw.checksum.get() == checksum_computed; }
    std::uint32_t reset_linear() const { return fmt::lin(raw.reset_segment, raw.reset_offset); }
};

class Rom {
public:
    explicit Rom(Bytes data);
    static Rom load(const std::filesystem::path& path);

    std::size_t size() const { return data_.size(); }
    ByteView bytes() const { return data_; }
    ByteView slice(std::uint32_t addr, std::size_t n) const;

    std::uint8_t u8(std::uint32_t a) const;
    std::uint16_t u16(std::uint32_t a) const;
    std::int16_t s16(std::uint32_t a) const { return std::int16_t(u16(a)); }
    /// Far pointer (segment word, offset word) at `a` -> linear address.
    std::uint32_t far(std::uint32_t a) const { return fmt::lin(u16(a), u16(a + 2)); }

    template <class T>
    T get(std::uint32_t a) const { return view<T>(data_, a); }

    /// Header detection: a WonderSwan image has no leading magic; it is
    /// recognised by its size (multiple of 64 KB), the far JMP at the
    /// footer and a matching footer checksum.
    FooterInfo footer() const;
    std::string sha1() const;

private:
    Bytes data_;
};

}  // namespace mmr
