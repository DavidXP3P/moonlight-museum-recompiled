// Game states and the RAM variables that drive them.  These are RAM layouts
// observed in the running game, not ROM data; see docs/gameplay_logic.md.
#pragma once

#include <cstdint>

namespace mmr::fmt {

/// State word at RAM 0x1380; handlers in the 20-word table at 4000:B5A2 [code].
enum class GameState : std::uint16_t {
    Title = 0,            // 1616  [runtime]
    Gameplay = 1,         // 2A4B  frame loop: input, objects, HLT to vblank [code]
    LoadStory = 2,        // 17E5  museum stage select (menu EC00), then 3, 9 or 19 [code, runtime]
    StageEntry = 3,       // 2409  saves slots 0 and 4 [runtime]
    ReloadRoom = 4,       // 24BA  [runtime]
    ExitOrDoor = 5,       // 25A6  checkpoint (not 0x61xx/0x62xx), then 4 [code]
    RestartRoom = 6,      // 2622  pause item 2 [code]
    StageClear = 7,       // 208E  [runtime]
    TitleIntro = 8,       // C294  own line IRQ C27B, object 0x38 [code]
    StoryTrigger = 9,     // 1AE4  lookup 2000:EDDF [runtime]
    StoryPanel = 10,      // 21CE  [runtime]
    MapSelect = 11,       // 187D  [runtime]
    TitleMenu = 12,       // 18EE  ticket (save file) select, menu module F410/F60B [code, runtime]
    LostLife = 13,        // 27A4  lost life / game over [runtime]
    ToMap = 14,           // 1ABE  -> 11 [runtime]
    LoadStory2 = 15,      // 17E5  same handler as 2 (museum) [runtime]
    Continue = 16,        // 2641  loads slots 0 and 4 [runtime]
    QuitAfterGameOver = 17,  // 2960 [runtime]
    Ending = 18,          // 1995  [runtime]
    WorldGraphics = 19,   // 1F92  [runtime]
};
constexpr int kGameStateCount = 20;
constexpr std::uint32_t kStateHandlerTable = 0x4B5A2;

/// RAM addresses with an established meaning [code unless marked].
namespace ram {
constexpr std::uint16_t World = 0x130A;            // 0-5, the museum's selection (4000:ED24, F255) [runtime]
constexpr std::uint16_t Vision = 0x130C;           // 0-5
constexpr std::uint16_t State = 0x1380;
constexpr std::uint16_t GameOverChoice = 0x1384;   // 0 / 0xFF, toggled left/right (4000:270A) [runtime]
constexpr std::uint16_t FrameCounter = 0x138E;
constexpr std::uint16_t InputHeld = 0x1390;        // after orientation remap 4000:BFD6 [runtime]
constexpr std::uint16_t InputPressed = 0x1392;
constexpr std::uint16_t Scratch = 0x1394;          // 0x01FF in play, death effect's RNG, goal radius, story idle count
constexpr std::uint16_t ModeFlags = 0x1398;        // bit0 vertical play, bit5 (0x20) goal reached
constexpr std::uint16_t EventFlags = 0x1399;       // bit1 ending done, bit2 script end, bit5 game cleared, bit7 new record
constexpr std::uint16_t CameraBiasB = 0x13AC;      // high nibble target
constexpr std::uint16_t CameraBiasA = 0x13AE;      // low nibble target
constexpr std::uint16_t StoryIndex = 0x13C0;
constexpr std::uint16_t ExitTablePtr = 0x13C2;
constexpr std::uint16_t LiveMask = 0x13C8;         // 32 bits: placement IDs currently alive
constexpr std::uint16_t OnceMask = 0x13CC;         // 32 bits: once-only placements already used
constexpr std::uint16_t PiecesMask = 0x13D0;       // bits 0-2 stage pieces, bit 7 gate opened
constexpr std::uint16_t KeysMask = 0x13D1;
constexpr std::uint16_t LockedMask = 0x13D2;
constexpr std::uint16_t SwitchMask = 0x13D4;       // buttons 0x23, hit switches 0x1F -> gates 0x24
constexpr std::uint16_t LeverMask = 0x13D6;        // lever 0x22 -> gates 0x28
constexpr std::uint16_t BreakableMask = 0x13D8;
constexpr std::uint16_t CollectedMask = 0x13DA;    // main collectible 0x32 IDs (0x13DA/0x13DC)
constexpr std::uint16_t CollectCount = 0x13DE;
constexpr std::uint16_t CollectShown = 0x13DF;
constexpr std::uint16_t Hp = 0x13E0;               // checkpoint block 0x13E0-0x13FF starts here
constexpr std::uint16_t Lives = 0x13E1;
constexpr std::uint16_t HeartMask = 0x13E8;
constexpr std::uint16_t ExtraLifeMask = 0x13E9;
constexpr std::uint16_t Backup = 0x13EA;           // copy of the masks + HP + lives (4000:B0BB / B11A)
constexpr std::uint16_t SignIndex = 0x13FD;
constexpr std::uint16_t StageId = 0x13FE;          // world/stage/room nibbles
constexpr std::uint16_t Timer = 0x1440;            // 32-bit time-attack counter
constexpr std::uint16_t Progress = 0x1480;         // 60-byte ProgressBlock
constexpr std::uint16_t Invulnerable = 0x03D9;     // player slot +0x19
constexpr std::uint16_t HeldObject = 0x03D6;       // player slot +0x16
constexpr std::uint16_t ClimbFlags = 0x03D2;
}  // namespace ram

/// Input bits of RAM 0x1390/0x1392 [runtime].
namespace input {
constexpr std::uint16_t YUp = 0x01, YRight = 0x02, YDown = 0x04, YLeft = 0x08;
constexpr std::uint16_t Up = 0x10, Right = 0x20, Down = 0x40, Left = 0x80;
constexpr std::uint16_t Start = 0x200, A = 0x400, B = 0x800;
}  // namespace input

}  // namespace mmr::fmt
