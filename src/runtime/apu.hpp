// WonderSwan sound hardware: four wave channels, channel 2 PCM voice, channel 4 noise.
// Turns SoundRegs snapshots into stereo PCM; no platform dependency.
//
// Band-limited synthesis (the default): every change of a channel's level is placed at its exact
// cycle through a windowed-sinc step, as blip_buf does, so high notes and noise do not alias.
// The older mode averages each channel over each output sample.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "rom.hpp"
#include "sound_driver.hpp"

namespace mmr {

/// Per-source gains, 0..1: the four channels and the PCM voice (music / effects volume, mutes).
struct ApuMix {
    std::array<float, 4> channel{1, 1, 1, 1};
    float voice = 1;
};

class Apu {
public:
    Apu(const Rom& rom, int sample_rate);

    void set_regs(const SoundRegs& r);
    void set_mix(const ApuMix& m) { mix_ = m; }
    void set_band_limited(bool on) { band_limited_ = on; }
    /// Wahoo mode: every note, noise hit and voice sample plays sample 1 instead (the notes at
    /// their pitch).  The real sound still runs underneath, unheard, so the game's timing holds.
    void set_wahoo(bool on) { wahoo_ = on; }
    int sample_rate() const { return rate_; }

    /// Append `frames` stereo samples (interleaved) to `out`.
    void render(int frames, std::vector<std::int16_t>& out);

    /// True once after the PCM voice reached its end address (4000:E79A).
    bool take_pcm_finished();

private:
    static constexpr int kTaps = 16, kPhases = 64;

    void step(int cycles, double& left, double& right);          // averaging mode
    void render_band_limited(int frames, std::vector<std::int16_t>& out);
    int sample(int c) const;                                      // channel c's current 4-bit level
    void add_delta(double at, float dl, float dr);                // at: output samples into the block
    void voice_advance(double cycles);
    void render_wahoo(int frames, std::vector<std::int16_t>& out);

    const Rom& rom_;
    int rate_;
    SoundRegs regs_;
    ApuMix mix_;
    bool band_limited_ = true;
    std::array<int, 4> timer_{};         // cycles until the next wave step
    std::array<unsigned, 4> pos_{};      // position in the 32-sample wave
    std::uint16_t lfsr_ = 0;
    std::uint32_t pcm_addr_ = 0;
    double pcm_phase_ = 0;
    std::uint8_t pcm_value_ = 0x80;
    bool pcm_on_ = false, pcm_finished_ = false;
    double cycle_acc_ = 0;
    double hp_left_ = 0, hp_right_ = 0;  // DC blocker state

    // Band-limited state: the level each source last output, the delta buffers (with the
    // kernel's tail carried into the next block) and the running sums.
    std::array<float, 5> level_l_{}, level_r_{};
    std::vector<float> buf_l_, buf_r_;
    float sum_l_ = 0, sum_r_ = 0;
    std::vector<std::array<float, kTaps>> kernel_;

    // Wahoo mode: sample 1's ROM range and one player per channel plus the voice.
    struct WahooVoice { double pos = -1; double rate = 1; };
    bool wahoo_ = false;
    std::uint32_t wahoo_start_ = 0, wahoo_end_ = 0;
    std::array<WahooVoice, 5> wahoo_voice_{};
    double wahoo_hp_left_ = 0, wahoo_hp_right_ = 0;
    std::vector<std::int16_t> scratch_;
};

}  // namespace mmr
