// WonderSwan (mono) display: two 32x32 tile layers, 128 sprites, 8+8 palettes of four shades.
// Renders a 224x144 frame of LCD shades (0 = lightest, 15 = darkest) from a RAM image.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

#include "../formats/graphics.hpp"

namespace mmr {

constexpr int kLcdWidth = 224, kLcdHeight = 144;

struct VideoRegs {
    std::uint8_t control = 0x2F;             // port 0x00
    std::uint8_t back_colour = 0;            // port 0x01
    std::uint8_t scr2_window[4] = {0, 0, 0xE0, 0x87};     // ports 0x08-0x0B: left, top, right, bottom
    std::uint8_t sprite_window[4] = {0, 0, 0xE0, 0x87};   // ports 0x0C-0x0F
    std::uint8_t scroll2_x = 0, scroll2_y = 0;
    std::array<std::uint8_t, kLcdHeight> scroll1_x{};     // per line (line-compare interrupts)
    std::uint8_t scroll1_y = 0;
    std::array<std::uint8_t, 32> palettes{};              // ports 0x20-0x3F
    int sprite_count = 0;                    // port 0x06
    /// The hardware copies the sprite table during VBlank, so a frame shows the table as it
    /// was at the end of the previous frame; when set, sprites are read from this copy.
    const std::uint8_t* sprite_table = nullptr;
    /// Per-line raster effects set by HBlank interrupts: the left/right edges of both windows,
    /// and screen 2's scroll.
    bool line_windows = false;
    std::array<std::uint8_t, kLcdHeight> window_left{}, window_right{};
    /// The same windows unclamped, for the wide view's columns beside the LCD (the goal iris).
    bool wide_windows = false;
    std::array<std::int16_t, kLcdHeight> wide_window_left{}, wide_window_right{};
    bool line_scroll2 = false;
    std::array<std::uint8_t, kLcdHeight> line_scroll2_x{}, line_scroll2_y{};
    /// Lines above this one show only the back colour: the control write landed mid-frame.
    int blank_lines = 0;
    /// Lines above this one still use these palettes: the palette writes landed mid-frame.
    int early_palette_lines = 0;
    std::array<std::uint8_t, 32> early_palettes{};
    /// Per palette byte: lines above this one still use early_palettes (writes spread over lines).
    std::array<std::uint8_t, 32> early_palette_line{};
    /// Map words (either screen, by RAM address) written while the frame was drawn: lines up to
    /// last_line still show the old word.
    struct MapPatch { std::uint16_t addr = 0, word = 0; std::uint8_t last_line = 0; };
    std::array<MapPatch, 48> map_patches{};
    int map_patch_count = 0;
    std::uint16_t map1 = 0x0800, map2 = 0x1800, sprites = 0x1600, tiles = 0x2000;
};

using LcdFrame = std::array<std::uint8_t, std::size_t(kLcdWidth) * kLcdHeight>;

void render_lcd(std::span<const std::uint8_t> ram, const VideoRegs& regs, LcdFrame& out);

// The wide view: `margin` more LCD columns on each side of the console's 224.  The middle is drawn
// from the console's maps as usual; screen 2 beyond it comes from `map2` (the room's tile word at
// a room tile, for the room pixel camera + LCD position), screen 1 wraps as on the console, and
// sprites come from `sprites` with full-range x (the console's table wraps at 256).
constexpr std::uint16_t kWideNone = 0xFFFF;
struct WideSprite {
    std::uint16_t attr = 0;
    int x = 0;
    int y = 0;                               // sideways: 0..255, wrapping as on the console
};
struct WideSource {
    int margin = 0;
    // Upright stages widen the picture's other way: `margin` more LCD lines above and below the
    // 144 (the console's x then wraps at 256 as usual, sprite y is full-range).
    bool rows = false;
    int camera_x = 0, camera_y = 0;          // room pixel at LCD (0, 0) for screen 2
    std::function<std::uint16_t(int tx, int ty)> map2;    // empty: screen 2 stays in the middle;
                                                           // kWideNone: nothing there (outside the room)
    // The HUD strips live in screen 1's map, which wraps: beside the screen their lines repeat
    // one blank column of the strip instead (LCD lines [0, hud_top) and [hud_bottom, 144)).
    int hud_top = 0, hud_bottom = kLcdHeight;
    int hud_blank_column = 15;           // the HUD strip: never written (stage pieces end at 14)
    int hud_top_blank_column = 14;       // the timer strip: never written (its "," is at 15)
    // Upright: screen 1 holds the HUD in LCD columns [0, hud_columns); beside the screen those
    // columns repeat one blank line of the strip.
    int hud_columns = 0;
    // Lines of the strip that stay blank, for map column 0 (keys end at line 103, the lives
    // icon starts at 112) and map column 1 (the "30" ends at line 135).
    int hud_blank_lines[2] = {104, 136};
    // Upright 6-1 / 6-2: the timer strip in LCD columns [224 - hud_right_columns, 224), blank
    // at line 24 (its icons end at line 23, the clock starts at line 32).
    int hud_right_columns = 0;
    int hud_right_blank_line = 24;
    const std::vector<WideSprite>* sprites = nullptr;     // null: the console's table
};
/// `out` gets (224 + 2 * margin) x 144 shades, or 224 x (144 + 2 * margin) with `rows`.
void render_wide(std::span<const std::uint8_t> ram, const VideoRegs& regs, const WideSource& src,
                 std::vector<std::uint8_t>& out);

}  // namespace mmr
