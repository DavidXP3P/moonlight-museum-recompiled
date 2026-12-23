#include "video.hpp"

#include <algorithm>

namespace mmr {

namespace {

constexpr int kMaxSpritesPerLine = 32;

struct Pixel { std::uint8_t shade; bool opaque; };

struct Renderer {
    std::span<const std::uint8_t> ram;
    const VideoRegs& r;
    const std::array<std::uint8_t, 32>* pals = &r.palettes;     // the palettes of the line drawn

    unsigned word(unsigned a) const { return ram[a] | ram[a + 1] << 8; }

    int tile_pixel(unsigned tile, int x, int y) const {
        const unsigned a = r.tiles + tile * 16 + unsigned(y) * 2;
        return ((ram[a] >> (7 - x)) & 1) | (((ram[a + 1] >> (7 - x)) & 1) << 1);
    }
    /// Palettes 4-7 and 12-15 treat colour 0 as transparent.
    Pixel lookup(unsigned pal, int c) const {
        const unsigned idx = ((*pals)[pal * 2 + (c >> 1)] >> ((c & 1) * 4)) & 7;
        return {fmt::kShadeLut[idx], c != 0 || !(pal & 4)};
    }
    Pixel layer(unsigned map, int x, int y, int line = -1) const {
        x &= 0xFF;
        y &= 0xFF;
        const unsigned at = map + unsigned(y >> 3) * 64 + unsigned(x >> 3) * 2;
        std::uint16_t w = std::uint16_t(word(at));
        for (int i = 0; i < r.map_patch_count && line >= 0; ++i)
            if (r.map_patches[std::size_t(i)].addr == at && line <= r.map_patches[std::size_t(i)].last_line)
                w = r.map_patches[std::size_t(i)].word;
        const fmt::MapWord m{w};
        const int tx = m.hflip() ? 7 - (x & 7) : x & 7, ty = m.vflip() ? 7 - (y & 7) : y & 7;
        return lookup(m.palette(), tile_pixel(m.tile(), tx, ty));
    }
};

}  // namespace

namespace {

// A window spanning the whole LCD width (height) is no limit for the columns (lines) beside it.
bool inside_wide(const std::uint8_t w[4], int x, int y, bool wide) {
    const bool x_in = (wide && w[0] == 0 && w[2] >= kLcdWidth - 1) || (x >= w[0] && x <= w[2]);
    const bool y_in = (wide && w[1] == 0 && w[3] >= kLcdHeight - 1) || (y >= w[1] && y <= w[3]);
    return x_in && y_in;
}

// Columns x0 .. x0 + width - 1 of lines y0 .. y0 + height - 1 (either may start below 0) into
// `out`, one row per line.  Lines beside the LCD use the nearest LCD line's registers.
void render_core(std::span<const std::uint8_t> ram, const VideoRegs& r, const WideSource* src, int x0, int width,
                 int y0, int height, std::uint8_t* out) {
    Renderer g{ram, r};
    const bool wide = src != nullptr;
    const bool rows = wide && src->rows;
    std::vector<bool> over2(static_cast<std::size_t>(width)), taken(static_cast<std::size_t>(width));
    for (int row = 0; row < height; ++row) {
        const int y = y0 + row;                  // the line drawn
        const int ly = std::clamp(y, 0, kLcdHeight - 1);   // the LCD line whose registers it uses
        const bool beside = y != ly;
        std::array<std::uint8_t, 32> mixed;
        g.pals = ly < r.early_palette_lines ? &r.early_palettes : &r.palettes;
        if (ly >= r.early_palette_lines && ly < 32) {
            bool any = false;
            for (std::size_t i = 0; i < 32; ++i) {
                const bool early = ly < r.early_palette_line[i];
                mixed[i] = early ? r.early_palettes[i] : r.palettes[i];
                any |= early;
            }
            if (any) g.pals = &mixed;
        }
        std::uint8_t* line = &out[std::size_t(row) * std::size_t(width)];
        std::fill(over2.begin(), over2.end(), false);
        std::uint8_t scr2_window[4], sprite_window[4];
        std::copy(std::begin(r.scr2_window), std::end(r.scr2_window), scr2_window);
        std::copy(std::begin(r.sprite_window), std::end(r.sprite_window), sprite_window);
        if (r.line_windows) {
            scr2_window[0] = sprite_window[0] = r.window_left[std::size_t(ly)];
            scr2_window[2] = sprite_window[2] = r.window_right[std::size_t(ly)];
        }
        // Beside the LCD a per-line window continues as its unclamped span.
        const bool span = wide && !rows && r.line_windows && r.wide_windows;
        const int span_l = span ? r.wide_window_left[std::size_t(ly)] : 0, span_r = span ? r.wide_window_right[std::size_t(ly)] : 0;
        auto inside = [&](const std::uint8_t w[4], int x) {
            if (span && (x < 0 || x >= kLcdWidth)) return x >= span_l && x <= span_r && y >= w[1] && y <= w[3];
            return inside_wide(w, x, y, wide);
        };
        if (ly < r.blank_lines) {
            std::fill(line, line + width, fmt::kShadeLut[r.back_colour & 7]);
            continue;
        }
        const int sx2 = r.line_scroll2 ? r.line_scroll2_x[std::size_t(ly)] : r.scroll2_x;
        const int sy2 = r.line_scroll2 ? r.line_scroll2_y[std::size_t(ly)] : r.scroll2_y;
        for (int i = 0; i < width; ++i) {
            const int x = x0 + i;
            line[i] = fmt::kShadeLut[r.back_colour & 7];
            if (r.control & 0x01) {
                int lx = x + r.scroll1_x[std::size_t(ly)];
                int my = y + r.scroll1_y;
                if (wide && (x < 0 || x >= kLcdWidth) && (y < src->hud_top || y >= src->hud_bottom))
                    lx = (y < src->hud_top ? src->hud_top_blank_column : src->hud_blank_column) * 8 + (x & 7);
                // Upright, beside the screen: screen 1 past line 143 holds other data, so the HUD
                // columns repeat a blank strip line and the rest the edge's tile row.
                if (rows && beside) {
                    if (x < src->hud_columns) my = src->hud_blank_lines[(x >> 3) & 1] + (y & 7);
                    else if (x >= kLcdWidth - src->hud_right_columns) my = src->hud_right_blank_line + (y & 7);
                    else my = (ly & ~7) + (y & 7) + r.scroll1_y;
                }
                const Pixel p = g.layer(r.map1, lx, my, ly);
                if (p.opaque) line[i] = p.shade;
            }
            if (r.control & 0x02) {
                const bool clip = (r.control & 0x20) && (inside(scr2_window, x) == bool(r.control & 0x10));
                if (clip) continue;
                Pixel p{0, false};
                if (x >= 0 && x < kLcdWidth && !beside) {
                    p = g.layer(r.map2, x + sx2, y + sy2, y);
                } else if (wide && src->map2) {
                    const int rx = src->camera_x + x, ry = src->camera_y + y;
                    const std::uint16_t word = src->map2(rx >> 3, ry >> 3);
                    if (word == kWideNone) continue;
                    const fmt::MapWord m{word};
                    const int tx = m.hflip() ? 7 - (rx & 7) : rx & 7, ty = m.vflip() ? 7 - (ry & 7) : ry & 7;
                    p = g.lookup(m.palette(), g.tile_pixel(m.tile(), tx, ty));
                }
                if (p.opaque) { line[i] = p.shade; over2[std::size_t(i)] = true; }
            }
        }
        if (!(r.control & 0x04)) continue;
        std::fill(taken.begin(), taken.end(), false);
        int on_line = 0;
        auto draw = [&](unsigned attr, int sx, int sy, bool wrap_x, bool wrap_y) {
            const int row = wrap_y ? (y - sy) & 0xFF : y - sy;
            if (row < 0 || row > 7) return;
            ++on_line;
            const unsigned pal = 8 + ((attr >> 9) & 7);
            for (int col = 0; col < 8; ++col) {
                const int x = wrap_x ? (sx + col) & 0xFF : sx + col;
                const int i = x - x0;
                if (i < 0 || i >= width || taken[std::size_t(i)]) continue;
                if ((r.control & 0x08) && inside(sprite_window, x) == bool(attr & 0x1000)) continue;
                const Pixel p = g.lookup(pal, g.tile_pixel(attr & 0x1FF, (attr & 0x4000) ? 7 - col : col,
                                                           (attr & 0x8000) ? 7 - row : row));
                if (!p.opaque) continue;
                if (!(attr & 0x2000) && over2[std::size_t(i)]) continue;
                taken[std::size_t(i)] = true;
                line[i] = p.shade;
            }
        };
        if (wide && src->sprites) {
            for (const WideSprite& e : *src->sprites) {
                if (on_line >= kMaxSpritesPerLine) break;
                draw(e.attr, e.x, e.y, rows, !rows);
            }
        } else {
            const std::uint8_t* table = r.sprite_table ? r.sprite_table : &ram[r.sprites];
            for (int i = 0; i < r.sprite_count && on_line < kMaxSpritesPerLine; ++i) {
                const std::uint8_t* e = table + i * 4;
                // The console's x wraps at 256: a sprite at 250 shows its right half at the left edge.
                draw(unsigned(e[0] | e[1] << 8), e[3], e[2], true, true);
            }
        }
    }
}

}  // namespace

void render_lcd(std::span<const std::uint8_t> ram, const VideoRegs& r, LcdFrame& out) {
    render_core(ram, r, nullptr, 0, kLcdWidth, 0, kLcdHeight, out.data());
}

void render_wide(std::span<const std::uint8_t> ram, const VideoRegs& r, const WideSource& src,
                 std::vector<std::uint8_t>& out) {
    if (src.rows) {
        const int height = kLcdHeight + 2 * src.margin;
        out.resize(std::size_t(kLcdWidth) * std::size_t(height));
        render_core(ram, r, &src, 0, kLcdWidth, -src.margin, height, out.data());
        return;
    }
    const int width = kLcdWidth + 2 * src.margin;
    out.resize(std::size_t(width) * kLcdHeight);
    render_core(ram, r, &src, -src.margin, width, 0, kLcdHeight, out.data());
}

}  // namespace mmr
