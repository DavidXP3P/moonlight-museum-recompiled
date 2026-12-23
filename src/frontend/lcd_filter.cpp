#include "lcd_filter.hpp"

#include <algorithm>
#include <cmath>

namespace mmr {

namespace {
struct Rgb { float r, g, b; };
// Light and dark ends of each palette; the shades lie on the line between them.
constexpr Rgb kLight[] = {{255, 255, 255}, {200, 206, 176}, {196, 222, 255}};
constexpr Rgb kDark[] = {{0, 0, 0}, {40, 48, 36}, {16, 22, 60}};

// Colour arithmetic on 0xAARRGGBB with weights in 0..256.
inline std::uint32_t mix(std::uint32_t a, std::uint32_t b, int w) {     // w = share of b
    const std::uint32_t rb = (((a & 0xFF00FF) * std::uint32_t(256 - w) + (b & 0xFF00FF) * std::uint32_t(w)) >> 8) & 0xFF00FF;
    const std::uint32_t g = (((a & 0x00FF00) * std::uint32_t(256 - w) + (b & 0x00FF00) * std::uint32_t(w)) >> 8) & 0x00FF00;
    return 0xFF000000u | rb | g;
}
inline float smooth(float t) { return t * t * (3 - 2 * t); }
}  // namespace

const char* shader_name(Shader s) {
    static constexpr const char* kNames[kShaderCount] = {"Off", "LCD shadow", "Dot matrix", "CRT", "Scale2x", "Soft",
                                                         "Scale3x", "Scale4x", "xBR", "VHS tape", "Curved TV", "Old film",
                                                         "Moonlight", "Comic print", "Pencil", "Mosaic", "Cross-stitch"};
    return kNames[std::clamp(int(s), 0, kShaderCount - 1)];
}

std::uint32_t lcd_colour(int palette, float level) {
    const int p = std::clamp(palette, 0, int(std::size(kLight)) - 1);
    const float t = std::clamp(level, 0.0f, 1.0f);
    auto m = [&](float a, float b) { return std::uint32_t(std::lround(a + (b - a) * t)); };
    return 0xFF000000u | m(kLight[p].r, kDark[p].r) << 16 | m(kLight[p].g, kDark[p].g) << 8 | m(kLight[p].b, kDark[p].b);
}

void LcdFilter::process(const std::uint8_t* frame, int lw, int lh, bool upright, int scale, const LcdLook& look,
                        std::vector<std::uint32_t>& out) {
    scale = std::max(1, scale);
    if (level_.size() != std::size_t(lw) * std::size_t(lh)) {
        level_.assign(std::size_t(lw) * std::size_t(lh), 0.0f);
        primed_ = false;
    }
    // Afterglow: each frame moves a pixel only part of the way to its new shade.
    const float keep = std::clamp(look.ghosting, 0, 100) / 100.0f * 0.7f;
    for (std::size_t i = 0; i < level_.size(); ++i) {
        const float now = frame[i] / 15.0f;
        level_[i] = primed_ ? level_[i] * keep + now * (1 - keep) : now;
    }
    primed_ = true;

    const int w = upright ? lh : lw, h = upright ? lw : lh;
    const float s = std::clamp(look.strength, 0, 100) / 100.0f;
    // Picture order (upright turns the right edge up).
    shown_.resize(std::size_t(w) * std::size_t(h));
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int lx = upright ? lw - 1 - y : x, ly = upright ? x : y;
            shown_[std::size_t(y) * std::size_t(w) + std::size_t(x)] = level_[std::size_t(ly) * std::size_t(lw) + std::size_t(lx)];
        }
    // LCD shadow: the WonderSwan's LCD shows a faint copy of the picture a pixel down and right.
    if (look.shader == Shader::LcdShadow) {
        const float k = 0.45f * s;
        for (int y = h - 1; y > 0; --y)
            for (int x = w - 1; x > 0; --x) {
                float& d = shown_[std::size_t(y) * std::size_t(w) + std::size_t(x)];
                d = std::max(d, d + (shown_[std::size_t(y - 1) * std::size_t(w) + std::size_t(x - 1)] - d) * k);
            }
    }
    // Colours through a 256-step table of the palette.
    std::array<std::uint32_t, 256> lut{};
    for (int i = 0; i < 256; ++i) lut[std::size_t(i)] = lcd_colour(look.palette, i / 255.0f);
    pic_.resize(shown_.size());
    for (std::size_t i = 0; i < shown_.size(); ++i)
        pic_[i] = lut[std::size_t(std::clamp(int(std::lround(shown_[i] * 255)), 0, 255))];

    if (look.shader == Shader::Moonlight) LcdEffects::moonlight(shown_, w, h, s, lut, pic_);
    if (look.shader > Shader::Xbr && look.shader != Shader::Moonlight) {
        effects_.draw({look.shader, shown_, w, h, scale, s, lut, look.seconds}, out);
        return;
    }

    const int ow = w * scale, oh = h * scale;
    out.resize(std::size_t(ow) * std::size_t(oh));
    auto at = [&](int x, int y) {
        return pic_[std::size_t(std::clamp(y, 0, h - 1)) * std::size_t(w) + std::size_t(std::clamp(x, 0, w - 1))];
    };
    // A line of the picture interpolated across: for each output column the two LCD pixels and
    // the weight of the second (`sharp` 1 = linear, more = crisper edges).
    std::vector<int> col_x(static_cast<std::size_t>(ow)), col_w(static_cast<std::size_t>(ow));
    auto columns = [&](float sharp) {
        for (int X = 0; X < ow; ++X) {
            const float u = (X + 0.5f) / float(scale) - 0.5f;
            const int x0 = int(std::floor(u));
            const float f = std::clamp((u - float(x0) - 0.5f) * sharp + 0.5f, 0.0f, 1.0f);
            col_x[std::size_t(X)] = x0;
            col_w[std::size_t(X)] = int(std::lround(smooth(f) * 256));
        }
    };
    auto line = [&](int y, std::vector<std::uint32_t>& row) {
        row.resize(std::size_t(ow));
        for (int X = 0; X < ow; ++X) {
            const int x0 = col_x[std::size_t(X)];
            row[std::size_t(X)] = mix(at(x0, y), at(x0 + 1, y), col_w[std::size_t(X)]);
        }
    };

    switch (look.shader) {
    case Shader::DotMatrix: {
        // Round dots with a gap of the LCD's light colour between them.
        const float radius = 0.5f - 0.18f * s;
        std::vector<int> mask(static_cast<std::size_t>(scale * scale));
        for (int dy = 0; dy < scale; ++dy)
            for (int dx = 0; dx < scale; ++dx) {
                const float fx = (dx + 0.5f) / float(scale) - 0.5f, fy = (dy + 0.5f) / float(scale) - 0.5f;
                const float d = std::sqrt(fx * fx + fy * fy);
                const float edge = 1.0f / float(scale);
                mask[std::size_t(dy * scale + dx)] = int(std::lround(std::clamp((radius - d) / edge + 0.5f, 0.0f, 1.0f) * 256));
            }
        const std::uint32_t gap = mix(lut[0], lut[255], int(24 * s));
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const std::uint32_t c = pic_[std::size_t(y) * std::size_t(w) + std::size_t(x)];
                for (int dy = 0; dy < scale; ++dy) {
                    std::uint32_t* o = &out[std::size_t(y * scale + dy) * std::size_t(ow) + std::size_t(x * scale)];
                    const int* m = &mask[std::size_t(dy * scale)];
                    for (int dx = 0; dx < scale; ++dx) o[dx] = mix(gap, c, m[dx]);
                }
            }
        return;
    }
    case Shader::Crt: {
        // Scanlines (a bright beam in the middle of each line), a little horizontal blur and an
        // aperture grille of red, green and blue columns.
        columns(2.5f);
        std::vector<int> beam(static_cast<std::size_t>(scale));
        const float sigma = 0.55f - 0.33f * s;
        for (int dy = 0; dy < scale; ++dy) {
            const float v = (dy + 0.5f) / float(scale) - 0.5f;
            beam[std::size_t(dy)] = int(std::lround(std::exp(-v * v / (2 * sigma * sigma)) * (1 + 0.25f * s) * 256));
        }
        const int lo = int(std::lround((1 - 0.25f * s) * 256)), hi = 256;
        const bool grille = scale >= 3;
        // Per output row of a line and grille phase, a table from channel value to result.
        std::vector<std::array<std::array<std::array<std::uint8_t, 256>, 3>, 3>> table(static_cast<std::size_t>(scale));
        for (int dy = 0; dy < scale; ++dy)
            for (int p = 0; p < 3; ++p)
                for (int c = 0; c < 3; ++c) {
                    const int f = (grille ? (p == c ? hi : lo) : 256) * beam[std::size_t(dy)] >> 8;
                    for (int v = 0; v < 256; ++v) table[std::size_t(dy)][std::size_t(p)][std::size_t(c)][std::size_t(v)] = std::uint8_t(std::min(255, v * f >> 8));
                }
        for (int y = 0; y < h; ++y) {
            line(y, row_a_);
            for (int dy = 0; dy < scale; ++dy) {
                std::uint32_t* o = &out[std::size_t(y * scale + dy) * std::size_t(ow)];
                const auto& t = table[std::size_t(dy)];
                auto put = [&](int X, int p) {
                    const std::uint32_t c = row_a_[std::size_t(X)];
                    o[X] = 0xFF000000u | std::uint32_t(t[std::size_t(p)][0][(c >> 16) & 0xFF]) << 16 |
                           std::uint32_t(t[std::size_t(p)][1][(c >> 8) & 0xFF]) << 8 | t[std::size_t(p)][2][c & 0xFF];
                };
                int X = 0;
                for (; X + 2 < ow; X += 3) { put(X, 0); put(X + 1, 1); put(X + 2, 2); }
                for (int p = 0; X < ow; ++X, ++p) put(X, p);
            }
        }
        return;
    }
    case Shader::Smooth:
    case Shader::Scale3x:
    case Shader::Scale4x: {
        // The AdvMAME / Scale2x family: each pixel becomes 2x2 (or 3x3) pixels whose corners
        // take a neighbour's colour where two neighbours agree on an edge; Scale4x is Scale2x
        // twice.  The result is then scaled the rest of the way.
        auto scale2x = [](const std::vector<std::uint32_t>& in, int sw, int sh, std::vector<std::uint32_t>& o) {
            o.resize(std::size_t(sw) * 4 * std::size_t(sh));
            auto px = [&](int x, int y) { return in[std::size_t(std::clamp(y, 0, sh - 1)) * std::size_t(sw) + std::size_t(std::clamp(x, 0, sw - 1))]; };
            for (int y = 0; y < sh; ++y)
                for (int x = 0; x < sw; ++x) {
                    const std::uint32_t e = px(x, y), b = px(x, y - 1), d = px(x - 1, y), f = px(x + 1, y), hh = px(x, y + 1);
                    std::uint32_t e0 = e, e1 = e, e2 = e, e3 = e;
                    if (b != hh && d != f) {
                        if (d == b) e0 = d;
                        if (b == f) e1 = f;
                        if (d == hh) e2 = d;
                        if (hh == f) e3 = f;
                    }
                    const std::size_t r0 = std::size_t(2 * y) * std::size_t(2 * sw) + std::size_t(2 * x);
                    o[r0] = e0; o[r0 + 1] = e1;
                    o[r0 + std::size_t(2 * sw)] = e2; o[r0 + std::size_t(2 * sw) + 1] = e3;
                }
        };
        auto scale3x = [](const std::vector<std::uint32_t>& in, int sw, int sh, std::vector<std::uint32_t>& o) {
            o.resize(std::size_t(sw) * 9 * std::size_t(sh));
            auto px = [&](int x, int y) { return in[std::size_t(std::clamp(y, 0, sh - 1)) * std::size_t(sw) + std::size_t(std::clamp(x, 0, sw - 1))]; };
            for (int y = 0; y < sh; ++y)
                for (int x = 0; x < sw; ++x) {
                    const std::uint32_t A = px(x - 1, y - 1), B = px(x, y - 1), C = px(x + 1, y - 1);
                    const std::uint32_t D = px(x - 1, y), E = px(x, y), F = px(x + 1, y);
                    const std::uint32_t G = px(x - 1, y + 1), H = px(x, y + 1), I = px(x + 1, y + 1);
                    std::uint32_t q[9] = {E, E, E, E, E, E, E, E, E};
                    if (B != H && D != F) {
                        q[0] = D == B ? D : E;
                        q[1] = (D == B && E != C) || (B == F && E != A) ? B : E;
                        q[2] = B == F ? F : E;
                        q[3] = (D == B && E != G) || (D == H && E != A) ? D : E;
                        q[5] = (B == F && E != I) || (H == F && E != C) ? F : E;
                        q[6] = D == H ? D : E;
                        q[7] = (D == H && E != I) || (H == F && E != G) ? H : E;
                        q[8] = H == F ? F : E;
                    }
                    for (int j = 0; j < 3; ++j)
                        for (int i = 0; i < 3; ++i)
                            o[std::size_t(3 * y + j) * std::size_t(3 * sw) + std::size_t(3 * x + i)] = q[j * 3 + i];
                }
        };
        int f = 2;
        if (look.shader == Shader::Smooth) scale2x(pic_, w, h, pic2_);
        else if (look.shader == Shader::Scale3x) { scale3x(pic_, w, h, pic2_); f = 3; }
        else { scale2x(pic_, w, h, row_b_); scale2x(row_b_, 2 * w, 2 * h, pic2_); f = 4; }
        // Strength softens the enlarged picture's steps when it is scaled further: the last
        // output column and row of each of its pixels take part of the next one.
        const int soft = scale > f ? int(std::lround(s * 64)) : 0;
        const int w2 = f * w, h2 = f * h;
        std::vector<int> sx(static_cast<std::size_t>(ow));
        std::vector<std::uint8_t> ex(static_cast<std::size_t>(ow));
        for (int X = 0; X < ow; ++X) {
            sx[std::size_t(X)] = std::min(w2 - 1, X * f / scale);
            ex[std::size_t(X)] = soft && (X + 1) * f / scale != X * f / scale && sx[std::size_t(X)] + 1 < w2;
        }
        auto across = [&](int sy, std::vector<std::uint32_t>& row) {      // one enlarged row, widened
            row.resize(std::size_t(ow));
            const std::uint32_t* src = &pic2_[std::size_t(sy) * std::size_t(w2)];
            for (int X = 0; X < ow; ++X) {
                const int x = sx[std::size_t(X)];
                row[std::size_t(X)] = ex[std::size_t(X)] ? mix(src[x], src[x + 1], soft) : src[x];
            }
        };
        int cached = -1;
        for (int Y = 0; Y < oh; ++Y) {
            const int sy = std::min(h2 - 1, Y * f / scale);
            if (sy != cached) {
                across(sy, row_a_);
                if (soft && sy + 1 < h2) across(sy + 1, row_b_);
                cached = sy;
            }
            std::uint32_t* o = &out[std::size_t(Y) * std::size_t(ow)];
            if (soft && (Y + 1) * f / scale != Y * f / scale && sy + 1 < h2)
                for (int X = 0; X < ow; ++X) o[X] = mix(row_a_[std::size_t(X)], row_b_[std::size_t(X)], soft);
            else
                std::copy(row_a_.begin(), row_a_.end(), o);
        }
        return;
    }
    case Shader::Xbr: {
        // xBR (Hyllian's rules, level 1): for each corner of a pixel, an edge running across the
        // corner is found by comparing weighted colour distances along both diagonals of the 5x5
        // neighbourhood.  Where one is found, the corner beyond the line from the middle of one
        // side to the middle of the next takes the nearer neighbour's colour, drawn straight at
        // the output scale with the area each output pixel has beyond the line.  Strength sets
        // how readily an edge counts (0 = only clear ones).
        auto lum = [](std::uint32_t c) { return int((c >> 16) & 0xFF) * 3 + int((c >> 8) & 0xFF) * 6 + int(c & 0xFF); };
        auto dist = [&](std::uint32_t a, std::uint32_t b) { return std::abs(lum(a) - lum(b)); };
        // Coverage (0..256) of each output pixel of a cell beyond the bottom-right cut x + y > 1.5.
        std::vector<int> cover(static_cast<std::size_t>(scale * scale));
        for (int dy = 0; dy < scale; ++dy)
            for (int dx = 0; dx < scale; ++dx) {
                int n = 0;
                for (int sy2 = 0; sy2 < 4; ++sy2)
                    for (int sx2 = 0; sx2 < 4; ++sx2) {
                        const float u = (dx + (sx2 + 0.5f) / 4) / float(scale), v = (dy + (sy2 + 0.5f) / 4) / float(scale);
                        n += u + v > 1.5f;
                    }
                cover[std::size_t(dy * scale + dx)] = n * 16;
            }
        const float bias = 1.0f + 0.5f * s;          // how much smaller one diagonal's sum must be
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const std::uint32_t E = at(x, y);
                std::uint32_t* base = &out[std::size_t(y * scale) * std::size_t(ow) + std::size_t(x * scale)];
                for (int dy = 0; dy < scale; ++dy)
                    std::fill(base + std::size_t(dy) * std::size_t(ow), base + std::size_t(dy) * std::size_t(ow) + scale, E);
                // The four corners: (sx, sy) points from the pixel towards the corner.
                for (int corner = 0; corner < 4; ++corner) {
                    const int sx2 = corner & 1 ? 1 : -1, sy2 = corner & 2 ? 1 : -1;
                    auto n = [&](int i, int j) { return at(x + i * sx2, y + j * sy2); };   // (i, j) towards the corner
                    // Neighbours in the corner's frame: F beside, H below, I diagonal, as for bottom-right.
                    const std::uint32_t F = n(1, 0), H = n(0, 1), I = n(1, 1), B = n(0, -1), D = n(-1, 0);
                    const std::uint32_t C = n(1, -1), G = n(-1, 1), F4 = n(2, 0), H5 = n(0, 2), I4 = n(2, 1), I5 = n(1, 2);
                    if (E == F || E == H) continue;
                    const int across = dist(E, C) + dist(E, G) + dist(I, F4) + dist(I, H5) + 4 * dist(H, F);
                    const int along = dist(H, D) + dist(H, I5) + dist(F, I4) + dist(F, B) + 4 * dist(E, I);
                    if (!(float(across) * bias < float(along))) continue;
                    const std::uint32_t px = dist(E, F) <= dist(E, H) ? F : H;
                    for (int dy = 0; dy < scale; ++dy)
                        for (int dx = 0; dx < scale; ++dx) {
                            // Mirror the bottom-right coverage into this corner.
                            const int cx = sx2 > 0 ? dx : scale - 1 - dx, cy = sy2 > 0 ? dy : scale - 1 - dy;
                            const int cv = cover[std::size_t(cy * scale + cx)];
                            if (!cv) continue;
                            std::uint32_t& o = base[std::size_t(dy) * std::size_t(ow) + std::size_t(dx)];
                            o = mix(o, px, cv);
                        }
                }
            }
        return;
    }
    case Shader::Soft: {
        // Bilinear between pixel centres; strength 0 is almost sharp, 100 fully smooth.
        const float sharp = 1 + (1 - s) * 7;
        columns(sharp);
        std::vector<int> row_w(static_cast<std::size_t>(scale)), row_off(static_cast<std::size_t>(scale));
        for (int dy = 0; dy < scale; ++dy) {
            const float v = (dy + 0.5f) / float(scale) - 0.5f;
            const int y0 = int(std::floor(v));
            const float f = std::clamp((v - float(y0) - 0.5f) * sharp + 0.5f, 0.0f, 1.0f);
            row_off[std::size_t(dy)] = y0;               // -1 or 0
            row_w[std::size_t(dy)] = int(std::lround(smooth(f) * 256));
        }
        std::vector<std::uint32_t> above, here, below;
        line(-1, above);
        line(0, here);
        for (int y = 0; y < h; ++y) {
            line(y + 1, below);
            for (int dy = 0; dy < scale; ++dy) {
                const auto& a = row_off[std::size_t(dy)] < 0 ? above : here;
                const auto& b = row_off[std::size_t(dy)] < 0 ? here : below;
                std::uint32_t* o = &out[std::size_t(y * scale + dy) * std::size_t(ow)];
                const int wgt = row_w[std::size_t(dy)];
                for (int X = 0; X < ow; ++X) o[X] = mix(a[std::size_t(X)], b[std::size_t(X)], wgt);
            }
            above.swap(here);
            here.swap(below);
        }
        return;
    }
    case Shader::None:
    case Shader::LcdShadow:
    default:
        break;
    }

    // Plain pixels; the grid darkens the last row and column of each LCD pixel (from 3 wide).
    const int grid = scale >= 3 ? int(std::clamp(look.grid, 0, 100) * 256 * 45 / 10000) : 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const std::uint32_t c = pic_[std::size_t(y) * std::size_t(w) + std::size_t(x)];
            const std::uint32_t edge = grid > 0 ? mix(c, 0xFF000000u, grid) : c;
            for (int dy = 0; dy < scale; ++dy) {
                std::uint32_t* row = &out[std::size_t(y * scale + dy) * std::size_t(ow) + std::size_t(x * scale)];
                const bool last_row = dy == scale - 1;
                for (int dx = 0; dx < scale; ++dx) row[dx] = (last_row || dx == scale - 1) ? edge : c;
            }
        }
}

}  // namespace mmr
