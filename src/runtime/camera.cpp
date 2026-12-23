#include "camera.hpp"

#include <algorithm>

namespace mmr {

Camera::Camera() { reset(); }

void Camera::reset() {
    x_ = 0;
    y_ = 0;
    bias_.a = fmt::kCameraNeutral;
    bias_.b = fmt::kCameraNeutral;
}

void Camera::update(int player_x, int player_y,
                    int room_pixel_w, int room_pixel_h,
                    std::uint8_t layer_byte) {
    // 4C96: ease bias toward the layer byte's targets.
    bias_.step(layer_byte);

    // 4C84: center viewport on the player, shifted by bias.
    int bias_x = (bias_.a - fmt::kCameraNeutral) / kBiasDivisor;
    int bias_y = (bias_.b - fmt::kCameraNeutral) / kBiasDivisor;

    int cx = player_x - kScreenWidth / 2 + bias_x;
    int cy = player_y - kGameHeight / 2  + bias_y;

    // Clamp to room boundaries.
    int max_x = std::max(0, room_pixel_w - kScreenWidth);
    int max_y = std::max(0, room_pixel_h - kScreenHeight);
    x_ = std::clamp(cx, 0, max_x);
    y_ = std::clamp(cy, 0, max_y);
}

// ---------------------------------------------------------------------------
// Parallax (02C0 line-compare IRQ chains)
// ---------------------------------------------------------------------------

std::vector<Camera::ParallaxBand>
Camera::parallax(int world, int cam_x, int frame) {
    std::vector<ParallaxBand> bands;

    if (world == 1 || world == 4) {
        // Chain A: four bands.
        int half = cam_x / 2 + frame;
        bands.push_back({  0,  31, half / 8});
        bands.push_back({ 31,  55, half / 16});
        bands.push_back({ 55, 135, cam_x / 64});
        bands.push_back({135, kScreenHeight, 0});
    } else if (world == 2 || world == 3 || world == 5) {
        // Chain B: two bands (foreground rate for the top).
        bands.push_back({  0,  80, cam_x});
        bands.push_back({ 80, 135, cam_x / 64});
        bands.push_back({135, kScreenHeight, 0});
    } else {
        // World 6 (and fallback): no parallax.
        bands.push_back({0, kScreenHeight, cam_x});
    }

    return bands;
}

}  // namespace mmr
