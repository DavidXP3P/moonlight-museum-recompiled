// The picture effects among the shaders (lcd_filter.hpp): a video tape, a curved TV, an old film,
// moonlight, a comic print, a pencil drawing, a mosaic and cross-stitch.  All on the CPU; what does
// not change from frame to frame (patterns, the tube's curve) is kept.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace mmr {

enum class Shader;             // lcd_filter.hpp

class LcdEffects {
public:
    struct In {
        Shader shader;
        const std::vector<float>& level;                // 0 = lightest .. 1 = darkest, in picture order
        int w, h, scale;
        float strength;                                 // 0..1
        const std::array<std::uint32_t, 256>& lut;      // the palette by level
        double seconds;                                 // for the ones that move
    };
    /// (w * scale) x (h * scale) ARGB pixels.
    void draw(const In& in, std::vector<std::uint32_t>& out);
    /// The picture in moonlight, still one pixel per LCD pixel.
    static void moonlight(const std::vector<float>& level, int w, int h, float strength, const std::array<std::uint32_t, 256>& lut,
                          std::vector<std::uint32_t>& pic);

private:
    struct Bend { std::uint32_t at; std::uint8_t weight, gain, glare, unused; };
    struct Touch { std::uint32_t colour; int weight; };  // a cell's pixel: this much of this colour

    void vhs(const In& in, std::vector<std::uint32_t>& out);
    void film(const In& in, std::vector<std::uint32_t>& out);
    void tube(const In& in, std::vector<std::uint32_t>& out);
    void print(const In& in, std::vector<std::uint32_t>& out);
    void cells(const In& in, std::vector<std::uint32_t>& out);
    void make_screen(Shader s, int scale);
    void make_cells(Shader s, int scale, float strength);

    std::vector<float> noise_, row_;
    std::vector<Bend> bend_;
    std::array<int, 4> bend_for_{};
    std::vector<std::uint8_t> screen_;                  // the darkness (0..63) from which a pixel takes ink
    int screen_size_ = 0, screen_scale_ = 0;
    Shader screen_for_{};
    std::vector<Touch> touch_;                          // four variants of a cell
    std::array<int, 3> touch_for_{};
};

}  // namespace mmr
