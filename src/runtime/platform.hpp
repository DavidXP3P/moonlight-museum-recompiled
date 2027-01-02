// Platform abstraction: what a frontend provides around the game session.
//
// The game side produces a finished LCD frame (video.hpp) and stereo PCM (apu.hpp); a backend
// only shows, plays and reads buttons.
//
// WonderSwan (mono) reference:
//   LCD     224 x 144, 8 of 16 grey shades, 159 lines of 256 cycles at 3.072 MHz = 75.47 Hz
//   Tiles   8x8 px, 2 bpp, 512 at 0x2000; maps 32x32 at 0x0800 / 0x1800 (as set up by this game)
//   Sprites 128 of 8x8 px, 32 per line; palettes 8-15
//   Sound   4 wave channels (32 x 4 bit), channel 2 PCM, channel 4 noise
#pragma once

#include <array>
#include <cstdint>
#include <span>

#include "sound_driver.hpp"
#include "video.hpp"

namespace mmr {

struct PlatformInput {
    std::uint16_t held = 0;
    std::uint16_t pressed = 0;
    bool rewind = false;                     // the rewind button is held
    bool fast = false;                       // fast forward: held, or switched on
};

class Platform {
public:
    virtual ~Platform() = default;

    static constexpr int kWidth = kLcdWidth;
    static constexpr int kHeight = kLcdHeight;
    static constexpr int kSampleRate = 44100;
    static constexpr int kChannels = 4;
    static constexpr double kFrameRate = 3'072'000.0 / (256 * 159);

    virtual PlatformInput poll_input() = 0;
    virtual void begin_frame() {}
    virtual void present(const LcdFrame&) {}
    /// Interleaved stereo at kSampleRate.
    virtual void queue_audio(std::span<const std::int16_t>) {}
    virtual bool should_quit() const { return false; }

    // Optional hooks for a backend that draws its own HUD or mixes channels itself.
    virtual void draw_hud(int /*hp*/, int /*lives*/, int /*dream_stones*/) {}
    virtual void end_frame() {}
    virtual void output_audio(const std::array<ChannelOutput, kChannels>&) {}
};

class HeadlessPlatform : public Platform {
public:
    void set_input(std::uint16_t held, std::uint16_t pressed) {
        next_.held = held;
        next_.pressed = pressed;
    }

    PlatformInput poll_input() override { return next_; }

    int frame_count() const { return frames_; }
    void begin_frame() override { ++frames_; }

private:
    PlatformInput next_{};
    int frames_ = 0;
};

}  // namespace mmr
