// Runtime camera: viewport tracking (4C84) and parallax (02C0 IRQ chains).
//
// The gameplay frame loop runs these in order:
//   4C96 — step bias toward the layer byte under the player
//   4C84 — set camera X/Y from the player slot, offset by bias, clamp to room
//
// The existing CameraBias (stage.hpp) handles 4C96.  This module adds:
//   - Camera::update() — the full per-frame camera step
//   - Room boundary clamping
//   - Parallax band computation for the background layer
//
// Parallax uses line-compare IRQs on the hardware; a port reproduces the same
// effect as layered scrolling at the documented band boundaries.
#pragma once

#include <cstdint>
#include <vector>

#include "stage.hpp"

namespace mmr {

// WonderSwan LCD: 224 x 144 pixels.  The bottom 16 px are the HUD.
constexpr int kScreenWidth  = 224;
constexpr int kScreenHeight = 144;
constexpr int kHudHeight    = 16;
constexpr int kGameHeight   = kScreenHeight - kHudHeight;  // 128

class Camera {
public:
    Camera();

    int x() const { return x_; }
    int y() const { return y_; }
    const CameraBias& bias() const { return bias_; }

    /// Per-frame update (4C96 + 4C84).
    ///   1. Step bias toward the layer byte's target.
    ///   2. Center viewport on the player, shifted by the bias offset.
    ///   3. Clamp to room boundaries.
    /// `layer_byte` comes from camera_byte(rom, room, player_x, player_y);
    /// for rooms with no layer, pass 0x88 (neutral).
    void update(int player_x, int player_y,
                int room_pixel_w, int room_pixel_h,
                std::uint8_t layer_byte);

    /// Reset to neutral (4A89: called on room entry).
    void reset();

    /// Force a position (used by room transitions).
    void set(int cx, int cy) { x_ = cx; y_ = cy; }

    // ---- parallax (02C0 IRQ chains) -----------------------------------------

    struct ParallaxBand {
        int y_start;     // first scan line (0-based from top)
        int y_end;       // one past the last scan line
        int scroll;      // screen-1 horizontal scroll for this band
    };

    /// Compute the parallax bands for a world.
    /// Returns the background-layer horizontal scroll at each band of scan
    /// lines.  The foreground (screen 2) always scrolls 1:1 with cam_x.
    ///
    /// Worlds 1, 4 — four bands (handlers A: 0450 → 0481 → 04B6 → 04E6):
    ///   lines  0-30:  (cam_x / 2 + frame) / 8
    ///   lines 31-54:  (cam_x / 2 + frame) / 16
    ///   lines 55-134: cam_x / 64
    ///   lines 135+:   0
    ///
    /// Worlds 2, 3, 5 — two bands (handlers B: 050D → 0538):
    ///   lines  0-79:  cam_x  (foreground rate — no parallax)
    ///   lines 80-134: cam_x / 64
    ///   lines 135+:   0
    ///
    /// World 6 — no parallax (all lines scroll at cam_x).
    static std::vector<ParallaxBand> parallax(int world, int cam_x, int frame);

    // ---- camera center formula (4C84) ---------------------------------------
    // The bias is in internal units (0-0x780, neutral 0x400, step 4/frame).
    // The camera offset from the bias:
    //   offset = (bias - neutral) / kBiasDivisor
    // The divisor maps the full bias range (±0x400) into a pixel offset that
    // fits the screen (~±56 px).  Best current estimate from runtime traces
    // of rooms with non-neutral layers: divide by 8.
    static constexpr int kBiasDivisor = 8;

private:
    int x_ = 0, y_ = 0;
    CameraBias bias_;
};

}  // namespace mmr
