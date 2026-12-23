// Sound driver data (bank 5) and note table (bank 4).  docs/file_formats.md §6.
#pragma once

#include "common.hpp"

namespace mmr::fmt {

constexpr std::uint32_t kAudioBank = 0x50000;
constexpr std::uint32_t kNoteTable = 0x4E7EE;  // 90 pitch words [code 4000:E49A]
constexpr int kNoteCount = 90;
constexpr std::uint32_t kCpuClock = 3'072'000;
constexpr int kSampleRate = 11'716;            // measured: 155.24 samples/frame x 75.472 Hz [runtime]
constexpr int kSampleRateNominal = 12'000;     // one byte per HBlank line (256 cycles) [code 4000:01A1]

/// 5000:0000.  [code: the driver init reads these four words]
struct AudioBankHeader {
    le16 wave_table;        // 0x00C9: 20 wave shapes of 16 bytes; the driver loads the first 4
    le16 sample_table;      // 0x0209: SampleEntry[10]
    le16 volume_envelopes;  // 0x0227: 56 word pointers, data bytes >= 0xFB are control codes
    le16 pitch_envelopes;   // 0x03DD: 20 word pointers, signed steps, 0x80 ends
};
static_assert(sizeof(AudioBankHeader) == 8);

/// 64 entries at 5000:0008; count = (wave_table - 8) / 3 [data].
struct SoundEntry {
    std::uint8_t priority_channel;  // low nibble = sequence slot 0-3 (0x58-byte blocks at RAM 0x100);
                                    // the whole byte is the priority: 4000:DD97 starts the sound only
                                    // if it is <= the byte stored for the running sound ([slot+0x0C]),
                                    // so a lower high nibble wins and equal values restart [code]
    le16 stream;                    // command stream offset in bank 5
};
static_assert(sizeof(SoundEntry) == 3);

/// Sample table entry: linear = 0x50000 + (seg_add << 12) + offset.
/// Entry 0 unused, 1-8 samples, 9 end marker [data: consecutive, ends at 0xF6CD].
struct SampleEntry {
    le16 offset;
    std::uint8_t seg_add;
};
static_assert(sizeof(SampleEntry) == 3);

/// 32 x 4-bit samples, low nibble first [doc: WonderSwan wave RAM format].
struct WaveShape {
    std::uint8_t packed[16];
    constexpr unsigned sample(int i) const { return (packed[i >> 1] >> ((i & 1) * 4)) & 0xF; }
};
static_assert(sizeof(WaveShape) == 16);

/// Channel frequency for a pitch register value [doc].
constexpr double note_frequency(unsigned pitch) {
    return double(kCpuClock) / (32.0 * (2048 - (pitch & 0x7FF)));
}

/// Sequence slots of the driver: priority byte 0xFF = free.  Set to 0xFF at init (DE7C),
/// on stop (DDDD) and when a stream ends with command 0x70 and no pending call (E040) [code].
constexpr std::uint16_t kSoundSlotRam = 0x0100;
constexpr std::uint16_t kSoundSlotSize = 0x58;
constexpr int kSoundSlots = 4;

// Command stream byte c: dispatch on the low nibble, or the high nibble when
// the low nibble is 0 [code 4000:DE8D].  0x20 jump(u16), 0x30 call(u16),
// 0x40/50/A0/B0 loop(count u8, target u16), 0x70 return/stop, x1 channel mask,
// xE notes (one byte per channel bit in the high nibble), x2-xC one parameter.

}  // namespace mmr::fmt
