// The player's own files: the ROM and an optional translation patch, raw or zipped.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace mmr {

// Paths as UTF-8 text (settings, command line, dropped files) and back.  On Windows a plain
// std::string path would be read in the ANSI code page instead.
inline std::filesystem::path utf8_path(const std::string& s) {
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}
inline std::string utf8_string(const std::filesystem::path& p) {
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

// The cartridge this port is made for: Kaze no Klonoa (Japan), 1 MB.
inline constexpr std::uint32_t kRomCrc32 = 0x80C6EF12;
inline constexpr std::size_t kRomSize = 0x100000;

// Reads a file whole.  A .zip gives its first entry whose extension is in `wanted` (lower case,
// with the dot); macOS resource forks (__MACOSX/, ._name) are skipped.  Throws with a short
// reason when the file can't be read or the zip holds nothing wanted.
std::vector<std::uint8_t> read_game_file(const std::filesystem::path& path, const std::vector<std::string>& wanted);

inline const std::vector<std::string> kRomExtensions = {".ws", ".wsc"};
inline const std::vector<std::string> kPatchExtensions = {".bps", ".ips", ".ups"};

// A translation patch beside the ROM, in this order: the ROM's name with a patch extension
// (Kaze no Klonoa.ips), the ROM's full name plus one (Kaze no Klonoa.ws.ips), then the only
// patch file in the folder, raw or zipped (Moonlight Museum 1.1.ips.zip).  Extensions match in
// any case.  Empty when there is none, or several and none named after the ROM.
std::filesystem::path find_patch_beside(const std::filesystem::path& rom);

// Why `rom` is not the cartridge this port runs, or empty when it is.  A wrong size can't run at
// all; another checksum may be a ROM someone patched already, which runs at the player's risk.
std::string check_rom(const std::vector<std::uint8_t>& rom);
inline bool rom_size_ok(const std::vector<std::uint8_t>& rom) { return rom.size() == kRomSize; }

}  // namespace mmr
