#include "apu.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace mmr {

namespace {
// Noise tap bit per port 0x8E mode [doc: WonderSwan noise LFSR].
constexpr int kNoiseTap[8] = {14, 10, 13, 4, 8, 6, 9, 11};
constexpr double kGain = 50.0;
constexpr double kDcPole = 0.9975;
// A channel stepping faster than this many cycles per wave sample is far above hearing; it is
// output as its average level instead of one step per sample.
constexpr int kMinPeriod = 6;
constexpr double kPi = 3.14159265358979323846;
}  // namespace

Apu::Apu(const Rom& rom, int sample_rate) : rom_(rom), rate_(sample_rate), kernel_(kPhases + 1) {
    // Windowed-sinc impulses (Blackman window, cutoff at 0.45 of the sample rate), one per
    // sub-sample phase, each summing to 1 so a delta adds exactly its size.
    for (int p = 0; p <= kPhases; ++p) {
        const double frac = double(p) / kPhases;
        double sum = 0;
        for (int k = 0; k < kTaps; ++k) {
            const double x = k - (kTaps / 2 - 1) - frac;          // distance from the step's time
            const double fc = 0.9;                                // of Nyquist
            const double sinc = x == 0 ? fc : std::sin(kPi * fc * x) / (kPi * x);
            const double n = (k + 1 - frac) / kTaps;               // 0..1 across the window
            const double win = 0.42 - 0.5 * std::cos(2 * kPi * n) + 0.08 * std::cos(4 * kPi * n);
            kernel_[std::size_t(p)][std::size_t(k)] = float(sinc * std::max(win, 0.0));
            sum += kernel_[std::size_t(p)][std::size_t(k)];
        }
        for (auto& v : kernel_[std::size_t(p)]) v = float(v / sum);
    }
    const auto hdr = rom.get<fmt::AudioBankHeader>(fmt::kAudioBank);
    const unsigned e = hdr.sample_table.get() + 3u;             // sample 1
    wahoo_start_ = fmt::kAudioBank + (std::uint32_t(rom.u8(fmt::kAudioBank + e + 2)) << 12) +
                   rom.u16(fmt::kAudioBank + e);
    wahoo_end_ = fmt::kAudioBank + (std::uint32_t(rom.u8(fmt::kAudioBank + e + 5)) << 12) +
                 rom.u16(fmt::kAudioBank + e + 3);
}

void Apu::set_regs(const SoundRegs& r) {
    for (int c = 0; c < 4; ++c)
        if (r.note_serial[std::size_t(c)] != regs_.note_serial[std::size_t(c)])
            wahoo_voice_[std::size_t(c)].pos = 0;
    if (r.pcm_serial != regs_.pcm_serial && r.pcm_start < r.pcm_end) wahoo_voice_[4].pos = 0;
    if (r.noise_serial != regs_.noise_serial && (r.noise & 0x08)) lfsr_ = 0;
    if (r.pcm_serial != regs_.pcm_serial) {
        pcm_addr_ = r.pcm_start;
        pcm_phase_ = 0;
        pcm_on_ = r.pcm_start < r.pcm_end;
        pcm_finished_ = false;
        if (pcm_on_) pcm_value_ = rom_.u8(pcm_addr_);
    }
    if (!r.pcm_playing) pcm_on_ = false;
    regs_ = r;
}

bool Apu::take_pcm_finished() { return std::exchange(pcm_finished_, false); }

// --------------------------------------------------------- averaging mode --

void Apu::step(int cycles, double& left, double& right) {
    for (int c = 0; c < 4; ++c) {
        if (!((regs_.control >> c) & 1)) continue;
        const int vl = regs_.volume[c] >> 4, vr = regs_.volume[c] & 0xF;
        if (c == 1 && (regs_.control & 0x20)) continue;
        const bool noise = c == 3 && (regs_.control & 0x80);
        const int period = 2048 - (regs_.pitch[c] & 0x7FF);
        int remain = cycles, area = 0;
        while (remain > 0) {
            if (timer_[c] <= 0 || timer_[c] > period) timer_[c] = period;
            const int run = std::min(remain, timer_[c]);
            int s;
            if (noise) {
                s = (lfsr_ & 1) * 15;
            } else {
                const std::uint8_t byte = regs_.wave[c * 16 + (pos_[c] >> 1)];
                s = (pos_[c] & 1) ? byte >> 4 : byte & 0xF;
            }
            area += s * run;
            remain -= run;
            timer_[c] -= run;
            if (timer_[c] == 0) {
                pos_[c] = (pos_[c] + 1) & 31;
                if (noise && (regs_.noise & 0x10)) {
                    const int tap = kNoiseTap[regs_.noise & 7];
                    const unsigned bit = 1u ^ ((lfsr_ >> 7) & 1u) ^ ((lfsr_ >> tap) & 1u);
                    lfsr_ = std::uint16_t(((lfsr_ << 1) | bit) & 0x7FFF);
                }
            }
        }
        left += double(area) * vl / cycles * mix_.channel[std::size_t(c)];
        right += double(area) * vr / cycles * mix_.channel[std::size_t(c)];
    }
    if (pcm_on_) {
        pcm_phase_ += double(cycles) * fmt::kSampleRate / fmt::kCpuClock;
        while (pcm_on_ && pcm_phase_ >= 1.0) {
            pcm_phase_ -= 1.0;
            if (++pcm_addr_ >= regs_.pcm_end) { pcm_on_ = false; pcm_finished_ = true; }
            else pcm_value_ = rom_.u8(pcm_addr_);
        }
        if ((regs_.control & 0x22) == 0x22) {
            if (regs_.voice_volume & 0x0C) left += pcm_value_ * mix_.voice;
            if (regs_.voice_volume & 0x03) right += pcm_value_ * mix_.voice;
        }
    } else if ((regs_.control & 0x22) == 0x22) {
        left += 0x80 * mix_.voice;
        right += 0x80 * mix_.voice;
    }
}

void Apu::render(int frames, std::vector<std::int16_t>& out) {
    if (wahoo_) {
        render_wahoo(frames, out);
        return;
    }
    if (band_limited_) {
        render_band_limited(frames, out);
        return;
    }
    for (int i = 0; i < frames; ++i) {
        cycle_acc_ += double(fmt::kCpuClock) / rate_;
        const int cycles = int(cycle_acc_);
        cycle_acc_ -= cycles;
        double l = 0, r = 0;
        step(cycles, l, r);
        hp_left_ += (l - hp_left_) * (1 - kDcPole);
        hp_right_ += (r - hp_right_) * (1 - kDcPole);
        out.push_back(std::int16_t(std::clamp((l - hp_left_) * kGain, -32767.0, 32767.0)));
        out.push_back(std::int16_t(std::clamp((r - hp_right_) * kGain, -32767.0, 32767.0)));
    }
}

// ------------------------------------------------------------ wahoo mode --

void Apu::render_wahoo(int frames, std::vector<std::int16_t>& out) {
    // The real sound, unheard: the PCM end, the noise and the wave timers keep their pace.
    scratch_.clear();
    wahoo_ = false;
    render(frames, scratch_);
    wahoo_ = true;
    if (wahoo_end_ <= wahoo_start_) {
        out.insert(out.end(), scratch_.begin(), scratch_.end());
        return;
    }
    const double len = double(wahoo_end_ - wahoo_start_);
    const double step = double(fmt::kSampleRate) / rate_;     // sample 1 at its own speed
    // A note's pitch against a middle note (C5, 523 Hz): that note plays the sample as recorded.
    std::array<float, 5> gl{}, gr{};
    std::array<double, 5> speed{};
    for (int c = 0; c < 4; ++c) {
        const std::size_t ci = std::size_t(c);
        const bool on = ((regs_.control >> c) & 1) && !(c == 1 && (regs_.control & 0x20));
        gl[ci] = on ? float(regs_.volume[ci] >> 4) / 15.0f * mix_.channel[ci] : 0.0f;
        gr[ci] = on ? float(regs_.volume[ci] & 0xF) / 15.0f * mix_.channel[ci] : 0.0f;
        const int period = 2048 - (regs_.pitch[ci] & 0x7FF);
        const double hz = double(fmt::kCpuClock) / (double(std::max(period, 1)) * 32.0);
        speed[ci] = c == 3 && (regs_.control & 0x80) ? 1.0 : std::clamp(hz / 523.25, 0.25, 4.0);
    }
    const bool routed = (regs_.control & 0x22) == 0x22;
    gl[4] = routed && (regs_.voice_volume & 0x0C) ? mix_.voice : 0.0f;
    gr[4] = routed && (regs_.voice_volume & 0x03) ? mix_.voice : 0.0f;
    speed[4] = 1.0;
    auto at = [&](double p) {
        const unsigned i = unsigned(p);
        const double f = p - i;
        const double a = rom_.u8(wahoo_start_ + i) - 128.0;
        const double b = i + 1 < unsigned(len) ? rom_.u8(wahoo_start_ + i + 1) - 128.0 : 0.0;
        return a + (b - a) * f;
    };
    for (int n = 0; n < frames; ++n) {
        double l = 0, r = 0;
        for (std::size_t v = 0; v < 5; ++v) {
            auto& w = wahoo_voice_[v];
            if (w.pos < 0) continue;
            const double s = at(w.pos);
            l += s * gl[v];
            r += s * gr[v];
            w.pos += step * speed[v];
            if (w.pos >= len - 1) w.pos = -1;
        }
        wahoo_hp_left_ += (l - wahoo_hp_left_) * (1 - kDcPole);
        wahoo_hp_right_ += (r - wahoo_hp_right_) * (1 - kDcPole);
        out.push_back(std::int16_t(std::clamp((l - wahoo_hp_left_) * kGain, -32767.0, 32767.0)));
        out.push_back(std::int16_t(std::clamp((r - wahoo_hp_right_) * kGain, -32767.0, 32767.0)));
    }
}

// ------------------------------------------------------ band-limited mode --

int Apu::sample(int c) const {
    if (c == 3 && (regs_.control & 0x80)) return (lfsr_ & 1) * 15;
    const std::uint8_t byte = regs_.wave[std::size_t(c * 16) + (pos_[std::size_t(c)] >> 1)];
    return (pos_[std::size_t(c)] & 1) ? byte >> 4 : byte & 0xF;
}

void Apu::add_delta(double at, float dl, float dr) {
    if (dl == 0 && dr == 0) return;
    const int i = int(at);
    const int phase = std::clamp(int((at - i) * kPhases + 0.5), 0, kPhases);
    const auto& k = kernel_[std::size_t(phase)];
    float* l = &buf_l_[std::size_t(i)];
    float* r = &buf_r_[std::size_t(i)];
    for (int t = 0; t < kTaps; ++t) {
        l[t] += dl * k[std::size_t(t)];
        r[t] += dr * k[std::size_t(t)];
    }
}

void Apu::render_band_limited(int frames, std::vector<std::int16_t>& out) {
    if (frames <= 0) return;
    const double cps = double(fmt::kCpuClock) / rate_;        // cycles per output sample
    // The block covers whole cycles; its first cycle sits cycle_acc_ cycles before sample 0.
    const double start = -cycle_acc_;
    const double span = frames * cps + cycle_acc_;
    const int total = int(span);
    cycle_acc_ = span - total;

    // Keep the kernel tail of the last block; clear the rest.
    const std::size_t need = std::size_t(frames + kTaps);
    if (buf_l_.size() < need) {
        buf_l_.resize(need, 0.0f);
        buf_r_.resize(need, 0.0f);
    }
    auto at = [&](double cycle) { return std::clamp((start + cycle) / cps, 0.0, double(frames) - 1e-6); };

    for (int c = 0; c < 4; ++c) {
        const std::size_t ci = std::size_t(c);
        const bool on = ((regs_.control >> c) & 1) && !(c == 1 && (regs_.control & 0x20));
        const float vl = float(regs_.volume[ci] >> 4) * mix_.channel[ci];
        const float vr = float(regs_.volume[ci] & 0xF) * mix_.channel[ci];
        const bool noise = c == 3 && (regs_.control & 0x80);
        const int period = 2048 - (regs_.pitch[ci] & 0x7FF);
        auto level_to = [&](double cycle, float s) {
            const float nl = on ? s * vl : 0.0f, nr = on ? s * vr : 0.0f;
            add_delta(at(cycle), nl - level_l_[ci], nr - level_r_[ci]);
            level_l_[ci] = nl;
            level_r_[ci] = nr;
        };
        if (!on) {
            level_to(0, 0);
            continue;
        }
        if (period < kMinPeriod && !noise) {
            int sum = 0;
            for (int i = 0; i < 32; ++i) {
                const std::uint8_t byte = regs_.wave[ci * 16 + std::size_t(i >> 1)];
                sum += (i & 1) ? byte >> 4 : byte & 0xF;
            }
            level_to(0, float(sum) / 32);
            continue;
        }
        level_to(0, float(sample(c)));
        int cycle = 0;
        while (cycle < total) {
            if (timer_[ci] <= 0 || timer_[ci] > period) timer_[ci] = period;
            const int run = std::min(total - cycle, timer_[ci]);
            cycle += run;
            timer_[ci] -= run;
            if (timer_[ci] != 0) break;
            pos_[ci] = (pos_[ci] + 1) & 31;
            if (noise && (regs_.noise & 0x10)) {
                const int tap = kNoiseTap[regs_.noise & 7];
                const unsigned bit = 1u ^ ((lfsr_ >> 7) & 1u) ^ ((lfsr_ >> tap) & 1u);
                lfsr_ = std::uint16_t(((lfsr_ << 1) | bit) & 0x7FFF);
            }
            level_to(cycle, float(sample(c)));
        }
    }

    // The PCM voice changes at its own rate (and sits at 0x80 when nothing plays).
    {
        const bool routed = (regs_.control & 0x22) == 0x22;
        auto voice_to = [&](double cycle, float v) {
            const float nl = routed && (!pcm_on_ || (regs_.voice_volume & 0x0C)) ? v * mix_.voice : 0.0f;
            const float nr = routed && (!pcm_on_ || (regs_.voice_volume & 0x03)) ? v * mix_.voice : 0.0f;
            add_delta(at(cycle), nl - level_l_[4], nr - level_r_[4]);
            level_l_[4] = nl;
            level_r_[4] = nr;
        };
        if (!pcm_on_) {
            voice_to(0, 0x80);
        } else {
            voice_to(0, float(pcm_value_));
            const double per = double(fmt::kCpuClock) / fmt::kSampleRate;   // cycles per PCM sample
            double cycle = (1.0 - pcm_phase_) * per;
            while (pcm_on_ && cycle < total) {
                if (++pcm_addr_ >= regs_.pcm_end) {
                    pcm_on_ = false;
                    pcm_finished_ = true;
                    voice_to(cycle, 0x80);
                } else {
                    pcm_value_ = rom_.u8(pcm_addr_);
                    voice_to(cycle, float(pcm_value_));
                }
                cycle += per;
            }
            if (pcm_on_) pcm_phase_ = 1.0 - (cycle - total) / per;
        }
    }

    for (int i = 0; i < frames; ++i) {
        sum_l_ += buf_l_[std::size_t(i)];
        sum_r_ += buf_r_[std::size_t(i)];
        hp_left_ += (sum_l_ - hp_left_) * (1 - kDcPole);
        hp_right_ += (sum_r_ - hp_right_) * (1 - kDcPole);
        out.push_back(std::int16_t(std::clamp((sum_l_ - hp_left_) * kGain, -32767.0, 32767.0)));
        out.push_back(std::int16_t(std::clamp((sum_r_ - hp_right_) * kGain, -32767.0, 32767.0)));
    }
    // Carry the tail to the front for the next block.
    std::copy(buf_l_.begin() + frames, buf_l_.begin() + frames + kTaps, buf_l_.begin());
    std::copy(buf_r_.begin() + frames, buf_r_.begin() + frames + kTaps, buf_r_.begin());
    std::fill(buf_l_.begin() + kTaps, buf_l_.end(), 0.0f);
    std::fill(buf_r_.begin() + kTaps, buf_r_.end(), 0.0f);
}

}  // namespace mmr
