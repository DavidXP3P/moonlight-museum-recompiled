#include "rom.hpp"

#include <fstream>
#include <iterator>

#include "sha1.hpp"

namespace mmr {

Rom::Rom(Bytes data) : data_(std::move(data)) {
    if (data_.empty() || data_.size() % fmt::kBankSize)
        throw FormatError("ROM size is not a nonzero multiple of 64 KB");
}

Rom Rom::load(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw FormatError("cannot open " + path.string());
    Bytes d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return Rom(std::move(d));
}

ByteView Rom::slice(std::uint32_t addr, std::size_t n) const {
    if (addr > data_.size() || data_.size() - addr < n)
        throw FormatError("slice out of range");
    return ByteView(data_).subspan(addr, n);
}

std::uint8_t Rom::u8(std::uint32_t a) const {
    if (a >= data_.size()) throw FormatError("u8 out of range");
    return data_[a];
}

std::uint16_t Rom::u16(std::uint32_t a) const {
    if (a + 1 >= data_.size()) throw FormatError("u16 out of range");
    return std::uint16_t(data_[a] | (data_[a + 1] << 8));
}

FooterInfo Rom::footer() const {
    FooterInfo fi{get<fmt::RomFooter>(std::uint32_t(data_.size() - 16)), 0};
    if (fi.raw.jmp_opcode != fmt::kFarJmpOpcode)
        throw FormatError("footer does not start with a far JMP (0xEA)");
    std::uint32_t sum = 0;
    for (std::size_t i = 0; i + 2 < data_.size(); ++i) sum += data_[i];
    fi.checksum_computed = std::uint16_t(sum);
    return fi;
}

std::string Rom::sha1() const { return sha1_hex(data_); }

}  // namespace mmr
