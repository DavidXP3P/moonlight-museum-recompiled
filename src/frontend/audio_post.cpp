#include "audio_post.hpp"

#include <algorithm>
#include <cmath>

namespace mmr {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kQ = 0.7071;
}  // namespace

double AudioPost::Biquad::run(double x, int ch) {
    const double y = b0 * x + z1[ch];
    z1[ch] = b1 * x - a1 * y + z2[ch];
    z2[ch] = b2 * x - a2 * y;
    return y;
}

void AudioPost::design(int sample_rate, AudioFilter filter) {
    rate_ = sample_rate;
    filter_ = filter;
    auto make = [&](double hz, bool high) {
        Biquad q;
        const double w = 2 * kPi * hz / sample_rate, c = std::cos(w), a = std::sin(w) / (2 * kQ);
        const double a0 = 1 + a;
        q.b0 = (high ? (1 + c) / 2 : (1 - c) / 2) / a0;
        q.b1 = (high ? -(1 + c) : 1 - c) / a0;
        q.b2 = q.b0;
        q.a1 = -2 * c / a0;
        q.a2 = (1 - a) / a0;
        return q;
    };
    use_high_ = filter == AudioFilter::Speaker;
    use_low_ = filter != AudioFilter::Headphones;
    if (use_high_) high_ = make(350, true);
    if (use_low_) low_ = make(filter == AudioFilter::Speaker ? 4500 : 9000, false);
}

void AudioPost::process(std::vector<std::int16_t>& pcm, int sample_rate, const Settings& s) {
    if (sample_rate != rate_ || s.audio_filter != filter_) design(sample_rate, s.audio_filter);
    const bool mono = !s.stereo || s.audio_filter == AudioFilter::Speaker;
    const double gain = s.mute ? 0.0 : s.volume / 100.0;
    if (!mono && !use_high_ && !use_low_ && gain == 1.0) return;
    for (std::size_t i = 0; i + 1 < pcm.size(); i += 2) {
        double l = pcm[i], r = pcm[i + 1];
        if (mono) l = r = (l + r) / 2;
        if (use_high_) { l = high_.run(l, 0); r = high_.run(r, 1); }
        if (use_low_) { l = low_.run(l, 0); r = low_.run(r, 1); }
        pcm[i] = std::int16_t(std::clamp(l * gain, -32767.0, 32767.0));
        pcm[i + 1] = std::int16_t(std::clamp(r * gain, -32767.0, 32767.0));
    }
}

}  // namespace mmr
