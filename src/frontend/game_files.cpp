#include "frontend/game_files.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <stdexcept>

#include <zlib.h>

#include "runtime/rom_patch.hpp"

namespace mmr {
namespace {

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool has_extension(const std::filesystem::path& p, const std::vector<std::string>& exts) {
    const std::string e = lower(utf8_string(p.extension()));
    return std::find(exts.begin(), exts.end(), e) != exts.end();
}

std::vector<std::uint8_t> read_all(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("cannot open " + utf8_string(path));
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(f), {});
}

std::uint32_t le(const std::vector<std::uint8_t>& d, std::size_t at, int bytes) {
    if (at + std::size_t(bytes) > d.size()) throw std::runtime_error("damaged zip file");
    std::uint32_t v = 0;
    for (int i = bytes - 1; i >= 0; --i) v = (v << 8) | d[at + std::size_t(i)];
    return v;
}

// The first wanted entry of a zip archive, through its central directory.
std::vector<std::uint8_t> unzip(const std::vector<std::uint8_t>& zip, const std::vector<std::string>& wanted) {
    // End of central directory: the last "PK\5\6" within the final 64 KB + 22 bytes.
    if (zip.size() < 22) throw std::runtime_error("not a zip file");
    std::size_t eocd = std::string::npos;
    const std::size_t lowest = zip.size() > 0x10000 + 22 ? zip.size() - 0x10000 - 22 : 0;
    for (std::size_t i = zip.size() - 22;; --i) {
        if (le(zip, i, 4) == 0x06054B50) { eocd = i; break; }
        if (i == lowest) break;
    }
    if (eocd == std::string::npos) throw std::runtime_error("not a zip file");
    const std::size_t count = le(zip, eocd + 10, 2);
    std::size_t at = le(zip, eocd + 16, 4);
    for (std::size_t n = 0; n < count; ++n) {
        if (le(zip, at, 4) != 0x02014B50) throw std::runtime_error("damaged zip file");
        const int method = int(le(zip, at + 10, 2));
        const std::uint32_t crc = le(zip, at + 16, 4);
        const std::size_t packed = le(zip, at + 20, 4), size = le(zip, at + 24, 4);
        const std::size_t name_len = le(zip, at + 28, 2), extra = le(zip, at + 30, 2), comment = le(zip, at + 32, 2);
        const std::size_t local = le(zip, at + 42, 4);
        if (at + 46 + name_len > zip.size()) throw std::runtime_error("damaged zip file");
        const std::string name(zip.begin() + std::ptrdiff_t(at + 46), zip.begin() + std::ptrdiff_t(at + 46 + name_len));
        at += 46 + name_len + extra + comment;

        const std::filesystem::path entry = utf8_path(name);
        const std::string base = utf8_string(entry.filename());
        if (name.rfind("__MACOSX/", 0) == 0 || base.rfind("._", 0) == 0 || base.empty()) continue;
        if (!has_extension(entry, wanted)) continue;
        if (size > 64u << 20) throw std::runtime_error(name + " is too big");

        if (le(zip, local, 4) != 0x04034B50) throw std::runtime_error("damaged zip file");
        const std::size_t data = local + 30 + le(zip, local + 26, 2) + le(zip, local + 28, 2);
        if (data + packed > zip.size()) throw std::runtime_error("damaged zip file");
        std::vector<std::uint8_t> out(size);
        if (method == 0) {
            if (packed != size) throw std::runtime_error("damaged zip file");
            std::copy_n(zip.begin() + std::ptrdiff_t(data), size, out.begin());
        } else if (method == 8) {
            z_stream z{};
            if (inflateInit2(&z, -MAX_WBITS) != Z_OK) throw std::runtime_error("cannot unpack the zip file");
            z.next_in = const_cast<Bytef*>(zip.data() + data);
            z.avail_in = uInt(packed);
            z.next_out = out.data();
            z.avail_out = uInt(out.size());
            const int r = inflate(&z, Z_FINISH);
            inflateEnd(&z);
            if (r != Z_STREAM_END || z.total_out != size) throw std::runtime_error("damaged zip file");
        } else {
            throw std::runtime_error(name + " uses a zip method this program can't unpack");
        }
        if (crc32(out.data(), out.size()) != crc) throw std::runtime_error("damaged zip file (checksum)");
        return out;
    }
    std::string list;
    for (const auto& e : wanted) list += (list.empty() ? "" : ", ") + e;
    throw std::runtime_error("the zip file holds no " + list + " file");
}

}  // namespace

std::vector<std::uint8_t> read_game_file(const std::filesystem::path& path, const std::vector<std::string>& wanted) {
    auto data = read_all(path);
    if (lower(utf8_string(path.extension())) == ".zip") return unzip(data, wanted);
    return data;
}

std::filesystem::path find_patch_beside(const std::filesystem::path& rom) {
    std::error_code ec;
    const auto dir = rom.has_parent_path() ? rom.parent_path() : std::filesystem::path(".");
    const std::string stem = lower(utf8_string(rom.stem())), name = lower(utf8_string(rom.filename()));
    std::filesystem::path by_stem, by_name, only;
    int patches = 0;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
        if (!e.is_regular_file(ec)) continue;
        const auto& p = e.path();
        const std::string file = lower(utf8_string(p.filename()));
        bool patch = has_extension(p, kPatchExtensions);
        if (!patch && lower(utf8_string(p.extension())) == ".zip")      // Moonlight Museum 1.1.ips.zip
            patch = has_extension(p.stem(), kPatchExtensions);
        if (!patch) continue;
        ++patches;
        only = p;
        const std::string inner = lower(utf8_string(p.extension())) == ".zip" ? lower(utf8_string(p.stem())) : file;
        const std::string inner_stem = lower(utf8_string(utf8_path(inner).stem()));
        if (inner_stem == stem && by_stem.empty()) by_stem = p;
        if (inner_stem == name && by_name.empty()) by_name = p;
    }
    if (!by_stem.empty()) return by_stem;
    if (!by_name.empty()) return by_name;
    return patches == 1 ? only : std::filesystem::path{};
}

std::string check_rom(const std::vector<std::uint8_t>& rom) {
    if (rom.size() != kRomSize)
        return "this file is " + (rom.size() >= 1024 ? std::to_string(rom.size() / 1024) + " KB" : std::to_string(rom.size()) + " bytes") +
               " - Kaze no Klonoa (Japan) is 1024 KB";
    if (crc32(rom.data(), rom.size()) != kRomCrc32)
        return "this is not Kaze no Klonoa (Japan) as dumped from the cartridge (CRC32 80C6EF12)";
    return {};
}

}  // namespace mmr
