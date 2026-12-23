#include "sound_driver.hpp"

#include <algorithm>

namespace mmr {

namespace {
constexpr std::uint32_t kVolumeCurve = 0x4E8A4;
constexpr unsigned kSlotSize = fmt::kSoundSlotSize;
constexpr unsigned kSlotEnd = fmt::kSoundSlotRam + fmt::kSoundSlots * kSlotSize;   // 0x260
constexpr int kMaxCommandsPerTick = 4096;
}  // namespace

SoundDriver::SoundDriver(const Rom& rom) : rom_(rom) {
    const auto hdr = rom.get<fmt::AudioBankHeader>(fmt::kAudioBank);
    wave_tbl_ = hdr.wave_table.get();
    sample_tbl_ = hdr.sample_table.get();
    vol_tbl_ = hdr.volume_envelopes.get();
    pitch_tbl_ = hdr.pitch_envelopes.get();
    sound_count_ = (wave_tbl_ - 8) / 3;
    // The original indexes both tables without a range check, so keep the full index range readable.
    for (int i = 0; i < fmt::kNoteCount; ++i) note_pitches_.push_back(rom.u16(fmt::kNoteTable + 2 * i));
    for (int i = 0; i < 256; ++i) volume_curve_.push_back(rom.u8(kVolumeCurve + i));

    // DD40
    for (int s = 0; s < fmt::kSoundSlots; ++s) b(fmt::kSoundSlotRam + s * kSlotSize + 0x0C) = 0xFF;
    for (int i = 0; i < 64; ++i) b(kWave + i) = d8(wave_tbl_ + i);
    setw(kGlobal + 0x0C, 0x0100);
    setw(kGlobal + 0x0E, 0x0302);
    regs_.control = 0x2F;
    std::copy_n(&b(kWave), 64, regs_.wave.begin());
}

bool SoundDriver::play(int id) {
    if (id < 0 || id >= sound_count_) return false;
    const unsigned e = 8 + 3 * unsigned(id);
    const std::uint8_t prio = d8(e);
    const unsigned s = fmt::kSoundSlotRam + (prio & 0xF) * kSlotSize;
    if (prio > b(s + 0x0C)) return false;
    b(s + 0x0C) = prio;
    setw(s, d16(e + 1));
    setw(s + 6, 0);
    setw(s + 8, 0);
    setw(s + 0xA, 0);
    b(s + 2) = 0;
    return true;
}

void SoundDriver::stop_pcm() {
    regs_.voice_volume = 0;
    b(kGlobal + 4) = 0;
    regs_.control &= 0xDD;
    b(kGlobal + 0x11) &= regs_.control;
    regs_.pcm_playing = false;
}

void SoundDriver::pcm_finished() {
    b(kGlobal + 4) = 0;
    regs_.pcm_playing = false;
}

void SoundDriver::stop(int i) {
    if (i < 0 || i >= fmt::kSoundSlots) return;
    const unsigned s = fmt::kSoundSlotRam + i * kSlotSize;
    if (b(s + 2) & 0x20) stop_pcm();
    const std::uint8_t mask = b(s + 3);
    setw(s, 0);
    setw(s + 6, 0);
    b(s + 2) = 0;
    b(s + 3) = 0;
    b(s + 0x0C) = 0xFF;
    for (int ch = 0; ch < 4; ++ch)
        if (mask & (0x80 >> ch)) regs_.volume[ch] = 0;
}

void SoundDriver::stop_all() {
    regs_.volume = {};
    regs_.noise = 0;
    for (int i = 0; i < fmt::kSoundSlots; ++i) {
        const unsigned s = fmt::kSoundSlotRam + i * kSlotSize;
        setw(s, 0);
        b(s + 3) = 0;
        b(s + 0x0C) = 0xFF;
    }
    setw(kGlobal + 0x14, 0);
    b(kGlobal + 0x16) = 0;
    stop_pcm();
}

SoundDriver::SlotView SoundDriver::slot(int i) const {
    const unsigned s = fmt::kSoundSlotRam + i * kSlotSize - kBase;
    return {std::uint16_t(ram_[s] | ram_[s + 1] << 8), ram_[s + 3], ram_[s + 0x0C]};
}

int SoundDriver::channel_slot(int ch) const {
    for (int i = 0; i < fmt::kSoundSlots; ++i) {
        const SlotView v = slot(i);
        if (v.stream != 0 && v.active() && (v.channels & (0x80 >> ch))) return i;
    }
    return -1;
}

std::array<ChannelOutput, 4> SoundDriver::output() const {
    std::array<ChannelOutput, 4> out;
    for (int c = 0; c < 4; ++c) {
        out[c].pitch = regs_.pitch[c] & 0x7FF;
        out[c].volume_left = regs_.volume[c] >> 4;
        out[c].volume_right = regs_.volume[c] & 0xF;
        out[c].active = (regs_.control >> c) & 1;
        out[c].pcm = c == 1 && (regs_.control & 0x20);
        out[c].noise = c == 3 && (regs_.control & 0x80);
    }
    return out;
}

// DE8D.  Global fields: +03 channels claimed this tick, +11 port 0x90 value.
void SoundDriver::tick() {
    b(kGlobal + 3) = 0;
    b(kGlobal + 0x11) = 0;
    for (unsigned s = fmt::kSoundSlotRam; s != kSlotEnd; s += kSlotSize) {
        if (w(s) == 0) continue;
        setw(kGlobal, s);
        // DF28: wait until len_a * len_b ticks have passed (counter 0 = run commands).
        const unsigned len = unsigned(b(s + 4)) * b(s + 5);
        if (b(s + 6) != 0 && len != w(s + 6)) {
            channel_tick(s);
            setw(s + 6, w(s + 6) + 1);
        } else if (run_commands(s)) {
            channel_tick(s);
            setw(s + 6, w(s + 6) + 1);
        }
    }
    regs_.control = b(kGlobal + 0x11);
    std::copy_n(&b(kWave), 64, regs_.wave.begin());
}

void SoundDriver::note_on(unsigned bx) {
    if (b(bx + 0x34)) {
        --b(bx + 0x34);
        return;
    }
    b(bx + 0x44) = 0;
    b(bx + 0x48) = 0;
    b(bx + 0x30) = 0;
    b(bx + 0x4C) = 0;
    b(bx + 0x54) = 0xFF;
    b(bx + 0x18) = 0;
}

bool SoundDriver::run_commands(unsigned s) {
    unsigned di = w(s);
    for (int guard = 0; guard < kMaxCommandsPerTick; ++guard) {
        const std::uint8_t op = d8(di++);
        const unsigned lo = op & 0xF, hi = op >> 4;
        static constexpr std::uint8_t kField[16] = {0, 0, 0x10, 0x1C, 0x20, 0x24, 0x28, 0x14,
                                                    0x34, 0x2C, 0x40, 0x40, 0x40, 0, 0, 0};
        if (lo >= 2 && lo <= 0xC) {
            for (unsigned ch = 0; ch < 4; ++ch)
                if (op & (0x80 >> ch)) b(s + ch + kField[lo]) = d8(di++);
            continue;
        }
        if (lo == 1) {                                   // E09A: channel mask, clears +10..+3B
            b(s + 3) = d8(di++);
            for (unsigned i = 0; i < 0x2C; ++i) b(s + 0x10 + i) = 0;
            continue;
        }
        if (lo == 0xE) {                                 // E1F1: notes
            for (unsigned ch = 0; ch < 4; ++ch) {
                if (!(op & (0x80 >> ch))) continue;
                const unsigned bx = s + ch;
                const std::uint8_t n = d8(di++);
                const bool noise = ch == 3 && (b(s + 2) & 0x80);
                if (n == 0) {
                    if (noise) b(bx + 0x40) |= 0x80;
                    else if (ch == 3) b(bx + 0x38) = std::uint8_t((b(bx + 0x38) | 0x80) + b(bx + 0x1C));
                    else b(bx + 0x38) |= 0x80;
                    continue;
                }
                b(bx + 0x38) = std::uint8_t(n + b(bx + 0x1C));
                if (noise) b(bx + 0x40) &= 0x7F;
                note_on(bx);
            }
            setw(s + 6, 0);
            setw(s, di);
            return true;
        }
        if (lo != 0) continue;                           // xD, xF: not used by any stream
        switch (hi) {
            case 0x1: b(s + 5) = d8(di++); break;
            case 0x2: di = d16(di); setw(s, di); break;
            case 0x3: setw(s + 0xA, di + 2); di = d16(di); break;
            case 0x4: case 0x5: case 0xA: case 0xB: {    // loops: +8 or +9 counts up to the operand
                const unsigned c = s + (hi >= 0xA ? 9 : 8);
                if (++b(c) == d8(di)) { b(c) = 0; di += 3; }
                else di = d16(di + 1);
                break;
            }
            case 0x6: play(d8(di++)); break;
            case 0x7:
                if (w(s + 0xA)) { di = w(s + 0xA); setw(s + 0xA, 0); break; }
                {                                        // E048: stream end
                    setw(s, 0);
                    setw(s + 6, 0);
                    b(s + 0x0C) = 0xFF;
                    if (b(s + 2) & 0x20) stop_pcm();
                    const std::uint8_t mask = std::uint8_t(~b(kGlobal + 3) & b(s + 3));
                    b(s + 3) = 0;
                    for (unsigned ch = 0; ch < 4; ++ch)
                        if (mask & (0x80 >> ch)) { b(s + ch + 0x10) = 0xFF; regs_.volume[ch] = 0; }
                    return false;
                }
            case 0x8: b(s + 3) = d8(di++); for (unsigned i = 0; i < 0x2C; ++i) b(s + 0x10 + i) = 0; break;
            case 0x9: {
                const std::uint8_t f = d8(di++);
                b(s + 2) = std::uint8_t((f & 0x40 ? 0x20 : 0) | (f & 0x10 ? 0x80 : 0));
                break;
            }
            default: b(s + 4) = d8(di++); break;         // 0x00 and 0xC0-0xF0 share DFAA
        }
    }
    setw(s, 0);
    return false;
}

// E2CF
void SoundDriver::channel_tick(unsigned s) {
    const std::uint8_t mask = std::uint8_t(~b(kGlobal + 3) & b(s + 3));
    for (unsigned ch = 0; ch < 4; ++ch) {
        const unsigned bx = s + ch;
        if (!(mask & (0x80 >> ch))) { b(bx + 0x38) = 0; continue; }
        if (ch == 1 && b(bx + 0x38) && (b(s + 2) & 0x20)) {          // E312: PCM sample
            if (b(kGlobal + 0x14) == 5) continue;
            b(kGlobal + 0x11) |= 0x22;
            if (b(bx + 0x18)) continue;
            const unsigned e = sample_tbl_ + 3u * b(bx + 0x38);
            regs_.pcm_start = fmt::kAudioBank + (std::uint32_t(d8(e + 2)) << 12) + d16(e);
            regs_.pcm_end = fmt::kAudioBank + (std::uint32_t(d8(e + 5)) << 12) + d16(e + 3);
            ++regs_.pcm_serial;
            regs_.pcm_playing = true;
            b(kGlobal + 4) = 1;
            regs_.voice_volume = 0x0F;
            b(bx + 0x18) = 1;
            continue;
        }
        if (ch == 3 && (b(s + 2) & 0x80)) {                          // E408: noise
            std::uint8_t vol = 0;
            std::uint16_t pitch = 0;
            if (b(bx + 0x38) == 0) continue;
            pitch = std::uint16_t(b(bx + 0x38) * 8 + w(bx + 0x20));
            pitch_envelope(bx, pitch, true);
            if (!(b(bx + 0x18) & 1)) {
                regs_.noise = std::uint8_t((b(bx + 0x40) & 0x7F) | 0x18);
                ++regs_.noise_serial;
                ++regs_.note_serial[3];
            }
            vol = (b(bx + 0x40) & 0x80) ? release(bx) : envelope(bx);
            regs_.volume[3] = vol;
            regs_.pitch[3] = pitch;
            b(kGlobal + 0x11) |= 0x88;
            continue;
        }
        if (b(bx + 0x38) == 0) continue;
        if (ch == 1 && (b(kGlobal + 4) & 1)) {                       // E37F: a tone takes channel 2 back
            stop_pcm();
            b(s + 2) &= 0xDF;
        }
        std::uint16_t pitch = 0;
        if (!(b(bx + 0x18) & 1)) ++regs_.note_serial[ch];
        regs_.volume[ch] = tone(bx, pitch);
        regs_.pitch[ch] = pitch;
        b(kGlobal + 0x11) |= std::uint8_t(1 << ch);
    }
    b(kGlobal + 3) |= b(s + 3);
}

// E4B2 / E426.  0x80 ends the envelope: with 0xFE next it loops to the byte after it.
void SoundDriver::pitch_envelope(unsigned bx, std::uint16_t& pitch, bool noise) {
    const std::uint8_t id = std::uint8_t(b(bx + 0x28) << 1);
    if (id == 0) return;
    std::uint8_t step = 0;
    for (int guard = 0; guard < 4; ++guard) {
        const unsigned di = d16(pitch_tbl_ + id) + b(bx + 0x4C);
        step = d8(di);
        if (step != 0x80) break;
        if (d8(di + 1) != 0xFE) {                        // E673: rereads 0x80 as the step
            --b(bx + 0x4C);
            break;
        }
        b(bx + 0x4C) = d8(di + 2);
    }
    const int scale = noise ? 8 : 1;
    pitch = std::uint16_t(pitch + std::int8_t(step) * scale);
    ++b(bx + 0x4C);
}

// E49A
std::uint8_t SoundDriver::tone(unsigned bx, std::uint16_t& pitch) {
    pitch = std::uint16_t(rom_.u16(fmt::kNoteTable + 2 * (b(bx + 0x38) & 0x7F)) + b(bx + 0x20));
    pitch_envelope(bx, pitch, false);
    if (!(b(bx + 0x18) & 1)) {
        const unsigned cached = kGlobal + 0x0C + (bx & 3);
        const std::uint8_t wave = b(bx + 0x40);
        if (wave != b(cached)) {
            b(cached) = wave;
            for (unsigned i = 0; i < 16; ++i) b(kWave + (bx & 3) * 16 + i) = d8(wave_tbl_ + wave * 16u + i);
        }
    }
    if (b(bx + 0x38) == 0x80) { b(bx + 0x18) = 1; return 0; }
    return b(bx + 0x38) > 0x80 ? release(bx) : envelope(bx);
}

// E540.  Envelope entries are (rate, target) pairs; rate 0 jumps to the target at once.
std::uint8_t SoundDriver::envelope(unsigned bx) {
    if (b(bx + 0x2C)) {
        if (b(bx + 0x2C) <= b(bx + 0x30)) return release(bx);
        ++b(bx + 0x30);
    }
    unsigned di = 0;
    std::uint8_t rate = 0;
    for (int guard = 0; guard < 4; ++guard) {
        di = d16(vol_tbl_ + std::uint8_t(b(bx + 0x24)) * 2u) + b(bx + 0x44);
        rate = d8(di);
        if (rate < 0xFB || rate == 0xFF) break;
        b(bx + 0x44) = d8(di + 1);
    }
    if (rate == 0xFF) return mix(bx, d8(di - 1));
    const std::uint8_t target = d8(di + 1);
    const unsigned acc = unsigned(b(bx + 0x48)) + rate;
    b(bx + 0x48) = std::uint8_t(acc);
    std::uint8_t& level = b(bx + 0x54);
    if (acc > 0xFF || (acc & 0xFF) == 0) {
        b(bx + 0x48) = 0;
        level = target;
        b(bx + 0x44) += 2;
        return mix(bx, target);
    }
    if (level == target) return mix(bx, target);
    if (level < target) {
        const unsigned up = unsigned(level) + rate;
        level = std::uint8_t(up);
        return mix(bx, up > 0xFF || target <= level ? target : level);
    }
    const bool borrow = level < rate;
    level = std::uint8_t(level - rate);
    return mix(bx, borrow || level <= target ? target : level);
}

// E576: add the byte before the next envelope's data every tick; overflow is silence.
std::uint8_t SoundDriver::release(unsigned bx) {
    const unsigned di = d16(vol_tbl_ + std::uint8_t(b(bx + 0x24) + 1) * 2u);
    const unsigned v = unsigned(d8(di - 1)) + b(bx + 0x54);
    b(bx + 0x18) = 1;
    if (v > 0xFF) return 0;
    b(bx + 0x54) = std::uint8_t(v);
    return mix(bx, std::uint8_t(v));
}

// E5EE: the right side uses the passed level, the left side the stored one.
std::uint8_t SoundDriver::mix(unsigned bx, std::uint8_t level) {
    const std::uint8_t pan = b(bx + 0x14), atten = b(bx + 0x10), master = b(kGlobal + 0x16);
    const unsigned r = unsigned(level) + ((pan & 0xFu) << 4) + atten + master;
    const unsigned l = unsigned(b(bx + 0x54)) + (pan & 0xF0u) + atten + master;
    b(bx + 0x18) = 1;
    const std::uint8_t right = r > 0xFF ? 0 : volume_curve_[r];
    const std::uint8_t left = l > 0xFF ? 0 : volume_curve_[l];
    return std::uint8_t(std::uint8_t(left << 4) | right);
}

}  // namespace mmr
