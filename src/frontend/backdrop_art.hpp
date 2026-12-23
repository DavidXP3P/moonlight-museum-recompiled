// The pictures the animated backgrounds are made of, computed once (no image files, nothing from
// the game): skies, stars, the moon, a turning dream stone, clouds, a museum wall.
#pragma once

#include <cstdint>
#include <vector>

namespace mmr::art {

/// ARGB, straight alpha.
struct Picture {
    int w = 0, h = 0;
    std::vector<std::uint32_t> px;
    Picture() = default;
    Picture(int width, int height) : w(width), h(height), px(std::size_t(width) * std::size_t(height)) {}
    std::uint32_t& at(int x, int y) { return px[std::size_t(y) * std::size_t(w) + std::size_t(x)]; }
};

/// A fixed random number 0..1 for things placed once: the n-th of thing i.
float chance(std::uint32_t i, std::uint32_t n);

// Whole-window skies.  `horizon` 0..1 is where the sea starts.
Picture night_sky(int w, int h);
Picture stone_deep(int w, int h);
Picture cloud_sky(int w, int h);
Picture sea(int w, int h);
constexpr float kHorizon = 0.62f;
Picture museum_wall(int w, int h);
constexpr float kDado = 0.80f;                  // the wall's wooden panels start here

// Sprites.
Picture dot(int size);                          // a star: a bright point with a halo
Picture sparkle(int size);                      // a four-pointed star
Picture glow(int size);                         // a wide soft light
Picture streak(int w, int h);                   // a shooting star, head on the right
Picture moon(int size);                         // the crescent of the logo
Picture edge(int size);                         // a shadow falling off to the right, 1 pixel high

/// The dream stone (a six-sided double pyramid) at kStoneTurns steps of a sixth of a turn, side by
/// side in rows of eight cells: its body in white to be tinted, and the light on it.
constexpr int kStoneTurns = 32;
struct Stone { Picture body, light; };
Stone stone(int cell);
Picture half(const Picture& p);                 // half the size, averaged

/// A bank of puffy clouds that repeats sideways, lit from above, open at the top.
Picture clouds(int w, int h, std::uint32_t seed);

}  // namespace mmr::art
