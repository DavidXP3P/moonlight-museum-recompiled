// Sound after the console's mix: mono or stereo, an output filter and the master volume.
//
//   Headphones       as the console's headphone jack: stereo, no extra shaping
//   Console speaker  the built-in speaker: mono, little bass, softer highs
//   Soft             stereo with the highest highs rounded off
#pragma once

#include <cstdint>
#include <vector>

#include "settings.hpp"

namespace mmr {

class AudioPost {
public:
    void process(std::vector<std::int16_t>& pcm, int sample_rate, const Settings& s);

private:
    // Second-order sections (RBJ cookbook), one state per channel.
    struct Biquad {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        double z1[2] = {0, 0}, z2[2] = {0, 0};
        double run(double x, int ch);
    };
    void design(int sample_rate, AudioFilter filter);

    int rate_ = 0;
    AudioFilter filter_ = AudioFilter::Headphones;
    Biquad high_, low_;
    bool use_high_ = false, use_low_ = false;
};

}  // namespace mmr
