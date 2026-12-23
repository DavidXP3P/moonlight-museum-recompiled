#include "backdrop_art.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace mmr::art {

namespace {
constexpr float kPi = std::numbers::pi_v<float>;

struct V3 {
    float x = 0, y = 0, z = 0;
    V3 operator+(V3 o) const { return {x + o.x, y + o.y, z + o.z}; }
    V3 operator-(V3 o) const { return {x - o.x, y - o.y, z - o.z}; }
    V3 operator*(float k) const { return {x * k, y * k, z * k}; }
};
float dot3(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 unit(V3 a) { return a * (1 / std::sqrt(dot3(a, a))); }
V3 mix(V3 a, V3 b, float t) { return a + (b - a) * t; }
float ramp(float a, float b, float v) {                              // smoothstep
    const float t = std::clamp((v - a) / (b - a), 0.f, 1.f);
    return t * t * (3 - 2 * t);
}

std::uint32_t hash(std::uint32_t x) {
    x ^= x >> 16; x *= 0x7FEB352Du;
    x ^= x >> 15; x *= 0x846CA68Bu;
    return x ^ x >> 16;
}
float hash01(int x, int y, std::uint32_t seed) {
    return float(hash(std::uint32_t(x) * 0x9E3779B1u ^ hash(std::uint32_t(y) + seed * 0x51ED27u)) >> 8) / 16777216.f;
}

/// Smooth noise 0..1 that repeats every `period` cells sideways (0: never).
float noise(float x, float y, int period, std::uint32_t seed) {
    const int ix = int(std::floor(x)), iy = int(std::floor(y));
    const float fx = x - float(ix), fy = y - float(iy);
    const float ux = fx * fx * (3 - 2 * fx), uy = fy * fy * (3 - 2 * fy);
    auto wrap = [&](int v) { return period ? ((v % period) + period) % period : v; };
    const float a = hash01(wrap(ix), iy, seed), b = hash01(wrap(ix + 1), iy, seed);
    const float c = hash01(wrap(ix), iy + 1, seed), d = hash01(wrap(ix + 1), iy + 1, seed);
    return (a + (b - a) * ux) * (1 - uy) + (c + (d - c) * ux) * uy;
}
float clouded(float x, float y, int period, std::uint32_t seed, int octaves = 5) {
    float sum = 0, size = 0.5f;
    for (int i = 0; i < octaves; ++i) {
        sum += size * noise(x, y, period, seed + std::uint32_t(i));
        x *= 2; y *= 2; period *= 2; size *= 0.5f;
    }
    return sum;
}

std::uint32_t argb(V3 c, float alpha = 1) {
    auto u = [](float v) { return std::uint32_t(std::clamp(v, 0.f, 255.f) + 0.5f); };
    return u(alpha * 255) << 24 | u(c.x) << 16 | u(c.y) << 8 | u(c.z);
}
/// Opaque, with half a step of noise so that dark gradients show no bands.
std::uint32_t dithered(V3 c, int x, int y) {
    const float n = hash01(x, y, 77) + hash01(x, y, 78) - 1;
    return argb(c + V3{n, n, n});
}
constexpr V3 kWhite{255, 255, 255};
// The menu's night (sdl2_platform.cpp) a little darker: it surrounds a picture.
constexpr V3 kTop{34, 27, 78}, kBottom{9, 10, 34};

float disc(float x, float y, float cx, float cy, float r, float soft) {
    return std::clamp((r - std::hypot(x - cx, y - cy)) / soft + 0.5f, 0.f, 1.f);
}
}  // namespace

float chance(std::uint32_t i, std::uint32_t n) { return hash01(int(i), int(n), 4242); }

Picture night_sky(int w, int h) {
    Picture p(w, h);
    const float u = 1.f / float(std::max(h, 1));
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float fx = float(x) * u, fy = float(y) * u;
            V3 c = mix(kTop, kBottom, fy);
            // The Milky Way, a ragged band from the lower left to the upper right.
            const float off = (fx - 0.5f * float(w) * u) * 0.42f + (fy - 0.5f);
            const float band = std::exp(-off * off * 14);
            const float n = clouded(fx * 3 + 7, fy * 3, 0, 11), dark = clouded(fx * 5, fy * 5 + 3, 0, 31);
            const float m = band * ramp(0.32f, 0.75f, n);
            c = c + V3{46, 38, 84} * m;
            c = c + V3{14, 30, 44} * (band * ramp(0.4f, 0.8f, clouded(fx * 2, fy * 2 + 9, 0, 51)));
            c = c * (1 - 0.35f * band * ramp(0.5f, 0.75f, dark));
            // Star dust, thicker in the band.
            const float r = hash01(x, y, 5);
            if (r > 0.9985f - 0.002f * m) c = c + V3{150, 150, 190} * (hash01(x, y, 6) * 0.7f);
            p.at(x, y) = dithered(c, x, y);
        }
    return p;
}

Picture stone_deep(int w, int h) {
    Picture p(w, h);
    const float u = 1.f / float(std::max(h, 1));
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float fx = float(x) * u, fy = float(y) * u;
            V3 c = mix({20, 20, 62}, {7, 20, 36}, fy);
            c = c + V3{4, 34, 38} * ramp(0.35f, 0.85f, clouded(fx * 1.6f, fy * 1.6f, 0, 71, 4));
            c = c + V3{30, 10, 46} * ramp(0.4f, 0.85f, clouded(fx * 1.3f + 5, fy * 1.3f, 0, 91, 4));
            // Shafts of light from above.
            const float ray = noise((fx * 1.2f - fy * 0.5f) * 5, 0.5f, 0, 17);
            c = c + V3{16, 26, 40} * (ramp(0.55f, 0.95f, ray) * (1 - fy));
            p.at(x, y) = dithered(c, x, y);
        }
    return p;
}

Picture cloud_sky(int w, int h) {
    Picture p(w, h);
    for (int y = 0; y < h; ++y) {
        const float fy = float(y) / float(std::max(h, 1));
        const V3 c = fy < 0.7f ? mix({24, 22, 66}, {58, 50, 112}, ramp(0, 0.7f, fy)) : mix({58, 50, 112}, {26, 24, 66}, ramp(0.7f, 1, fy));
        for (int x = 0; x < w; ++x) {
            V3 d = c;
            if (fy < 0.5f && hash01(x, y, 5) > 0.9992f) d = d + V3{130, 130, 160} * (hash01(x, y, 6) * (1 - 2 * fy));
            p.at(x, y) = dithered(d, x, y);
        }
    }
    return p;
}

Picture sea(int w, int h) {
    Picture p(w, h);
    const float u = 1.f / float(std::max(h, 1));
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float fx = float(x) * u, fy = float(y) * u;
            V3 c;
            if (fy < kHorizon) {
                const float t = fy / kHorizon;
                c = mix({18, 18, 56}, {52, 58, 112}, t * t);
                const float n = ramp(0.45f, 0.8f, clouded(fx * 1.5f, fy * 7, 0, 23));     // long thin clouds
                c = c + V3{22, 20, 34} * (n * ramp(0.2f, 0.9f, t));
                if (hash01(x, y, 5) > 0.9988f) c = c + V3{150, 150, 180} * (hash01(x, y, 6) * (1 - t));
            } else {
                const float t = (fy - kHorizon) / (1 - kHorizon);
                c = mix({34, 42, 92}, {6, 9, 32}, std::sqrt(t));
                // Swell: long streaks that grow towards the front.
                const float n = noise(fx * (30 - 22 * t), (fy - kHorizon) * (260 - 190 * t), 0, 41);
                c = c * (0.86f + 0.28f * n);
            }
            p.at(x, y) = dithered(c, x, y);
        }
    return p;
}

Picture museum_wall(int w, int h) {
    Picture p(w, h);
    const float u = 1.f / float(std::max(h, 1));
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float fx = (float(x) - 0.5f * float(w)) * u, fy = float(y) * u;
            V3 c;
            if (fy < kDado) {
                // Wallpaper: broad stripes with a woven ornament of leaves and stars.
                const float sx = fx * 9, sy = fy * 9;
                const float stripe = ramp(-0.15f, 0.15f, std::sin(sx * kPi));
                const float shift = std::floor(sx) - 2 * std::floor(sx / 2);
                const float mx = sx - std::floor(sx) - 0.5f, my = sy + shift * 0.5f - std::floor(sy + shift * 0.5f) - 0.5f;
                const float a = std::atan2(my, mx), r = std::hypot(mx, my * 0.8f);
                const float petal = 0.2f + 0.13f * std::cos(4 * a) + 0.04f * std::cos(8 * a);
                const float leaf = std::clamp((petal - r) * 26, 0.f, 1.f) - 0.75f * std::clamp((petal * 0.55f - r) * 26, 0.f, 1.f);
                c = mix({40, 26, 66}, {47, 31, 76}, stripe) + V3{17, 12, 22} * leaf;
                c = c * (0.62f + 0.38f * std::exp(-(fy - 0.36f) * (fy - 0.36f) * 7));        // light from above
            } else {
                // Panelled wood below a rail.
                const float t = (fy - kDado) / (1 - kDado);
                const float grain = clouded(fx * 5, fy * 46, 0, 61, 4);
                c = mix({44, 26, 30}, {60, 37, 36}, grain) * (0.85f - 0.4f * t);
                const float bx = fx * 3.2f - std::floor(fx * 3.2f) - 0.5f;
                const float d = std::max(std::abs(bx) - 0.40f, (std::abs(t - 0.58f) - 0.30f) * 0.45f);   // a sunk panel
                if (std::abs(d) < 0.012f) c = c * (bx + (t - 0.58f) > 0 ? 1.7f : 0.45f);
                else if (d < 0) c = c * 0.86f;
                if (t < 0.13f) c = V3{84, 56, 46} * (0.6f + 0.6f * std::sin(t / 0.13f * kPi));
            }
            p.at(x, y) = dithered(c, x, y);
        }
    return p;
}

Picture dot(int size) {
    Picture p(size, size);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const float r = std::hypot(float(x) + 0.5f - float(size) / 2, float(y) + 0.5f - float(size) / 2) / (float(size) / 2);
            const float a = ramp(0.34f, 0.12f, r) * 0.95f + 0.30f * std::pow(std::max(0.f, 1 - r), 2.5f);
            p.at(x, y) = argb(kWhite, std::min(a, 1.f));
        }
    return p;
}

Picture sparkle(int size) {
    Picture p(size, size);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            float a = 0;
            for (int s = 0; s < 9; ++s) {
                const float fx = std::abs((float(x) + (float(s % 3) + 0.5f) / 3) / float(size) * 2 - 1);
                const float fy = std::abs((float(y) + (float(s / 3) + 0.5f) / 3) / float(size) * 2 - 1);
                a += std::pow(fx / 0.94f, 0.5f) + std::pow(fy / 0.94f, 0.5f) < 1 ? 1 / 9.f : 0;   // an astroid
            }
            const float r = std::hypot(float(x) + 0.5f - float(size) / 2, float(y) + 0.5f - float(size) / 2) / (float(size) / 2);
            a += 0.22f * std::pow(std::max(0.f, 1 - r), 3.f);
            p.at(x, y) = argb({255, 246, 214}, std::min(a, 1.f));
        }
    return p;
}

Picture glow(int size) {
    Picture p(size, size);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const float r = std::hypot(float(x) + 0.5f - float(size) / 2, float(y) + 0.5f - float(size) / 2) / (float(size) / 2);
            const float a = std::pow(ramp(1, 0, r), 2.f) * 255 + hash01(x, y, 9) - 0.5f;
            p.at(x, y) = argb(kWhite, r < 1 ? std::clamp(a, 0.f, 255.f) / 255 : 0);
        }
    return p;
}

Picture streak(int w, int h) {
    Picture p(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float t = (float(x) + 0.5f) / float(w), v = std::abs((float(y) + 0.5f) / float(h) * 2 - 1);
            const float wide = 0.12f + 0.6f * t;
            const float a = t * t * std::max(0.f, 1 - v / wide) * ramp(1, 0.93f, t);
            p.at(x, y) = argb({240, 240, 255}, a);
        }
    return p;
}

Picture moon(int size) {
    // The logo's crescent: a disc of 330 with a disc of 272 cut out, up and to the right.
    Picture p(size, size);
    const float k = 700.f / float(size);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const float fx = (float(x) + 0.5f) * k, fy = (float(y) + 0.5f) * k;
            const float a = disc(fx, fy, 350, 350, 330, k) * (1 - disc(fx, fy, 500, 280, 272, k));
            const float t = std::clamp((fx + fy) / 1300, 0.f, 1.f);
            V3 c = t < 0.5f ? mix({255, 243, 200}, {248, 214, 118}, t * 2) : mix({248, 214, 118}, {224, 160, 62}, t * 2 - 1);
            c = c * (0.94f + 0.12f * clouded(fx / 90, fy / 90, 0, 3, 3));
            p.at(x, y) = argb(c, a);
        }
    return p;
}

Picture edge(int size) {
    Picture p(size, 1);
    for (int x = 0; x < size; ++x) {
        const float t = (float(x) + 0.5f) / float(size);
        p.at(x, 0) = argb({}, (1 - t) * (1 - t) * (1 - t));
    }
    return p;
}

Stone stone(int cell) {
    constexpr int kColumns = 8, kFine = 3;
    Stone s{Picture(cell * kColumns, cell * (kStoneTurns / kColumns)), Picture(cell * kColumns, cell * (kStoneTurns / kColumns))};
    // Half height 1, half width 0.63 as in the logo; seen from a little above.
    constexpr float kWide = 0.63f, kFill = 0.95f, kTilt = 0.16f;
    const float inner = kWide * std::cos(kPi / 6), len = std::sqrt(1 + inner * inner);
    const V3 light = unit({-0.55f, 0.75f, 0.65f}), back = unit({0.45f, -0.3f, 0.8f});
    for (int turn = 0; turn < kStoneTurns; ++turn) {
        std::array<V3, 12> face;                                    // outward; every plane is inner / len from the middle
        for (int i = 0; i < 6; ++i) {
            const float a = (float(i) + float(turn) / kStoneTurns) * kPi / 3;
            for (int up = 0; up < 2; ++up) {
                V3 n = V3{std::cos(a), (up ? 1.f : -1.f) * inner, std::sin(a)} * (1 / len);
                face[std::size_t(i * 2 + up)] = {n.x, n.y * std::cos(kTilt) - n.z * std::sin(kTilt), n.y * std::sin(kTilt) + n.z * std::cos(kTilt)};
            }
        }
        const float reach = inner / len;
        for (int y = 0; y < cell; ++y)
            for (int x = 0; x < cell; ++x) {
                float body = 0, shine = 0;
                int hits = 0;
                for (int k = 0; k < kFine * kFine; ++k) {
                    const V3 o{((float(x) + (float(k % kFine) + 0.5f) / kFine) / float(cell) * 2 - 1) / kFill,
                               -((float(y) + (float(k / kFine) + 0.5f) / kFine) / float(cell) * 2 - 1) / kFill, 2};
                    // Where a ray enters and which face it meets; `next` is the second nearest, for edges.
                    auto pass = [&](V3 from, V3 dir, float& in, int& f_in, float& next, float& out, int& f_out) {
                        in = next = -100; out = 100; f_in = f_out = 0;
                        for (int i = 0; i < 12; ++i) {
                            const V3 n = face[std::size_t(i)];
                            const float speed = dot3(n, dir), gap = reach - dot3(n, from);
                            if (std::abs(speed) < 1e-5f) { if (gap < 0) out = -200; continue; }
                            const float t = gap / speed;
                            if (speed < 0) {
                                if (t > in) { next = in; in = t; f_in = i; } else next = std::max(next, t);
                            } else if (t < out) { out = t; f_out = i; }
                        }
                    };
                    float in, next, out;
                    int f_in, f_out;
                    const V3 ray{0, 0, -1};
                    pass(o, ray, in, f_in, next, out, f_out);
                    if (in >= out) continue;
                    ++hits;
                    const V3 n = face[std::size_t(f_in)], at = o + ray * in;
                    // On into the stone, bent, to the face behind: its light shows through.
                    const float cosi = -dot3(n, ray), eta = 1 / 1.7f;
                    const V3 bent = unit(ray * eta + n * (eta * cosi - std::sqrt(1 - eta * eta * (1 - cosi * cosi))));
                    float in2, next2, out2;
                    int f2, behind;
                    pass(at + bent * 0.001f, bent, in2, f2, next2, out2, behind);
                    const float lit = std::max(0.f, dot3(n, light)), through = 0.5f + 0.5f * dot3(face[std::size_t(behind)], back * -1);
                    body += 0.24f + 0.42f * lit + 0.42f * through * through * through;
                    const V3 mirror = ray + n * (2 * cosi);
                    shine += 0.75f * std::pow(std::max(0.f, dot3(mirror, light)), 14.f) + 0.22f * std::max(0.f, 1 - (in - next) * 22) + 0.10f * (1 - cosi);
                }
                const int px = (turn % kColumns) * cell + x, py = turn / kColumns * cell + y;
                const float cover = float(hits) / (kFine * kFine), v = hits ? body / float(hits) * 255 : 150;
                s.body.at(px, py) = argb({v, v, v}, cover * 0.94f);
                s.light.at(px, py) = argb(kWhite, std::min(1.f, shine / (kFine * kFine)));
            }
    }
    return s;
}

Picture half(const Picture& p) {
    Picture o(p.w / 2, p.h / 2);
    for (int y = 0; y < o.h; ++y)
        for (int x = 0; x < o.w; ++x) {
            float a = 0;
            V3 c;
            for (int k = 0; k < 4; ++k) {
                const std::uint32_t v = p.px[std::size_t(2 * y + k / 2) * std::size_t(p.w) + std::size_t(2 * x + k % 2)];
                const float va = float(v >> 24) / 255 + 0.001f;
                c = c + V3{float(v >> 16 & 255), float(v >> 8 & 255), float(v & 255)} * va;
                a += va;
            }
            o.at(x, y) = argb(c * (1 / a), std::max(0.f, a / 4 - 0.001f));
        }
    return o;
}

Picture clouds(int w, int h, std::uint32_t seed) {
    // Heaped puffs, the far and high ones first, each a ball lit from above.
    std::vector<float> shade(std::size_t(w) * std::size_t(h)), cover(shade.size());
    constexpr int kRows = 7, kPuffs = 22;
    for (int row = 0; row < kRows; ++row)
        for (int i = 0; i < kPuffs; ++i) {
            const std::uint32_t id = seed * 1000 + std::uint32_t(row * kPuffs + i);
            const float t = float(row) / (kRows - 1);
            const float cx = (float(i) + chance(id, 0) * 0.9f) / kPuffs * float(w);
            const float hill = noise(cx / float(w) * 5, 0.5f, 5, seed + 40);
            const float r = float(h) * (0.10f + 0.13f * chance(id, 1) + 0.05f * t);
            const float cy = float(h) * (0.62f - 0.42f * hill * (1 - 0.6f * t) + 0.55f * t + 0.10f * chance(id, 2));
            for (int y = std::max(0, int(cy - r)); y < std::min(h, int(cy + r) + 1); ++y)
                for (int x = int(cx - r); x <= int(cx + r); ++x) {
                    const float dx = (float(x) - cx) / r, dy = (float(y) - cy) / r;
                    const float d = std::sqrt(dx * dx + dy * dy) + 0.16f * (clouded(float(x + w) / 26, float(y) / 26, 0, seed + 9, 3) - 0.45f);
                    const float a = ramp(1, 0.86f, d);
                    if (a <= 0) continue;
                    const float top = 0.5f - 0.5f * dy - 0.18f * dx;                     // 1 at the lit side
                    const float v = 0.30f + 0.70f * ramp(0.05f, 1.05f, top) - 0.16f * t;
                    const std::size_t at = std::size_t(y) * std::size_t(w) + std::size_t((x % w + w) % w);
                    shade[at] += (v - shade[at]) * a;
                    cover[at] += (1 - cover[at]) * a;
                }
        }
    Picture p(w, h);
    for (std::size_t i = 0; i < p.px.size(); ++i) {
        const float v = shade[i] / std::max(cover[i], 0.01f) * 255;
        p.px[i] = cover[i] > 0 ? argb({v, v, v}, cover[i]) : 0x00A0A0A0;
    }
    return p;
}

}  // namespace mmr::art
