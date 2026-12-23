// Full game state machine (20 states, 4000:0229 / B5A2).
//
// Wraps GameSession (the state-1 frame loop) with the remaining states:
// title, menus, story triggers, stage clear, lost life / game over,
// map select, ending, save/load.  Each state's handler runs once per
// frame and returns the next state; a state change resets the counter.
#pragma once

#include <array>
#include <vector>
#include <cstdint>
#include <filesystem>
#include <string>

#include "../formats/game_state.hpp"
#include "game_loop.hpp"
#include "game_session.hpp"
#include "save.hpp"
#include "sound_driver.hpp"

namespace mmr {

class GameDriver {
public:
    GameDriver(const Rom& rom, SoundDriver& sound,
               const std::filesystem::path& save_path = {});

    bool start_stage(int stage_index);

    struct FrameResult {
        bool quit = false;
    };

    FrameResult frame(std::uint16_t held, std::uint16_t pressed);

    VideoRegs video() const;
    /// video() as the LCD shows it: sprites come from the table latched at the previous VBlank.
    VideoRegs display_video() const;
    /// The sprite table holds the pause menu's or a sign's sprites, not the game's objects.
    bool menu_sprites() const;
    /// The goal iris (4000:3B5E) closes over the stage.
    bool iris_running() const { return iris_ >= 0; }
    std::span<const std::uint8_t> ram() const { return session_.ram(); }
    /// The cartridge's save RAM as the game left it.
    const std::vector<std::uint8_t>& save_ram() const { return sram_.data(); }
    const CollisionMap& collision() const { return session_.collision(); }
    /// The picture is shown turned while an upright stage is on screen.  The stage's upright bit
    /// stays set after it (the game over screen alone clears it), but the clear screen, stories,
    /// the save prompt and the map are drawn sideways.
    bool vertical() const {
        using S = fmt::GameState;
        const bool stage = state_ == S::Gameplay || state_ == S::ReloadRoom || state_ == S::ExitOrDoor ||
                           state_ == S::RestartRoom || state_ == S::LostLife;
        return stage && session_.vertical();
    }
    std::uint16_t console_buttons(std::uint16_t wanted) const { return session_.console_buttons(wanted); }
    /// Buttons are passed as the console's own (X/Y pads as wired), not turned with the picture:
    /// what an emulator recording presses.
    void set_raw_buttons(bool raw) { raw_buttons_ = raw; }
    /// The next frame is one where the original's game loop overran (a lag frame): only its
    /// VBlank work runs, presses wait for the next frame.  For replaying emulator recordings.
    void lag_next_frame() { lag_next_ = true; }
    // The next frame uses the buttons undelayed: the original's VBlank handler, late after a heavy
    // loop, read them after the frame ended (runtime; only replayed from recordings).
    void early_input_next_frame() { early_next_ = true; }
    // How long a press takes to show: 0 = as the console (the loop reads the buttons of the last
    // VBlank, the LCD shows the sprite table and scroll latched then), 1 = the buttons of this
    // frame, 2 = also this frame's sprites and scroll.  Comparisons use 0.
    void set_latency(int level, bool show_current = false) {
        low_latency_input_ = level >= 1;
        present_current_ = level >= 2 || show_current;
        session_.set_present_current(present_current_);
    }
    // The next frame's newly pressed buttons are lost: the original's VBlank handler replaced them
    // before its loop read them (runtime; only replayed from recordings).
    void drop_press_next_frame() { drop_next_ = true; }
    // The next state 4 room loads take these frame counts (the original's vary by a frame with the
    // sound driver's VBlank work; only replayed from recordings).
    void override_room_loads(std::vector<int> frames) { load_overrides_ = std::move(frames); }
    int skipped_spawns() const { return session_.skipped_spawns(); }
    int stage_index() const { return session_.stage_index(); }

    fmt::GameState state() const { return state_; }
    /// The state as the original keeps it at RAM 0x1380.  It differs from state() where the driver
    /// splits or joins handlers: a story before a stage runs inside state 3, a story's own
    /// handler (9) first writes the state after it, and state 3's room load is state 4.
    fmt::GameState ram_state() const;
    /// Switches state as the original's dispatcher would (tools and tests).
    void enter_state(fmt::GameState s) { set_state(s); }
    GameSession& session() { return session_; }
    const GameSession& session() const { return session_; }

private:
    using u8 = std::uint8_t;
    using u16 = std::uint16_t;

    void set_state(fmt::GameState s);
    void mirror_ram();
    void save_sram();
    void load_sram();

    // Palette fade system
    void save_palettes();
    void darken_palettes(int amount);       // 0 = original, 7 = black
    void restore_palettes();
    void set_all_palettes(u8 shade_bits);   // fill every entry with one shade

    // Screen helpers
    void blank_screen();
    void load_screen_bpe(std::uint32_t rom_addr, unsigned ram_dest);
    void write_screen2(unsigned offset, u16 value);

    // State handlers (return next state)
    fmt::GameState do_title_intro(u16 held, u16 pressed);
    fmt::GameState do_title(u16 held, u16 pressed);
    fmt::GameState do_title_menu(u16 held, u16 pressed);
    fmt::GameState do_continue(u16 held, u16 pressed);
    fmt::GameState do_story_trigger(u16 held, u16 pressed);
    fmt::GameState do_story_panel(u16 held, u16 pressed);
    fmt::GameState do_map_select(u16 held, u16 pressed);
    fmt::GameState do_load_story(u16 held, u16 pressed);
    fmt::GameState do_stage_entry(u16 held, u16 pressed);
    fmt::GameState do_gameplay(u16 held, u16 pressed);
    fmt::GameState do_reload_room(u16 held, u16 pressed);
    fmt::GameState do_exit_door(u16 held, u16 pressed);
    void door_fade();
    fmt::GameState do_restart_room(u16 held, u16 pressed);
    fmt::GameState do_stage_clear(u16 held, u16 pressed);
    fmt::GameState do_lost_life(u16 held, u16 pressed);
    fmt::GameState do_to_map(u16 held, u16 pressed);
    fmt::GameState do_quit(u16 held, u16 pressed);
    fmt::GameState do_ending(u16 held, u16 pressed);
    fmt::GameState do_world_gfx(u16 held, u16 pressed);

    void update_progress();
    struct StoryEntry { u16 id; int script; fmt::GameState next; };
    StoryEntry lookup_story(u16 id) const;

    // Title screen rendering
    void setup_title_screen();
    void setup_namco_logo();
    void update_namco_logo();
    void draw_title_menu();
    unsigned put_sprite_block(unsigned spr, unsigned tile, int w, int h, int x, int y, u16 attr_bits);
    void write_tile(unsigned tile_index, const u8 bitmap[8]);
    void write_text(int row, int col, const char* text, unsigned tile_base, u16 pal_bits);
    bool title_ready_ = false;
    bool namco_loaded_ = false;
    int namco_sprites_ = 0;
    int title_sprites_ = 0;
    std::array<u8, 16> title_target_{};
    bool menu_open_ = false;
    int menu_present_ = 0;     // bit 0 = vision save, bit 1 = cleared save
    int menu_cursor_ = 0;      // 0-5, mapped through cs:15FD
    int confirm_at_ = 0;       // counter_ when the menu choice was confirmed, 0 = not yet

    // Ticket (save file) select, state 12 (4000:18EE, menu module 4000:F410/F60B)
    void ticket_init();
    void ticket_load_screen();
    void ticket_refresh();
    void ticket_step(u16 pressed);
    void save_step(u16 pressed);
    void ticket_draw_tickets(unsigned& spr);
    void draw_layout(unsigned& spr, unsigned index, int x, int y, unsigned offset);
    struct Ticket {
        bool new_game = true;               // 0x1399 bit 2 / 0x12DF
        bool save = false;                  // state 11: the save prompt (menu F86B)
        int sub = 0;                        // 0x131E
        int cursor = 0;                     // 0x131C
        int t = 0;                          // 0x131F
        int choice = 0;                     // 0x131D: 0 = YES, 1 = NO
        int overwrite = 0;                  // 0x1340
        int scroll = 0;                     // 0x12DA
        bool only_selected = false;         // 0x12DE
        std::array<bool, 3> used{};         // 0x1316
        std::array<std::array<u8, 4>, 3> info{};   // 0x1332: stage, world, count, gems
        u8 ctrl = 0;
        int top = 0, bottom = 0x8F;         // window ports 0x09/0x0D and 0x0B/0x0F
        int frame = 0;                      // 0x138E
        int exit = 0;
    };
    Ticket ticket_{};
    int ticket_sprites_ = 0;

    // Museum stage select, states 2 and 15 (4000:17E5, setup F1C0, menu EC00)
    void museum_init();
    void museum_step(u16 pressed);
    struct Museum {
        int row = 1;                        // 0x1308: 0 = WORLD, 1 = VISION, 2 = gallery
        int world = 0, vision = 0;          // 0x130A, 0x130C
        bool cleared = false;               // 0x133E bit 0
        int frame = 0;                      // 0x138E
        int exit = 0;
        bool gallery = false;
        u8 ctrl = 0;
    };
    Museum museum_{};
    int museum_sprites_ = 0;
    u16 room_id_ = 0;                       // 0x12D8
    bool progress_loaded_ = false;          // a ticket's progress block is in RAM at 0x1480
    void begin_stage(int stage);

    // Gallery, state 19 (4000:1F92): a world picture revealed by collected items
    void gallery_load_screen();
    void gallery_load_world();
    void gallery_step();
    int gallery_world_ = 1;                 // 0x13FE high nibble
    int gallery_revealed_ = 0;              // 0x13DF
    int gallery_frame_ = 0;                 // 0x138E
    bool museum_from_gallery_ = false;
    bool museum_after_game_over_ = false, museum_quick_ = false;      // the museum is entered from the gallery's exit
    int museum_first_line_ = 0;             // first displayed line of the museum's first frame
    int gallery_fade_ = 0;                  // frames into a 4000:0250 fade, 0 = none
    int gallery_next_ = 0;                  // world after the fade, 0 = leave for the museum
    int gallery_sprites_ = 0;
    u8 gallery_ctrl_ = 0;
    std::array<u8, 16> gallery_sprite_pal_{};

    // Stage clear, state 7 (4000:208E): "VISION CLEAR" over the gallery's world panel
    void clear_draw();
    void clear_wave(VideoRegs& r) const;
    fmt::GameState route_after_story();     // state 9's fallback and state 10 (4000:1B68, 21CE)
    void draw_stage_number(int col, int row, unsigned stage_byte);
    int clear_frame_ = 0;                   // 0x138E
    int clear_exit_ = 0;
    int wave_left_ = 0;                     // object 0x3A's +0x1A, 0 = no wave
    int wave_start_ = 0;                    // 0x1394
    u8 clear_ctrl_ = 0;
    int museum_anim_x_ = 0, museum_anim_y_ = 0;   // 0x1351, 0x1350
    bool museum_anim_ = false;              // 0x133F bit 0

    // Goal iris (4000:3B5E): 200 frames of a shrinking circular window around Klonoa
    void iris_windows(VideoRegs& r) const;
    int iris_ = -1;                         // BP of the routine, -1 = not running
    int iris_radius_ = 0;                   // 0x1394
    int door_kind_ = -1;                    // state 5's wipe (0x138E & 3), -1 = none
    int door_bp_ = 0;
    bool door_load_ = false;                // state 4 after a door: its own load times
    int load_frames_ = 0;

    // Stage title card, state 3 (4000:2409 -> 2319), then state 4's room reload
    void card_draw();
    int card_stage_ = -1;
    int card_frame_ = 0;                    // 0x138E
    int card_exit_ = 0;
    u8 card_ctrl_ = 0;
    int ticket_shown_scroll_ = 0;           // port 0x13, written from 0x139F in VBlank

    // Pause (4000:11B6): the sprite palettes fade out (086A), the menu is drawn as sprite blocks
    // (DCB8) every frame, an item's action or B fades it out again.
    struct PauseRun {
        int t = -1;                 // frames since Start, -1 = not paused
        int close = -1;             // frames since the menu was left, -1 = open
        int restart = -1;           // frames into the restart fade (0250), -1 = none
        int cursor = 0, items = 4;
        bool do_restart = false;
        u8 ctrl = 0x2F;
        int sprites = -1;           // sprite count while the menu runs, -1 = the game's
        int ctrl_hold = 0;          // frames the LCD stays at 0x23 after the menu closed
        bool resume_now = false;    // the menu closed this frame: the game runs it
        bool sign = false;          // 0x13FD set: a signboard's picture instead of the menu
        int quitting = 0;           // frames into "vision select"'s fade (1005), 0 = none
        int turning = 0;            // frames into the orientation switch (0FAF), 0 = none
        int late = 0;               // frames until the first iteration's sprites show
        int hold = 0;               // frames before the first iteration (nothing woke it)
        int config = -1;            // frames into the key config screen (0E27), -1 = not there
        int config_back = -1;       // frames since it returned to the menu (1051 + 1106)
        bool config_b = false;      // the layout shown: false = A (DI = 0)
        std::array<u8, 16> faded{}; // sprite palettes 086A restores
    };
    PauseRun pause_{};
    bool raw_buttons_ = false;
    bool lag_next_ = false;
    bool early_next_ = false;
    bool low_latency_input_ = false, present_current_ = false;
    bool drop_next_ = false;
    std::vector<int> load_overrides_;
    std::uint16_t input_held_ = 0, input_pressed_ = 0;   // last frame's buttons
    std::uint16_t lag_pressed_ = 0;
    bool hud_patch_frame_ = false;          // the turned HUD's redraw lands mid-frame
    std::uint16_t console(std::uint16_t wanted) const { return raw_buttons_ ? wanted : session_.console_buttons(wanted); }
    void screen_reset();
    void draw_big_number(unsigned value, int col, int row);
    fmt::GameState do_game_over(u16 pressed);
    u8 lost_ctrl_ = 0;                      // port 0x00 on the lives screen
    int lost_sprites_ = 0;
    bool game_over_choice_ = false;         // 0x1384: false = continue
    void game_over_buttons();
    struct CreditObject {                   // object 0x38
        bool active = false;
        int x = 0, y = 0, counter = 0, life = 0, palette = 0;
        unsigned entry = 0, tile = 0;
        u16 attr = 0;
    };
    struct Credits {                        // state 18 and its object 0x39
        std::array<CreditObject, 32> objects{};
        int counter = 0, sprites = 0, fade = 0;
        u8 ctrl = 0;
    };
    Credits credits_{};
    void credits_spawn(unsigned record);
    void credits_update();
    fmt::GameState do_quit_after_game_over(u16 pressed);
    u8 quit_ctrl_ = 0;
    int lcd_wait_ = 0;
    bool card_preset_ = false;              // the card was set up in the story's last frame
    bool card_ready_ = false;               // the card's first two frames are done
    void card_setup();                      // gameplay frames left with the LCD still off
    fmt::GameState pause_step(u16 pressed);
    fmt::GameState pause_close_frame(int lag);
    void pause_load_menu();
    /// Where the sign picture's decode ends: 20 (before line 31), 40 (31-55) or 100 (after 55).
    int sign_decode_end() const;
    void pause_load_item();
    void pause_draw();
    unsigned sprite_block(unsigned at, unsigned tile, int w, int h, int x, int y);
    void config_load();
    fmt::GameState config_step(u16 pressed);

    // Story system: state 9 (4000:1AE4) running text box object 0x3D (4000:BBD4)
    void load_shared_tiles();
    void show_panel(int n);
    void load_raw_screen(unsigned id, unsigned map, unsigned tile_base, bool palettes);
    void story_init_screen();
    void story_clear_line(int line);
    void story_put_glyph(unsigned code);
    void story_step(u16 held, u16 pressed);
    void story_command(u8 op, u8 arg, u16 held, u16 pressed);
    void story_draw();
    void fade_start(int mode, int speed);
    void fade_update();
    bool story_screen_active() const;

    struct StoryState {
        std::vector<u8> bytecode;
        int pc = 0;
        int line = 0, col = 2, top = 0;     // write line, column, first visible line (+12, +13, +15)
        int x = 12, y = 110;                // current origin (+1E, +1F); scrolls up by 10 px
        int counter = 0;                    // +1C: char timer, wait counter, scroll counter
        u8 cur = 0;                         // +14: byte under the pc
        bool done = false;                  // 0x1399 bit 1
        int load_wait = 0;                  // frames still spent decoding a panel
        bool loading = false;               // this frame ran F4
        bool pending_palettes = false;      // panel palettes land when the decode ends
        int fade_out = 0;                   // frames into an F6 00 fade (0250), 0 = none
        u16 kept_press = 0;                 // presses during a decode
        std::array<u8, 32> fade_saved{};
        std::array<u8, 16> palettes{};
        fmt::GameState next_state = fmt::GameState::MapSelect;
    };
    StoryState story_{};
    bool story_active_ = false;
    bool story_pending_ = false;

    struct Fader {                          // object 0x3B (4000:D6AE)
        bool active = false;
        int mode = 0, mask = 0, counter = 0;
        std::array<u8, 16> saved{};
    };
    Fader fader_{};
    u8 story_ctrl_ = 0;                     // port 0x00 while a story runs
    int story_sprites_ = 0;
    int story_frame_ = 0;                   // 0x138E
    int story_idle_ = 0;                    // 0x1394: frames since the script ended
    int story_exit_ = 0;                    // frames into the exit fade, 0 = running
    bool story_after_clear_ = false;        // the world's ending story, run by state 10
    bool story_restarts_game_ = false;       // 1-1's story reached through state 10 after the last world
    bool story_exit_quick_ = false;         // the exit came from Start
    int story_first_line_ = 0;              // first displayed line while the display comes on

    std::array<u8, 512> sprite_latch_{};
    int sprite_latch_count_ = 0;

    const Rom& rom_;
    SoundDriver& sound_;
    GameSession session_;
    GameLoop loop_;
    Sram sram_;
    std::filesystem::path save_path_;

    fmt::GameState state_ = fmt::GameState::TitleIntro;
    int counter_ = 0;

    // Fade state
    std::array<u8, 32> saved_palettes_{};
    int fade_dir_ = 0;        // +1 = fading out (to black), -1 = fading in, 0 = none
    int fade_level_ = 0;      // 0 = normal, 7 = black

    // State-specific
    u16 story_id_ = 0;
    int story_next_state_ = 0;
    int pending_stage_ = -1;   // stage to load after fade-out completes
    bool screen_loaded_ = false;
};

}  // namespace mmr
