// The LCD look: the game's 16 grey shades through a palette, an afterglow that blends each
// pixel with the last frames (the slow WonderSwan LCD), a grid between the LCD's pixels, and a
// choice of shaders (LCD shadow, dot matrix, CRT, pixel-art smoothing: Scale2x/3x/4x and xBR, soft
// bilinear; the picture effects are in lcd_effects.hpp).
// It runs on the CPU into an ARGB picture `scale` times the LCD's size.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "../runtime/video.hpp"
#include "lcd_effects.hpp"

namespace mmr {

// Saved by number: new shaders go at the end; the menu shows them in kShaderMenuOrder.
enum class Shader { None, LcdShadow, DotMatrix, Crt, Smooth, Soft, Scale3x, Scale4x, Xbr,
                    Vhs, Tube, Film, Moonlight, Comic, Pencil, Mosaic, Stitch };
constexpr int kShaderCount = 17;
constexpr Shader kShaderMenuOrder[kShaderCount] = {
    Shader::None, Shader::LcdShadow, Shader::DotMatrix, Shader::Moonlight, Shader::Crt, Shader::Tube, Shader::Vhs, Shader::Film,
    Shader::Comic, Shader::Pencil, Shader::Mosaic, Shader::Stitch,
    Shader::Smooth, Shader::Scale3x, Shader::Scale4x, Shader::Xbr, Shader::Soft};
const char* shader_name(Shader s);
/// Output pixels per LCD pixel a shader wants at least.
constexpr int shader_min_scale(Shader s) {
    switch (s) {
        case Shader::Scale4x: case Shader::Mosaic: case Shader::Stitch: case Shader::Comic: case Shader::Pencil: return 4;
        case Shader::Scale3x: case Shader::Vhs: case Shader::Film: case Shader::Tube: return 3;
        case Shader::Smooth: case Shader::Xbr: return 2;
        default: return 1;
    }
}
/// ... and at most: a tape and a film are soft anyway.
constexpr int shader_max_scale(Shader s) { return s == Shader::Vhs || s == Shader::Film ? 3 : s == Shader::Tube ? 6 : 8; }
/// Whether its picture is stretched to the window smoothly.
constexpr bool shader_blends(Shader s) { return s == Shader::Vhs || s == Shader::Film || s == Shader::Tube; }
/// Whether a shader needs several screen pixels per LCD pixel.
constexpr bool shader_needs_scale(Shader s) { return s != Shader::None && s != Shader::LcdShadow && s != Shader::Moonlight; }

struct LcdLook {
    int palette = 0;                     // settings.hpp palette_name()
    int grid = 0;                        // 0-100 %
    int ghosting = 0;                    // 0-100 %
    Shader shader = Shader::None;
    int strength = 60;                   // 0-100 %, how strongly the shader shows
    double seconds = 0;                  // the clock of the shaders that move (tape, film)
};

class LcdFilter {
public:
    /// `upright` turns the picture a quarter (144 wide, 224 high).  `out` gets
    /// (width * scale) x (height * scale) ARGB pixels.
    void process(const LcdFrame& frame, bool upright, int scale, const LcdLook& look, std::vector<std::uint32_t>& out) {
        process(frame.data(), kLcdWidth, kLcdHeight, upright, scale, look, out);
    }
    /// Any LCD size (the wide view is wider than 224).
    void process(const std::uint8_t* frame, int width, int height, bool upright, int scale, const LcdLook& look,
                 std::vector<std::uint32_t>& out);
    /// The afterglow starts over (after a jump in time: warps, loading a state).
    void reset() { primed_ = false; }

private:
    std::vector<float> level_;           // 0 = lightest .. 1 = darkest, LCD order
    std::vector<float> shown_;           // the same in picture order, after the LCD shadow
    std::vector<std::uint32_t> pic_, pic2_, row_a_, row_b_;
    LcdEffects effects_;
    bool primed_ = false;
};

/// ARGB colour of a darkness level (0..1) in a palette.
std::uint32_t lcd_colour(int palette, float level);

}  // namespace mmr
