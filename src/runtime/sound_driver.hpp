// Sound driver (bank 4, DD40-E7DD), ported instruction by instruction.
//
// The driver state is kept as a byte image of the RAM it uses in the console
// (0x100-0x2BF): four sequence slots of 0x58 bytes, the global block at 0x260
// and the wave RAM at 0x280.  Slot fields are per hardware channel: the code
// addresses them as [bx + field] with bx advancing one byte per channel.
// emu/check_sound_regs.lua records the registers the original writes;
// tests/cpp/test_runtime.cpp replays them against this class.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "../formats/audio.hpp"
#include "rom.hpp"

namespace mmr {

/// Sound registers after a driver tick, plus the PCM sample request.
struct SoundRegs {
    std::array<std::uint16_t, 4> pitch{};   // ports 0x80-0x87
    std::array<std::uint8_t, 4> volume{};   // ports 0x88-0x8B: left << 4 | right
    std::uint8_t noise = 0;                 // port 0x8E (bit 3 = LFSR reset strobe)
    std::uint32_t noise_serial = 0;         // changes on every write of port 0x8E
    std::uint8_t control = 0;               // port 0x90
    std::uint8_t voice_volume = 0;          // port 0x94
    std::array<std::uint8_t, 64> wave{};    // RAM 0x280 (port 0x8F = 0x0A)
    std::uint32_t pcm_start = 0, pcm_end = 0;   // linear ROM range of the last sample request
    std::uint32_t pcm_serial = 0;           // changes when a sample is (re)started
    bool pcm_playing = false;
    std::array<std::uint32_t, 4> note_serial{};   // changes when a channel starts a note (not hardware)
};

/// Per-channel summary of SoundRegs.
struct ChannelOutput {
    std::uint16_t pitch = 0;
    std::uint8_t volume_left = 0, volume_right = 0;
    bool active = false;
    bool noise = false;
    bool pcm = false;
};

class SoundDriver {
public:
    explicit SoundDriver(const Rom& rom);

    /// 4000:DD97.  True if the priority check passed.
    bool play(int id);
    /// Free one sequence slot (the E040 path of the original).
    void stop(int slot);
    /// 4000:DE51.
    void stop_all();
    /// 4000:DE8D, once per VBlank.
    void tick();
    /// The HBlank sample player reached the end address (E79A).
    void pcm_finished();

    const SoundRegs& regs() const { return regs_; }
    std::array<ChannelOutput, 4> output() const;

    struct SlotView {
        std::uint16_t stream;
        std::uint8_t channels, priority;
        bool active() const { return priority != 0xFF; }
    };
    SlotView slot(int i) const;
    /// The slot that plays hardware channel `ch` (0-3), or -1: slots claim channels in order
    /// (channel_tick's mask), so the first active slot using it wins.  Music plays in slot 3.
    int channel_slot(int ch) const;

    std::uint8_t master_attenuation() const { return ram_[kGlobal + 0x16 - kBase]; }
    void set_master_attenuation(std::uint8_t v) { ram_[kGlobal + 0x16 - kBase] = v; }
    int sound_count() const { return sound_count_; }
    const std::vector<std::uint16_t>& note_pitches() const { return note_pitches_; }
    const std::vector<std::uint8_t>& volume_curve() const { return volume_curve_; }

private:
    static constexpr unsigned kBase = 0x100, kGlobal = 0x260, kWave = 0x280;

    std::uint8_t& b(unsigned a) { return ram_[a - kBase]; }
    std::uint16_t w(unsigned a) const { return std::uint16_t(ram_[a - kBase] | ram_[a - kBase + 1] << 8); }
    void setw(unsigned a, unsigned v) { ram_[a - kBase] = std::uint8_t(v); ram_[a - kBase + 1] = std::uint8_t(v >> 8); }
    std::uint8_t d8(unsigned off) const { return rom_.u8(fmt::kAudioBank + (off & 0xFFFF)); }
    std::uint16_t d16(unsigned off) const { return std::uint16_t(d8(off) | d8(off + 1) << 8); }

    void stop_pcm();                        // DE37
    bool run_commands(unsigned slot);       // DF47; false if the stream ended
    void note_on(unsigned ch_addr);
    void channel_tick(unsigned slot);       // E2CF
    std::uint8_t tone(unsigned bx, std::uint16_t& pitch);          // E49A
    std::uint8_t envelope(unsigned bx);     // E540
    std::uint8_t release(unsigned bx);      // E576
    std::uint8_t mix(unsigned bx, std::uint8_t level);             // E5EE
    void pitch_envelope(unsigned bx, std::uint16_t& pitch, bool noise);

    const Rom& rom_;
    std::array<std::uint8_t, 0x2C0 - 0x100> ram_{};
    SoundRegs regs_;
    int sound_count_ = 0;
    std::vector<std::uint16_t> note_pitches_;
    std::vector<std::uint8_t> volume_curve_;
    std::uint16_t wave_tbl_ = 0, sample_tbl_ = 0, vol_tbl_ = 0, pitch_tbl_ = 0;
};

}  // namespace mmr
