// Audio tables, story scripts, graphics helpers and image/audio writers.
#pragma once

#include <array>
#include <filesystem>
#include <string>
#include <vector>

#include "../formats/audio.hpp"
#include "../formats/graphics.hpp"
#include "../formats/story.hpp"
#include "rom.hpp"

namespace mmr {

// ---- audio -----------------------------------------------------------------
struct SoundEntry { int index; std::uint8_t priority_channel; std::uint16_t stream; };
struct Sample { int index; std::uint32_t addr; std::uint32_t size; };

std::vector<SoundEntry> sound_table(const Rom& rom);
std::vector<Sample> samples(const Rom& rom);
std::array<std::array<std::uint8_t, 32>, 4> wave_shapes(const Rom& rom);
std::vector<std::uint16_t> note_table(const Rom& rom);

/// Start rule of the sound driver (4000:DD97, E040, DDDD).
struct SoundSlots {
    std::array<std::uint8_t, fmt::kSoundSlots> priority{0xFF, 0xFF, 0xFF, 0xFF};
    /// True if the sound starts (and takes the slot); false if a running sound has priority.
    bool play(std::uint8_t priority_channel) {
        auto& cur = priority[priority_channel & 3];
        if (priority_channel > cur) return false;
        cur = priority_channel;
        return true;
    }
    void finish(int slot) { priority[slot & 3] = 0xFF; }
};
/// Write 8-bit unsigned mono PCM as a WAV file.
void write_wav(const std::filesystem::path& path, ByteView pcm, int rate = fmt::kSampleRate);

// ---- story -----------------------------------------------------------------
struct ScriptToken {
    int op = -1;                  // -1 for a text run
    std::vector<std::uint8_t> args;
    std::string name() const;
};
struct Script {
    int index = -1;
    std::uint32_t addr = 0;
    std::vector<ScriptToken> tokens;
    std::size_t size() const;
    Bytes assemble() const;
};
Script parse_script(const Rom& rom, std::uint32_t addr, int index = -1, std::size_t limit = 20000);
std::vector<Script> scripts(const Rom& rom);
std::vector<fmt::TriggerEntry> triggers(const Rom& rom);
/// Character codes -> UTF-8; codes outside the charset (and the blank 0xAF) become "<XX>".
std::string decode_text(const std::vector<std::uint8_t>& codes);

// ---- graphics --------------------------------------------------------------
/// Grey level (0 = black, 255 = white) for a shade index through the boot LUT.
constexpr std::uint8_t shade_to_gray(unsigned shade) { return std::uint8_t(255 - fmt::kShadeLut[shade & 7] * 17); }
/// Render `count` tiles as a sheet `columns` tiles wide, colour indices 0-3.
std::vector<std::uint8_t> tiles_to_indices(ByteView tiles, int columns, int& width, int& height);
/// Write an 8-bit greyscale PGM (portable, no library needed).
void write_pgm(const std::filesystem::path& path, const std::vector<std::uint8_t>& gray, int width, int height);

}  // namespace mmr
