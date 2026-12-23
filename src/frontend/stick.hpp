// The left stick as a D-pad.  A stick is not one: let go, it springs back past its centre for a
// moment, which read as a tap the other way and turned Klonoa round; pushed sideways it is rarely
// quite level, which added Up or Down.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>

#include "../formats/game_state.hpp"

namespace mmr {

class Stick {
public:
    static constexpr int kFull = 32767;
    static constexpr int kDeadZone = 35;                     // % of the way, unless set otherwise
    static constexpr int kFirm = 24000;                      // far enough to mean it at once
    static constexpr std::uint32_t kSpringMs = 80;           // how long letting go may swing
    static constexpr double kDiagonal = 0.4142;              // tan 22.5 deg: eight equal directions

    /// The directions (fmt::input) for a reading of the stick at a time in ms.  The dead zone (%)
    /// is a circle: slanted, each axis alone never gets past 71 %.
    std::uint16_t update(int x, int y, std::uint32_t now, int dead_zone = kDeadZone) {
        const int ax = std::abs(x), ay = std::abs(y);
        const int press = kFull * dead_zone / 100, way = int(std::hypot(double(x), double(y)));
        const Push push{way > press, way < press * 3 / 4, way > std::max(kFirm, (press + kFull) / 2)};
        const int sx = axis(0, ay * kDiagonal > ax ? 0 : x, push, now), sy = axis(1, ax * kDiagonal > ay ? 0 : y, push, now);
        return std::uint16_t((sx < 0 ? fmt::input::Left : sx > 0 ? fmt::input::Right : 0) |
                             (sy < 0 ? fmt::input::Up : sy > 0 ? fmt::input::Down : 0));
    }

private:
    struct Push { bool starts, ends, firm; };                // how far the stick is out
    struct Axis {
        int held = 0, left = 0;                              // -1, 0, 1: the direction now, the last one let go
        std::uint32_t since = 0;                             // when that was
    };
    std::array<Axis, 2> axes_{};

    int axis(int i, int v, Push push, std::uint32_t now) {
        Axis& a = axes_[std::size_t(i)];
        const int side = v < 0 ? -1 : v > 0 ? 1 : 0;
        if (a.held && (side != a.held || push.ends)) {
            a.left = a.held;
            a.since = now;
            a.held = 0;
        }
        if (!a.held && side && push.starts && (side != -a.left || push.firm || now - a.since >= kSpringMs)) a.held = side;
        return a.held;
    }
};

}  // namespace mmr
