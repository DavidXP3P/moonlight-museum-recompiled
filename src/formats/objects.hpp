// Objects: placement, enemy scripts, exits, interaction matrix, RAM object slots.
// docs/file_formats.md §5, BANK_MAP.md "Bank 8", docs/gameplay_logic.md.
#pragma once

#include "common.hpp"

namespace mmr::fmt {

// ---- placement lookup [code 4000:B3A0 setup] --------------------------------
constexpr std::uint32_t kPlacementSegments = 0x4ACC0;  // word per world (1-based): 0x8000 or 0x3000
constexpr std::uint32_t kPlacementLookup = 0x802EA;    // word per world (1-based) -> stage table in bank 8
constexpr std::uint32_t kExitTable = 0x80556;          // word per (world-1)*8 + stage -> exit list in bank 8
constexpr std::uint32_t kSpriteTable = 0x80000;        // 64 words: player animation start in segment 2

/// 16-byte placement record.  The list starts after two words (player start
/// x, y) and ends at the first record whose +1 byte is nonzero [code B3A0].
struct PlacementRecord {
    std::uint8_t id;            // +0  bit number in live (0x13C8/CA) and once (0x13CC/CE) masks [code B3A0].
                                //     Not unique: 412 of 418 shared-ID groups repeat the same spawn type
                                //     and position with different activation boxes, so several boxes
                                //     form one activation area and the shared live bit prevents a
                                //     second instance [data].  The other 6 groups differ in position
                                //     (only one of them can be live at a time) [data; intent spec].
    std::uint8_t zero;          // +1  0 = valid; nonzero ends the list [code]
    std::uint8_t spawn;         // +2  spawn type 0-42 (index into 8000:00DA), bit 7 = once only [code+runtime]
    std::uint8_t param;         // +3  passed in CH to the init routine [code]
    le16 x;                     // +4  spawn position, px
    le16 y;                     // +6
    le16 act_x;                 // +8  activation box centre [code: |px-act_x| <= radius_x]
    le16 act_y;                 // +A
    std::uint8_t radius_y;      // +C  [code: compared with |dy|]
    std::uint8_t radius_x;      // +D
    le16 link;                  // +E  passed in BP; enemy script link relative to the list start [data 98.5%]
    constexpr unsigned spawn_type() const { return spawn & 0x7F; }
    constexpr bool once() const { return spawn & 0x80; }
};
static_assert(sizeof(PlacementRecord) == 16);

/// Enemy movement script step: same 16-byte record format, read by 4000:6670.
enum class ScriptCommand : std::uint8_t { Wait = 0, PatrolX = 1, PatrolY = 2, Fire = 3, SetHome = 4 };

struct PatrolStep {
    std::int8_t speed;          // +0  signed px/frame-ish speed; enter routine may flip by player side [code 655E]
    std::uint8_t command;       // +1  ScriptCommand
    le16 low;                   // +2  lower bound px; low <= high in 908/908 steps [data]
    le16 high;                  // +4  upper bound px
    le16 leash;                 // +6  Manhattan px; beyond it -> respawner 0x3E via 4000:79A6 [code]
    le16 duration;              // +8  frames before following the link, 0 = forever [code]
    std::uint8_t fixed_dir;     // +A  patrol_x only: 0 = start direction from the parity of player x (0x3C2)
                                //     + frame counter (0x138E), else keep the sign of +0 [code 651C];
                                //     values 0/1/2 in the 305 patrol_x steps; patrol_y steps are all 0 and 6448 ignores it
    std::uint8_t turn_pause;    // +B  frames to pause when turning [code 6462]
    std::uint8_t pad_c[2];      // +C  0 in all 620 enemy patrol steps; no ES read of +C/+D in 6380-6700 [data, code]
    le16 link;                  // +E  next step, relative to the list start
};
static_assert(sizeof(PatrolStep) == 16);
// Wait step: +3 = frames / 4.  Fire step: +2, +3 limit shots via 4000:AB82.  SetHome: home from +4.

/// 8-byte exit record; list ends with a 0xFFFF word [code 4000:B326 handlers].
/// The scan (4000:B33C) walks records in list order, checks at most 35, compares
/// +0 with the low byte of 0x13FE, and stops at the first record whose handler
/// returns AX >= 1.  An earlier record with the same room, point and handler
/// therefore shadows a later one [code].
struct ExitRecord {
    std::uint8_t room;          // +0  room nibble the exit sits in
    std::uint8_t partner;       // +1  index of the partner record (506/508 links are mutual) [data]
    le16 x;                     // +2  trigger point; fires within 12 px Manhattan [code]
    le16 y;                     // +4
    le16 handler;               // +6  ExitHandler
};
static_assert(sizeof(ExitRecord) == 8);

enum class ExitHandler : std::uint16_t {
    HeldUp = 0,      // held bit 0x10 of 0x1390 -> partner room/position  [code B27C]
    HeldDown = 1,    // 0x40                                              [code B225]
    HeldLeft = 2,    // 0x80                                              [code B1D3]
    HeldRight = 3,   // 0x20                                              [code B180]
    Goal = 4,        // Up pressed: bit 0x20 of 0x1398 -> state 7; once per stage [code B16E, data 36/36]
    Door = 5,        // Up pressed, sound 0x20 -> partner                 [code B2CE]
};
constexpr int kExitTriggerDistance = 12;

// ---- interaction matrix (bank 7) [code 4000:06D6] ---------------------------
constexpr std::uint32_t kInteractionReach = 0x79870;    // 64x64 le16, 16 units/px, 0xFFFF = always
constexpr std::uint32_t kInteractionHandler = 0x7B870;  // 64x64 le16, bank-4 offset, 0 = none
constexpr int kObjectTypes = 64;
constexpr std::uint32_t interaction_cell(std::uint32_t table, int actor, int target) {
    return table + std::uint32_t(actor) * 128 + std::uint32_t(target) * 2;
}

// ---- object slots in RAM -----------------------------------------------------
// 40 slots of 32 bytes from 0x300 to 0x7E0: the update loop 056A and the draw
// loop 05AE both walk CX = 0x28 slots from 0x300 [code].
//   0x300-0x3A0  6 system/effect slots, allocated by B585 (poof 16, effect 11,
//                3C, 3F, text box 3D, palette fade 3B, wave 3A, timer 35)
//   0x3C0        the player
//   0x3E0        in practice the boomerang: B53D takes the first free slot from 0x3C0
//   0x400-0x7E0  32 object slots: B555 scans up, B56D scans down
// Update (056A): a slot runs its 8000:01EA handler when +00 != 0 and bit 1 of +01
// is clear; afterwards the low nibble of +11 moves into the low nibble of +10
// and is cleared (a per-frame latch of contact flags).  Draw (05AE): culled
// outside camera -16..+240 px (x) and -16..+160 px (y) unless bit 3 of +01 is set.
// Field meanings below are the ones the code uses consistently across types
// (+00..+09, +0C, +0E, +14, +16, +1C, +1E are [code]/[runtime]); the names of
// +18/+1A, +1D and +1F are per-type uses seen in a few handlers and are
// [spec] as general meanings.  This is a RAM layout, not ROM data.
struct ObjectSlot {
    std::uint8_t type;          // +00 object type 0x00-0x3F [code: AL = type]
    std::uint8_t active;        // +01 bit 0 live (AH = 1 at init), bit 1 update suspended (056A),
                                //     bit 3 never culled when drawing (05AE) [code]
    le16 x;                     // +02 position (player: 1/16 px; interaction uses +02/+04)
    le16 y;                     // +04
    std::int8_t vx;             // +06 velocity [code 622B]
    std::int8_t ax;             // +07 acceleration
    std::int8_t vy;             // +08
    std::int8_t ay;             // +09
    std::uint8_t scratch_0a[2]; // +0A
    le16 flags;                 // +0C state flags (0x20 hover, 0x400 holding, 0x1000 hurt tile, 0x2000 boomerang out)
    le16 link;                  // +0E linked slot / script link
    std::uint8_t scratch_10[4]; // +10/+11: contact flags; +11 low nibble set this frame, latched into +10
                                //     by 056A (player +10: ground/walk flags)
    le16 param;                 // +14 init parameter (delayed spawner: delay / 4 frames)
    le16 script;                // +16 enemies: current script step; player: held object slot (0x3D6)
    le16 aux_x;                 // +18 per type: attach point, script pointer, column top; player +19 = invulnerable frames (0x3D9)
    le16 aux_y;                 // +1A
    std::uint8_t counter;       // +1C frame counter
    std::uint8_t run;           // +1D player: run length (skid after 20)
    std::uint8_t original;      // +1E original type (held enemy), signboard index, variant
    std::uint8_t variant;       // +1F
};
static_assert(sizeof(ObjectSlot) == 32);
constexpr std::uint16_t kFirstSlot = 0x0300;
constexpr std::uint16_t kPlayerSlot = 0x03C0;
constexpr std::uint16_t kFirstObjectSlot = 0x0400;
constexpr std::uint16_t kLastSlot = 0x07E0;
constexpr int kSlotCount = (kLastSlot - kFirstSlot) / 32 + 1;          // 40
constexpr int kSystemSlotCount = (kPlayerSlot - kFirstSlot) / 32;      // 6
constexpr int kObjectSlotCount = (kLastSlot - kFirstObjectSlot) / 32 + 1;  // 32

/// Spawn type -> object type created (first element) and, for the delayed
/// spawner 0x1B, the type it turns into.  [code 8000:00DA; runtime: 29 types seen]
struct SpawnChain { std::uint8_t first, final_type; };
constexpr std::uint8_t kDelayedSpawner = 0x1B;
constexpr SpawnChain kSpawnObject[43] = {
    {0x1B, 0x03}, {0x1B, 0x04}, {0x12, 0x12}, {0x08, 0x08}, {0x1B, 0x05}, {0x1B, 0x07},
    {0x1B, 0x17}, {0x1B, 0x18}, {0x19, 0x19}, {0x1A, 0x1A}, {0x1C, 0x1C}, {0x1C, 0x1C},
    {0x1C, 0x1C}, {0x1C, 0x1C}, {0x1D, 0x1D}, {0x1E, 0x1E}, {0x1F, 0x1F}, {0x20, 0x20},
    {0x21, 0x21}, {0x22, 0x22}, {0x23, 0x23}, {0x24, 0x24}, {0x25, 0x25}, {0x1B, 0x26},
    {0x27, 0x27}, {0x28, 0x28}, {0x1B, 0x12}, {0x2A, 0x2A}, {0x2B, 0x2B}, {0x2C, 0x2C},
    {0x1B, 0x2D}, {0x1B, 0x07}, {0x1B, 0x17}, {0x32, 0x32}, {0x32, 0x32}, {0x31, 0x31},
    {0x1B, 0x05}, {0x1B, 0x2E}, {0x33, 0x33}, {0x33, 0x33}, {0x34, 0x34}, {0x35, 0x35},
    {0x35, 0x35},
};

}  // namespace mmr::fmt
