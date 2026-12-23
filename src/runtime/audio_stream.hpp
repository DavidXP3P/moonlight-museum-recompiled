// Sound command streams of bank 5 (driver 4000:DE8D), envelopes and wave shapes.
//
// Command byte c: dispatch on the low nibble, or on the high nibble when the
// low nibble is 0.  High-nibble commands: 0x20 jump u16, 0x30 call u16,
// 0x40/0x50/0xA0/0xB0 loop (count u8, target u16), 0x70 return/stop, others
// one byte.  Low-nibble commands: x1 channel mask (one byte), xE notes and
// x2-xC per-channel parameters (one byte per channel bit set in the high
// nibble); xD and xF are undefined.  Note bytes: 0 = key-off (bit 7 of the
// note, release phase E576); otherwise note + transpose indexes the pitch table,
// or, depending on set_flags, is a noise pitch (ch. 4) or sample number (ch. 2).
#pragma once

#include <map>
#include <string>
#include <vector>

#include "../formats/audio.hpp"
#include "rom.hpp"

namespace mmr::audio {

constexpr std::uint16_t kStreamStart = 0x0630, kStreamEnd = 0x3770;

constexpr std::uint8_t kFlagNoise = 0x10;   // set_flags: channel 4 noise [code E0B3]
constexpr std::uint8_t kFlagPcm = 0x40;     // set_flags: channel 2 PCM
/// Channel-4 pitch register in noise mode (4000:E41A-E485) [code, runtime].
constexpr std::uint16_t noise_pitch(std::uint8_t note, std::uint16_t detune = 0) {
    return std::uint16_t(note * 8 + detune);
}

struct Command {
    std::uint16_t addr = 0;            // offset in bank 5
    std::uint8_t op = 0;
    std::string name;
    std::vector<std::uint8_t> args;
    bool has_target = false;
    std::uint16_t target = 0;
    std::size_t size() const;
};

/// Decode one command at bank-5 offset p (throws FormatError for xD/xF).
Command decode_command(const Rom& rom, std::uint16_t p);
/// Every command reachable from `start` (jumps followed, calls and loops queued).
std::map<std::uint16_t, Command> disassemble(const Rom& rom, std::uint16_t start);

struct Envelope {
    int id = 0;
    std::uint16_t offset = 0;
    std::vector<std::uint8_t> bytes;   // to the next envelope's start
};
/// 56 volume envelopes (bytes >= 0xFB are control codes, 4000:E64D).
std::vector<Envelope> volume_envelopes(const Rom& rom);
/// 20 pitch envelopes (signed steps, 0x80 ends, 4000:E432).
std::vector<Envelope> pitch_envelopes(const Rom& rom);
/// All 20 wave shapes as 32 samples of 4 bits (the driver loads the first 4).
std::vector<std::vector<std::uint8_t>> all_wave_shapes(const Rom& rom);

}  // namespace mmr::audio
