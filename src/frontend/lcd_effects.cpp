#include "lcd_effects.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <thread>

#include "lcd_filter.hpp"

namespace mmr {

namespace {
constexpr float kTurn = 2 * std::numbers::pi_v<float>;
constexpr int kNoise = 8192;                            // a power of two
using Table = std::array<std::uint32_t, 256>;

std::uint32_t hash(std::uint32_t x) {
    x ^= x >> 16; x *= 0x7FEB352Du;
    x ^= x >> 15; x *= 0x846CA68Bu;
    return x ^ x >> 16;
}
float hash01(std::uint32_t x) { return float(hash(x + 0x9E3779B9u) >> 8) / 16777216.f; }
float ramp(float a, float b, float v) {
    const float t = std::clamp((v - a) / (b - a), 0.f, 1.f);
    return t * t * (3 - 2 * t);
}
inline std::uint32_t mix(std::uint32_t a, std::uint32_t b, int w) {     // w = share of b, 0..256
    const std::uint32_t rb = (((a & 0xFF00FF) * std::uint32_t(256 - w) + (b & 0xFF00FF) * std::uint32_t(w)) >> 8) & 0xFF00FF;
    const std::uint32_t g = (((a & 0x00FF00) * std::uint32_t(256 - w) + (b & 0x00FF00) * std::uint32_t(w)) >> 8) & 0x00FF00;
    return 0xFF000000u | rb | g;
}
int part(float v) { return std::clamp(int(std::lround(v * 256)), 0, 256); }

/// Colours between a few given ones, dark to light, as a table by level (0 = light).
struct Stop { float at; std::uint32_t colour; };
template <std::size_t N>
Table gradient(const Stop (&stops)[N]) {
    Table t{};
    for (int i = 0; i < 256; ++i) {
        const float v = 1 - float(i) / 255;
        std::size_t k = 1;
        while (k + 1 < N && v > stops[k].at) ++k;
        t[std::size_t(i)] = mix(stops[k - 1].colour, stops[k].colour, part((v - stops[k - 1].at) / (stops[k].at - stops[k - 1].at)));
    }
    return t;
}
/// Runs f(first, last) over 0..n in up to four pieces at once.
template <class F>
void in_pieces(int n, F f) {
    const int pieces = std::clamp(int(std::thread::hardware_concurrency()) / 2, 1, 4);
    std::array<std::thread, 3> helpers;
    for (int i = 1; i < pieces; ++i) helpers[std::size_t(i - 1)] = std::thread(f, n * i / pieces, n * (i + 1) / pieces);
    f(0, n / pieces);
    for (auto& t : helpers)
        if (t.joinable()) t.join();
}
int step(float level) { return std::clamp(int(level * 255 + 0.5f), 0, 255); }
}  // namespace

void LcdEffects::draw(const In& in, std::vector<std::uint32_t>& out) {
    if (noise_.empty()) {
        noise_.resize(kNoise);                          // -1..1, mostly small
        for (int i = 0; i < kNoise; ++i)
            noise_[std::size_t(i)] = hash01(std::uint32_t(i * 3)) + hash01(std::uint32_t(i * 3 + 1)) + hash01(std::uint32_t(i * 3 + 2)) - 1.5f;
    }
    out.resize(std::size_t(in.w * in.scale) * std::size_t(in.h * in.scale));
    switch (in.shader) {
        case Shader::Vhs: vhs(in, out); break;
        case Shader::Film: film(in, out); break;
        case Shader::Tube: tube(in, out); break;
        case Shader::Comic:
        case Shader::Pencil: print(in, out); break;
        default: cells(in, out); break;
    }
}

// A video tape: soft brightness, colour that lags and bleeds at every edge, noise, lines that do not
// quite start at the same place, and now and then a band of bad tracking that wanders through.
void LcdEffects::vhs(const In& in, std::vector<std::uint32_t>& out) {
    const int ow = in.w * in.scale, oh = in.h * in.scale, k = in.scale;
    const float s = in.strength;
    const auto field = std::uint32_t(in.seconds * 30);  // new noise 30 times a second
    // The band: every eleven seconds, from the bottom to the top.
    const double cycle = in.seconds / 11;
    const auto round = std::uint32_t(cycle);
    const float band = 1.15f - 1.5f * float(cycle - std::floor(cycle)) / (0.45f + 0.25f * hash01(round));
    const int pad = 4 * k, reach = std::max(1, int(1.6f * float(k)));
    const float grain = 13.f * s, fringe = 0.85f * s;
    const int lag = std::max(1, int(std::lround((0.5f + 1.1f * s) * float(k))));
    in_pieces(oh, [&](int first, int end) {
    std::vector<float> row(std::size_t(ow + 2 * pad + 1)), sum(row.size() + 1);
    for (int Y = first; Y < end; ++Y) {
        const float v = float(Y) / float(oh);
        const std::uint32_t id = field * 4099u + std::uint32_t(Y);
        const float in_band = std::max(0.f, 1 - std::abs(v - band) / 0.045f);
        // How far the line slips, in LCD pixels: a slow sway, a shiver, the band, and the skewed last lines.
        float slip = s * (0.35f * std::sin(v * 7 + float(std::fmod(in.seconds, 1000.0)) * 1.3f) + 0.22f * (hash01(id) - 0.5f));
        slip += s * in_band * (2.4f * std::sin(v * 60 + float(field % 1000)) + 3.f * (hash01(id + 7) - 0.5f));
        const float last = std::max(0.f, (v - 0.978f) / 0.022f);
        slip += s * last * last * (3.5f + 2.5f * hash01(field));
        const float* line = &in.level[std::size_t(Y / k) * std::size_t(in.w)];
        const std::size_t n = row.size();
        for (std::size_t i = 0; i < n; ++i) {
            const float u = std::clamp((float(int(i) - pad) + 0.5f) / float(k) - 0.5f - slip, 0.f, float(in.w) - 1.001f);
            const int x = int(u);
            const float f = u - float(x);
            row[i] = line[x] + (line[x + 1] - line[x]) * f * f * (3 - 2 * f);
        }
        sum[0] = 0;
        for (std::size_t i = 0; i < n; ++i) sum[i + 1] = sum[i] + row[i];
        const float* dust = &noise_[hash(id + 1) % (kNoise / 2)];
        const float* blotch = &noise_[hash(id / 3 + 2) % (kNoise / 2)];
        const float lines = Y % k == k - 1 ? 1 - 0.13f * s : 1;
        const float snow = in_band * s * 60;
        std::uint32_t* o = &out[std::size_t(Y) * std::size_t(ow)];
        const float wide = 1.f / float(2 * reach + 1);
        for (int X = 0; X < ow; ++X) {
            const int i = X + pad;
            auto soft = [&](int at) { return (sum[std::size_t(at + reach + 1)] - sum[std::size_t(at - reach)]) * wide; };
            const float l = row[std::size_t(i)];
            // Red comes late and blue early, both smeared.
            const float r = l + (soft(i - lag) - l) * fringe, b = l + (soft(i + lag) - l) * fringe, g = l;
            const std::uint32_t cr = in.lut[std::size_t(step(r))], cg = in.lut[std::size_t(step(g))], cb = in.lut[std::size_t(step(b))];
            float n1 = dust[X] * grain;
            if (snow > 0 && dust[X] > 0.35f) n1 += snow;
            const float tone = blotch[X / (6 * k)] * grain * 0.55f;
            auto put = [&](std::uint32_t c, float add) { return std::uint32_t(std::clamp(float(c) * lines + add, 0.f, 255.f)); };
            o[X] = 0xFF000000u | put((cr >> 16) & 255, n1 + tone) << 16 | put((cg >> 8) & 255, n1 - tone * 0.4f) << 8 | put(cb & 255, n1 - tone * 0.6f);
        }
    }
    });
}

// An old film: sepia, grain, a picture that weaves a little in the gate, scratches, dust, dark corners.
void LcdEffects::film(const In& in, std::vector<std::uint32_t>& out) {
    static constexpr Stop kSepia[] = {{0, 0xFF1E1410}, {0.35f, 0xFF6A4C36}, {0.7f, 0xFFC09C72}, {1, 0xFFF6E8C8}};
    static const Table sepia = gradient(kSepia);
    const int ow = in.w * in.scale, oh = in.h * in.scale, k = in.scale;
    const float s = in.strength;
    Table tone{};
    for (std::size_t i = 0; i < 256; ++i) tone[i] = mix(in.lut[i], sepia[i], part(std::min(1.f, 0.35f + s)));
    const auto frame = std::uint32_t(in.seconds * 18);  // as fast as a silent film
    const float shift_x = s * 0.45f * std::sin(float(std::fmod(in.seconds, 1000.0)) * 2.1f) + s * 0.18f * (hash01(frame) - 0.5f);
    const float shift_y = s * 0.30f * std::sin(float(std::fmod(in.seconds, 1000.0)) * 1.3f + 1) + s * 0.25f * (hash01(frame + 9) - 0.5f);
    const float flicker = s * 5 * (hash01(frame / 2 + 50) - 0.5f);
    row_.resize(std::size_t(ow));                       // the darkening per column: vignette and scratches
    for (int X = 0; X < ow; ++X) {
        const float u = (float(X) + 0.5f) / float(ow) * 2 - 1;
        row_[std::size_t(X)] = -s * 62 * std::pow(std::abs(u), 3.2f);
    }
    for (std::uint32_t i = 0; i < 3; ++i) {
        const std::uint32_t life = frame / (7 + 5 * i) + i * 1000;      // each stays for about half a second
        if (hash01(life) > 0.34f) continue;
        const int x = int((hash01(life + 1) + 0.002f * std::sin(float(frame % 1000))) * float(ow));
        const float bright = s * (hash01(life + 2) < 0.6f ? 34.f : -40.f);
        for (int X = std::max(0, x); X < std::min(ow, x + 1 + k / 4); ++X) row_[std::size_t(X)] += bright;
    }
    const float grain = 20 * s;
    in_pieces(oh, [&](int first, int end) {
    for (int Y = first; Y < end; ++Y) {
        const float vy = std::clamp((float(Y) + 0.5f) / float(k) - 0.5f - shift_y, 0.f, float(in.h) - 1.001f);
        const int y = int(vy);
        const float fy = vy - float(y), gy = std::clamp((fy - 0.5f) * 1.8f + 0.5f, 0.f, 1.f);
        const float* a = &in.level[std::size_t(y) * std::size_t(in.w)];
        const float* b = a + in.w;
        const float v = (float(Y) + 0.5f) / float(oh) * 2 - 1, dark = flicker - s * 50 * std::pow(std::abs(v), 3.2f);
        const float* dust = &noise_[hash(frame * 977u + std::uint32_t(Y)) % (kNoise / 2)];
        std::uint32_t* o = &out[std::size_t(Y) * std::size_t(ow)];
        for (int X = 0; X < ow; ++X) {
            const float ux = std::clamp((float(X) + 0.5f) / float(k) - 0.5f - shift_x, 0.f, float(in.w) - 1.001f);
            const int x = int(ux);
            const float gx = std::clamp((ux - float(x) - 0.5f) * 1.8f + 0.5f, 0.f, 1.f);
            const float up = a[x] + (a[x + 1] - a[x]) * gx, low = b[x] + (b[x + 1] - b[x]) * gx;
            const std::uint32_t c = tone[std::size_t(step(up + (low - up) * gy))];
            const int add = int(dark + row_[std::size_t(X)] + dust[X] * grain);
            auto put = [&](std::uint32_t p) { return std::uint32_t(std::clamp(int(p) + add, 0, 255)); };
            o[X] = 0xFF000000u | put((c >> 16) & 255) << 16 | put((c >> 8) & 255) << 8 | put(c & 255);
        }
    }
    });
    // Dust and a hair, each on a single frame.
    for (std::uint32_t i = 0; i < 4; ++i) {
        const std::uint32_t id = frame * 31 + i;
        if (hash01(id) > 0.16f) continue;
        const float cx = hash01(id + 100) * float(ow), cy = hash01(id + 200) * float(oh), r = (0.5f + 0.9f * hash01(id + 300)) * float(k);
        const int w = part(0.75f * s);
        for (int Y = std::max(0, int(cy - r)); Y < std::min(oh, int(cy + r) + 1); ++Y)
            for (int X = std::max(0, int(cx - r)); X < std::min(ow, int(cx + r) + 1); ++X)
                if (std::hypot(float(X) - cx, (float(Y) - cy) * 1.4f) < r) {
                    std::uint32_t& p = out[std::size_t(Y) * std::size_t(ow) + std::size_t(X)];
                    p = mix(p, i % 2 ? 0xFFF8F0DCu : 0xFF1A120Eu, w);
                }
    }
}

// A TV with a curved tube: the picture bulges, lines glow, the corners are round and dark, and the
// glass catches a little light at the top left.
void LcdEffects::tube(const In& in, std::vector<std::uint32_t>& out) {
    const int ow = in.w * in.scale, oh = in.h * in.scale;
    const std::array<int, 4> want{in.w, in.h, in.scale, int(in.strength * 100)};
    if (bend_.size() != out.size() || bend_for_ != want) {
        bend_for_ = want;
        bend_.resize(out.size());
        const float s = in.strength, bulge = 0.010f + 0.045f * s, sigma = 0.62f - 0.34f * s;
        const float shape = float(oh) / float(ow);      // a tube bends less along its short side
        in_pieces(oh, [&](int first, int end) {
        for (int Y = first; Y < end; ++Y)
            for (int X = 0; X < ow; ++X) {
                const float u = (float(X) + 0.5f) / float(ow) * 2 - 1, v = (float(Y) + 0.5f) / float(oh) * 2 - 1;
                const float x = u * (1 + bulge * v * v), y = v * (1 + bulge * u * u / std::max(shape, 0.6f) * 0.9f);
                const float lx = (x * 0.5f + 0.5f) * float(in.w) - 0.5f, ly = (y * 0.5f + 0.5f) * float(in.h);
                const int x0 = std::clamp(int(std::floor(lx)), 0, in.w - 2), y0 = std::clamp(int(ly), 0, in.h - 1);
                const float f = std::clamp((lx - float(x0) - 0.5f) * 2.2f + 0.5f, 0.f, 1.f);
                const float beam = ly - float(y0) - 0.5f;
                float gain = std::exp(-beam * beam / (2 * sigma * sigma)) * (1.06f + 0.22f * s);
                gain *= 1 - s * 0.30f * ramp(0.25f, 1.9f, u * u + v * v);
                // Rounded edges of the glass, a pixel or two soft.
                const float corner = 0.075f * std::min(float(ow), float(oh)), hx = float(ow) / 2, hy = float(oh) / 2;
                const float qx = std::abs(x) * hx - (hx - corner), qy = std::abs(y) * hy - (hy - corner);
                const float edge = std::hypot(std::max(qx, 0.f), std::max(qy, 0.f)) + std::min(std::max(qx, qy), 0.f) - corner;
                const float inside = std::clamp(-edge / (0.35f * float(in.scale)), 0.f, 1.f);
                const float gx = u + 0.62f, gy = v + 0.70f, glare = std::exp(-(gx * gx * 5 + gy * gy * 14 + gx * gy * 6)) * 20 * s;
                bend_[std::size_t(Y) * std::size_t(ow) + std::size_t(X)] = {
                    std::uint32_t(y0 * in.w + x0), std::uint8_t(std::min(255, part(f))),
                    std::uint8_t(std::clamp(gain * inside * 128, 0.f, 255.f)), std::uint8_t(glare * inside), 0};
            }
        });
    }
    std::vector<std::uint32_t> src(in.level.size());
    for (std::size_t i = 0; i < src.size(); ++i) src[i] = in.lut[std::size_t(step(in.level[i]))];
    in_pieces(int(out.size()), [&](int first, int end) {
        for (int i = first; i < end; ++i) {
            const Bend& b = bend_[std::size_t(i)];
            const std::uint32_t c = mix(src[b.at], src[b.at + 1], b.weight);
            auto put = [&](std::uint32_t p) { return std::min<std::uint32_t>(255, (p * b.gain >> 7) + b.glare); };
            out[std::size_t(i)] = 0xFF000000u | put((c >> 16) & 255) << 16 | put((c >> 8) & 255) << 8 | put(c & 255);
        }
    });
}

// Ink on paper.  A repeating pattern says from which darkness on each output pixel takes ink: round
// dots along the diagonals (comic), or pencil strokes one way and, in the dark, the other way too.
void LcdEffects::make_screen(Shader s, int scale) {
    if (screen_for_ == s && screen_scale_ == scale) return;
    screen_for_ = s;
    screen_scale_ = scale;
    const bool dots = s == Shader::Comic;
    const int period = std::max(4, int(std::lround(float(scale) * (dots ? 1.5f : 1.25f))));
    screen_size_ = dots ? period : period * 40;
    screen_.resize(std::size_t(screen_size_) * std::size_t(screen_size_));
    // Soft patches, `n` across the pattern, which repeat with it.
    auto patch = [&](int x, int y, int n) {
        const float u = float(x) / float(screen_size_) * float(n), v = float(y) / float(screen_size_) * float(n);
        const int ix = int(u), iy = int(v);
        const float fx = ramp(0, 1, u - float(ix)), fy = ramp(0, 1, v - float(iy));
        auto at = [&](int i, int j) { return hash01(std::uint32_t((iy + j) % n * n + (ix + i) % n + n * 1000)); };
        return (at(0, 0) * (1 - fx) + at(1, 0) * fx) * (1 - fy) + (at(0, 1) * (1 - fx) + at(1, 1) * fx) * fy;
    };
    for (int y = 0; y < screen_size_; ++y)
        for (int x = 0; x < screen_size_; ++x) {
            float t;
            if (dots) {
                const float a = float(x + y) / float(period) * kTurn, b = float(x - y) / float(period) * kTurn;
                t = 0.5f - 0.25f * (std::cos(a) + std::cos(b));
                t = 0.08f + 0.80f * t;
            } else {
                // Strokes that sway a little and press unevenly; everything repeats with the pattern.
                const float size = float(screen_size_), fx = float(x) / size * kTurn, fy = float(y) / size * kTurn;
                const float sway = 0.45f * patch(x, y, 5) + 0.15f * std::sin(fx + 1.2f * std::sin(fy));
                const float a = float(x + y) / float(period) + sway, b = float(x - 2 * y) / float(period) * 0.5f + sway * 0.8f;
                const float one = std::abs(a - std::floor(a) - 0.5f) * 2, two = std::abs(b - std::floor(b) - 0.5f) * 2;
                const float press = 0.16f * (patch(x, y, 9) - 0.5f) + 0.12f * (patch(x, y, 23) - 0.5f);
                const float tooth = (hash01(std::uint32_t(y * screen_size_ + x)) - 0.5f) * 0.24f;       // the paper's grain
                t = std::min(0.18f + 0.66f * one + press, 0.50f + 0.55f * two + press) + tooth;
                t = std::min(t, 0.86f + tooth * 0.3f);
            }
            screen_[std::size_t(y) * std::size_t(screen_size_) + std::size_t(x)] = std::uint8_t(std::clamp(t * 63, 1.f, 63.f));
        }
}

void LcdEffects::print(const In& in, std::vector<std::uint32_t>& out) {
    make_screen(in.shader, in.scale);
    const int k = in.scale, ow = in.w * k;
    const bool comic = in.shader == Shader::Comic;
    const float s = in.strength;
    // By threshold and darkness, the colour that comes out.
    std::vector<std::uint32_t> ink(64 * 256);
    for (int t = 0; t < 64; ++t)
        for (int d = 0; d < 256; ++d) {
            const float level = float(d) / 255, at = float(t) / 63, soft = comic ? 0.10f : 0.26f;
            std::uint32_t c;
            if (comic) {
                // A blue plate for the greys, a black one for the darks, on yellowed paper.
                c = mix(0xFFF8F0DA, 0xFF5E9CC8, part(ramp(-soft, soft, level * 0.98f - at)));
                c = mix(c, 0xFF1C1A2C, part(ramp(-soft, soft, (level - 0.42f) * 1.9f - at)));
            } else {
                const float grain = (at - 0.5f) * 0.05f;
                c = mix(0xFFF4F0E6, 0xFFD8D2C6, part(0.2f + grain));
                c = mix(c, 0xFF6C6A72, part(ramp(0.12f, 0.8f, level) * 0.55f));                     // smudged under the strokes
                c = mix(c, 0xFF2E2D36, part(0.88f * ramp(-soft, soft, level - at) * (0.45f + 0.55f * level)));
            }
            ink[std::size_t(t * 256 + d)] = mix(in.lut[std::size_t(d)], c, part(std::min(1.f, 0.25f + s * 0.85f)));
        }
    std::vector<int> dark(static_cast<std::size_t>(in.w));
    for (int y = 0; y < in.h; ++y) {
        for (int x = 0; x < in.w; ++x) dark[std::size_t(x)] = step(in.level[std::size_t(y) * std::size_t(in.w) + std::size_t(x)]);
        for (int dy = 0; dy < k; ++dy) {
            const int Y = y * k + dy;
            const std::uint8_t* scr = &screen_[std::size_t(Y % screen_size_) * std::size_t(screen_size_)];
            std::uint32_t* o = &out[std::size_t(Y) * std::size_t(ow)];
            int sx = 0;
            for (int x = 0; x < in.w; ++x) {
                const std::uint32_t* by = &ink[std::size_t(dark[std::size_t(x)])];
                for (int dx = 0; dx < k; ++dx) {
                    *o++ = by[scr[sx] * 256];
                    if (++sx == screen_size_) sx = 0;
                }
            }
        }
    }
}

// Every LCD pixel as a thing: a small glazed tile in mortar, or a cross of thread on cloth.
void LcdEffects::make_cells(Shader s, int scale, float strength) {
    const std::array<int, 3> want{int(s), scale, int(strength * 100)};
    if (touch_for_ == want) return;
    touch_for_ = want;
    touch_.assign(std::size_t(4 * scale * scale), {0, 0});
    constexpr int kFine = 4;
    for (int variant = 0; variant < 4; ++variant)
        for (int y = 0; y < scale; ++y)
            for (int x = 0; x < scale; ++x) {
                float light = 0, dark = 0, ground = 0;  // shares of the pixel, averaged over fine points
                for (int f = 0; f < kFine * kFine; ++f) {
                    const float u = (float(x) + (float(f % kFine) + 0.5f) / kFine) / float(scale) * 2 - 1;
                    const float v = (float(y) + (float(f / kFine) + 0.5f) / kFine) / float(scale) * 2 - 1;
                    if (s == Shader::Mosaic) {
                        // Tiles sit a little askew, each its own way.
                        const float turn = (float(variant) - 1.5f) * 0.045f, a = u + v * turn, b = v - u * turn;
                        const float d = std::pow(std::pow(std::abs(a), 6.f) + std::pow(std::abs(b), 6.f), 1 / 6.f);
                        if (d > 0.88f) { ground += 1; continue; }
                        const float rim = ramp(0.60f, 0.86f, d), side = std::clamp((-a - b) * 1.2f, -1.f, 1.f);
                        light += std::max(0.f, side) * rim * 0.62f + 0.30f * ramp(0.42f, 0.1f, std::hypot(a + 0.38f, b + 0.42f));
                        dark += std::max(0.f, -side) * rim * 0.50f + 0.05f * float(variant);
                    } else {
                        // Two threads, the one over the other; twisted, so lit along the middle.
                        const float over = std::abs(u + v) / 1.414f, under = std::abs(u - v) / 1.414f;
                        const float along = (u - v) / 1.414f, across = (u + v) / 1.414f;
                        const float len = 0.92f, thick = 0.29f;
                        const bool top = over < thick && std::abs(along) < len * 1.3f, low = under < thick && std::abs(across) < len * 1.3f;
                        if (!top && !low) {
                            ground += 1;
                            continue;
                        }
                        const float d = (top ? over : under) / thick, run = top ? along : across;
                        light += 0.30f * (1 - d * d) + 0.10f * std::max(0.f, std::sin(run * 13 + d * 3 + float(variant)));
                        dark += 0.30f * d * d * d + (top ? 0 : 0.35f * ramp(thick * 1.9f, thick, over));
                    }
                }
                constexpr float n = kFine * kFine;
                light = light / n * strength * 1.3f; dark = dark / n * strength * 1.3f; ground /= n;
                ground *= s == Shader::Mosaic ? std::min(1.f, 0.25f + strength) : 0.30f + 0.25f * strength;
                // Fold the three into one colour and its share.
                const std::uint32_t base = s == Shader::Mosaic ? 0xFF6E6878u : (x + y) % 2 ? 0xFF9A8E78u : 0xFF7E7260u;
                const float sum = std::min(1.f, light + dark + ground), total = std::max(light + dark + ground, 1e-4f);
                auto channel = [&](int shift) { return std::uint32_t((light * 255 + ground * float((base >> shift) & 255)) / total); };
                touch_[std::size_t((variant * scale + y) * scale + x)] = {0xFF000000u | channel(16) << 16 | channel(8) << 8 | channel(0), part(sum)};
            }
}

void LcdEffects::cells(const In& in, std::vector<std::uint32_t>& out) {
    make_cells(in.shader, in.scale, in.strength);
    const int k = in.scale, ow = in.w * k;
    for (int y = 0; y < in.h; ++y)
        for (int x = 0; x < in.w; ++x) {
            const std::uint32_t c = in.lut[std::size_t(step(in.level[std::size_t(y) * std::size_t(in.w) + std::size_t(x)]))];
            const Touch* t = &touch_[std::size_t(hash(std::uint32_t(y * 1024 + x)) % 4) * std::size_t(k * k)];
            for (int dy = 0; dy < k; ++dy, t += k) {
                std::uint32_t* o = &out[std::size_t(y * k + dy) * std::size_t(ow) + std::size_t(x * k)];
                for (int dx = 0; dx < k; ++dx) o[dx] = mix(c, t[dx].colour, t[dx].weight);
            }
        }
}

// The stage at night: indigo shadows, moon-coloured light, and a soft shine around what is bright.
void LcdEffects::moonlight(const std::vector<float>& level, int w, int h, float strength, const Table& lut, std::vector<std::uint32_t>& pic) {
    static constexpr Stop kNight[] = {{0, 0xFF0A0A26}, {0.3f, 0xFF2C2A6A}, {0.6f, 0xFF6464B4}, {0.85f, 0xFFB8B4DC}, {1, 0xFFFFF0C4}};
    static const Table night = gradient(kNight);
    // Light blurred twice by a box of nine: across, then down.
    std::vector<float> glow(level.size()), pass(level.size());
    for (std::size_t i = 0; i < level.size(); ++i) glow[i] = ramp(0.45f, 1, 1 - level[i]);
    constexpr int kReach = 4;
    auto blur = [&](const std::vector<float>& from, std::vector<float>& to, int lines, int length, int step_line, int step_at) {
        for (int l = 0; l < lines; ++l) {
            auto at = [&](int i) { return std::size_t(l * step_line + std::clamp(i, 0, length - 1) * step_at); };
            float sum = 0;
            for (int i = -kReach; i <= kReach; ++i) sum += from[at(i)];
            for (int i = 0; i < length; ++i) {
                to[at(i)] = sum / (2 * kReach + 1);
                sum += from[at(i + kReach + 1)] - from[at(i - kReach)];
            }
        }
    };
    for (int i = 0; i < 2; ++i) { blur(glow, pass, h, w, w, 1); blur(pass, glow, w, h, 1, w); }
    const int share = part(std::min(1.f, 0.3f + strength * 1.1f));
    for (std::size_t i = 0; i < level.size(); ++i) {
        const auto d = std::size_t(step(level[i]));
        pic[i] = mix(mix(lut[d], night[d], share), 0xFFFFE6B0u, part(0.24f * strength * glow[i]));
    }
}

}  // namespace mmr
