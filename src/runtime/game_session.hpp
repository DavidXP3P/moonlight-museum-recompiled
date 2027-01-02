// Gameplay session: the state-1 frame loop (4000:2A4B) with room loading, the player, camera,
// spawning, interactions, HUD and sprite output, ported from bank 4.
//
// State lives in a RAM image with the console's addresses (object slots at 0x300, sprite list at
// 0x1600, tile memory at 0x2000, ...), so it can be compared byte for byte with the original
// (emu/check_session.lua) and drawn by render_lcd().
//
// Stages 1-3, 2-3, 2-5, 3-2, 4-6, 5-2, 5-3, 5-4, 6-2 and 6-3 are played with the console held upright
// (bit 0 of 0x1398): the game's up is the LCD's right edge and tiles, map and sprites are drawn turned.
// All object types that stage placement can create are ported
// (game_session.cpp, game_objects.cpp); the title/ending figures 38/39 and the text box 3D are not.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "rng.hpp"
#include "sound_driver.hpp"
#include "stage.hpp"
#include "video.hpp"

namespace mmr {

class GameSession {
public:
    GameSession(const Rom& rom, SoundDriver& sound);
    /// After copying a session (save states, rewind): copies share the stages, so room_ is still
    /// right; kept for sessions with stages of their own.
    void rebase_room(const GameSession& from);

    /// Stage entry (state 3): stage_index 0-35.  False if there is no such stage.
    bool start_stage(int stage_index);
    /// State 4 for the current stage ID and spawn point.
    void load_room();
    void set_entry_facing();                               // 2479: 0x13E3 bit 7 from the stage table
    /// Set room and spawn point directly (px), then load it.
    void warp(int room, int x, int y);

    enum class Event { None, RoomChange, StageClear, LostLife, GameOver };

    /// One pass of the frame loop followed by the VBlank handler.  Console buttons as wired
    /// (RAM 0x1388 / 0x138C); in upright stages the Y pad moves and the X pad is A/B (BFD6).
    Event frame(std::uint16_t held, std::uint16_t pressed);

    /// Registers for the frame the LCD shows next.
    VideoRegs video() const;
    std::span<const std::uint8_t> ram() const { return ram_; }
    const CollisionMap& collision() const { return collision_; }
    /// Write console RAM directly (tests and tools).
    void poke(unsigned address, std::uint8_t value) { ram_[address & 0x3FFF] = value; }
    /// Palette access for the driver's screen and fade logic.
    std::uint8_t palette(int i) const { return palettes_[i & 31]; }
    void set_palette(int i, std::uint8_t v) { palettes_[i & 31] = v; }

    bool vertical() const { return b(0x1398) & 1; }
    // A lag frame: the VBlank that cut into the overrunning loop came after its camera update,
    // so the scroll registers already get this frame's camera (runtime).
    void show_current_scroll() {
        shown_scroll_x_ = u8(w(0x13A0) >> 4);
        shown_scroll_y_ = u8(w(0x13A2) >> 4);
        shown_cam_ = w(0x13A0);
    }
    // Show this frame's camera instead of the one the hardware latched at VBlank (the frontend's
    // lowest-latency mode; off for comparisons).
    void set_present_current(bool on) { present_current_ = on; }
    // The wide view (frontend): the room's screen 2 word at a tile of the camera's frame (upright:
    // turned, as screen 2 holds it; kWideNone outside the room), and the sprites of every object
    // within `margin` LCD columns (upright: lines) beside the screen, drawn as the game draws them
    // but placed past the console's 256 (the game's RAM is left as it was).
    // `repeat_edges`: past the room's left and right ends, its end metatile column again.
    std::uint16_t room_word(int tx, int ty, bool repeat_edges = false) const;
    /// Collect the wide sprites in each frame (margin < 0: off).  They are drawn right after the
    /// game's own draw pass, so they show the same objects.
    void set_wide_margin(int margin) { wide_margin_ = margin; }
    const std::vector<WideSprite>& wide_sprite_list() const { return wide_sprites_; }
    /// Spawn objects this many pixels further to the sides (0 = as the game; changes play).
    void set_activation_margin(int px) { activation_margin_ = px; }
    std::uint16_t rng_state() const { return rng_.state; }
    bool dying() const { return death_timer_ > 0; }        // 3EE5's effect runs (0x138E stands still)
    void hud_clear();                                      // C370
    void stream_tiles();                                   // 03F0's tile part (the VBlank handler)
    // A room change returns RoomChange with the new room loaded, unless deferred: then the driver
    // plays the door wipe (state 5) and loads the room in state 4.
    void set_defer_room_change(bool on) { defer_room_change_ = on; }
    void door_wipe_start();                                // 25A6: tile 0x1D3 blanked
    void door_wipe(int kind, int bp);                      // one VBlank of the wipe (2BE4 etc.)
    void switch_orientation();                             // 0FAF without its fade (D6AE)
    void reload_sprite_tiles();                            // 1426
    void start_fade(std::uint16_t ax, std::uint16_t dx) { fade_start(ax, dx); }   // D6AE
    void turn_tile_range(unsigned first, unsigned count) { turn_tiles(first, count); }   // 4230
    void hud_redraw() { hud_setup(); }                     // C370 + C4DE
    /// BFD6: the button layout applied to raw buttons.
    std::uint16_t layout_buttons(std::uint16_t raw) const { return remap(raw); }
    /// The pause menu's "restart" (4000:1035 then the room reload): back to the checkpoint.
    void restart_room();                                   // state 6 (4000:2622)
    /// Console buttons that give the game the wanted directions and A/B/Start in this stage.
    std::uint16_t console_buttons(std::uint16_t wanted) const;
    /// Room pixel shown at LCD pixel (x, y).
    void room_pixel(int x, int y, int& room_x, int& room_y) const;
    /// LCD pixel of a room pixel.
    void lcd_pixel(int room_x, int room_y, int& x, int& y) const;
    int stage_index() const { return stage_index_; }
    std::uint16_t stage_id() const { return w(0x13FE); }
    /// Placement records whose spawn type has no port (none in the game's data).
    int skipped_spawns() const { return skipped_; }

    static bool is_vertical(const Rom& rom, int stage_index);

private:
    using u8 = std::uint8_t;
    using u16 = std::uint16_t;
    using s8 = std::int8_t;
    using s16 = std::int16_t;

    // ---- RAM / ROM access ---------------------------------------------------
    u8& b(unsigned a) { return ram_[a & 0x3FFF]; }
    u8 b(unsigned a) const { return ram_[a & 0x3FFF]; }
    u16 w(unsigned a) const { return u16(ram_[a & 0x3FFF] | ram_[(a + 1) & 0x3FFF] << 8); }
    void setw(unsigned a, unsigned v) { ram_[a & 0x3FFF] = u8(v); ram_[(a + 1) & 0x3FFF] = u8(v >> 8); }
    void addw(unsigned a, int v) { setw(a, unsigned(w(a) + v)); }
    s8 sb(unsigned a) const { return s8(b(a)); }
    s16 sw(unsigned a) const { return s16(w(a)); }
    u8 list8(unsigned off) const;        // byte of the placement segment (0x13C4)
    u16 list16(unsigned off) const { return u16(list8(off) | list8(off + 1) << 8); }
    s16 sine(unsigned i) const;          // 4000:B5CA
    void copy_rom(std::uint32_t linear, unsigned dest, unsigned bytes);
    void sound(int id) { sound_.play(id); }

    // ---- collision ----------------------------------------------------------
    struct Probe { u8 hit, cls; };
    Probe probe(u16 x, u16 y, u8 flag, u8& bh) const;      // 43E5
    void set_collision(u16 x, u16 y, int wtiles, int htiles, unsigned v);

    // ---- slots --------------------------------------------------------------
    void clear_slot(unsigned di);
    unsigned find_slot(unsigned first, int count, int step) const;
    void motion(unsigned di);                              // 622B
    void despawn(unsigned di);                             // 61F8
    void defeat(unsigned di);                              // 79A6 / 79D0
    void sparkle(u16 x, u16 y, unsigned kind);             // D4A0
    void release_held();                                   // 5FB2
    unsigned manhattan_to_player(unsigned di) const;
    u8 seek(u16 target, u16 from, u8 count, int shift) const;

    // ---- frame steps --------------------------------------------------------
    void update_objects();
    void update(unsigned type, unsigned di);
    void interactions();
    void interact_row(unsigned di, unsigned first, bool stop_on_change);
    void interact(u16 handler, unsigned di, unsigned si);
    void camera_bias();
    void camera(bool snap);
    void draw_objects();
    void draw(unsigned type, unsigned di, u8 x, u8 y);
    void spawn_scan();
    void spawn(unsigned rec);
    bool spawn_init(unsigned spawn_type, unsigned di, u16 x, u16 y, u8 param, u16 link);
    void exit_scan();
    void vblank();

    // ---- objects ------------------------------------------------------------
    void player_update();
    void player_draw(u8 x, u8 y);
    void pick_animation();
    void face(u16 bx, u16& bp);
    void attack(u16& bp);
    void throw_held(unsigned di, u16& bp);
    void climb(u16 bx, u16 dx, u16& bp);
    void jump(u16 dx, u16& bp);
    void tile_damage(u8 cls);
    void contact_damage(unsigned si);
    void boomerang_update(unsigned di);
    void script(unsigned di);                              // 6670
    void script_enter(unsigned di, u16 si);
    void patrol_x(unsigned di, u16 si);
    void patrol_y(unsigned di, u16 si);
    void script_tail(unsigned di, u16 si);
    void enemy_collision(unsigned di);                     // 6146
    void caught_update(unsigned di);
    void held_follow(unsigned di);                         // 7712
    void held_update(unsigned di);
    void thrown_update(unsigned di);
    void ladder_update(unsigned di);
    void capture(unsigned di, unsigned si, u8 becomes);    // 60D4

    // ---- game_objects.cpp ---------------------------------------------------
    bool update_more(unsigned type, unsigned di);
    bool interact_more(u16 handler, unsigned di, unsigned si);
    bool draw_more(unsigned type, unsigned di, u8 x, u8 y);
    bool spawn_more(unsigned spawn_type, unsigned di, u16 x, u16 y, u8 param, u16 link);
    int grid_dx(unsigned a, unsigned c) const;
    int grid_dy(unsigned a, unsigned c) const;
    void align_x(unsigned slot, unsigned from);
    void mark(unsigned a, u8 bits_a, unsigned c, u8 bits_c);
    bool in_box(unsigned di, unsigned si, int bx, int cx) const;
    void turn_x(unsigned e, unsigned other);
    void turn_y(unsigned e, unsigned other);
    void land_on(unsigned si);
    void explode_at(u16 x, u16 y, u8 id);
    void explode(unsigned di);
    void blast(u16 x, u16 y);
    void block_burst(unsigned block);
    void fire(unsigned from);
    void settle(unsigned di, u8 type);
    void drop_bomb(unsigned di);
    void fuse(unsigned di);
    void boomerang_capture(unsigned di, unsigned si, u8 becomes);
    void thrown_walls(unsigned di);
    void block_motion(unsigned di);
    void caught_motion(unsigned di, u8 becomes);
    void updraft_update(unsigned di);
    void shooter_update(unsigned di);
    void script_fire(unsigned di, u16 si);
    void player_block(unsigned di, unsigned si);
    void player_lift(unsigned di, unsigned si);
    void player_updraft(unsigned di, unsigned si);
    void player_platform(unsigned di, unsigned si);
    void block_on_pressed(unsigned di, unsigned si);
    void block_on_block(unsigned di, unsigned si);
    void thrown_on_block(unsigned di, unsigned si);
    void enemy_on_block(unsigned di, unsigned si, bool bomb);
    void block_on_mover(unsigned di, unsigned si);
    void thrown_on_mover(unsigned di, unsigned si);
    void bomb_on_block(unsigned di, unsigned si);
    void bomb_lands(unsigned di, unsigned si);
    void lift_block(unsigned di, unsigned si);
    void thrown_on_lift(unsigned di, unsigned si);
    void push_player_down();
    void lift_held(unsigned di, unsigned si);
    void block_held(unsigned di, unsigned si);
    void mover_held(unsigned di, unsigned si);
    void updraft_carry(unsigned di, unsigned si, int reach, int rise);
    void platform_block(unsigned di, unsigned si);
    void timed_block_step(unsigned di, unsigned si);
    void hit_switch(unsigned si);
    void toggle_switch(unsigned si);
    void ring(unsigned base, u8 x, u8 y, u8 ch, u8 cl);
    void draw_enemy(unsigned base, unsigned di, u8 x, u8 y);
    void draw_lever_gate(unsigned di, u8 x, u8 y);
    void draw_timer();

    // ---- sprites and HUD ----------------------------------------------------
    void sprite(unsigned attr, u8 x, u8 y);
    void sprite_grid(unsigned attr, u8 x, u8 y, int cols, int rows, bool hflip = false);
    void sprite_turned(unsigned attr, u8 x, u8 y, int cols, int rows, bool vflip = false);
    void tiles(unsigned attr, u8 x, u8 y, int cols, int rows, int hx, int hy, int vx, int vy);
    void quad(unsigned attr, u8 x, u8 y) { tiles(attr, x, y, 2, 2, -8, -8, 0, -8); }                   // D092
    void block3(unsigned attr, u8 x, u8 y) { tiles(attr, x, y, 3, 3, -0xC, -0xC, 3, -0xC); }           // D1A1
    void block4(unsigned attr, u8 x, u8 y) { tiles(attr, x, y, 4, 4, -0x10, -0x10, 8, -0x10); }        // D118
    void plank(unsigned attr, u8 x, u8 y, int rows) { tiles(attr, x, y, 4, rows, -0x10, -8, 0, -0x10); }  // D44C
    void outline(unsigned attr, u8 x, u8 y);               // 8DA8
    void bob(u8& x, u8& y, int d) const { if (vertical()) x = u8(x - d); else y = u8(y + d); }
    bool sprite_room(unsigned limit) const { return w(0x1382) < limit; }
    void hud_setup();
    void hud_hearts();
    void hud_heart_sprites();
    void hud_keys();
    void hud_pieces();
    void hud_count(u8 v);
    void hud_lives();
    void hud_put(unsigned attr, u8 x, u8 y);
    void hud_digit(unsigned v, u8 x, u8 y);

    // ---- death effect (3EE5/3F18) -------------------------------------------
    void death_scatter();

    // ---- pause menu (11B6) --------------------------------------------------

    // ---- loading ------------------------------------------------------------
    void load_tiles();
    void copy_sprite_tiles();
    void turn_tiles(unsigned first, unsigned count);       // 4230
    u16 remap(u16 raw) const;                              // BFD6
    static u16 turned(u16 word) { return u16((word & 0x3FFF) | (word & 0x8000) >> 1 | (word & 0x4000) << 1); }   // 4A28
    void load_maps();
    void draw_room_maps();
    void preload_enemy_tiles();
    void animated_tiles(bool icons, bool held, bool player);
    void fade_start(u16 ax, u16 dx);
    void fade_update(unsigned di);
    void checkpoint_backup();
    void checkpoint_restore();
    void refresh_map2();

    const Rom& rom_;
    SoundDriver& sound_;
    std::shared_ptr<const std::vector<Stage>> stages_;   // read only: copies (save states, rewind) share it
    std::array<u8, 0x4000> ram_{};
    std::array<u8, 32> palettes_{};
    CollisionMap collision_{1, 1};
    const Room* room_ = nullptr;
    int stage_index_ = 0;
    int skipped_ = 0;
    u8 window_top_ = 0, window_right_ = 0xE0;
    int death_timer_ = 0;
    bool defer_room_change_ = false;
    int death_wake_line() const;
    bool death_slip_ = false;
    bool present_current_ = false;
    int activation_margin_ = 0;
    int wide_margin_ = -1;
    std::vector<WideSprite> wide_sprites_;
    void collect_wide_sprites(unsigned drawn_before);
    std::array<std::uint8_t, 32> fade_line_{};   // per palette byte, see VideoRegs::early_palette_line
    u8 shown_scroll_x_ = 0, shown_scroll_y_ = 0;
    u16 shown_cam_ = 0;
    std::array<u8, 32> fade_shown_{};       // palettes before this frame's fade step
    int fade_lines_ = 0;                    // lines still showing them
    std::array<VideoRegs::MapPatch, 24> death_patches_{};   // also the timer digits (draw_timer)
    bool patch_hud_ = false;
    int death_patch_count_ = 0;
    Rng rng_;
};

}  // namespace mmr
