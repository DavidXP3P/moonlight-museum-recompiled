#include "game_driver.hpp"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <fstream>

#include "assets.hpp"
#include "bpe.hpp"

namespace mmr {


namespace {
constexpr std::uint32_t kStoryTable = 0x2EDDF;  // 2000:EDDF, 15 entries of 6 bytes
constexpr int kStageTotal = 36;

// Story script system
constexpr std::uint32_t kScriptPtrs   = 0x4BB84;  // 14 near pointers in bank 4
constexpr std::uint32_t kScriptBase   = 0x20000;   // scripts live in bank 2
// Addresses the program holds as instruction operands.  They are read from the code in the ROM,
// so a translation patch that moves the data (and the operand with it) is followed:
//   4000:BEEF  MOV SI,D9DF   font tiles in segment 2000 (codes 0x00-0xAF, then labels)
//   4000:F279  MOV BP,F027   museum sprite tiles (digits, stars, arrow) in segment F000
//   4000:0DE6  MOV BP,ES:[1399+BX]   the key config pages' table in bank 1 (also 0DF4/0E05/0E13)
constexpr std::uint32_t kFontOperand = 0x4BEF0, kSharedOperand = 0x4F27A, kConfigOperand = 0x40DE9;
constexpr unsigned kSharedDest        = 0x36F0;     // RAM dest for shared tiles
constexpr unsigned kPanelDest         = 0x2010;     // RAM dest for panel tiles (tile 1)
constexpr int kPanelRow = 1, kPanelCol = 4;         // top-left of panel on screen 2 [code F17C]

// Text box object 0x3D: 4 lines of 24 glyphs in tile memory from tile 0x1A0, drawn as 3 rows
// of 24 sprites (palette 5) 10 px apart; the wait cursor uses tiles 0x198-0x19F (palette 7).
constexpr unsigned kTextTileBase = 0x1A0;
constexpr int kTextWidth = 24;
constexpr unsigned kCursorTiles = 0x2D95F, kCursorTile = 0x198;
constexpr int kStoryOriginX = 12, kStoryOriginY = 110;     // DX = 0x0C6E [code 1BCF]
constexpr int kCursorX = 206, kCursorY = 132;
constexpr int kCursorBob[8] = {0, 0, 0, 0, 0, -1, -2, -1};   // cs:BE2E
constexpr std::uint8_t kStoryWindow[4] = {8, 108, 216, 140}; // ports 0x0C-0x0F [code 1BB5]
constexpr std::uint8_t kStorySpritePal[16] = {               // ports 0x30-0x3F on entering state 9
    0x20, 0x43, 0x00, 0x42, 0x27, 0x54, 0x20, 0x54, 0x77, 0x77, 0x20, 0x74, 0x77, 0x77, 0x00, 0x62,
};
constexpr int kStoryFadeSpeed = 16;           // F5 0-3 call D6AE with AX = 0x10
constexpr int kStoryIdleLimit = 750;          // 0x2EE frames after the script ends
// The first panel's decode runs into the frame the story's display comes on: it starts at line 2,
// or line 28 after a world's last stage (runtime: the replayed prologue, world 1's ending).
constexpr int kStoryFirstLine = 2, kStoryFirstLineClear = 28;
constexpr int kFade0250End = 61;             // 086A's 61 iterations
constexpr int kStoryExitStep = 8, kStoryExitDark = 63, kStoryExitEnd = 127;
// Frames the original's loop stays busy decoding a bank F panel (F4 1-27); raw screens (F4 0,
// 28-30) take one frame.  Measured in Mesen over all 14 scripts, the frames follow the decoder's
// cycles (bpe::Stream::cycles): 4 up to 143857 cycles, 5 from 144619 on, a frame more for every
// 40704 (one frame of 159 lines) beyond.  Panels 1 and 2, shown only in the ending (script 10),
// start earlier in their frame and take one frame less (runtime).
constexpr std::uint32_t kPanelBusyFrom5 = 144240, kFrameCycles = 159 * 256;
int panel_busy_frames(int n, std::uint32_t cycles) {
    const long over = long(cycles) - long(kPanelBusyFrom5);
    const int frames = 5 + int(over >= 0 ? over / long(kFrameCycles) : -((-over + long(kFrameCycles) - 1) / long(kFrameCycles)));
    return std::max(1, frames - (n == 1 || n == 2 ? 1 : 0));
}
constexpr unsigned kRawTileBase = 236;        // AL = 0xEC [code F1AE, F1B9]

constexpr int kFadeSpeed  = 3;   // frames per fade step (0→7 in 21 frames ≈ 0.28 s)
constexpr int kClearHold  = 120; // frames to hold on stage clear before fade-out
constexpr int kDeathHold  = 90;  // frames before game-over fade-out

// Namco logo (state 8): 61 tiles at ROM 0x79492 -> tile 100.  Each letter is a 4x3 sprite
// block (the (R) mark one sprite) with its own sprite palette.  A letter appears at its spawn
// frame, steps every palette nibble one shade toward 0x7420 every 8 frames starting 7 frames
// later, starts stepping back down 359 frames after spawning and is removed after 407.
// Sprites are listed in spawn order, which decides who wins where blocks overlap.
constexpr std::uint32_t kNamcoTileRom = 0x79492;
constexpr unsigned kNamcoTileCount = 61;
constexpr unsigned kNamcoTileBase = 100;
constexpr unsigned kNamcoTileRam = 0x2000 + kNamcoTileBase * 16;
constexpr std::uint16_t kNamcoTarget = 0x7420;
constexpr int kNamcoStepFrames = 8, kNamcoFirstStep = 7, kNamcoFadeOut = 359, kNamcoLife = 407;
constexpr int kNamcoEnd = 601;

struct NamcoLetter {
    int x, y;
    unsigned tile;      // first tile, relative to kNamcoTileBase
    int w, h;           // in tiles
    int spawn;
    unsigned pal;       // sprite palette 0-7
};
constexpr NamcoLetter kNamcoLetters[6] = {
    { 67, 60, 12, 4, 3,  10, 4},  // a
    {128, 60, 36, 4, 3,  25, 6},  // c
    { 95, 60, 24, 4, 3,  45, 5},  // m
    { 40, 60,  0, 4, 3,  70, 0},  // n
    {156, 60, 48, 4, 3,  90, 7},  // o
    {186, 60, 60, 1, 1, 130, 1},  // (R)
};

// Title (state 0), 4000:1616.  Background palettes fade in from white, one shade per nibble
// every 4 frames.  Start/A (accepted from frame 32) opens the menu drawn by 4000:1512: items
// stack from y=84 every 20 px, "vision" (SRAM slot 0) first, then "cleared" (slots 1-3), then
// "new game".  The selected item uses the 13x2 graphics at x=60 with sprite palette 3, the
// others the 11x2 graphics at x=68 with sprite palette 2.
constexpr int kTitleFadeFirst = 7, kTitleFadeStep = 4, kTitleFadeLast = 31, kTitleInputDelay = 32;
struct MenuItem { std::uint32_t normal, selected; unsigned tile; };
constexpr MenuItem kMenuItems[3] = {   // UI table 3 entries n and n+4, bank 3
    {0x38DA7, 0x39209, 434},   // はじめから
    {0x38F1D, 0x393C3, 460},   // クリアしたところから
    {0x39093, 0x3957D, 486},   // ビジョンのとちゅうから
};
constexpr unsigned kMenuTiles = 26;
constexpr int kMenuTop = 84, kMenuSpacing = 20;
// Selected item for (present items, cursor 0-5), cs:15FD.  Bit 0 = vision, bit 1 = cleared.
constexpr std::uint8_t kMenuSelect[4][6] = {
    {0, 0, 0, 0, 0, 0}, {2, 0, 2, 0, 2, 0}, {1, 0, 1, 0, 1, 0}, {2, 0, 1, 2, 0, 1},
};
constexpr std::uint8_t kTitleDimmed[16] = {   // 4000:172B
    0x00, 0x00, 0x00, 0x10, 0x10, 0x11, 0x00, 0x00, 0x30, 0x54, 0x00, 0x21, 0x00, 0x00, 0x00, 0x00,
};
constexpr int kConfirmFadeFirst = 2, kConfirmFadeStep = 8, kConfirmFrames = 63;
constexpr unsigned kSoundCursor = 0x2B, kSoundConfirm = 0x2F, kSoundCancel = 0x30;

// Ticket select (state 12): raw screen 0x7105 -> screen 2 backdrop, 0x7104 -> screen 1 with
// palettes, sprite tiles A000:A6B0 -> tile 0x46, sprite palettes 9000:FA40, layouts 9000:FA50.
constexpr std::uint32_t kTicketSpriteTiles = 0xAA6B0, kTicketSpritePal = 0x9FA40, kLayoutTable = 0x9FA50;
constexpr unsigned kTicketTileDest = 0x2460;
constexpr int kTicketFirstLoop = 8;          // the original spends 7 frames loading (runtime)
constexpr int kSaveFirstLoop = 7;
constexpr int kGameplayLcdWait = 2;          // after state 4 the LCD comes on in the third frame (runtime)            // state 11 loads one frame faster (runtime)
constexpr int kTicketSlide = 40;             // 0x131F counts to 0x28
constexpr int kTicketExitEnd = 60;           // 4000:0250 fade from the deciding frame, then the next state
constexpr unsigned kSoundSelect = 0x2E, kSoundBuzzer = 0x31;

// Museum (state 2): raw screen 0x7103 -> screen 2 backdrop, 0x7102 -> screen 1 at tile 0x15 with
// palettes, sprite tiles F000:F027 -> 0x36F0, sprite palettes 9000:FA30.
constexpr std::uint32_t kMuseumSpritePal = 0x9FA30;
constexpr int kMuseumFirstLoop = 6;          // first menu frame after the setup (runtime)
// The setup runs into the first menu frame: the display comes on at line 19, or 17 coming back
// from the gallery (runtime).  Those lines go with the original's museum sprite stream, which
// the decoder takes 73574 cycles over; another stream (a translation's) moves them a line per 256.
constexpr int kMuseumFirstLine = 19, kMuseumFirstLineGallery = 17;
constexpr long kSharedStreamCycles = 73574;
constexpr int kMuseumExitEnd = 60;           // 4000:0250 fade from the deciding frame, then the next state
constexpr unsigned kSoundMuseum = 0x3C, kSoundWorld = 0x2D;
constexpr unsigned kDigitTile = 0x0F6F;      // '0', palette 7
constexpr unsigned kStarTile = 0x0D7E, kBigStarTile = 0x097F, kArrowTile = 0x0F83;
constexpr std::uint16_t kArrowPos[3] = {0x0A0C, 0x0A17, 0x0A5A};   // cs:EF2F

// Stage title card (4000:2319): "VISION" (bank 3 0x7300, BPE) and the stage number glyphs of UI
// table 0 (bank 3 0x81A9) on screen 2 over a black screen 1; vertical stages add a 12-tile hint.
constexpr std::uint8_t kCardPalettes[16] = {
    0x77, 0x77, 0x20, 0x64, 0x32, 0x64, 0x77, 0x77, 0x10, 0x42, 0x77, 0x77, 0x00, 0x63, 0x00, 0x63,
};
constexpr std::uint32_t kCardVision = 0x37300, kCardGlyphs = 0x381A9, kCardHint = 0x38CCB;
constexpr std::uint32_t kStageMusic = 0x800CC;     // 8000:00CC, per world [code 1C4B]
constexpr int kCardFadeSpeed = 8, kCardMusicFrame = 0x50, kCardInputFrame = 0x51;
constexpr int kCardLimit = 0xC8, kCardLimitVertical = 0xC8 + 0x177;
constexpr std::uint16_t kCardButtons = 0x0EF0;
constexpr int kCardExitDark = 61, kGameplayFadeSpeed = 4;

// Frames state 4 (4000:24BA) spends loading each room before gameplay resumes, measured in Mesen
// for all 216 rooms (emu: redirect the dispatcher to state 4, count frames until state 1).
struct RoomLoad { std::uint16_t room; std::uint8_t frames; };
constexpr RoomLoad kRoomLoadFrames[] = {
    {0x1101, 19}, {0x1102, 11}, {0x1103, 17}, {0x1201, 14}, {0x1202, 16}, {0x1203, 14}, {0x1204, 15}, {0x1301, 15},
    {0x1302, 15}, {0x1303, 15}, {0x1401, 20}, {0x1402, 20}, {0x1403, 20}, {0x1501, 15}, {0x1502, 15}, {0x1503, 11},
    {0x1504, 15}, {0x1505, 15}, {0x1506, 19}, {0x1601, 19}, {0x1602, 15}, {0x1603, 15}, {0x1604, 20}, {0x1605, 11},
    {0x1606, 11}, {0x1607, 11}, {0x2101, 15}, {0x2102, 15}, {0x2103, 17}, {0x2104, 19}, {0x2105, 16}, {0x2201, 8},
    {0x2202, 12}, {0x2203, 19}, {0x2204, 13}, {0x2205, 19}, {0x2206, 18}, {0x2301, 19}, {0x2302, 19}, {0x2303, 19},
    {0x2401, 18}, {0x2402, 15}, {0x2403, 15}, {0x2404, 12}, {0x2405, 13}, {0x2501, 15}, {0x2502, 19}, {0x2503, 14},
    {0x2505, 11}, {0x2601, 14}, {0x2602, 19}, {0x2603, 12}, {0x2605, 18}, {0x2607, 14}, {0x3101, 19}, {0x3102, 19},
    {0x3103, 20}, {0x3201, 15}, {0x3202, 19}, {0x3203, 11}, {0x3204, 13}, {0x3205, 13}, {0x3206, 11}, {0x3301, 18},
    {0x3302, 19}, {0x3303, 11}, {0x3304, 11}, {0x3305, 19}, {0x3306, 15}, {0x3401, 12}, {0x3402, 13}, {0x3403, 19},
    {0x3404, 19}, {0x3405, 13}, {0x3501, 12}, {0x3502, 19}, {0x3503, 13}, {0x3504, 13}, {0x3505, 15}, {0x3506, 13},
    {0x3507, 13}, {0x3508, 19}, {0x3601, 11}, {0x3602, 18}, {0x3603, 9}, {0x3604, 13}, {0x3605, 20}, {0x3606, 13},
    {0x3607, 9}, {0x3608, 12}, {0x3609, 15}, {0x360A, 9}, {0x360B, 15}, {0x4101, 19}, {0x4102, 19}, {0x4103, 12},
    {0x4104, 19}, {0x4105, 10}, {0x4201, 15}, {0x4202, 15}, {0x4203, 13}, {0x4204, 13}, {0x4205, 17}, {0x4206, 15},
    {0x4301, 15}, {0x4302, 11}, {0x4303, 13}, {0x4304, 19}, {0x4305, 15}, {0x4306, 15}, {0x4307, 19}, {0x4401, 9},
    {0x4402, 11}, {0x4403, 15}, {0x4404, 15}, {0x4405, 19}, {0x4406, 15}, {0x4407, 11}, {0x4501, 17}, {0x4502, 19},
    {0x4503, 14}, {0x4504, 13}, {0x4505, 13}, {0x4506, 13}, {0x4507, 15}, {0x4508, 12}, {0x4601, 11}, {0x4602, 13},
    {0x4603, 13}, {0x4604, 19}, {0x4605, 15}, {0x4606, 12}, {0x4607, 19}, {0x4608, 11}, {0x4609, 15}, {0x5101, 11},
    {0x5102, 11}, {0x5103, 11}, {0x5104, 11}, {0x5105, 13}, {0x5106, 19}, {0x5107, 11}, {0x5108, 19}, {0x5201, 15},
    {0x5202, 15}, {0x5203, 15}, {0x5204, 15}, {0x5301, 13}, {0x5302, 13}, {0x5303, 13}, {0x5304, 13}, {0x5305, 15},
    {0x5306, 19}, {0x5307, 20}, {0x5401, 20}, {0x5402, 19}, {0x5403, 19}, {0x5404, 20}, {0x5501, 15}, {0x5502, 15},
    {0x5503, 13}, {0x5504, 13}, {0x5505, 19}, {0x5506, 19}, {0x5601, 19}, {0x5602, 19}, {0x5603, 15}, {0x5604, 18},
    {0x5605, 13}, {0x5606, 19}, {0x6101, 10}, {0x6102, 18}, {0x6103, 8}, {0x6104, 18}, {0x6105, 18}, {0x6106, 8},
    {0x6107, 18}, {0x6108, 8}, {0x6201, 8}, {0x6202, 12}, {0x6203, 8}, {0x6204, 12}, {0x6205, 8}, {0x6206, 14},
    {0x6207, 8}, {0x6208, 18}, {0x6209, 8}, {0x6301, 8}, {0x6302, 19}, {0x6303, 19}, {0x6304, 18}, {0x6305, 10},
    {0x6401, 18}, {0x6402, 12}, {0x6403, 18}, {0x6404, 16}, {0x6405, 14}, {0x6406, 18}, {0x6407, 18}, {0x6408, 12},
    {0x6501, 19}, {0x6502, 19}, {0x6503, 19}, {0x6504, 18}, {0x6601, 10}, {0x6602, 19}, {0x6603, 15}, {0x6604, 19},
    {0x6605, 14}, {0x6606, 12}, {0x6607, 19}, {0x6608, 19}, {0x6609, 19}, {0x660A, 12}, {0x660B, 12}, {0x660C, 12},
};

int room_load_frames(unsigned room) {
    for (const auto& r : kRoomLoadFrames)
        if (r.room == room) return r.frames;
    return 8;
}

// Frames state 4 takes after a door (state 5), from the state 4 frame to the state 1 frame, measured
// in Mesen for every door destination (emu/measure_door_loads.lua): the time depends on where in
// the room Klonoa enters.  Rooms reached otherwise use kRoomLoadFrames.
struct DoorLoad { std::uint8_t stage, room; std::uint16_t x, y; std::uint8_t down, frames; };
constexpr DoorLoad kDoorLoadFrames[] = {
// DOOR_LOADS_BEGIN
    {0x11, 0x01, 0x5E80, 0x0840, 0, 19}, {0x11, 0x02, 0x0100, 0x0E40, 0, 11}, {0x11, 0x02, 0x1E80, 0x0E40, 0, 11}, {0x11, 0x03, 0x0100, 0x0840, 0, 17},
    {0x12, 0x01, 0x2E80, 0x0740, 0, 13}, {0x12, 0x02, 0x0100, 0x0F40, 0, 15}, {0x12, 0x02, 0x1E80, 0x09C0, 0, 15}, {0x12, 0x02, 0x1E80, 0x0F40, 0, 15},
    {0x12, 0x02, 0x1E80, 0x1540, 0, 15}, {0x12, 0x03, 0x0100, 0x0540, 0, 13}, {0x12, 0x03, 0x0100, 0x0B40, 0, 13}, {0x12, 0x04, 0x0100, 0x1E40, 0, 15},
    {0x13, 0x01, 0x1E80, 0x1040, 0, 32}, {0x13, 0x01, 0x1E80, 0x1940, 0, 32}, {0x13, 0x02, 0x0100, 0x1540, 0, 32}, {0x13, 0x02, 0x0100, 0x1E40, 0, 32},
    {0x13, 0x02, 0x1E80, 0x0C40, 0, 32}, {0x13, 0x02, 0x1E80, 0x1B40, 0, 32}, {0x13, 0x03, 0x0100, 0x0E40, 0, 32}, {0x13, 0x03, 0x0100, 0x1D40, 0, 32},
    {0x14, 0x01, 0x3800, 0x0330, 1, 20}, {0x14, 0x01, 0x5C00, 0x0330, 1, 20}, {0x14, 0x02, 0x0400, 0x0330, 1, 20}, {0x14, 0x02, 0x1C00, 0x0330, 1, 20},
    {0x14, 0x02, 0x3800, 0x0D40, 0, 20}, {0x14, 0x02, 0x5B00, 0x0330, 1, 20}, {0x14, 0x02, 0x5C00, 0x0D40, 0, 20}, {0x14, 0x03, 0x0400, 0x0E40, 0, 20},
    {0x14, 0x03, 0x1C00, 0x0E40, 0, 20}, {0x14, 0x03, 0x5B00, 0x0E40, 0, 20}, {0x15, 0x01, 0x0100, 0x0940, 0, 15}, {0x15, 0x01, 0x0F00, 0x0340, 1, 15},
    {0x15, 0x01, 0x3E80, 0x0740, 0, 15}, {0x15, 0x02, 0x0100, 0x0740, 0, 15}, {0x15, 0x02, 0x3E80, 0x0D40, 0, 15}, {0x15, 0x03, 0x0100, 0x0940, 0, 11},
    {0x15, 0x03, 0x0100, 0x1E40, 0, 11}, {0x15, 0x04, 0x0100, 0x0540, 0, 15}, {0x15, 0x04, 0x3E80, 0x0940, 0, 15}, {0x15, 0x05, 0x0100, 0x0740, 0, 15},
    {0x15, 0x05, 0x0100, 0x0D40, 0, 15}, {0x15, 0x05, 0x0F00, 0x0D40, 0, 15}, {0x15, 0x05, 0x3E80, 0x0540, 0, 15}, {0x15, 0x06, 0x2E80, 0x0740, 0, 19},
    {0x15, 0x06, 0x2E80, 0x0D40, 0, 19}, {0x15, 0x06, 0x2E80, 0x1940, 0, 19}, {0x16, 0x01, 0x0100, 0x0E40, 0, 20}, {0x16, 0x01, 0x0100, 0x1E40, 0, 20},
    {0x16, 0x01, 0x0100, 0x2E40, 0, 20}, {0x16, 0x01, 0x1E80, 0x0E40, 0, 20}, {0x16, 0x01, 0x1E80, 0x1E40, 0, 20}, {0x16, 0x01, 0x1E80, 0x2E40, 0, 20},
    {0x16, 0x02, 0x3E80, 0x0E40, 0, 15}, {0x16, 0x03, 0x0100, 0x0E40, 0, 15}, {0x16, 0x04, 0x2E80, 0x0E40, 0, 19}, {0x16, 0x04, 0x2E80, 0x1E40, 0, 19},
    {0x16, 0x05, 0x0100, 0x0E40, 0, 11}, {0x16, 0x05, 0x1E80, 0x0E40, 0, 11}, {0x16, 0x06, 0x0100, 0x0E40, 0, 11}, {0x16, 0x06, 0x0100, 0x1E40, 0, 11},
    {0x16, 0x07, 0x0100, 0x0E40, 0, 11}, {0x16, 0x07, 0x1E80, 0x0E40, 0, 11}, {0x21, 0x01, 0x3E80, 0x0A40, 0, 15}, {0x21, 0x02, 0x0100, 0x0A40, 0, 15},
    {0x21, 0x02, 0x3100, 0x0340, 1, 15}, {0x21, 0x03, 0x0100, 0x0D40, 0, 17}, {0x21, 0x03, 0x4100, 0x0D40, 0, 17}, {0x21, 0x04, 0x2E80, 0x0B40, 0, 19},
    {0x21, 0x04, 0x2E80, 0x1D40, 0, 19}, {0x21, 0x05, 0x0100, 0x0B40, 0, 17}, {0x22, 0x01, 0x0E80, 0x0840, 0, 8}, {0x22, 0x02, 0x0100, 0x0840, 0, 13},
    {0x22, 0x02, 0x2500, 0x0300, 1, 13}, {0x22, 0x03, 0x0100, 0x0740, 0, 19}, {0x22, 0x03, 0x2500, 0x1D40, 0, 19}, {0x22, 0x04, 0x0100, 0x0B40, 0, 12},
    {0x22, 0x04, 0x2E80, 0x0740, 0, 12}, {0x22, 0x05, 0x1E80, 0x0B40, 0, 19}, {0x22, 0x05, 0x1E80, 0x1F40, 0, 19}, {0x22, 0x06, 0x0100, 0x0F40, 0, 19},
    {0x23, 0x01, 0x2E80, 0x0940, 0, 35}, {0x23, 0x01, 0x2E80, 0x1D40, 0, 35}, {0x23, 0x02, 0x0100, 0x0940, 0, 35}, {0x23, 0x02, 0x0100, 0x1D40, 0, 35},
    {0x23, 0x02, 0x2100, 0x1D40, 0, 35}, {0x23, 0x02, 0x2D00, 0x1D40, 0, 35}, {0x23, 0x03, 0x2100, 0x0300, 1, 35}, {0x23, 0x03, 0x2D00, 0x0300, 1, 35},
    {0x24, 0x01, 0x5D00, 0x0B40, 0, 18}, {0x24, 0x02, 0x0100, 0x0A40, 0, 14}, {0x24, 0x02, 0x3D00, 0x02C0, 1, 14}, {0x24, 0x03, 0x1E80, 0x0540, 0, 14},
    {0x24, 0x03, 0x1E80, 0x1C40, 0, 14}, {0x24, 0x04, 0x0100, 0x0740, 0, 12}, {0x24, 0x04, 0x2E80, 0x0D40, 0, 12}, {0x24, 0x05, 0x0100, 0x0D40, 0, 12},
    {0x25, 0x01, 0x0300, 0x0D40, 0, 31}, {0x25, 0x02, 0x0100, 0x0740, 0, 35}, {0x25, 0x02, 0x0100, 0x1D40, 0, 35}, {0x25, 0x02, 0x0D00, 0x02C0, 1, 35},
    {0x25, 0x02, 0x2E80, 0x1D40, 0, 35}, {0x25, 0x03, 0x0100, 0x1340, 0, 31}, {0x25, 0x05, 0x0E80, 0x0740, 0, 27}, {0x25, 0x05, 0x0E80, 0x1D40, 0, 27},
    {0x26, 0x01, 0x3E80, 0x0940, 0, 14}, {0x26, 0x02, 0x0100, 0x1940, 0, 19}, {0x26, 0x02, 0x2E80, 0x1940, 0, 19}, {0x26, 0x03, 0x0100, 0x0540, 0, 12},
    {0x26, 0x03, 0x0100, 0x2D40, 0, 12}, {0x26, 0x05, 0x1E80, 0x0D40, 0, 18}, {0x26, 0x05, 0x1E80, 0x1F40, 0, 18}, {0x26, 0x05, 0x1E80, 0x2D40, 0, 18},
    {0x26, 0x07, 0x0100, 0x0B40, 0, 14}, {0x26, 0x07, 0x0100, 0x1D40, 0, 14}, {0x31, 0x01, 0x5900, 0x0D40, 0, 19}, {0x31, 0x02, 0x0300, 0x0CC0, 0, 19},
    {0x31, 0x02, 0x5900, 0x0340, 1, 19}, {0x31, 0x03, 0x0300, 0x0340, 1, 19}, {0x32, 0x01, 0x0100, 0x0640, 0, 31}, {0x32, 0x01, 0x0100, 0x0E40, 0, 31},
    {0x32, 0x01, 0x0100, 0x1E40, 0, 31}, {0x32, 0x01, 0x1E80, 0x0840, 0, 31}, {0x32, 0x01, 0x1E80, 0x0E40, 0, 31}, {0x32, 0x01, 0x1E80, 0x1740, 0, 31},
    {0x32, 0x01, 0x1E80, 0x1E40, 0, 31}, {0x32, 0x02, 0x0100, 0x0940, 0, 35}, {0x32, 0x02, 0x0100, 0x1140, 0, 35}, {0x32, 0x02, 0x0100, 0x1E40, 0, 35},
    {0x32, 0x02, 0x2E80, 0x0640, 0, 35}, {0x32, 0x02, 0x2E80, 0x0E40, 0, 35}, {0x32, 0x02, 0x2E80, 0x1E40, 0, 35}, {0x32, 0x03, 0x0E80, 0x0940, 0, 27},
    {0x32, 0x03, 0x0E80, 0x1140, 0, 27}, {0x32, 0x03, 0x0E80, 0x1E40, 0, 27}, {0x32, 0x04, 0x0100, 0x0640, 0, 29}, {0x32, 0x04, 0x0100, 0x0E40, 0, 29},
    {0x32, 0x04, 0x2E80, 0x0640, 0, 29}, {0x32, 0x04, 0x2E80, 0x0E40, 0, 29}, {0x32, 0x05, 0x0100, 0x0740, 0, 29}, {0x32, 0x05, 0x0100, 0x0E40, 0, 29},
    {0x32, 0x05, 0x2E80, 0x0740, 0, 29}, {0x32, 0x05, 0x2E80, 0x0E40, 0, 29}, {0x32, 0x06, 0x0100, 0x0640, 0, 27}, {0x32, 0x06, 0x0100, 0x0E40, 0, 27},
    {0x32, 0x06, 0x0100, 0x1740, 0, 27}, {0x32, 0x06, 0x0100, 0x1E40, 0, 27}, {0x33, 0x01, 0x0100, 0x0B40, 0, 19}, {0x33, 0x01, 0x0100, 0x1E40, 0, 19},
    {0x33, 0x01, 0x2900, 0x01C0, 1, 19}, {0x33, 0x01, 0x2E80, 0x1E40, 0, 19}, {0x33, 0x02, 0x0100, 0x1E40, 0, 19}, {0x33, 0x02, 0x0900, 0x1E40, 0, 19},
    {0x33, 0x02, 0x2E80, 0x1340, 0, 19}, {0x33, 0x03, 0x0100, 0x0340, 0, 11}, {0x33, 0x03, 0x0100, 0x1D40, 0, 11}, {0x33, 0x04, 0x0E80, 0x0B40, 0, 11},
    {0x33, 0x04, 0x0E80, 0x1E40, 0, 11}, {0x33, 0x05, 0x2E80, 0x1E40, 0, 19}, {0x33, 0x06, 0x0100, 0x1E40, 0, 15}, {0x33, 0x06, 0x1E80, 0x0D40, 0, 15},
    {0x34, 0x01, 0x2E80, 0x0840, 0, 13}, {0x34, 0x02, 0x0100, 0x0840, 0, 13}, {0x34, 0x02, 0x0100, 0x2840, 0, 13}, {0x34, 0x02, 0x0E80, 0x0540, 0, 13},
    {0x34, 0x02, 0x0E80, 0x0B40, 0, 13}, {0x34, 0x02, 0x0E80, 0x1540, 0, 13}, {0x34, 0x02, 0x0E80, 0x2540, 0, 13}, {0x34, 0x02, 0x0E80, 0x2D40, 0, 13},
    {0x34, 0x03, 0x0100, 0x0D40, 0, 19}, {0x34, 0x03, 0x0100, 0x1540, 0, 19}, {0x34, 0x04, 0x0100, 0x0D40, 0, 19}, {0x34, 0x04, 0x0100, 0x1340, 0, 19},
    {0x34, 0x04, 0x0100, 0x1D40, 0, 19}, {0x34, 0x05, 0x2E80, 0x0840, 0, 13}, {0x35, 0x01, 0x0700, 0x02C0, 1, 13}, {0x35, 0x01, 0x2900, 0x02C0, 1, 13},
    {0x35, 0x02, 0x0100, 0x0540, 0, 19}, {0x35, 0x02, 0x0100, 0x1540, 0, 19}, {0x35, 0x02, 0x0100, 0x1D40, 0, 19}, {0x35, 0x02, 0x0700, 0x1D40, 0, 19},
    {0x35, 0x02, 0x2900, 0x1D40, 0, 19}, {0x35, 0x02, 0x2E80, 0x0540, 0, 19}, {0x35, 0x02, 0x2E80, 0x0D40, 0, 19}, {0x35, 0x02, 0x2E80, 0x1D40, 0, 19},
    {0x35, 0x03, 0x0100, 0x0540, 0, 13}, {0x35, 0x04, 0x0100, 0x0540, 0, 13}, {0x35, 0x05, 0x0100, 0x1D40, 0, 15}, {0x35, 0x06, 0x2E80, 0x0540, 0, 13},
    {0x35, 0x07, 0x2E80, 0x0D40, 0, 13}, {0x35, 0x08, 0x2E80, 0x1D40, 0, 19}, {0x36, 0x01, 0x1E80, 0x0D40, 0, 11}, {0x36, 0x02, 0x0100, 0x0D40, 0, 19},
    {0x36, 0x02, 0x0100, 0x1D40, 0, 19}, {0x36, 0x02, 0x0100, 0x2940, 0, 19}, {0x36, 0x02, 0x1E80, 0x0840, 0, 19}, {0x36, 0x02, 0x1E80, 0x0D40, 0, 19},
    {0x36, 0x02, 0x1E80, 0x1D40, 0, 19}, {0x36, 0x02, 0x1E80, 0x2D40, 0, 19}, {0x36, 0x03, 0x0100, 0x0D40, 0, 9}, {0x36, 0x03, 0x0E80, 0x0440, 0, 9},
    {0x36, 0x03, 0x0E80, 0x0740, 0, 9}, {0x36, 0x04, 0x0100, 0x0440, 0, 13}, {0x36, 0x04, 0x0100, 0x0740, 0, 13}, {0x36, 0x05, 0x0100, 0x1AC0, 0, 19},
    {0x36, 0x05, 0x2E80, 0x0D40, 0, 19}, {0x36, 0x05, 0x2E80, 0x1D40, 0, 19}, {0x36, 0x06, 0x2E80, 0x0AC0, 0, 13}, {0x36, 0x07, 0x0100, 0x0D40, 0, 9},
    {0x36, 0x07, 0x0E80, 0x0340, 0, 9}, {0x36, 0x07, 0x0E80, 0x0C40, 0, 9}, {0x36, 0x08, 0x0100, 0x0340, 0, 13}, {0x36, 0x08, 0x0100, 0x0C40, 0, 13},
    {0x36, 0x08, 0x2900, 0x0D40, 0, 13}, {0x36, 0x09, 0x0100, 0x0840, 0, 15}, {0x36, 0x09, 0x0100, 0x0D40, 0, 15}, {0x36, 0x09, 0x0100, 0x1D40, 0, 15},
    {0x36, 0x09, 0x1900, 0x02D0, 1, 15}, {0x36, 0x0A, 0x0100, 0x0340, 0, 9}, {0x36, 0x0A, 0x0E80, 0x0940, 0, 9}, {0x36, 0x0B, 0x3E80, 0x0540, 0, 15},
    {0x41, 0x01, 0x0100, 0x0D40, 0, 19}, {0x41, 0x02, 0x0500, 0x0200, 1, 19}, {0x41, 0x02, 0x2E80, 0x1D40, 0, 19}, {0x41, 0x03, 0x0700, 0x0E40, 0, 12},
    {0x41, 0x03, 0x2E80, 0x0BC0, 0, 12}, {0x41, 0x04, 0x0100, 0x0BC0, 0, 19}, {0x41, 0x04, 0x5E80, 0x08C0, 0, 19}, {0x41, 0x04, 0x5E80, 0x0E40, 0, 19},
    {0x41, 0x05, 0x0100, 0x08C0, 0, 10}, {0x41, 0x05, 0x0100, 0x0E40, 0, 10}, {0x42, 0x01, 0x3E80, 0x0740, 0, 15}, {0x42, 0x02, 0x0100, 0x0740, 0, 15},
    {0x42, 0x02, 0x3E80, 0x06C0, 0, 15}, {0x42, 0x03, 0x0100, 0x06C0, 0, 13}, {0x42, 0x03, 0x1D00, 0x0D40, 0, 13}, {0x42, 0x04, 0x0100, 0x0740, 0, 13},
    {0x42, 0x04, 0x1D00, 0x0300, 1, 13}, {0x42, 0x05, 0x0500, 0x0D40, 0, 17}, {0x42, 0x05, 0x4E80, 0x0740, 0, 17}, {0x42, 0x06, 0x0500, 0x0300, 1, 15},
    {0x43, 0x01, 0x0D00, 0x0E40, 0, 15}, {0x43, 0x01, 0x2500, 0x0E40, 0, 15}, {0x43, 0x01, 0x3E80, 0x0740, 0, 15}, {0x43, 0x01, 0x3E80, 0x0E40, 0, 15},
    {0x43, 0x02, 0x0100, 0x0740, 0, 11}, {0x43, 0x02, 0x0100, 0x0E40, 0, 11}, {0x43, 0x03, 0x0D00, 0x0210, 1, 13}, {0x43, 0x03, 0x1100, 0x0D40, 0, 13},
    {0x43, 0x03, 0x2500, 0x0210, 1, 13}, {0x43, 0x04, 0x0100, 0x05C0, 0, 19}, {0x43, 0x04, 0x0500, 0x0200, 1, 19}, {0x43, 0x04, 0x2E80, 0x0C40, 0, 19},
    {0x43, 0x04, 0x2E80, 0x1540, 0, 19}, {0x43, 0x05, 0x0100, 0x0C40, 0, 15}, {0x43, 0x05, 0x0100, 0x1540, 0, 15}, {0x43, 0x06, 0x1900, 0x1E40, 0, 15},
    {0x43, 0x06, 0x1E80, 0x05C0, 0, 15}, {0x43, 0x07, 0x1100, 0x0200, 1, 19}, {0x44, 0x01, 0x0100, 0x0940, 0, 9}, {0x44, 0x01, 0x0E80, 0x0540, 0, 9},
    {0x44, 0x02, 0x0100, 0x0540, 0, 11}, {0x44, 0x03, 0x1700, 0x01E0, 1, 15}, {0x44, 0x03, 0x1F00, 0x01F0, 1, 15}, {0x44, 0x03, 0x3E80, 0x0340, 0, 15},
    {0x44, 0x03, 0x3E80, 0x0E40, 0, 15}, {0x44, 0x04, 0x1700, 0x0E40, 0, 15}, {0x44, 0x04, 0x1F00, 0x0E40, 0, 15}, {0x44, 0x04, 0x3E80, 0x0240, 0, 15},
    {0x44, 0x04, 0x3E80, 0x07C0, 0, 15}, {0x44, 0x05, 0x0100, 0x0D40, 0, 19}, {0x44, 0x05, 0x0100, 0x12C0, 0, 19}, {0x44, 0x05, 0x0100, 0x1E40, 0, 19},
    {0x44, 0x05, 0x2E80, 0x0540, 0, 19}, {0x44, 0x05, 0x2E80, 0x1D40, 0, 19}, {0x44, 0x06, 0x0100, 0x1140, 0, 15}, {0x44, 0x07, 0x0100, 0x0940, 0, 11},
    {0x45, 0x01, 0x4E80, 0x0E40, 0, 17}, {0x45, 0x02, 0x0B00, 0x02C0, 1, 19}, {0x45, 0x02, 0x2E80, 0x0540, 0, 19}, {0x45, 0x03, 0x0100, 0x0E40, 0, 15},
    {0x45, 0x03, 0x3D00, 0x01D0, 1, 15}, {0x45, 0x04, 0x0100, 0x0C40, 0, 13}, {0x45, 0x04, 0x2D00, 0x0D40, 0, 13}, {0x45, 0x05, 0x0100, 0x0840, 0, 13},
    {0x45, 0x05, 0x2E80, 0x0C40, 0, 13}, {0x45, 0x06, 0x0100, 0x0540, 0, 13}, {0x45, 0x06, 0x2E80, 0x0840, 0, 13}, {0x45, 0x07, 0x0B00, 0x0E40, 0, 15},
    {0x45, 0x07, 0x3E80, 0x0440, 0, 15}, {0x45, 0x08, 0x0100, 0x0440, 0, 13}, {0x46, 0x01, 0x0100, 0x0540, 0, 27}, {0x46, 0x02, 0x0100, 0x0540, 0, 29},
    {0x46, 0x02, 0x2E80, 0x0540, 0, 29}, {0x46, 0x03, 0x0E80, 0x0440, 0, 29}, {0x46, 0x03, 0x0E80, 0x2E40, 0, 29}, {0x46, 0x04, 0x0100, 0x0440, 0, 36},
    {0x46, 0x04, 0x2100, 0x01C0, 1, 36}, {0x46, 0x05, 0x0100, 0x0540, 0, 31}, {0x46, 0x05, 0x1300, 0x1D40, 0, 31}, {0x46, 0x06, 0x0100, 0x0540, 0, 29},
    {0x46, 0x06, 0x2E80, 0x0540, 0, 29}, {0x46, 0x07, 0x0100, 0x0540, 0, 35}, {0x46, 0x07, 0x0100, 0x1140, 0, 35}, {0x46, 0x07, 0x0100, 0x1940, 0, 35},
    {0x46, 0x07, 0x2E80, 0x0540, 0, 35}, {0x46, 0x08, 0x0100, 0x0540, 0, 27}, {0x46, 0x08, 0x0100, 0x1940, 0, 27}, {0x46, 0x08, 0x0E80, 0x0540, 0, 27},
    {0x46, 0x08, 0x0E80, 0x1140, 0, 27}, {0x46, 0x08, 0x0E80, 0x1940, 0, 27}, {0x46, 0x09, 0x1E80, 0x0540, 0, 31}, {0x46, 0x09, 0x1E80, 0x1940, 0, 31},
    {0x51, 0x01, 0x1D00, 0x0940, 0, 11}, {0x51, 0x02, 0x1B00, 0x0D40, 0, 11}, {0x51, 0x02, 0x1E80, 0x0940, 0, 11}, {0x51, 0x03, 0x0100, 0x0940, 0, 11},
    {0x51, 0x03, 0x0300, 0x0D40, 0, 11}, {0x51, 0x03, 0x1D00, 0x0D40, 0, 11}, {0x51, 0x03, 0x1E80, 0x0940, 0, 11}, {0x51, 0x04, 0x0100, 0x0940, 0, 11},
    {0x51, 0x04, 0x1E80, 0x0740, 0, 11}, {0x51, 0x05, 0x0100, 0x0940, 0, 13}, {0x51, 0x05, 0x0100, 0x1540, 0, 13}, {0x51, 0x05, 0x0100, 0x1D40, 0, 13},
    {0x51, 0x05, 0x0100, 0x2740, 0, 13}, {0x51, 0x05, 0x0500, 0x1D40, 0, 13}, {0x51, 0x05, 0x0D00, 0x0540, 0, 13}, {0x51, 0x06, 0x0100, 0x0940, 0, 19},
    {0x51, 0x06, 0x2E80, 0x0940, 0, 19}, {0x51, 0x06, 0x2E80, 0x1540, 0, 19}, {0x51, 0x06, 0x2E80, 0x1D40, 0, 19}, {0x51, 0x07, 0x0100, 0x0B40, 0, 11},
    {0x51, 0x07, 0x0100, 0x1640, 0, 11}, {0x51, 0x07, 0x0E80, 0x0940, 0, 11}, {0x51, 0x08, 0x2E80, 0x0B40, 0, 19}, {0x51, 0x08, 0x2E80, 0x1640, 0, 19},
    {0x52, 0x01, 0x0100, 0x0B40, 0, 31}, {0x52, 0x01, 0x0100, 0x1D40, 0, 31}, {0x52, 0x02, 0x0100, 0x0B40, 0, 31}, {0x52, 0x02, 0x0100, 0x1340, 0, 31},
    {0x52, 0x02, 0x0100, 0x1D40, 0, 31}, {0x52, 0x02, 0x1E80, 0x0B40, 0, 31}, {0x52, 0x02, 0x1E80, 0x1D40, 0, 31}, {0x52, 0x03, 0x0100, 0x1D40, 0, 31},
    {0x52, 0x03, 0x1E80, 0x0B40, 0, 31}, {0x52, 0x03, 0x1E80, 0x1340, 0, 31}, {0x52, 0x03, 0x1E80, 0x1D40, 0, 31}, {0x52, 0x04, 0x1E80, 0x1D40, 0, 31},
    {0x53, 0x01, 0x2500, 0x0340, 1, 29}, {0x53, 0x01, 0x2E80, 0x0940, 0, 29}, {0x53, 0x02, 0x0100, 0x0740, 0, 30}, {0x53, 0x02, 0x0B00, 0x0340, 1, 30},
    {0x53, 0x02, 0x2500, 0x0D40, 0, 30}, {0x53, 0x02, 0x2700, 0x0540, 0, 30}, {0x53, 0x03, 0x0900, 0x0540, 0, 30}, {0x53, 0x03, 0x0B00, 0x0CC0, 0, 30},
    {0x53, 0x03, 0x2500, 0x0340, 1, 30}, {0x53, 0x03, 0x2E80, 0x0B40, 0, 30}, {0x53, 0x04, 0x0100, 0x0B40, 0, 30}, {0x53, 0x04, 0x2500, 0x0CC0, 0, 30},
    {0x53, 0x04, 0x2700, 0x0540, 0, 30}, {0x53, 0x04, 0x2E80, 0x0B40, 0, 30}, {0x53, 0x05, 0x0100, 0x1940, 0, 32}, {0x53, 0x06, 0x1B00, 0x2B40, 0, 36},
    {0x53, 0x06, 0x1E80, 0x0B40, 0, 36}, {0x53, 0x06, 0x1E80, 0x2740, 0, 36}, {0x53, 0x07, 0x0100, 0x0B40, 0, 36}, {0x53, 0x07, 0x0100, 0x1B40, 0, 36},
    {0x53, 0x07, 0x2700, 0x1D40, 0, 36}, {0x53, 0x07, 0x2D00, 0x1940, 0, 36}, {0x54, 0x01, 0x0700, 0x1340, 0, 36}, {0x54, 0x01, 0x0B00, 0x1B40, 0, 36},
    {0x54, 0x01, 0x2700, 0x1340, 0, 36}, {0x54, 0x01, 0x2700, 0x1B40, 0, 36}, {0x54, 0x02, 0x0300, 0x0540, 0, 35}, {0x54, 0x02, 0x0300, 0x0F40, 0, 35},
    {0x54, 0x02, 0x0300, 0x1540, 0, 35}, {0x54, 0x03, 0x0300, 0x0D40, 0, 36}, {0x54, 0x03, 0x2D00, 0x0D40, 0, 36}, {0x54, 0x04, 0x0300, 0x1540, 0, 36},
    {0x54, 0x04, 0x0F00, 0x0B40, 0, 36}, {0x54, 0x04, 0x2900, 0x0B40, 0, 36}, {0x55, 0x01, 0x0100, 0x0940, 0, 15}, {0x55, 0x01, 0x0100, 0x1D40, 0, 15},
    {0x55, 0x01, 0x1E80, 0x1140, 0, 15}, {0x55, 0x01, 0x1E80, 0x1D40, 0, 15}, {0x55, 0x02, 0x0100, 0x1140, 0, 15}, {0x55, 0x02, 0x0100, 0x1D40, 0, 15},
    {0x55, 0x02, 0x1E80, 0x0740, 0, 15}, {0x55, 0x02, 0x1E80, 0x0C40, 0, 15}, {0x55, 0x02, 0x1E80, 0x1D40, 0, 15}, {0x55, 0x03, 0x0100, 0x0740, 0, 13},
    {0x55, 0x03, 0x0100, 0x0C40, 0, 13}, {0x55, 0x04, 0x0100, 0x0D40, 0, 13}, {0x55, 0x04, 0x2E80, 0x0540, 0, 13}, {0x55, 0x04, 0x2E80, 0x0B40, 0, 13},
    {0x55, 0x05, 0x0100, 0x1540, 0, 19}, {0x55, 0x05, 0x0100, 0x1B40, 0, 19}, {0x55, 0x06, 0x2E80, 0x0940, 0, 19}, {0x55, 0x06, 0x2E80, 0x1D40, 0, 19},
    {0x56, 0x01, 0x0100, 0x0B40, 0, 19}, {0x56, 0x01, 0x0100, 0x1B40, 0, 19}, {0x56, 0x01, 0x1E80, 0x0D40, 0, 19}, {0x56, 0x01, 0x1E80, 0x1B40, 0, 19},
    {0x56, 0x01, 0x1E80, 0x2D40, 0, 19}, {0x56, 0x02, 0x2E80, 0x1B40, 0, 19}, {0x56, 0x03, 0x1E80, 0x0B40, 0, 15}, {0x56, 0x04, 0x0100, 0x0B40, 0, 19},
    {0x56, 0x04, 0x0100, 0x1D40, 0, 19}, {0x56, 0x04, 0x2E80, 0x1D40, 0, 19}, {0x56, 0x05, 0x0100, 0x0D40, 0, 13}, {0x56, 0x05, 0x0100, 0x1D40, 0, 13},
    {0x56, 0x05, 0x2E80, 0x0D40, 0, 13}, {0x56, 0x06, 0x0100, 0x0D40, 0, 19}, {0x56, 0x06, 0x0100, 0x2D40, 0, 19}, {0x61, 0x01, 0x1E80, 0x05C0, 0, 10},
    {0x61, 0x02, 0x0100, 0x05C0, 0, 18}, {0x61, 0x02, 0x5E80, 0x0940, 0, 18}, {0x61, 0x03, 0x0100, 0x0940, 0, 8}, {0x61, 0x03, 0x0E80, 0x0940, 0, 8},
    {0x61, 0x04, 0x0100, 0x0940, 0, 18}, {0x61, 0x04, 0x5E80, 0x0940, 0, 18}, {0x61, 0x05, 0x0100, 0x0940, 0, 18}, {0x61, 0x05, 0x5E80, 0x0940, 0, 18},
    {0x61, 0x06, 0x0100, 0x0940, 0, 8}, {0x61, 0x06, 0x0E80, 0x0940, 0, 8}, {0x61, 0x07, 0x0100, 0x0940, 0, 18}, {0x61, 0x07, 0x5E80, 0x0940, 0, 18},
    {0x61, 0x08, 0x0100, 0x0940, 0, 8}, {0x62, 0x01, 0x0E80, 0x0540, 0, 24}, {0x62, 0x02, 0x0100, 0x2D40, 0, 28}, {0x62, 0x02, 0x0E80, 0x0540, 0, 28},
    {0x62, 0x03, 0x0100, 0x0D40, 0, 24}, {0x62, 0x03, 0x0E80, 0x0D40, 0, 24}, {0x62, 0x04, 0x0100, 0x2D40, 0, 28}, {0x62, 0x04, 0x0E80, 0x0540, 0, 28},
    {0x62, 0x05, 0x0100, 0x0840, 0, 24}, {0x62, 0x05, 0x0E80, 0x0840, 0, 24}, {0x62, 0x06, 0x0100, 0x0540, 0, 30}, {0x62, 0x06, 0x0E80, 0x3D40, 0, 30},
    {0x62, 0x07, 0x0100, 0x0D40, 0, 24}, {0x62, 0x07, 0x0E80, 0x0540, 0, 24}, {0x62, 0x08, 0x0100, 0x0940, 0, 35}, {0x62, 0x08, 0x0100, 0x5D40, 0, 35},
    {0x62, 0x09, 0x0E80, 0x0D40, 0, 24}, {0x63, 0x01, 0x0E80, 0x0E40, 0, 24}, {0x63, 0x02, 0x0100, 0x0E40, 0, 35}, {0x63, 0x02, 0x5E80, 0x0E40, 0, 35},
    {0x63, 0x03, 0x0100, 0x0E40, 0, 35}, {0x63, 0x03, 0x5E80, 0x0C40, 0, 35}, {0x63, 0x04, 0x0100, 0x0C40, 0, 35}, {0x63, 0x04, 0x5E80, 0x0E40, 0, 35},
    {0x63, 0x05, 0x0100, 0x0E40, 0, 26}, {0x64, 0x01, 0x5E80, 0x0940, 0, 18}, {0x64, 0x02, 0x0100, 0x0540, 0, 12}, {0x64, 0x02, 0x0100, 0x2340, 0, 12},
    {0x64, 0x03, 0x0100, 0x0740, 0, 18}, {0x64, 0x03, 0x5E80, 0x0740, 0, 18}, {0x64, 0x04, 0x0100, 0x4D40, 0, 16}, {0x64, 0x04, 0x0E80, 0x0540, 0, 16},
    {0x64, 0x05, 0x0100, 0x0540, 0, 14}, {0x64, 0x05, 0x0E80, 0x3940, 0, 14}, {0x64, 0x06, 0x0100, 0x0B40, 0, 18}, {0x64, 0x06, 0x5E80, 0x0740, 0, 18},
    {0x64, 0x07, 0x0100, 0x0D40, 0, 18}, {0x64, 0x07, 0x5E80, 0x0940, 0, 18}, {0x64, 0x08, 0x2E80, 0x0D40, 0, 12}, {0x65, 0x01, 0x0300, 0x1D40, 0, 19},
    {0x65, 0x01, 0x1F00, 0x1140, 0, 19}, {0x65, 0x01, 0x2300, 0x1140, 0, 19}, {0x65, 0x01, 0x2300, 0x1540, 0, 19}, {0x65, 0x01, 0x2700, 0x1140, 0, 19},
    {0x65, 0x01, 0x2D00, 0x1740, 0, 19}, {0x65, 0x01, 0x2D00, 0x1B40, 0, 19}, {0x65, 0x02, 0x2B00, 0x0B40, 0, 19}, {0x65, 0x02, 0x2B00, 0x1340, 0, 19},
    {0x65, 0x03, 0x0300, 0x0D40, 0, 19}, {0x65, 0x03, 0x0300, 0x1140, 0, 19}, {0x65, 0x03, 0x1300, 0x1B40, 0, 19}, {0x65, 0x03, 0x2300, 0x1B40, 0, 19},
    {0x65, 0x04, 0x0300, 0x1140, 0, 19}, {0x65, 0x04, 0x0300, 0x1540, 0, 19}, {0x65, 0x04, 0x2D00, 0x1D40, 0, 19}, {0x66, 0x01, 0x1E80, 0x0640, 0, 10},
    {0x66, 0x02, 0x0100, 0x1540, 0, 19}, {0x66, 0x02, 0x2E80, 0x0940, 0, 19}, {0x66, 0x03, 0x0100, 0x0D40, 0, 14}, {0x66, 0x03, 0x1E80, 0x1940, 0, 14},
    {0x66, 0x04, 0x0100, 0x0F40, 0, 19}, {0x66, 0x04, 0x2E80, 0x1940, 0, 19}, {0x66, 0x05, 0x0100, 0x0F40, 0, 14}, {0x66, 0x05, 0x1E80, 0x0F40, 0, 14},
    {0x66, 0x06, 0x0100, 0x0D40, 0, 12}, {0x66, 0x06, 0x2E80, 0x0940, 0, 12}, {0x66, 0x07, 0x0100, 0x0940, 0, 18}, {0x66, 0x07, 0x0100, 0x1D40, 0, 18},
    {0x66, 0x07, 0x2E80, 0x1340, 0, 18}, {0x66, 0x08, 0x0100, 0x1140, 0, 19}, {0x66, 0x08, 0x2E80, 0x1740, 0, 19}, {0x66, 0x09, 0x2E80, 0x1D40, 0, 19},
    {0x66, 0x0A, 0x0100, 0x0D40, 0, 12}, {0x66, 0x0A, 0x2E80, 0x0D40, 0, 12}, {0x66, 0x0B, 0x0100, 0x0B40, 0, 12}, {0x66, 0x0B, 0x2E80, 0x0D40, 0, 12},
    {0x66, 0x0C, 0x0100, 0x0D40, 0, 12},
// DOOR_LOADS_END
};

int door_load_frames(unsigned stage, unsigned room, unsigned x, unsigned y, bool down) {
    for (const auto& d : kDoorLoadFrames)
        if (d.stage == stage && d.room == room && d.x == x && d.y == y && bool(d.down) == down) return d.frames;
    return room_load_frames(stage << 8 | room);
}

// Frames state 4 takes for a stage's first room after its title card, which loads more than a
// room change (measured in Mesen by forcing state 3 for each stage; world 6 from the EX stage
// recordings; 0 would fall back to the room table).  Index (world - 1) * 6 + stage - 1.
constexpr std::uint8_t kStageLoadFrames[36] = {
    19, 13, 32, 20, 15, 19,   15,  8, 35, 18, 31, 14,   19, 31, 19, 13, 13, 11,
    19, 15, 15,  9, 17, 27,   11, 31, 29, 36, 15, 19,   10, 24, 24, 18, 19, 10,
};

int stage_load_frames(unsigned room) {
    const unsigned world = room >> 12, stage = (room >> 8) & 15;
    if ((room & 0xFF) == 1 && world >= 1 && world <= 6 && stage >= 1 && stage <= 6) {
        const int n = kStageLoadFrames[(world - 1) * 6 + stage - 1];
        if (n) return n;
    }
    return room_load_frames(room);
}

// Gallery (4000:1F92): raw screen 0x7108 on screen 1 at tile 1, the world picture (bank 0, 20 x 18
// tiles from tile 0x1C, attributes at 0x3840) revealed two cells per piece in the order of the
// piece table at bank 3 0x9A2B; 22 overlay tiles from bank 3 0x7B69 at tile 0x1EA.
constexpr std::uint32_t kGalleryPieces = 0x39A2B, kGalleryOverlay = 0x37B69;
constexpr int kGalleryPieceCount = 180;
// The picture decode keeps the loop busy: the frame's raw screen shows first, the picture and the
// loop six frames later (runtime).
constexpr int kGalleryEntryScreen = 3, kGalleryEntryLoop = 9;

// Goal iris (4000:3B5E, HBlank handlers 3A6D / 3AE0 for vertical stages).
constexpr int kIrisRadius = 0x8C, kIrisFrames = 200, kIrisFadeStep = 16;
constexpr std::uint8_t kIrisControl = 0x2E;

// Stage clear (4000:208E): "VISION" (bank 3 0x7300) and "CLEAR." (0x74D7) on screen 2 over the
// gallery screen; at frame 80 object 0x3A starts the HBlank wave (D925) for 250 frames, at 300 the
// lettering tiles are replaced from bank 3 0x7CC9, at 400 the new-world banner shows if 0x1399
// bit 6 is set.
constexpr std::uint32_t kClearLetters = 0x374D7, kClearAltTiles = 0x37CC9, kSineTable = 0x4B5CA;
constexpr int kClearScreen = 3, kClearWorld = 8;
constexpr int kClearWaveFrame = 0x50, kClearWaveLength = 250, kClearSwapFrame = 300, kClearBannerFrame = 400;
constexpr int kClearLimit = 2000, kClearExitEnd = 62, kClearNoStoryWait = 64;
// Loading the world's gallery keeps the loop's first frame busy: the display comes on at this line
// of it, and from world 2 on the loop starts a frame later (runtime, by world).
constexpr int kClearLoopByWorld[7] = {9, 9, 10, 10, 10, 10, 10};
constexpr int kClearFirstLine[7] = {125, 125, 7, 0, 0, 30, 15};
constexpr unsigned kSoundClear = 0x37, kSoundReveal = 0x38, kSoundNewWorld = 0x32;

unsigned isqrt16(unsigned v) {                     // 4000:0266
    unsigned r = 0;
    while ((r + 1) * (r + 1) <= v) ++r;
    return r;
}
constexpr int kGalleryFadeDark = 62, kGalleryReloadScreen = 63, kGalleryReloadWorld = 69, kGalleryReloadLoop = 70;
constexpr unsigned kSoundPage = 0x2C;

std::uint8_t step_nibbles(std::uint8_t v, std::uint8_t target, int dir) {
    int lo = v & 0xF, hi = v >> 4;
    const int tlo = target & 0xF, thi = target >> 4;
    if (dir > 0) { lo += lo < tlo; hi += hi < thi; }
    else { lo -= lo > 0; hi -= hi > 0; }
    return std::uint8_t(lo | hi << 4);
}

// 5x7 bitmap font, one byte per row (bits 7-3 used, left-aligned).
// Index: 0=space, 1=A .. 26=Z, 27=0 .. 36=9, 37='-', 38='!', 39='.', 40=':'
constexpr int kFontChars = 41;
constexpr std::uint8_t kFont[kFontChars][7] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00},  //   (space)
    {0x20,0x50,0x88,0xF8,0x88,0x88,0x88},  // A
    {0xF0,0x88,0x88,0xF0,0x88,0x88,0xF0},  // B
    {0x70,0x88,0x80,0x80,0x80,0x88,0x70},  // C
    {0xF0,0x88,0x88,0x88,0x88,0x88,0xF0},  // D
    {0xF8,0x80,0x80,0xF0,0x80,0x80,0xF8},  // E
    {0xF8,0x80,0x80,0xF0,0x80,0x80,0x80},  // F
    {0x70,0x88,0x80,0xB8,0x88,0x88,0x70},  // G
    {0x88,0x88,0x88,0xF8,0x88,0x88,0x88},  // H
    {0x70,0x20,0x20,0x20,0x20,0x20,0x70},  // I
    {0x38,0x10,0x10,0x10,0x10,0x90,0x60},  // J
    {0x88,0x90,0xA0,0xC0,0xA0,0x90,0x88},  // K
    {0x80,0x80,0x80,0x80,0x80,0x80,0xF8},  // L
    {0x88,0xD8,0xA8,0x88,0x88,0x88,0x88},  // M
    {0x88,0xC8,0xA8,0x98,0x88,0x88,0x88},  // N
    {0x70,0x88,0x88,0x88,0x88,0x88,0x70},  // O
    {0xF0,0x88,0x88,0xF0,0x80,0x80,0x80},  // P
    {0x70,0x88,0x88,0x88,0xA8,0x90,0x68},  // Q
    {0xF0,0x88,0x88,0xF0,0xA0,0x90,0x88},  // R
    {0x70,0x88,0x80,0x70,0x08,0x88,0x70},  // S
    {0xF8,0x20,0x20,0x20,0x20,0x20,0x20},  // T
    {0x88,0x88,0x88,0x88,0x88,0x88,0x70},  // U
    {0x88,0x88,0x88,0x88,0x50,0x50,0x20},  // V
    {0x88,0x88,0x88,0x88,0xA8,0xD8,0x88},  // W
    {0x88,0x88,0x50,0x20,0x50,0x88,0x88},  // X
    {0x88,0x88,0x50,0x20,0x20,0x20,0x20},  // Y
    {0xF8,0x08,0x10,0x20,0x40,0x80,0xF8},  // Z
    {0x70,0x88,0x98,0xA8,0xC8,0x88,0x70},  // 0
    {0x20,0x60,0x20,0x20,0x20,0x20,0x70},  // 1
    {0x70,0x88,0x08,0x10,0x20,0x40,0xF8},  // 2
    {0x70,0x88,0x08,0x30,0x08,0x88,0x70},  // 3
    {0x10,0x30,0x50,0x90,0xF8,0x10,0x10},  // 4
    {0xF8,0x80,0xF0,0x08,0x08,0x88,0x70},  // 5
    {0x70,0x88,0x80,0xF0,0x88,0x88,0x70},  // 6
    {0xF8,0x08,0x10,0x20,0x20,0x20,0x20},  // 7
    {0x70,0x88,0x88,0x70,0x88,0x88,0x70},  // 8
    {0x70,0x88,0x88,0x78,0x08,0x88,0x70},  // 9
    {0x00,0x00,0x00,0xF8,0x00,0x00,0x00},  // -
    {0x20,0x20,0x20,0x20,0x20,0x00,0x20},  // !
    {0x00,0x00,0x00,0x00,0x00,0x00,0x20},  // .
    {0x00,0x20,0x00,0x00,0x00,0x20,0x00},  // :
};

int char_index(char c) {
    if (c == ' ') return 0;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 1;
    if (c >= 'a' && c <= 'z') return c - 'a' + 1;
    if (c >= '0' && c <= '9') return c - '0' + 27;
    if (c == '-') return 37;
    if (c == '!') return 38;
    if (c == '.') return 39;
    if (c == ':') return 40;
    return 0;
}
}  // namespace

// ------------------------------------------------------------------- init --

GameDriver::GameDriver(const Rom& rom, SoundDriver& sound,
                       const std::filesystem::path& save_path)
    : rom_(rom), sound_(sound), session_(rom, sound), loop_(rom),
      save_path_(save_path) {
    session_.set_defer_room_change(true);
    load_sram();
}

bool GameDriver::start_stage(int stage_index) {
    bool ok = session_.start_stage(stage_index);
    if (ok) {
        set_state(fmt::GameState::Gameplay);
        // Fade in from black
        save_palettes();
        fade_dir_ = -1;
        fade_level_ = 7;
        darken_palettes(7);
    }
    return ok;
}

void GameDriver::set_state(fmt::GameState s) {
    state_ = s;
    counter_ = 0;
    screen_loaded_ = false;
    if (s == fmt::GameState::StageClear) clear_exit_ = 0;    // the last clear's, or ram_state() starts with 9
}

// --------------------------------------------------------------- SRAM I/O --

void GameDriver::save_sram() {
    if (save_path_.empty()) return;
    std::ofstream f(save_path_, std::ios::binary);
    if (!f) return;
    const auto& d = sram_.data();
    f.write(reinterpret_cast<const char*>(d.data()), long(d.size()));
}

void GameDriver::load_sram() {
    if (save_path_.empty()) {
        sram_ = Sram::blank();
        return;
    }
    std::ifstream f(save_path_, std::ios::binary);
    if (!f) {
        sram_ = Sram::blank();
        return;
    }
    std::vector<std::uint8_t> d(fmt::kSramSize);
    f.read(reinterpret_cast<char*>(d.data()), long(d.size()));
    if (f.gcount() != long(fmt::kSramSize)) {
        sram_ = Sram::blank();
        return;
    }
    try {
        sram_ = Sram(std::move(d));
    } catch (...) {
        sram_ = Sram::blank();
    }
}

// -------------------------------------------------------- palette fading --

void GameDriver::save_palettes() {
    for (int i = 0; i < 32; ++i)
        saved_palettes_[unsigned(i)] = session_.palette(i);
}

void GameDriver::restore_palettes() {
    for (int i = 0; i < 32; ++i)
        session_.set_palette(i, saved_palettes_[unsigned(i)]);
}

void GameDriver::darken_palettes(int amount) {
    // Each palette byte holds two 4-bit entries, each 3-bit shade (0=light, 7=dark).
    // Darken = shift shades toward 7.
    for (int i = 0; i < 32; ++i) {
        u8 orig = saved_palettes_[unsigned(i)];
        int lo = orig & 0x07;
        int hi = (orig >> 4) & 0x07;
        lo = std::min(7, lo + amount);
        hi = std::min(7, hi + amount);
        session_.set_palette(i, u8(lo | (hi << 4)));
    }
}

void GameDriver::set_all_palettes(u8 shade_bits) {
    u8 val = u8(shade_bits | (shade_bits << 4));
    for (int i = 0; i < 32; ++i)
        session_.set_palette(i, val);
}

// --------------------------------------------------------- screen helpers --

void GameDriver::blank_screen() {
    for (unsigned a = 0x800; a < 0x1000; a += 2) {
        session_.poke(a, 0);
        session_.poke(a + 1, 0);
    }
    for (unsigned a = 0x1800; a < 0x2000; a += 2) {
        session_.poke(a, 0);
        session_.poke(a + 1, 0);
    }
}

void GameDriver::load_screen_bpe(std::uint32_t rom_addr, unsigned ram_dest) {
    try {
        auto stream = bpe::decode(rom_.bytes(), rom_addr, false);
        for (unsigned i = 0; i < stream.data.size() && ram_dest + i < 0x4000; ++i)
            session_.poke(ram_dest + i, stream.data[i]);
    } catch (...) {}
}

void GameDriver::write_screen2(unsigned offset, u16 value) {
    session_.poke(0x1800 + offset, u8(value));
    session_.poke(0x1801 + offset, u8(value >> 8));
}

void GameDriver::write_tile(unsigned tile_index, const u8 bitmap[8]) {
    unsigned addr = 0x2000 + tile_index * 16;
    for (int row = 0; row < 8; ++row) {
        session_.poke(addr + row * 2,     bitmap[row]);
        session_.poke(addr + row * 2 + 1, bitmap[row]);
    }
}

void GameDriver::write_text(int row, int col, const char* text,
                             unsigned tile_base, u16 pal_bits) {
    for (int i = 0; text[i]; ++i) {
        int ci = char_index(text[i]);
        unsigned tile = tile_base + unsigned(ci);
        u16 word = u16(tile) | pal_bits;
        unsigned offset = unsigned(row * 32 + col + i) * 2;
        write_screen2(offset, word);
    }
}

void GameDriver::setup_title_screen() {
    auto rom_data = rom_.bytes();

    // The original title screen loads two raw screens (0x4F28E):
    //   Screen 7 (0x7107) → 224 tiles at tile 61, tilemap → screen 2
    //   Screen 6 (0x7106) → 61 tiles at tile 0,  tilemap → screen 1
    // Screen 1 = sky/background, Screen 2 = title logo overlay.
    constexpr std::uint32_t kScreen6 = 0x20000;  // far ptr at kRawScreenList+5*4
    constexpr unsigned kTiles6 = 61, kMetas6 = 25;
    constexpr std::uint32_t kScreen7 = 0x20748;  // far ptr at kRawScreenList+6*4
    constexpr unsigned kTiles7 = 224, kMetas7 = 21;
    constexpr unsigned kTileBase7 = 61;

    // Load Screen 6 tiles → tile RAM at tile 0 (RAM 0x2000)
    std::uint32_t src = kScreen6 + 8;
    for (unsigned i = 0; i < kTiles6 * 16 && src + i < rom_data.size(); ++i)
        session_.poke(0x2000 + i, rom_data[src + i]);

    // Load Screen 7 tiles → tile RAM at tile 61 (RAM 0x23D0)
    src = kScreen7 + 8;
    unsigned dst = 0x2000 + kTileBase7 * 16;
    for (unsigned i = 0; i < kTiles7 * 16 && src + i < rom_data.size(); ++i)
        session_.poke(dst + i, rom_data[src + i]);

    // Build Screen 7 metatile map → screen 2 (0x1800), tile_base=61
    std::uint32_t meta7 = kScreen7 + 8 + kTiles7 * 16;
    std::uint32_t grid7 = meta7 + kMetas7 * 32;
    for (int my = 0; my < 8; ++my) {
        for (int mx = 0; mx < 8; ++mx) {
            unsigned mi = rom_data[grid7 + unsigned(my * 8 + mx)];
            for (int ty = 0; ty < 4; ++ty) {
                for (int tx = 0; tx < 4; ++tx) {
                    u16 word = 0;
                    if (mi < kMetas7) {
                        auto off = meta7 + mi * 32 + unsigned(ty * 4 + tx) * 2;
                        word = u16(rom_data[off]) | u16(rom_data[off + 1] << 8);
                        unsigned tile = ((word & 0x1FF) + kTileBase7) & 0x1FF;
                        word = u16((word & 0xFE00) | tile);
                    }
                    unsigned mc = unsigned(mx * 4 + tx) & 31u;
                    unsigned mr = unsigned(my * 4 + ty) & 31u;
                    write_screen2((mr * 32 + mc) * 2, word);
                }
            }
        }
    }

    // Build Screen 6 metatile map → screen 1 (0x0800), tile_base=0
    std::uint32_t meta6 = kScreen6 + 8 + kTiles6 * 16;
    std::uint32_t grid6 = meta6 + kMetas6 * 32;
    for (int my = 0; my < 8; ++my) {
        for (int mx = 0; mx < 8; ++mx) {
            unsigned mi = rom_data[grid6 + unsigned(my * 8 + mx)];
            for (int ty = 0; ty < 4; ++ty) {
                for (int tx = 0; tx < 4; ++tx) {
                    u16 word = 0;
                    if (mi < kMetas6) {
                        auto off = meta6 + mi * 32 + unsigned(ty * 4 + tx) * 2;
                        word = u16(rom_data[off]) | u16(rom_data[off + 1] << 8);
                    }
                    unsigned mc = unsigned(mx * 4 + tx) & 31u;
                    unsigned mr = unsigned(my * 4 + ty) & 31u;
                    unsigned mapoff = (mr * 32 + mc) * 2;
                    session_.poke(0x0800 + mapoff, u8(word));
                    session_.poke(0x0801 + mapoff, u8(word >> 8));
                }
            }
        }
    }

    // Set screen palettes from raw screen data (identical for both screens)
    std::uint32_t pal_addr = grid7 + 64;
    for (int i = 0; i < 16; ++i)
        session_.set_palette(i, rom_data[pal_addr + i]);

    // Set sprite palettes (from Title handler at 0x41628, ports 0x30-0x3E)
    constexpr u8 spr_pals[16] = {
        0x00, 0x00, 0x10, 0x63, 0x26, 0x43, 0x20, 0x64,
        0x10, 0x42, 0x77, 0x77, 0x00, 0x00, 0x00, 0x63,
    };
    for (int i = 0; i < 16; ++i)
        session_.set_palette(16 + i, spr_pals[i]);

    title_ready_ = true;
}

unsigned GameDriver::put_sprite_block(unsigned spr, unsigned tile, int w, int h, int x, int y, u16 attr_bits) {
    for (int row = 0; row < h; ++row)
        for (int col = 0; col < w; ++col, ++spr, ++tile) {
            const u16 attr = u16(tile | attr_bits);
            const unsigned a = 0x1600 + spr * 4;
            session_.poke(a + 0, u8(attr));
            session_.poke(a + 1, u8(attr >> 8));
            session_.poke(a + 2, u8(y + row * 8));
            session_.poke(a + 3, u8(x + col * 8));
        }
    return spr;
}

void GameDriver::setup_namco_logo() {
    auto rom_data = rom_.bytes();
    for (unsigned i = 0; i < kNamcoTileCount * 16; ++i)
        session_.poke(kNamcoTileRam + i, rom_data[kNamcoTileRom + i]);
    for (int i = 16; i < 32; ++i)
        session_.set_palette(i, 0);
    namco_sprites_ = 0;
}

void GameDriver::update_namco_logo() {
    unsigned spr = 0;
    for (const auto& l : kNamcoLetters) {
        const int age = counter_ - l.spawn;
        if (age < 0 || age > kNamcoLife) continue;
        const int in = age < kNamcoFirstStep ? 0 : std::min(7, (age - kNamcoFirstStep) / kNamcoStepFrames + 1);
        const int out = age < kNamcoFadeOut ? 0 : std::min(7, (age - kNamcoFadeOut) / kNamcoStepFrames + 1);
        u16 pal = 0;
        for (int n = 0; n < 4; ++n) {
            const int target = (kNamcoTarget >> (n * 4)) & 0xF;
            pal = u16(pal | std::max(0, std::min(in, target) - out) << (n * 4));
        }
        session_.set_palette(int(16 + l.pal * 2), u8(pal));
        session_.set_palette(int(17 + l.pal * 2), u8(pal >> 8));
        if (age < kNamcoLife)
            spr = put_sprite_block(spr, kNamcoTileBase + l.tile, l.w, l.h, l.x, l.y, u16(l.pal << 9 | 0x2000));
    }
    namco_sprites_ = int(spr);
}

void GameDriver::draw_title_menu() {
    auto rom_data = rom_.bytes();
    const int selected = kMenuSelect[menu_present_][menu_cursor_];
    int y = kMenuTop;
    unsigned spr = 0;
    for (int item = 2; item >= 0; --item) {
        if (item > 0 && !(menu_present_ & (item == 2 ? 1 : 2))) continue;
        const MenuItem& m = kMenuItems[item];
        const bool sel = item == selected;
        const std::uint32_t src = sel ? m.selected : m.normal;
        for (unsigned i = 0; i < kMenuTiles * 16; ++i)
            session_.poke(0x2000 + m.tile * 16 + i, rom_data[src + i]);
        spr = sel ? put_sprite_block(spr, m.tile, 13, 2, 60, y, 0x2600)
                  : put_sprite_block(spr, m.tile, 11, 2, 68, y, 0x2400);
        y += kMenuSpacing;
    }
    title_sprites_ = int(spr);
}

// ------------------------------------------------------------ pause (11B6) --

namespace {
// Bank 1: the menu panels (0x0000: 4 items, 0x0829: 5 items; turned then upright), the signs'
// pictures after them (0x0829 + 2 (n + 1)), and the highlighted items (0x086D, upright then turned).
constexpr unsigned kPauseBgHead = 0x10000, kPauseBg0829 = 0x10829, kPauseMenuTable = 0x1086D;
constexpr int kPauseStep = 8, kPauseSteps = 7, kPauseFadeEnd = 61;   // 086A
constexpr int kPauseTurnFrames = 18;
constexpr std::uint8_t kHudRedrawLine = 119;
constexpr unsigned kPausePanelTiles = 0x14C, kPauseItemTiles = 0x1BF;
constexpr unsigned kPauseSaveFrom = 0x34C0;   // the menu's graphics overwrite the sprite tiles from here
constexpr unsigned kSoundPause = 0x33, kSoundPauseCursor = 0x2B, kSoundPauseConfirm = 0x2F, kSoundPauseCancel = 0x30;
// 1051: the menu's sprite palettes (ports 0x30-0x3F); 13BA: the game's.
constexpr std::uint8_t kPausePalettes[16] = {0x32, 0x65, 0x32, 0x54, 0x26, 0x43, 0x20, 0x64,
                                   0x27, 0x53, 0x00, 0x00, 0x20, 0x74, 0x00, 0x00};
constexpr std::uint8_t kGameSpritePalettes[16] = {0x00, 0x70, 0x00, 0x42, 0x27, 0x54, 0x20, 0x54,
                                        0x10, 0x64, 0x00, 0x74, 0x00, 0x62, 0x00, 0x64};
}  // namespace

// 1051: the menu panel, with a fifth item (the orientation switch) on stages before the furthest.
void GameDriver::pause_load_menu() {
    const auto ram = session_.ram();
    const bool vert = session_.vertical();
    session_.hud_clear();                            // C370
    for (unsigned i = 0; i < 16; ++i) session_.set_palette(16 + int(i), kPausePalettes[i]);
    if (pause_.sign) {                               // the sign's picture, turned on turned stages
        const auto pic = bpe::decode(rom_.bytes(), 0x10000 + rom_.u16(kPauseBg0829 + 2 * (ram[0x13FD] + 1u)), false);
        for (unsigned i = 0; i < pic.data.size() && kPauseSaveFrom + i < 0x4000; ++i)
            session_.poke(kPauseSaveFrom + i, pic.data[i]);
        if (vert) session_.turn_tile_range(kPausePanelTiles, 0x7E);
        return;
    }
    const unsigned stage = ram[0x13FF];
    const bool five = stage < ram[0x148F] && (stage & 0xF0) != 0x60;
    pause_.items = five ? 5 : 4;
    const unsigned table = five ? kPauseBg0829 : kPauseBgHead;
    const auto panel = bpe::decode(rom_.bytes(), 0x10000 + rom_.u16(table + 2 * (vert ? 0 : 1)), false);
    for (unsigned i = 0; i < panel.data.size() && kPauseSaveFrom + i < 0x4000; ++i)
        session_.poke(kPauseSaveFrom + i, panel.data[i]);
    pause_load_item();
}

// The decode of a sign's picture starts at line 2 and runs over two frames; on world 1's stages
// (line interrupts at 31, 55, 135 and VBlank, about 3500 cycles in all) it ends at line
// (cycles + 3500) / 256 - 316, which measured in Mesen for all 32 signs of the original and of a
// translation.  Up to line 31 counts as early (the line 31 interrupt is still to come), from 55 on
// as late.
int GameDriver::sign_decode_end() const {
    const auto ram = session_.ram();
    const auto pic = bpe::decode(rom_.bytes(), 0x10000 + rom_.u16(kPauseBg0829 + 2 * (ram[0x13FD] + 1u)), false);
    const long line = (long(pic.cycles) + 3500) / 256 - 316;
    return line < 32 ? 20 : line < 55 ? 40 : 100;
}

// 1106: the highlighted item's graphics.
void GameDriver::pause_load_item() {
    const int index = pause_.cursor + (session_.vertical() ? 5 : 0);
    const auto item = bpe::decode(rom_.bytes(), 0x10000 + rom_.u16(kPauseMenuTable + 2u * unsigned(index)), false);
    for (unsigned i = 0; i < item.data.size() && 0x3BF0 + i < 0x4000; ++i)
        session_.poke(0x3BF0 + i, item.data[i]);
}

// DCB8: a w x h block of sprites from tile on, each attribute byte (palette and flips) following
// the block's tiles.  Returns the next sprite table address.
unsigned GameDriver::sprite_block(unsigned at, unsigned tile, int w, int h, int x, int y) {
    const auto ram = session_.ram();
    unsigned attrs = 0x2000 + (tile + unsigned(w * h)) * 16;
    for (int r = 0; r < h; ++r)
        for (int c = 0; c < w; ++c, ++tile, ++attrs, at += 4) {
            const u16 attr = u16(((tile | 0x2000) & 0xF1FF) | unsigned(ram[attrs]) << 8);
            session_.poke(at, u8(attr));
            session_.poke(at + 1, u8(attr >> 8));
            session_.poke(at + 2, u8(y + 8 * r));
            session_.poke(at + 3, u8(x + 8 * c));
        }
    return at;
}

// The loop's drawing: the highlighted item, then the panel (11B6), or the sign (1138: 14 x 9
// sprites, the turned version column by column from the right).
void GameDriver::pause_draw() {
    unsigned at = 0x1600;
    const bool vert = session_.vertical();
    if (pause_.sign) {
        const auto ram = session_.ram();
        unsigned tile = kPausePanelTiles, attrs = 0x3CA0;
        for (int a = 0; a < 9; ++a)
            for (int b = 0; b < 14; ++b, ++tile, ++attrs, at += 4) {
                const u16 attr = u16(((tile | 0x2000) & 0xF1FF) | unsigned(ram[attrs]) << 8);
                session_.poke(at, u8(attr));
                session_.poke(at + 1, u8(attr >> 8));
                session_.poke(at + 2, u8(vert ? 0x10 + 8 * b : 0x24 + 8 * a));
                session_.poke(at + 3, u8(vert ? 0x8C - 8 * a : 0x38 + 8 * b));
            }
    } else if (vert) {
        at = sprite_block(at, kPauseItemTiles, 2, 9, 0x82 - 12 * pause_.cursor, 0x24);
        at = sprite_block(at, kPausePanelTiles, 9, 11, 0x50, 0x1C);
    } else {
        at = sprite_block(at, kPauseItemTiles, 9, 2, 0x4C, 0x2A + 12 * pause_.cursor);
        at = sprite_block(at, kPausePanelTiles, 11, 9, 0x44, 0x24);
    }
    pause_.sprites = int(at - 0x1600) / 4;
}

// DC8: the key config page (8 x 10 at 0x34C0) and the other layout's label (6 x 2 at 0x3A10)
// from the bank 1 table at 0x11399 (the operand at 4000:0DE9), for the layout shown and the
// orientation.
void GameDriver::config_load() {
    const unsigned bx = session_.vertical() ? 2 : 0;
    const std::uint32_t table = 0x10000 + rom_.u16(kConfigOperand);
    auto load = [&](unsigned entry, unsigned dest) {
        const auto d = bpe::decode(rom_.bytes(), 0x10000 + rom_.u16(table + entry + bx), false);
        for (unsigned i = 0; i < d.data.size() && dest + i < 0x4000; ++i) session_.poke(dest + i, d.data[i]);
    };
    if (!pause_.config_b) { load(0x0, 0x34C0); load(0xC, 0x3A10); }
    else { load(0x8, 0x3A10); load(0x4, 0x34C0); }
}

// 0E27: left/right switch the layout shown, confirm keeps it (0x1398 bit 1, bit 2 when turned),
// B cancels; either way 1051 and 1106 bring the menu back with item 2 highlighted.
fmt::GameState GameDriver::config_step(u16 pressed) {
    const bool vert = session_.vertical();
    const int f = ++pause_.config;
    pause_.ctrl = 0x2F;
    const u16 raw = pressed, rp = session_.layout_buttons(raw);
    if (rp & (fmt::input::Left | fmt::input::Right)) {
        pause_.config_b = !pause_.config_b;
        config_load();
        sound_.play(kSoundPauseCursor);
    }
    unsigned at = 0x1600;
    if (!vert) {
        if (!pause_.config_b) {
            at = sprite_block(at, 0x14C, 8, 10, 0x28, 0x18);
            at = sprite_block(at, 0x1A1, 6, 2, 0x80, 0x20);
        } else {
            at = sprite_block(at, 0x1A1, 6, 2, 0x30, 0x20);
            at = sprite_block(at, 0x14C, 8, 10, 0x78, 0x18);
        }
    } else if (!pause_.config_b) {
        at = sprite_block(at, 0x14C, 10, 8, 0x48, 0x04);
        at = sprite_block(at, 0x1A1, 2, 6, 0x80, 0x54);
    } else {
        at = sprite_block(at, 0x1A1, 2, 6, 0x80, 0x0C);
        at = sprite_block(at, 0x14C, 10, 8, 0x48, 0x4C);
    }
    pause_.sprites = int(at - 0x1600) / 4;
    (void)f;
    const bool confirm = raw & (vert ? 0x250 : 0x600), cancel = raw & (vert ? 0xA0 : 0x800);
    if (!confirm && !cancel) return fmt::GameState::Gameplay;
    if (confirm) {
        sound_.play(kSoundPauseConfirm);
        const u8 bit = vert ? 0x04 : 0x02;
        const u8 flags = session_.ram()[0x1398];
        session_.poke(0x1398, u8(pause_.config_b ? flags | bit : flags & ~bit));
    } else {
        sound_.play(kSoundPauseCancel);
    }
    pause_.config = -1;                              // F8F
    pause_.cursor = 2;
    pause_.config_back = 0;
    if (vert) return fmt::GameState::Gameplay;       // turned: the decode starts a frame later
    pause_load_menu();
    pause_load_item();
    pause_.ctrl = 0x2B;
    return fmt::GameState::Gameplay;
}

fmt::GameState GameDriver::pause_step(u16 pressed) {
    sound_.tick();
    const bool vert = session_.vertical();
    const int lag = vert ? 1 : 0;                    // the turned stages run a frame behind
    auto fade = [&](int u, int first) {
        if (u == first)
            for (int i = 0; i < 16; ++i) pause_.faded[unsigned(i)] = session_.palette(16 + i);
        if (u >= first && (u - first) % kPauseStep == 0 && u - first < kPauseStep * kPauseSteps)
            for (int i = 16; i < 32; ++i) session_.set_palette(i, step_nibbles(session_.palette(i), 0, -1));
        if (u == first + kPauseFadeEnd) {
            pause_.ctrl = 0x23;
            pause_.sprites = 0;
            for (int i = 0; i < 16; ++i) session_.set_palette(16 + i, pause_.faded[unsigned(i)]);
        }
    };

    if (pause_.quitting > 0) {                       // 1005: 0250 over every palette, then the museum
        const int q = pause_.quitting++;
        if (q % kPauseStep == 0 && q < kPauseStep * kPauseSteps)
            for (int i = 0; i < 32; ++i) session_.set_palette(i, step_nibbles(session_.palette(i), 0, -1));
        if (q < kPauseFadeEnd) return fmt::GameState::Gameplay;
        pause_ = PauseRun{};
        return fmt::GameState::ToMap;
    }
    if (pause_.restart >= 0) {                       // 0250 over every palette, then state 4
        const int r = pause_.restart++;
        if (r % kPauseStep == 0 && r < kPauseStep * kPauseSteps)
            for (int i = 0; i < 32; ++i) session_.set_palette(i, step_nibbles(session_.palette(i), 0, -1));
        if (r < kPauseFadeEnd) return fmt::GameState::Gameplay;
        pause_ = PauseRun{};
        session_.restart_room();
        return fmt::GameState::ReloadRoom;
    }

    if (pause_.turning > 0) {                        // 0FAF rebuilding the room (runtime: 18 frames)
        if (++pause_.turning < kPauseTurnFrames) return fmt::GameState::Gameplay;
        pause_.turning = 0;
        session_.start_fade(8, 0);
        pause_.close = 0;
        return pause_close_frame(session_.vertical() ? 1 : 0);
    }
    if (pause_.close >= 0) return pause_close_frame(lag);
    if (pause_.config >= 0) return config_step(pressed);
    if (pause_.late > 0) {                           // the first iteration ran into VBlank
        --pause_.late;
        if (pause_.late == 0) { pause_draw(); return fmt::GameState::Gameplay; }
    }
    if (pause_.config_back >= 0) {                   // 1051 and 1106 bring the menu's graphics back
        const int b = ++pause_.config_back;
        if (vert) {                                  // the old sprites show the new tiles meanwhile
            if (b == 1) { pause_load_menu(); pause_load_item(); }
            if (b == 2) pause_.ctrl = 0x2B;
            if (b == 3) pause_.ctrl = 0x2F;
            if (b < 3) return fmt::GameState::Gameplay;
        } else if (b < 2) {
            return fmt::GameState::Gameplay;
        }
        pause_.config_back = -1;
    }
    const int t = ++pause_.t, first = 1 + lag;
    fade(t, first);
    if (t == first + kPauseFadeEnd + lag) pause_load_menu();
    if (t < first + kPauseFadeEnd + 2 + lag) return fmt::GameState::Gameplay;
    if (t == first + kPauseFadeEnd + 2 + lag) {
        // 120F: the first iteration waits for any interrupt after the decode.  World 1 and 4 raise
        // line interrupts at 31, 55 and 135, worlds 2 and 3 at 135, world 5 from 0x46 on, world 6
        // and the turned stages none.  The decode ends before line 31 for some signs, after 55 for
        // others (runtime); the drawing takes 12 more lines.
        const unsigned world = session_.ram()[0x13FF] >> 4;
        int end = 40;
        if (pause_.sign) end = sign_decode_end();
        int wake = 144;
        if (!vert) {
            if (world == 1 || world == 4) wake = end < 31 ? 31 : end < 55 ? 55 : end < 135 ? 135 : 144;
            else if (world == 2 || world == 3) wake = end < 135 ? 135 : 144;
            else if (world == 5) wake = end < 0x46 ? 0x46 : end < 0x87 ? end : 144;
        }
        if (wake >= 144) {                           // nothing wakes it before the next frame
            // On turned stages a sign's 126 tiles are turned too (4230, about 880 lines): the
            // first iteration comes 3 frames later still, 4 when the decode ends late (runtime).
            pause_.hold = 1 + (vert && pause_.sign ? (end > 55 ? 4 : 3) : 0);
            return fmt::GameState::Gameplay;
        }
        if (wake + 12 >= 144) {                      // the LCD comes on, the sprites a frame later
            pause_.ctrl = 0x2F;
            pause_.sprites = 0;
            pause_.late = 1;
            return fmt::GameState::Gameplay;
        }
    }
    if (pause_.hold > 0 && --pause_.hold > 0) return fmt::GameState::Gameplay;

    pause_.ctrl = 0x2F;                              // the menu loop
    const u16 raw = pressed, rp = session_.layout_buttons(raw);
    if (pause_.sign) {
        pause_draw();
        if (rp & (fmt::input::Start | fmt::input::A | fmt::input::B)) {
            sound_.play(kSoundPauseConfirm);
            pause_.close = 0;
            return pause_close_frame(lag);
        }
        return fmt::GameState::Gameplay;
    }
    if (rp & fmt::input::Down) {
        pause_.cursor = pause_.cursor + 1 < pause_.items ? pause_.cursor + 1 : 0;
        pause_load_item();
        sound_.play(kSoundPauseCursor);
    }
    if (rp & fmt::input::Up) {
        pause_.cursor = pause_.cursor == 0 ? pause_.items - 1 : pause_.cursor - 1;
        pause_load_item();
        sound_.play(kSoundPauseCursor);
    }
    pause_draw();
    const bool confirm = raw & (vert ? 0x250 : 0x600), cancel = raw & (vert ? 0xA0 : 0x800);
    if (confirm) {
        sound_.play(kSoundPauseConfirm);
        switch (pause_.cursor) {
            case 1:                                  // 1035
                sound_.stop_all();
                pause_.do_restart = true;
                break;
            case 2: {                                // 0E27: the key config screen
                const u8 flags = session_.ram()[0x1398];
                pause_.config_b = flags & (vert ? 0x04 : 0x02);
                config_load();
                pause_.config = 0;
                pause_.ctrl = 0x2B;
                return fmt::GameState::Gameplay;
            }
            case 4:                                  // 0FAF: the other orientation, LCD off meanwhile
                session_.switch_orientation();
                pause_.ctrl = 0;
                pause_.turning = 1;
                return fmt::GameState::Gameplay;
            case 3:                                  // 1005: its own fade, save, the museum
                pause_.quitting = 1;
                for (int i = 0; i < 32; ++i) session_.set_palette(i, step_nibbles(session_.palette(i), 0, -1));
                return fmt::GameState::Gameplay;
            default: break;
        }
        pause_.close = 0;
    } else if (cancel) {
        sound_.play(kSoundPauseCancel);
        pause_.close = 0;
    }
    if (pause_.close < 0) return fmt::GameState::Gameplay;
    return pause_close_frame(lag);              // 086A's first step comes in this frame
}

fmt::GameState GameDriver::pause_close_frame(int lag) {
    const bool vert = lag != 0;
    auto fade = [&](int u, int first) {
        if (u == first)
            for (int i = 0; i < 16; ++i) pause_.faded[unsigned(i)] = session_.palette(16 + i);
        if (u >= first && (u - first) % kPauseStep == 0 && u - first < kPauseStep * kPauseSteps)
            for (int i = 16; i < 32; ++i) session_.set_palette(i, step_nibbles(session_.palette(i), 0, -1));
        if (u == first + kPauseFadeEnd) {
            pause_.ctrl = 0x23;
            pause_.sprites = 0;
            for (int i = 0; i < 16; ++i) session_.set_palette(16 + i, pause_.faded[unsigned(i)]);
        }
    };
    {
        const int u = ++pause_.close, first = 1 + lag;
        fade(u, first);
        if (u == first + kPauseFadeEnd) {
            session_.reload_sprite_tiles();          // 1426
            session_.poke(0x13FD, 0);                // 1372
            session_.poke(0x1398, u8(session_.ram()[0x1398] & ~0x08));
        }
        if (u == first + kPauseFadeEnd + (vert ? 6 : 0)) {   // 13BA, C370, C4DE unless restarting
            for (unsigned i = 0; i < 16; ++i) session_.set_palette(16 + int(i), kGameSpritePalettes[i]);
            if (pause_.do_restart) session_.hud_clear();
            else session_.hud_redraw();
            // Turned, the redraw runs while the frame is drawn: the column stays blank above
            // about line 119 in this frame (runtime: 118 to 134).
            if (vert && !pause_.do_restart) hud_patch_frame_ = true;
        }
        if (u < first + kPauseFadeEnd + 1 + (vert ? 6 : 0)) return fmt::GameState::Gameplay;
        if (pause_.do_restart) {                    // 0250's first step comes in this frame
            pause_ = PauseRun{};
            pause_.restart = 1;
            for (int i = 0; i < 32; ++i) session_.set_palette(i, step_nibbles(session_.palette(i), 0, -1));
            return fmt::GameState::Gameplay;
        }
        pause_ = PauseRun{};
        pause_.ctrl_hold = 1;                        // the game runs this frame, the LCD comes on next frame
        pause_.resume_now = true;
        return fmt::GameState::Gameplay;
    }
}

// -------------------------------------------------------- story system --

bool GameDriver::story_screen_active() const {
    return state_ == fmt::GameState::StoryTrigger ||
           state_ == fmt::GameState::StoryPanel;
}

void GameDriver::load_shared_tiles() {
    load_screen_bpe(0xF0000 + rom_.u16(kSharedOperand), kSharedDest);
}

void GameDriver::load_raw_screen(unsigned id, unsigned map, unsigned tile_base, bool palettes) {
    auto rom_data = rom_.bytes();
    const std::uint32_t at = rom_.far(fmt::kRawScreenList + 4 * (id - 0x7101));
    const unsigned tiles = rom_.u16(at), metas = rom_.u16(at + 2) & 0x7FFF;
    for (unsigned i = 0; i < tiles * 16; ++i)
        session_.poke(0x2000 + ((tile_base * 16 + i) & 0x1FFF), rom_data[at + 8 + i]);
    const std::uint32_t meta = at + 8 + tiles * 16, grid = meta + metas * 32;
    for (int my = 0; my < 8; ++my)
        for (int mx = 0; mx < 8; ++mx) {
            const unsigned mi = rom_data[grid + unsigned(my * 8 + mx)];
            for (int ty = 0; ty < 4; ++ty)
                for (int tx = 0; tx < 4; ++tx) {
                    u16 word = 0;
                    if (mi < metas) {
                        word = rom_.u16(meta + mi * 32 + unsigned(ty * 4 + tx) * 2);
                        word = u16((word & 0xFE00) | (((word & 0x1FF) + tile_base) & 0x1FF));
                    }
                    const unsigned off = unsigned((my * 4 + ty) * 32 + mx * 4 + tx) * 2;
                    session_.poke(map + off, u8(word));
                    session_.poke(map + off + 1, u8(word >> 8));
                }
        }
    if (palettes)
        for (int i = 0; i < 16; ++i)
            story_.palettes[unsigned(i)] = rom_data[grid + 64 + unsigned(i)];
    story_.pending_palettes = palettes;
}

void GameDriver::show_panel(int n) {
    if (n == 0) { load_raw_screen(0x7101, 0x0800, kRawTileBase, false); return; }
    if (n > fmt::kPanelCount) { load_raw_screen(unsigned(0x70ED + n), 0x0800, kRawTileBase, true); return; }
    int index = n - 1;

    std::uint32_t addr = 0xF0000 + rom_.u16(0xF0002 + 2 * unsigned(index));
    auto stream = bpe::decode(rom_.bytes(), addr, false);
    if (stream.data.size() < sizeof(fmt::StoryPanel)) return;

    auto panel = view<fmt::StoryPanel>(stream.data, 0);

    for (unsigned a = 0x2000; a < 0x2010; ++a)
        session_.poke(a, 0);
    for (unsigned i = 0; i < 220 * 16; ++i)
        session_.poke(kPanelDest + i, stream.data[i]);

    for (int r = 0; r < fmt::kPanelTilesH; ++r) {
        for (int c = 0; c < fmt::kPanelTilesW; ++c) {
            int idx = r * fmt::kPanelTilesW + c;
            u16 word = u16(1 + idx) | u16(panel.attr[idx] << 8);
            write_screen2(unsigned((kPanelRow + r) * 32 + kPanelCol + c) * 2, word);
        }
    }
    for (int i = 0; i < 16; ++i)
        story_.palettes[unsigned(i)] = panel.palette.pal[i / 2].b[i % 2];
    story_.pending_palettes = true;
    story_.load_wait = panel_busy_frames(n, stream.cycles) - 1;
}

void GameDriver::story_clear_line(int line) {
    const unsigned a = 0x2000 + (kTextTileBase + unsigned((line & 3) * kTextWidth)) * 16;
    for (unsigned i = 0; i < unsigned(kTextWidth) * 16; ++i)
        session_.poke(a + i, 0);
}

void GameDriver::story_put_glyph(unsigned code) {
    const unsigned dest = 0x2000 + (kTextTileBase + unsigned((story_.line & 3) * kTextWidth + story_.col)) * 16;
    const unsigned font = rom_.u16(kFontOperand);
    for (unsigned b = 0; b < 16; ++b)                        // offsets wrap inside segment 2000
        session_.poke(dest + b, rom_.bytes()[0x20000 + ((font + code * 16 + b) & 0xFFFF)]);
}

// 4000:1480 then 1AE4: blank display, cleared tiles/maps/sprites, story palettes and window,
// and a fresh text box (4000:BBD4).
void GameDriver::story_init_screen() {
    story_ctrl_ = 0;
    story_sprites_ = 0;
    story_frame_ = 0;
    story_idle_ = 0;
    story_exit_ = 0;
    fader_ = Fader{};
    for (unsigned a = 0x2000; a < 0x4000; ++a) session_.poke(a, 0);
    for (unsigned a = 0x0800; a < 0x1000; ++a) session_.poke(a, 0);
    for (unsigned a = 0x1800; a < 0x2000; a += 2) write_screen2(a - 0x1800, 0x0E00);
    for (unsigned a = 0x1600; a < 0x1800; ++a) session_.poke(a, 0);
    for (int i = 0; i < 16; ++i) session_.set_palette(16 + i, kStorySpritePal[i]);
    story_.line = 0; story_.col = 2; story_.top = 0; story_.counter = 0;
    story_.x = kStoryOriginX; story_.y = kStoryOriginY;
    for (int l = 0; l < 4; ++l) story_clear_line(l);
    for (unsigned i = 0; i < 8 * 16; ++i)
        session_.poke(0x2000 + kCursorTile * 16 + i, rom_.bytes()[kCursorTiles + i]);
}

void GameDriver::fade_start(int mode, int speed) {
    if (fader_.active) return;                       // 0x1385 bits 0-1 [code D6AE]
    fader_.active = true;
    fader_.mode = mode;
    fader_.mask = speed - 1;
    fader_.counter = 0;
    const int base = mode & 1 ? 16 : 0;
    for (int i = 0; i < 16; ++i) {
        fader_.saved[unsigned(i)] = session_.palette(base + i);
        if (mode < 2) session_.set_palette(base + i, 0);
    }
}

// Object 0x3B (4000:D84F): a step every (mask + 1) frames, up toward the saved palettes for
// modes 0/1 or down toward white for 2/3; modes 2/3 restore the saved palettes at the end.
void GameDriver::fade_update() {
    if (!fader_.active) return;
    const int base = fader_.mode & 1 ? 16 : 0;
    ++fader_.counter;
    if ((fader_.counter & fader_.mask) == 0)
        for (int i = 0; i < 16; ++i)
            session_.set_palette(base + i, fader_.mode < 2
                ? step_nibbles(session_.palette(base + i), fader_.saved[unsigned(i)], +1)
                : step_nibbles(session_.palette(base + i), 0, -1));
    if (fader_.counter > fader_.mask * 8) {
        if (fader_.mode >= 2)
            for (int i = 0; i < 16; ++i) session_.set_palette(base + i, fader_.saved[unsigned(i)]);
        fader_.active = false;
    }
}

// Text box update, 4000:BD8C: one script byte per frame.
void GameDriver::story_step(u16 held, u16 pressed) {
    auto& s = story_;
    if (((s.top - 1) & 3) == s.line) {               // a fourth line: scroll up 10 px over 20 frames
        ++s.counter;
        s.y -= s.counter & 1;
        if (s.counter == 20) {
            s.top = (s.top + 1) & 3;
            s.x = kStoryOriginX;
            s.y = kStoryOriginY;
            s.counter = 1;
        }
        return;
    }
    if (s.pc >= int(s.bytecode.size())) return;
    const u8 op = s.bytecode[unsigned(s.pc)];
    const u8 arg = s.pc + 1 < int(s.bytecode.size()) ? s.bytecode[unsigned(s.pc + 1)] : 0;
    s.cur = op;
    if (op >= 0xF0) { story_command(op, arg, held, pressed); return; }
    const int c = (held & fmt::input::B) ? 0 : (s.counter + 1) & 3;
    if (c == 0) {
        story_put_glyph(op);
        ++s.pc;
        ++s.col;
    }
    s.counter = c;
}

// Command table 4000:BD6C.
void GameDriver::story_command(u8 op, u8 arg, u16 held, u16 pressed) {
    auto& s = story_;
    switch (op) {
    case 0xF1:
        if (!fader_.active && (held & fmt::input::B)) { s.counter = 0; s.pc += 2; break; }
        if (++s.counter >= arg) { s.counter = 0; s.pc += 2; }
        break;
    case 0xF2:
        if (!fader_.active && (pressed & (fmt::input::Start | fmt::input::A | fmt::input::B))) ++s.pc;
        break;
    case 0xF3:
        for (unsigned k = 0; k < 4; ++k) { s.col = int(k); story_put_glyph(0xB0 + 4u * arg + k); }
        s.col = 4;
        s.pc += 2;
        break;
    case 0xF4:
        show_panel(arg);
        s.loading = true;
        s.pc += 2;
        break;
    case 0xF5:
        if (arg < 4) {
            if (story_ctrl_ == 0) story_first_line_ = story_after_clear_ ? kStoryFirstLineClear : kStoryFirstLine;
            fade_start(arg, kStoryFadeSpeed);
            story_ctrl_ |= 0x0F;
        }
        else if (arg == 5) story_ctrl_ &= 0x0D;
        else if (arg == 6) {
            story_ctrl_ = 0;
            session_.set_palette(0, 0);
            session_.set_palette(1, 0);
            for (unsigned a = 0x0800; a < 0x1000; ++a) session_.poke(a, 0);
            for (unsigned a = 0; a < 0x800; a += 2) write_screen2(a, 0x0E00);
        } else story_ctrl_ &= 0x33;
        s.pc += 2;
        break;
    case 0xF6:                                       // BC69: a sound, or with 0 the 0250 fade-out
        if (arg) sound_.play(arg);
        else {                                       // the script waits for it; its first step is now
            for (int i = 0; i < 32; ++i) s.fade_saved[unsigned(i)] = session_.palette(i);
            for (int i = 0; i < 32; ++i) session_.set_palette(i, step_nibbles(session_.palette(i), 0, -1));
            s.fade_out = 1;
        }
        s.pc += 2;
        break;
    case 0xFE:
        s.x = kStoryOriginX; s.y = kStoryOriginY;
        s.line = 0; s.col = 2; s.top = 0;
        ++s.pc;
        for (int l = 0; l < 4; ++l) story_clear_line(l);
        break;
    case 0xFF:
        s.done = true;
        break;
    default:                                         // F0, F7-FD: next line
        ++s.pc;
        s.line = (s.line + 1) & 3;
        s.col = 2;
        s.counter = 0;
        story_clear_line(s.line);
        break;
    }
}

// Text box draw, 4000:BE36.
void GameDriver::story_draw() {
    unsigned spr = 0;
    auto put = [&](unsigned attr, int x, int y) {
        const unsigned a = 0x1600 + spr++ * 4;
        session_.poke(a, u8(attr));
        session_.poke(a + 1, u8(attr >> 8));
        session_.poke(a + 2, u8(y));
        session_.poke(a + 3, u8(x));
    };
    if (story_.cur == 0xF2) {
        const int f = (story_frame_ >> 3) & 7;
        put((kCursorTile + unsigned(f)) | 0x2E00, kCursorX, kCursorY + kCursorBob[f]);
    }
    for (int r = 0; r < 3; ++r) {
        const unsigned first = kTextTileBase + unsigned(((story_.top + r) & 3) * kTextWidth);
        for (int c = 0; c < kTextWidth; ++c)
            put((first + unsigned(c)) | 0x0A00, story_.x + c * 8, story_.y + r * 10);
    }
    story_sprites_ = int(spr);
}

// ------------------------------------------------------------- main frame --

fmt::GameState GameDriver::ram_state() const {
    using S = fmt::GameState;
    switch (state_) {
        case S::StoryTrigger:
            if (pending_stage_ >= 0 && !story_restarts_game_) return S::StageEntry;
            return story_.bytecode.empty() ? lookup_story(story_id_).next : story_.next_state;
        case S::StageEntry: return card_stage_ >= 0 && card_ready_ && card_exit_ > kCardExitDark ? S::ReloadRoom : S::StageEntry;
        case S::StageClear: return clear_exit_ > kClearExitEnd ? S::StoryTrigger : S::StageClear;
        default: return state_;
    }
}

void GameDriver::mirror_ram() {
    auto put = [&](unsigned a, unsigned v) { session_.poke(a, u8(v)); session_.poke(a + 1, u8(v >> 8)); };
    put(fmt::ram::State, unsigned(ram_state()));
    // The original's scratch word: 0x01FF from the start of state 1 (2A6E), so 0x1395 is 1 while a
    // stage plays; the death effect's random numbers; the goal's radius; a story's idle count.
    if (state_ == fmt::GameState::Gameplay)
        put(fmt::ram::Scratch, iris_ >= 0 ? unsigned(std::max(iris_radius_, 0)) : session_.dying() ? session_.rng_state() : 0x01FF);
    else if (state_ == fmt::GameState::StoryTrigger)
        put(fmt::ram::Scratch, unsigned(story_idle_));
}

GameDriver::FrameResult GameDriver::frame(std::uint16_t held, std::uint16_t pressed) {
    // RAM the port itself never reads, but RetroAchievements does: written every frame.
    struct RamMirror {
        GameDriver& game;
        ~RamMirror() { game.mirror_ram(); }
    } mirror{*this};
    FrameResult result;
    // The game sees the buttons a frame after they are pressed (read at VBlank, used by the next
    // loop), except while an upright world 5 stage plays: its every-line HBlank handler moves
    // the loop so that it uses them in the same frame (runtime).
    {
        const bool now = low_latency_input_ ||
                         (state_ == fmt::GameState::Gameplay && (session_.ram()[0x13FF] >> 4) == 5 &&
                          !session_.vertical());
        const std::uint16_t h = held, p = pressed;
        if (early_next_) {
            early_next_ = false;
            pressed = std::uint16_t(p | input_pressed_);
            input_held_ = h;
            input_pressed_ = 0;
        } else {
            if (!now) { held = input_held_; pressed = input_pressed_; }
            input_held_ = h;
            input_pressed_ = now ? 0 : p;
        }
        if (drop_next_) {
            drop_next_ = false;
            pressed = 0;
        }
    }
    {
        const VideoRegs shown = video();
        const auto ram = session_.ram();
        for (unsigned a = 0; a < sprite_latch_.size(); ++a)
            sprite_latch_[a] = ram[(shown.sprites + a) & 0x3FFF];
        sprite_latch_count_ = shown.sprite_count;
        ticket_shown_scroll_ = ticket_.scroll;
    }
    if (lag_next_) {                                 // the game's loop overran: only VBlank runs
        lag_next_ = false;
        if (state_ == fmt::GameState::Gameplay && pause_.t < 0 && iris_ < 0 && !session_.dying()) {
            lag_pressed_ |= pressed;
            session_.show_current_scroll();
            session_.stream_tiles();
            sound_.tick();
            return result;
        }
    }
    pressed = std::uint16_t(pressed | lag_pressed_);
    lag_pressed_ = 0;
    ++counter_;

    // Advance palette fade each frame
    if (fade_dir_ != 0 && (counter_ % kFadeSpeed) == 0) {
        fade_level_ += fade_dir_;
        if (fade_level_ <= 0) {
            fade_level_ = 0;
            fade_dir_ = 0;
            restore_palettes();
        } else if (fade_level_ >= 7) {
            fade_level_ = 7;
            fade_dir_ = 0;
            set_all_palettes(7);
            if (story_pending_) {
                story_pending_ = false;
                set_state(fmt::GameState::StoryTrigger);
                return result;
            }
            if (pending_stage_ >= 0) {
                int s = pending_stage_;
                pending_stage_ = -1;
                begin_stage(s);
                set_state(fmt::GameState::Gameplay);
                // Begin fade-in
                save_palettes();
                fade_dir_ = -1;
                fade_level_ = 7;
                darken_palettes(7);
                return result;
            }
        } else {
            darken_palettes(fade_level_);
        }
    }

    fmt::GameState next = state_;
    switch (state_) {
        case fmt::GameState::TitleIntro:       next = do_title_intro(held, pressed); break;
        case fmt::GameState::Title:            next = do_title(held, pressed); break;
        case fmt::GameState::TitleMenu:        next = do_title_menu(held, pressed); break;
        case fmt::GameState::Continue:         next = do_continue(held, pressed); break;
        case fmt::GameState::StoryTrigger:     next = do_story_trigger(held, pressed); break;
        case fmt::GameState::StoryPanel:       next = do_story_panel(held, pressed); break;
        case fmt::GameState::MapSelect:        next = do_map_select(held, pressed); break;
        case fmt::GameState::LoadStory:
        case fmt::GameState::LoadStory2:       next = do_load_story(held, pressed); break;
        case fmt::GameState::StageEntry:       next = do_stage_entry(held, pressed); break;
        case fmt::GameState::Gameplay:         next = do_gameplay(held, pressed); break;
        case fmt::GameState::ReloadRoom:       next = do_reload_room(held, pressed); break;
        case fmt::GameState::ExitOrDoor:       next = do_exit_door(held, pressed); break;
        case fmt::GameState::RestartRoom:      next = do_restart_room(held, pressed); break;
        case fmt::GameState::StageClear:       next = do_stage_clear(held, pressed); break;
        case fmt::GameState::LostLife:         next = do_lost_life(held, pressed); break;
        case fmt::GameState::ToMap:            next = do_to_map(held, pressed); break;
        case fmt::GameState::QuitAfterGameOver:next = do_quit_after_game_over(pressed); break;
        case fmt::GameState::Ending:           next = do_ending(held, pressed); break;
        case fmt::GameState::WorldGraphics:    next = do_world_gfx(held, pressed); break;
    }

    if (next != state_)
        set_state(next);

    return result;
}

// HBlank handlers 3A6D (3AE0 on vertical stages): each line's window spans the circle of radius
// 0x1394 around Klonoa's screen position.
void GameDriver::iris_windows(VideoRegs& r) const {
    const auto ram = session_.ram();
    auto word = [&](unsigned a) { return unsigned(ram[a] | ram[a + 1] << 8); };
    const bool vertical = session_.vertical();
    const unsigned cy = ((vertical ? word(0x3C2) : word(0x3C4)) - word(0x13A2)) >> 4 & 0xFFF;
    const unsigned cx = vertical ? ((unsigned(ram[0x13B2]) << 8) - word(0x3C4) - word(0x13A0)) >> 4 & 0xFFF
                                 : (word(0x3C2) - word(0x13A0)) >> 4 & 0xFFF;
    const unsigned radius = unsigned(std::max(iris_radius_, 0)) & 0xFF;
    r.control = kIrisControl;
    r.line_windows = true;
    // The handler takes almost two lines: it reads the line counter on every other line and its
    // window applies from the line after next.  159 lines a frame, so the parity flips each frame.
    const int parity = iris_ & 1;
    for (int y = 0; y < kLcdHeight; ++y) {
        int read = y - 2;
        if ((read & 1) != parity) --read;
        const unsigned line = read < 0 ? 0 : unsigned(read);
        const int d = std::int8_t(std::uint8_t(line - (cy & 0xFF)));
        const int v = int(radius * radius) - d * d;
        const unsigned half = isqrt16(unsigned(std::max(v, 0)));
        const unsigned left = (cx - half) & 0xFFFF, right = (cx + half) & 0xFFFF;
        unsigned l = left & 0xFF;                     // NOT AH, AND AL,AH: 0 when the span starts left of 0
        l &= ~(left >> 8) & 0xFF;
        l = (l + 1) & 0xFF;
        if (vertical && l < 0x10) l = 0x10;
        r.window_left[std::size_t(y)] = u8(l);
        r.window_right[std::size_t(y)] = u8(right < 0xE0 ? right : 0xE0);
        // Unclamped, for the wide view: the circle goes on beside the screen.
        const int scx = cx >= 0x800 ? int(cx) - 0x1000 : int(cx);
        r.wide_window_left[std::size_t(y)] = std::int16_t(scx - int(half) + 1);
        r.wide_window_right[std::size_t(y)] = std::int16_t(scx + int(half));
    }
    r.wide_windows = !vertical;
}

bool GameDriver::menu_sprites() const {
    return pause_.restart >= 0 || ((pause_.t >= 0 || pause_.close >= 0) && pause_.sprites >= 0);
}

VideoRegs GameDriver::display_video() const {
    VideoRegs r = video();
    if (present_current_) return r;                  // this frame's sprite table, not the latch
    r.sprite_table = sprite_latch_.data();
    r.sprite_count = sprite_latch_count_;
    return r;
}

VideoRegs GameDriver::video() const {
    if (state_ == fmt::GameState::TitleIntro && namco_loaded_) {
        VideoRegs r{};
        r.control = 0x04;
        r.back_colour = 0;
        r.sprites = 0x1600;
        r.tiles = 0x2000;
        r.sprite_count = namco_sprites_;
        for (int i = 0; i < 32; ++i)
            r.palettes[unsigned(i)] = session_.palette(i);
        return r;
    }
    if (state_ == fmt::GameState::Title) {
        VideoRegs r{};
        r.control = 0x07;
        r.back_colour = 0;
        r.map1 = 0x0800;
        r.map2 = 0x1800;
        r.sprites = 0x1600;
        r.tiles = 0x2000;
        r.sprite_count = title_sprites_;
        for (int i = 0; i < 32; ++i)
            r.palettes[unsigned(i)] = session_.palette(i);
        return r;
    }
    if (story_screen_active()) {
        VideoRegs r{};
        r.control = story_ctrl_;
        r.back_colour = 0;
        r.map1 = 0x0800;
        r.map2 = 0x1800;
        r.sprites = 0x1600;
        r.tiles = 0x2000;
        r.sprite_count = story_sprites_;
        std::copy(std::begin(kStoryWindow), std::end(kStoryWindow), r.sprite_window);
        r.blank_lines = story_first_line_;
        for (int i = 0; i < 32; ++i)
            r.palettes[unsigned(i)] = session_.palette(i);
        return r;
    }
    if (state_ == fmt::GameState::Ending) {
        VideoRegs r{};
        r.control = credits_.ctrl;
        r.back_colour = 0;
        r.map1 = 0x0800;
        r.map2 = 0x1800;
        r.sprites = 0x1600;
        r.tiles = 0x2000;
        r.sprite_count = credits_.sprites;
        for (int i = 0; i < 32; ++i)
            r.palettes[unsigned(i)] = session_.palette(i);
        return r;
    }
    if (state_ == fmt::GameState::QuitAfterGameOver) {
        VideoRegs r{};
        r.control = quit_ctrl_;
        r.back_colour = 0;
        r.map1 = 0x0800;
        r.map2 = 0x1800;
        r.sprites = 0x1600;
        r.tiles = 0x2000;
        r.sprite_count = 0;
        if (wave_left_) clear_wave(r);
        for (int i = 0; i < 32; ++i)
            r.palettes[unsigned(i)] = session_.palette(i);
        return r;
    }
    if (state_ == fmt::GameState::LostLife) {
        VideoRegs r{};
        r.control = lost_ctrl_;
        r.back_colour = 0;
        r.map1 = 0x0800;
        r.map2 = 0x1800;
        r.sprites = 0x1600;
        r.tiles = 0x2000;
        r.sprite_count = std::int8_t(session_.ram()[fmt::ram::Lives]) < 0 ? lost_sprites_ : 0;
        for (int i = 0; i < 32; ++i)
            r.palettes[unsigned(i)] = session_.palette(i);
        return r;
    }
    if (state_ == fmt::GameState::ReloadRoom) {
        VideoRegs r{};
        r.control = 0;
        return r;
    }
    if (state_ == fmt::GameState::StageClear) {
        VideoRegs r{};
        r.control = clear_ctrl_;
        r.back_colour = 0;
        r.map1 = 0x0800;
        r.map2 = 0x1800;
        r.sprites = 0x1600;
        r.tiles = 0x2000;
        r.sprite_count = gallery_sprites_;
        if (wave_left_) clear_wave(r);
        if (clear_frame_ == 1 && !clear_exit_) r.blank_lines = kClearFirstLine[std::clamp(gallery_world_, 0, 6)];
        for (int i = 0; i < 32; ++i)
            r.palettes[unsigned(i)] = session_.palette(i);
        return r;
    }
    if (state_ == fmt::GameState::WorldGraphics) {
        VideoRegs r{};
        r.control = gallery_ctrl_;
        r.back_colour = 0;
        r.map1 = 0x0800;
        r.map2 = 0x1800;
        r.sprites = 0x1600;
        r.tiles = 0x2000;
        r.sprite_count = gallery_sprites_;
        for (int i = 0; i < 32; ++i)
            r.palettes[unsigned(i)] = session_.palette(i);
        return r;
    }
    if (state_ == fmt::GameState::StageEntry && card_stage_ >= 0) {
        VideoRegs r{};
        r.control = card_ctrl_;
        r.back_colour = 0;
        r.map1 = 0x0800;
        r.map2 = 0x1800;
        r.sprites = 0x1600;
        r.tiles = 0x2000;
        r.sprite_count = 0;
        for (int i = 0; i < 32; ++i)
            r.palettes[unsigned(i)] = session_.palette(i);
        return r;
    }
    if (state_ == fmt::GameState::LoadStory || state_ == fmt::GameState::LoadStory2) {
        VideoRegs r{};
        r.control = museum_.ctrl;
        if (museum_.frame == 1 && !museum_.exit) r.blank_lines = museum_first_line_;
        r.back_colour = 0;
        r.map1 = 0x0800;
        r.map2 = 0x1800;
        r.sprites = 0x1600;
        r.tiles = 0x2000;
        r.sprite_count = museum_sprites_;
        for (int i = 0; i < 32; ++i)
            r.palettes[unsigned(i)] = session_.palette(i);
        return r;
    }
    if (state_ == fmt::GameState::TitleMenu || state_ == fmt::GameState::MapSelect) {
        VideoRegs r{};
        r.control = ticket_.ctrl;
        r.back_colour = 0;
        r.map1 = 0x0800;
        r.map2 = 0x1800;
        r.sprites = 0x1600;
        r.tiles = 0x2000;
        r.sprite_count = ticket_sprites_;
        r.scroll2_y = u8(ticket_shown_scroll_);
        const std::uint8_t win[4] = {0, u8(ticket_.top), 0xF0, u8(ticket_.bottom)};
        std::copy(std::begin(win), std::end(win), r.scr2_window);
        std::copy(std::begin(win), std::end(win), r.sprite_window);
        for (int i = 0; i < 32; ++i)
            r.palettes[unsigned(i)] = session_.palette(i);
        return r;
    }
    if (state_ == fmt::GameState::TitleIntro && !namco_loaded_) {
        VideoRegs r{};
        r.control = 0x03;    // screen 1 + screen 2
        r.back_colour = 0;
        r.map1 = 0x0800;
        r.map2 = 0x1800;
        r.tiles = 0x2000;
        for (int i = 0; i < 32; ++i)
            r.palettes[unsigned(i)] = session_.palette(i);
        return r;
    }
    VideoRegs r = session_.video();
    if (iris_ >= 0) iris_windows(r);
    if (hud_patch_frame_)
        for (unsigned i = 0; i < 18 && r.map_patch_count + 2 <= int(r.map_patches.size()); ++i)
            for (unsigned c = 0; c < 2; ++c)
                r.map_patches[std::size_t(r.map_patch_count++)] = {u16(0x800 + 0x40 * i + 2 * c), 0x174B, kHudRedrawLine - 1};
    if (lcd_wait_ > 0) {
        r.control = 0;
    } else if (pause_.restart >= 0) {
        r.control = 0x23;
    } else if (pause_.t >= 0 || pause_.close >= 0) {
        r.control = pause_.ctrl;
        if (pause_.sprites >= 0) r.sprite_count = pause_.sprites;
    } else if (pause_.ctrl_hold > 0) {
        r.control = 0x23;
    }
    return r;
}

// ============================================================ state handlers

// --- Title screen ---

fmt::GameState GameDriver::do_title_intro(u16, u16) {
    sound_.tick();
    if (counter_ == 1) {
        setup_namco_logo();
        namco_loaded_ = true;
        sound_.play(0x3D);
    }
    update_namco_logo();
    if (counter_ >= kNamcoEnd) {
        namco_loaded_ = false;
        return fmt::GameState::Title;
    }
    return fmt::GameState::TitleIntro;
}

fmt::GameState GameDriver::do_title(u16, u16 pressed) {
    sound_.tick();

    if (counter_ == 1) {
        setup_title_screen();
        for (int i = 0; i < 16; ++i) {
            title_target_[unsigned(i)] = session_.palette(i);
            session_.set_palette(i, 0);
        }
        title_sprites_ = 0;
        menu_open_ = false;
        menu_cursor_ = 0;
        confirm_at_ = 0;
        menu_present_ = (sram_.valid() && sram_.used(0) ? 1 : 0) |
                        (sram_.valid() && (sram_.used(1) || sram_.used(2) || sram_.used(3)) ? 2 : 0);
        sound_.play(0x1A);
    }

    if (counter_ >= kTitleFadeFirst && counter_ <= kTitleFadeLast &&
        (counter_ - kTitleFadeFirst) % kTitleFadeStep == 0)
        for (int i = 0; i < 16; ++i)
            session_.set_palette(i, step_nibbles(session_.palette(i), title_target_[unsigned(i)], +1));

    if (confirm_at_) {
        const int t = counter_ - confirm_at_;
        if (t >= kConfirmFadeFirst && (t - kConfirmFadeFirst) % kConfirmFadeStep == 0)
            for (int i = 0; i < 16; ++i)
                session_.set_palette(i, step_nibbles(session_.palette(i), 0, -1));
        if (t < kConfirmFrames)
            return fmt::GameState::Title;
        switch (kMenuSelect[menu_present_][menu_cursor_]) {
            case 1: ticket_.new_game = false; return fmt::GameState::TitleMenu;
            case 2: return fmt::GameState::Continue;
        }
        story_id_ = 0;
        story_ = StoryState{};
        pending_stage_ = -1;
        ticket_.new_game = true;
        return fmt::GameState::StoryTrigger;
    }

    title_sprites_ = 0;
    if (menu_open_) {
        if (pressed & fmt::input::Up) {
            menu_cursor_ = (menu_cursor_ + 1) % 6;
            sound_.play(kSoundCursor);
        } else if (pressed & fmt::input::Down) {
            menu_cursor_ = (menu_cursor_ + 5) % 6;
            sound_.play(kSoundCursor);
        }
        if (pressed & fmt::input::B) {
            menu_open_ = false;
            sound_.play(kSoundCancel);
            for (int i = 0; i < 16; ++i)
                session_.set_palette(i, title_target_[unsigned(i)]);
        }
        draw_title_menu();
    }

    if (counter_ >= kTitleInputDelay && (pressed & (fmt::input::Start | fmt::input::A))) {
        sound_.play(kSoundConfirm);
        if (menu_open_) {
            confirm_at_ = counter_;
            title_sprites_ = 0;
        } else {
            menu_open_ = true;
            for (int i = 0; i < 16; ++i)
                session_.set_palette(i, kTitleDimmed[i]);
        }
    }
    return fmt::GameState::Title;
}

// Sprite layout (4000:F56A): width x height tiles numbered on from the record's base word.
void GameDriver::draw_layout(unsigned& spr, unsigned index, int x, int y, unsigned offset) {
    const std::uint32_t rec = 0x90000 + rom_.u16(kLayoutTable + 2 * index);
    const unsigned base = rom_.u16(rec + 2) + offset;
    spr = put_sprite_block(spr, base & 0x1FF, rom_.bytes()[rec] / 8, rom_.bytes()[rec + 1] / 8, x, y, u16(base & 0xFE00));
}

// 4000:F410 and the screen loads of state 12.
void GameDriver::ticket_init() {
    const bool new_game = ticket_.new_game;
    ticket_ = Ticket{};
    ticket_.new_game = new_game;
    ticket_refresh();
    if (new_game) {
        ticket_.cursor = 0;
        for (int i = 0; i < 3; ++i) if (!ticket_.used[unsigned(i)]) { ticket_.cursor = i; break; }
    } else {
        ticket_.cursor = std::clamp(int(session_.ram()[0x1487]), 0, 2);
    }
    ticket_load_screen();
}

// 4000:F360: which tickets hold data, and the stage, count and gems each shows.
void GameDriver::ticket_refresh() {
    for (int i = 0; i < 3; ++i) {
        const auto& d = sram_.data();
        const std::size_t o = fmt::kSlotBase + fmt::kSlotSize * std::size_t(i + 1);
        ticket_.used[unsigned(i)] = sram_.valid() && sram_.used(i + 1);
        int stage = (d[o + 0x11] & 0xF) - 1, carry = 0;
        if (stage == 0) { stage = 6; carry = 1; }
        auto& info = ticket_.info[unsigned(i)];
        info[0] = u8(stage);
        info[1] = u8((d[o + 0x11] >> 4) - carry);
        info[2] = d[o + 0x21];
        info[3] = u8(std::popcount(unsigned(d[o + 0x29] & 0x3F)));
    }
}

void GameDriver::ticket_load_screen() {
    for (unsigned a = 0x2000; a < 0x4000; ++a) session_.poke(a, 0);
    for (unsigned a = 0x1600; a < 0x1800; ++a) session_.poke(a, 0);
    load_raw_screen(0x7105, 0x0800, 0, false);
    for (unsigned a = 0; a < 0x800; ++a) session_.poke(0x1800 + a, session_.ram()[0x0800 + a]);
    load_raw_screen(0x7104, 0x0800, 0x3F, true);
    for (int i = 0; i < 16; ++i) session_.set_palette(i, story_.palettes[unsigned(i)]);
    story_.pending_palettes = false;
    load_screen_bpe(kTicketSpriteTiles, kTicketTileDest);
    for (int i = 0; i < 16; ++i) session_.set_palette(16 + i, rom_.bytes()[kTicketSpritePal + unsigned(i)]);
    ticket_sprites_ = 0;
}

// The three tickets, 4000:F9CE.  Positions are word additions to (x << 8 | y), so a negative
// or carrying y moves x by one, as in the original.
void GameDriver::ticket_draw_tickets(unsigned& spr) {
    struct Pos { int x, y; };
    auto at = [](unsigned word, unsigned add) {
        const unsigned v = (word + add) & 0xFFFF;
        return Pos{int(v >> 8), int(v & 0xFF)};
    };
    for (int i = 0; i < 3; ++i) {
        if (ticket_.only_selected && i != ticket_.cursor) continue;
        const unsigned yw = unsigned(0x22 + 0x28 * i - ticket_.scroll) & 0xFFFF;   // 0x12DC
        if (!ticket_.used[unsigned(i)]) {
            const Pos p = at(yw, 0x6400);
            draw_layout(spr, 7, p.x, p.y, 0);
            continue;
        }
        const auto& info = ticket_.info[unsigned(i)];
        Pos p = at(yw, 0x750C);                       // 4000:F4FD: collected count
        const unsigned count = info[2];
        if (count >= 10) {
            spr = put_sprite_block(spr, 0xE6 + count / 10 % 10, 1, 1, p.x, p.y, 0x2800);
            p = at(unsigned(p.x << 8 | p.y), 0x0900);
        }
        spr = put_sprite_block(spr, 0xE6 + count % 10, 1, 1, p.x, p.y, 0x2800);
        p = at(yw, 0x5C0C);
        draw_layout(spr, 0x17, p.x, p.y, 0);
        if ((info[0] | info[1] << 8) > 0x0506) {      // game cleared: gem row
            if (info[3]) {
                unsigned w = (yw + 0x8A0C) & 0xFFFF;
                draw_layout(spr, 0x16, int(w >> 8), int(w & 0xFF), 0);
                w = (w + 0x0800) & 0xFFFF;
                for (int g = 0; g < info[3]; ++g) {
                    w = (w + 0x0900) & 0xFFFF;
                    draw_layout(spr, 0x18, int(w >> 8), int(w & 0xFF), 0);
                }
            }
            p = at(yw, 0x5DFB);
            draw_layout(spr, 0x0C, p.x, p.y, 0);
        } else {
            auto digit = [&](unsigned n, unsigned add) {   // 4000:F545, a 2x2 glyph
                unsigned w = (yw + add) & 0xFFFF;
                const unsigned t = 0x46 + 4 * (n - 1);
                const unsigned steps[4] = {0, 0x0800, 0xF808, 0x0800};
                for (unsigned k = 0; k < 4; ++k) {
                    w = (w + steps[k]) & 0xFFFF;
                    spr = put_sprite_block(spr, t + k, 1, 1, int(w >> 8), int(w & 0xFF), 0x2800);
                }
            };
            digit(info[1], 0x5CFB);
            digit(7, 0x6CFB);
            digit(info[0], 0x7CFB);
            p = at(yw, 0x90FB);
            draw_layout(spr, 6, p.x, p.y, 0);
        }
    }
}

// Sub-states of 4000:F88E (table cs:F8A1): save prompt, zoom onto the current ticket, confirm,
// "saved".  The tickets are drawn in every sub-state but the prompt.
void GameDriver::save_step(u16 pressed) {
    auto& k = ticket_;
    unsigned spr = 0;
    auto stamp = [&](int x, int y) {                     // 4000:F5A6
        if (pressed & fmt::input::Left) { sound_.play(kSoundCursor); ++k.choice; }
        if (pressed & fmt::input::Right) { sound_.play(kSoundCursor); --k.choice; }
        k.choice &= 1;
        draw_layout(spr, 9, x, y, unsigned(k.choice * 16));
        if (k.frame & 0x18) {
            draw_layout(spr, 10, x - 12, y + 8, 0);
            draw_layout(spr, 11, x + 36, y + 8, 0);
        }
    };
    switch (k.sub) {
    case 0:                                              // 4000:F9A2
        k.sub = 1;
        break;
    case 1:                                              // 4000:F8AF
        k.ctrl = 0x05;
        k.only_selected = false;
        draw_layout(spr, 0x13, 0x38, 0x30, 0);
        if (pressed & fmt::input::A) {
            if (k.choice == 1) { k.sub = 6; sound_.play(kSoundCancel); }
            else { ++k.sub; sound_.play(kSoundSelect); }
        }
        stamp(0x78, 0x5A);
        break;
    case 2:                                              // 4000:F80D, the shared zoom
        k.ctrl = 0x2F;
        k.top = 0x18 + k.t;
        k.bottom = 0x8C - k.t;
        k.scroll += k.cursor == 0 ? -1 : k.cursor == 2 ? 1 : 0;
        if (++k.t == kTicketSlide) { k.t = 0; k.sub = 3; k.only_selected = true; k.choice = k.overwrite; }
        break;
    case 3: {                                            // 4000:F8F4
        k.ctrl = 0x27;
        if (k.used[unsigned(k.cursor)]) {
            draw_layout(spr, 0x10, 0x30, 0x18, 0);
            draw_layout(spr, 0x11, 0x30, 0x24, 0);
        }
        draw_layout(spr, 0x12, 0x30, 0x30, 0);
        stamp(0x80, 0x68);
        const bool no = (pressed & fmt::input::B) || ((pressed & fmt::input::A) && k.choice == 1);
        if ((pressed & fmt::input::A) && k.choice == 0) {
            ++k.sub;
            sound_.play(kSoundConfirm);
            session_.poke(0x1487, u8(k.cursor));
            if (sram_.valid()) {                         // 4000:F332, F3FC
                sram_.save(k.cursor + 1, Progress::unpack(session_.ram().data() + fmt::ram::Progress));
                sram_.clear(0);
                save_sram();
            }
            ticket_refresh();
        } else if (no) {
            k.sub = 1;
            k.scroll = 0;
            k.choice = 0;
            sound_.play(kSoundCancel);
        }
        break;
    }
    case 4:                                              // 4000:F982
        if (pressed & fmt::input::A) ++k.sub;
        if (pressed & fmt::input::B) ++k.sub;
        draw_layout(spr, 0x15, 0x30, 0x24, 0);
        break;
    default:
        break;
    }
    if (k.sub != 1) ticket_draw_tickets(spr);
    ticket_sprites_ = int(spr);
}

// Sub-states of 4000:F627 (table cs:F63A).
void GameDriver::ticket_step(u16 pressed) {
    auto& k = ticket_;
    unsigned spr = 0;
    auto star = [&]() {                          // 4000:F9AA
        draw_layout(spr, 8, 0x46, 0x1E + 0x28 * k.cursor, unsigned(((k.frame >> 3) & 3) * 9));
    };
    switch (k.sub) {
    case 0:
        k.sub = 1;
        break;
    case 1:
        k.ctrl = 0x07;
        k.only_selected = false;
        if (pressed & fmt::input::Up) { sound_.play(kSoundCursor); k.cursor = (k.cursor + 2) % 3; }
        if (pressed & fmt::input::Down) { sound_.play(kSoundCursor); k.cursor = (k.cursor + 1) % 3; }
        if (pressed & fmt::input::A) {
            const bool used = k.used[unsigned(k.cursor)];
            if (!k.new_game && !used) sound_.play(kSoundBuzzer);
            else {
                k.overwrite = k.new_game && used;
                ++k.sub;
                sound_.play(kSoundSelect);
            }
        }
        if (pressed & fmt::input::B) { k.sub = 6; sound_.play(kSoundCancel); }
        draw_layout(spr, 0x0D + (k.new_game ? 1u : 0u), 0x18, 0x0C, 0);
        draw_layout(spr, 0x0F, 0x30, 0x0C, 0);
        star();
        break;
    case 2:
    case 4: {
        const bool in = k.sub == 2;
        k.ctrl = 0x2F;
        if (in) { k.top = 0x18 + k.t; k.bottom = 0x8C - k.t; }
        else { k.only_selected = false; k.top = 0x40 - k.t; k.bottom = 0x64 + k.t; }
        const int dir = k.cursor == 0 ? -1 : k.cursor == 2 ? 1 : 0;
        k.scroll += in ? dir : -dir;
        if (++k.t == kTicketSlide) {
            k.t = 0;
            if (in) { k.sub = 3; k.only_selected = true; k.choice = k.overwrite; }
            else k.sub = 1;
        }
        if (!in) star();
        break;
    }
    case 3: {
        k.ctrl = 0x27;
        if (k.new_game && k.used[unsigned(k.cursor)]) {
            draw_layout(spr, 0x14, 0x30, 0x18, 0);
            draw_layout(spr, 0x11, 0x30, 0x24, 0);
        }
        draw_layout(spr, 0x12, 0x30, 0x30, 0);
        if (pressed & fmt::input::Left) { sound_.play(kSoundCursor); ++k.choice; }   // 4000:F5A6
        if (pressed & fmt::input::Right) { sound_.play(kSoundCursor); --k.choice; }
        k.choice &= 1;
        draw_layout(spr, 9, 0x80, 0x68, unsigned(k.choice * 16));
        if (k.frame & 0x18) {
            draw_layout(spr, 10, 0x80 - 12, 0x68 + 8, 0);
            draw_layout(spr, 11, 0x80 + 36, 0x68 + 8, 0);
        }
        if (pressed & fmt::input::A) {
            if (k.choice == 1) { ++k.sub; sound_.play(kSoundCancel); }
            else {
                k.sub = 5;
                sound_.play(kSoundConfirm);
                if (k.new_game) session_.poke(0x1487, u8(k.cursor));
            }
        } else if (pressed & fmt::input::B) { ++k.sub; sound_.play(kSoundCancel); }
        break;
    }
    default:
        break;
    }
    ticket_draw_tickets(spr);
    ticket_sprites_ = int(spr);
}

// State 12 (4000:18EE).  Back returns to the title; a chosen ticket leads into world 1's intro
// for a new game, or on to the map with the loaded progress.
fmt::GameState GameDriver::do_title_menu(u16, u16 pressed) {
    sound_.tick();
    if (counter_ == 1) {
        ticket_init();
        return fmt::GameState::TitleMenu;
    }
    if (counter_ < kTicketFirstLoop) return fmt::GameState::TitleMenu;
    if (!ticket_.exit) {
        ticket_step(pressed);
        ++ticket_.frame;
        if (ticket_.sub < 5) return fmt::GameState::TitleMenu;
        ticket_.exit = 1;                        // the menu module runs first in the loop
        sound_.stop_all();
    }
    {
        const int t = ticket_.exit++ - 1;
        ticket_sprites_ = 0;
        if (t % kStoryExitStep == 0 && t < kStoryExitStep * 7)
            for (int i = 0; i < 32; ++i)
                session_.set_palette(i, step_nibbles(session_.palette(i), 0, -1));
        if (t < kTicketExitEnd) return fmt::GameState::TitleMenu;
        ticket_.ctrl = 0;
        if (ticket_.sub == 6) return fmt::GameState::Title;
        if (ticket_.new_game) {
            if (sram_.valid()) { sram_.clear(ticket_.cursor + 1); save_sram(); }
            story_id_ = 0x1101;
            story_ = StoryState{};
            pending_stage_ = 0;
            progress_loaded_ = false;
            return fmt::GameState::StoryTrigger;
        }
        {                                        // 4000:F77F: load the ticket, room = furthest:01
            const auto& d = sram_.data();
            const std::size_t o = fmt::kSlotBase + fmt::kSlotSize * std::size_t(ticket_.cursor + 1) + 2;
            for (unsigned i = 0; i < 60; ++i) session_.poke(fmt::ram::Progress + i, d[o + i]);
            room_id_ = u16(session_.ram()[0x148F] << 8 | 1);
            progress_loaded_ = true;
        }
        return fmt::GameState::LoadStory;
    }
}

fmt::GameState GameDriver::do_continue(u16, u16) {
    if (counter_ == 1) {
        if (sram_.valid() && sram_.used(4)) {
            Progress p = sram_.load(4);
            session_.poke(fmt::ram::Lives, p.lives);
            session_.poke(fmt::ram::Hp, 3);
        }
        session_.start_stage(session_.stage_index());
        save_palettes();
        fade_dir_ = -1;
        fade_level_ = 7;
        darken_palettes(7);
    }
    return fmt::GameState::Gameplay;
}

// --- Story / map: skip through to gameplay ---

GameDriver::StoryEntry GameDriver::lookup_story(u16 id) const {
    for (int i = 0; i < 15; ++i) {
        const std::uint32_t a = kStoryTable + unsigned(i) * 6;
        const u16 entry_id = rom_.u16(a);
        if (entry_id == id)
            return {entry_id, int(rom_.u16(a + 2)), fmt::GameState(rom_.u16(a + 4))};
    }
    return {id, 0, fmt::GameState::MapSelect};
}

// State 9 (4000:1AE4): runs the script in its own loop.  Start ends it at any time; after the
// script's FF, Start/A/B or 750 idle frames end it.  The exit (4000:1C34 -> 0250) fades every
// palette to white in 8-frame steps, blanks the LCD and waits 64 frames.
fmt::GameState GameDriver::do_story_trigger(u16 held, u16 pressed) {
    sound_.tick();
    story_first_line_ = 0;

    if (counter_ == 1) {
        if (story_.bytecode.empty()) {
            auto entry = lookup_story(story_id_);
            u16 ptr = rom_.u16(kScriptPtrs + 2 * unsigned(entry.script));
            std::uint32_t addr = kScriptBase + ptr;
            story_ = StoryState{};
            while (rom_.bytes()[addr] != 0xFF) {
                story_.bytecode.push_back(rom_.bytes()[addr]);
                ++addr;
            }
            story_.bytecode.push_back(0xFF);
            story_.next_state = entry.next;
        }
        story_init_screen();
        story_active_ = true;
        return fmt::GameState::StoryTrigger;
    }

    if (story_exit_) {
        const int t = story_exit_++;
        if (t % kStoryExitStep == 1 && t < kStoryExitStep * 7)
            for (int i = 0; i < 32; ++i)
                session_.set_palette(i, step_nibbles(session_.palette(i), 0, -1));
        if (t == kStoryExitDark - 1 && story_exit_quick_) ++story_exit_;
        if (t == kStoryExitDark || (t == kStoryExitDark - 1 && story_exit_quick_)) story_ctrl_ = 0;
        // With the quick start the card after a story still comes at the usual frame (runtime).
        const int end = kStoryExitEnd - 1 + (story_id_ != 0 && !story_exit_quick_ && pending_stage_ >= 0 ? 1 : 0);
        if (t < end) return fmt::GameState::StoryTrigger;
        const fmt::GameState next = story_.next_state;
        story_active_ = false;
        story_after_clear_ = false;
        story_restarts_game_ = false;
        story_ = StoryState{};
        if (pending_stage_ >= 0) {                   // the story ran inside state 3: its card follows at once
            card_stage_ = pending_stage_;
            pending_stage_ = -1;
            card_setup();
            card_preset_ = true;
            return fmt::GameState::StageEntry;
        }
        if (next == fmt::GameState::StoryPanel) return route_after_story();
        return next;
    }

    if (story_.fade_out > 0) {                       // 0250 (086A with both palette sets), then DE51
        const int t = story_.fade_out++;
        story_sprites_ = 0;
        if (t % kStoryExitStep == 0 && t < kStoryExitStep * 7)
            for (int i = 0; i < 32; ++i) session_.set_palette(i, step_nibbles(session_.palette(i), 0, -1));
        if (t == kFade0250End) {
            story_ctrl_ = 0x23;
            for (int i = 16; i < 32; ++i) session_.set_palette(i, story_.fade_saved[unsigned(i)]);
            sound_.stop_all();
            story_.fade_out = 0;
        }
        return fmt::GameState::StoryTrigger;
    }
    if (story_.load_wait > 0) {                      // presses wait in 0x138C meanwhile
        --story_.load_wait;
        story_sprites_ = 0;
        story_.kept_press = u16(story_.kept_press | pressed);
        return fmt::GameState::StoryTrigger;
    }
    const u16 script_pressed = u16(pressed | story_.kept_press);   // the script sees them; the
    story_.kept_press = 0;                                         // Start check (below) does not
    if (story_.pending_palettes) {
        for (int i = 0; i < 16; ++i) session_.set_palette(i, story_.palettes[unsigned(i)]);
        story_.pending_palettes = false;
    }
    story_step(held, script_pressed);
    if (story_.loading) {
        story_.loading = false;
        story_sprites_ = 0;
        fade_update();
        ++story_frame_;
        return fmt::GameState::StoryTrigger;
    }
    fade_update();
    story_draw();

    bool end = (pressed & fmt::input::Start) != 0;
    if (!end && story_.done)
        end = (pressed & (fmt::input::A | fmt::input::B)) || ++story_idle_ > kStoryIdleLimit;
    if (end) {
        // The fade (0250) takes its first step a frame after the key, except after Start or in
        // state 10's story, where it starts at once; after Start the LCD also goes off a frame
        // sooner, as 0250's caller blanks it in the frame the fade ends (runtime).
        story_exit_ = 1;
        // The fade (0250) starts in this frame, except at the end of the prologue, which state 12
        // runs, and of the last world's story, which state 18 follows (runtime).
        story_exit_quick_ = (pressed & fmt::input::Start) != 0;
        if ((story_id_ != 0 && story_.next_state != fmt::GameState::Ending) || story_exit_quick_) {
            story_exit_ = 2;
            for (int i = 0; i < 32; ++i)
                session_.set_palette(i, step_nibbles(session_.palette(i), 0, -1));
        }
        if (story_.next_state != fmt::GameState::Ending) story_sprites_ = 0;   // the text stays before the credits
        sound_.stop_all();
    }
    ++story_frame_;
    return fmt::GameState::StoryTrigger;
}

fmt::GameState GameDriver::do_story_panel(u16 held, u16 pressed) {
    // State 10: show a final story panel, then to map
    // Reuse the same script mechanism if active, otherwise just advance
    if (story_active_) {
        sound_.tick();
        story_step(held, pressed);
        if (story_.done) {
            story_active_ = false;
            story_ = StoryState{};
            return fmt::GameState::MapSelect;
        }
        return fmt::GameState::StoryPanel;
    }
    return fmt::GameState::MapSelect;
}

// State 11 (4000:187D): the save prompt after a world, then the museum at the room just played.
fmt::GameState GameDriver::do_map_select(u16, u16 pressed) {
    sound_.tick();
    if (counter_ == 1) {
        ticket_ = Ticket{};
        ticket_.save = true;
        ticket_.cursor = std::clamp(int(session_.ram()[0x1487]), 0, 2);   // 4000:F434
        ticket_refresh();
        ticket_load_screen();
        return fmt::GameState::MapSelect;
    }
    if (counter_ < kSaveFirstLoop) return fmt::GameState::MapSelect;
    if (!ticket_.exit) {
        save_step(pressed);
        ++ticket_.frame;
        if (ticket_.sub < 5) return fmt::GameState::MapSelect;
        ticket_.exit = 1;
        sound_.stop_all();
    }
    const int t = ticket_.exit++ - 1;
    ticket_sprites_ = 0;
    if (t % kStoryExitStep == 0 && t < kStoryExitStep * 7)
        for (int i = 0; i < 32; ++i)
            session_.set_palette(i, step_nibbles(session_.palette(i), 0, -1));
    if (t < kTicketExitEnd) return fmt::GameState::MapSelect;
    ticket_.ctrl = 0;
    room_id_ = u16(session_.ram()[0x12D8] | session_.ram()[0x12D9] << 8);
    progress_loaded_ = true;
    return fmt::GameState::LoadStory;
}

// Starts a stage, keeping a continued game's progress block (start_stage clears all RAM).
void GameDriver::begin_stage(int stage) {
    std::array<u8, 60> progress{};
    for (unsigned i = 0; i < progress.size(); ++i) progress[i] = session_.ram()[fmt::ram::Progress + i];
    session_.start_stage(stage);
    if (progress_loaded_) {
        for (unsigned i = 0; i < progress.size(); ++i) session_.poke(fmt::ram::Progress + i, progress[i]);
        session_.poke(fmt::ram::Lives, progress[0x1F]);          // 0x149F, the museum's second counter
        session_.poke(0x13F7, progress[0x1F]);                    // and the checkpoint's copy
    }
    progress_loaded_ = true;
}

// 4000:1480 + F1C0.
void GameDriver::museum_init() {
    const auto ram = session_.ram();
    museum_ = Museum{};
    museum_anim_ = false;
    unsigned flags = ram[0x1399];
    if (flags & 0x80) {
        flags &= ~0x80u;
        museum_anim_ = true;
        sound_.play(kSoundNewWorld);
        museum_anim_x_ = 0xD0;
        museum_anim_y_ = 0x00;
    }
    museum_.cleared = ram[0x148F] == 0xFF && ram[0x1497] != 0;
    unsigned hi = 0;
    if (flags & 0x20) {
        flags &= ~0x20u;
        if (ram[0x1497]) {
            unsigned bits = ram[0x1497];
            hi = 0x60;
            do { ++hi; } while (!(bits & 1) && (bits >>= 1, true));
        }
    } else if (flags & 0x40) {
        flags &= ~0x40u;
        hi = (ram[0x14AF] >> 4) + 0x60;
    } else if (room_id_) {
        hi = room_id_ >> 8;
        if (hi == 0xFF) hi = ram[0x14AF];
    }
    session_.poke(0x1399, u8(flags));
    if (hi) {
        museum_.world = int(hi >> 4) - 1;
        museum_.vision = int(hi & 0xF) - 1;
    }
    session_.poke(fmt::ram::World, u8(museum_.world));
    session_.poke(fmt::ram::Vision, u8(museum_.vision));
    for (unsigned a = 0x2000; a < 0x4000; ++a) session_.poke(a, 0);
    for (unsigned a = 0x1600; a < 0x1800; ++a) session_.poke(a, 0);
    load_raw_screen(0x7103, 0x0800, 0, false);
    for (unsigned a = 0; a < 0x800; ++a) session_.poke(0x1800 + a, session_.ram()[0x0800 + a]);
    load_raw_screen(0x7102, 0x0800, 0x15, true);
    for (int i = 0; i < 16; ++i) session_.set_palette(i, story_.palettes[unsigned(i)]);
    story_.pending_palettes = false;
    load_shared_tiles();
    for (int i = 0; i < 16; ++i) session_.set_palette(16 + i, rom_.bytes()[kMuseumSpritePal + unsigned(i)]);
    museum_sprites_ = 0;
    sound_.play(kSoundMuseum);
}

// Menu step and draw, 4000:EC00.
void GameDriver::museum_step(u16 pressed) {
    auto& m = museum_;
    const auto ram = session_.ram();
    const unsigned furthest = ram[0x148F];
    m.ctrl = m.cleared ? 0x07 : 0x05;
    unsigned anim_spr = 0;
    if (museum_anim_) {                                  // 4000:EC13: a star flies in from the right
        anim_spr = put_sprite_block(0, 0x17E, 1, 1, museum_anim_x_, museum_anim_y_, 0x0800);
        museum_anim_x_ = (museum_anim_x_ - 4) & 0xFF;
        museum_anim_y_ = (museum_anim_y_ + 1) & 0xFF;
        if (museum_anim_x_ == 0) museum_anim_ = false;
    }
    if (pressed & fmt::input::Down) { sound_.play(kSoundCursor); m.row = (m.row + 1) % 3; }
    if (pressed & fmt::input::Up) { sound_.play(kSoundCursor); m.row = (m.row + 2) % 3; }
    int w = m.world, v = m.vision;
    auto stage_byte = [](int ww, int vv) { return unsigned((ww + 1) << 4) + unsigned(vv + 1); };
    // 4000:EF45: may (w, v) be selected?  Clamps the vision inside the furthest world.
    auto reachable_world = [&](int ww, int& vv) {
        if (stage_byte(ww, vv) <= furthest) return true;
        if ((furthest & 0xF0) == unsigned((ww + 1) << 4)) { vv = int(furthest & 0xF) - 1; return true; }
        return false;
    };
    const u8 bits = ram[0x1497];
    auto world6_prev = [&](int& vv) {                    // 4000:F002
        for (int c = vv + 1; ; ) {
            if (--c == 0) { w = 4; vv = 5; return; }
            if (bits >> (c - 1) & 1) { vv = c - 1; return; }
        }
    };
    auto world6_next = [&](int& vv, unsigned& snd) {   // 4000:EFAF
        if (vv == 5) { snd = kSoundBuzzer; return; }
        for (int c = vv + 2; ; ++c) {
            if (c == 7) { vv = 5; snd = kSoundBuzzer; world6_prev(vv); return; }   // none further: back from 6
            if (bits >> (c - 1) & 1) { vv = c - 1; return; }
        }
    };
    if (m.row == 0) {
        if (pressed & fmt::input::Right) {
            ++w;
            if (w == 6) { w = 5; sound_.play(kSoundBuzzer); }
            else if (w == 5 && !m.cleared) { w = 4; sound_.play(kSoundBuzzer); }
            else {
                if (w == 5) { unsigned ignored = 0; --v; world6_next(v, ignored); }
                if (reachable_world(w, v)) sound_.play(kSoundWorld);
                else { --w; sound_.play(kSoundBuzzer); }
            }
        } else if (pressed & fmt::input::Left) {
            if (--w < 0) { w = 0; sound_.play(kSoundBuzzer); }
            else if (reachable_world(w, v)) sound_.play(kSoundWorld);
            else { ++w; sound_.play(kSoundBuzzer); }
        }
    } else if (m.row == 1) {
        unsigned snd = 0;
        auto next = [&]() {                              // 4000:EF74
            if (w == 5) { world6_next(v, snd); return; }
            if (++v != 6) return;
            v = 0;
            if (++w == 5) {
                if (m.cleared) { --v; world6_next(v, snd); }
                else { --w; v = 5; snd = kSoundBuzzer; }
            }
        };
        auto prev = [&]() {                              // 4000:EFDB
            if (w == 5) { world6_prev(v); return; }
            if (--v != -1) return;
            if (w == 0) { v = 0; snd = kSoundBuzzer; return; }
            v = 5;
            --w;
        };
        if (pressed & fmt::input::Right) {
            snd = 0x2C;
            next();
            if (stage_byte(w, v) > furthest) { snd = kSoundBuzzer; prev(); }
        } else if (pressed & fmt::input::Left) {
            snd = 0x2C;
            prev();
            if (stage_byte(w, v) > furthest) { snd = kSoundBuzzer; next(); }
        }
        if (snd) sound_.play(snd);
    }
    m.world = w;
    m.vision = v;
    session_.poke(fmt::ram::World, u8(w));
    session_.poke(fmt::ram::Vision, u8(v));

    unsigned spr = anim_spr;
    auto put = [&](unsigned attr, unsigned pos) {        // 4000:F4AC
        spr = put_sprite_block(spr, attr & 0x1FF, 1, 1, int(pos >> 8 & 0xFF), int(pos & 0xFF), u16(attr & 0xFE00));
    };
    auto number = [&](unsigned value, unsigned pos, unsigned base, bool always_tens) {   // 4000:F4BF
        const unsigned tens = value / base, ones = value % base;
        put(kDigitTile + ones, pos);
        if (always_tens || tens) put(kDigitTile + tens, (pos - 0x0800) & 0xFFFF);
    };
    if (w == 5) { put(0x0F7D, 0x7011); put(0x0F7C, 0x6811); }
    else put(kDigitTile + unsigned(w + 1), 0x7011);
    put(kDigitTile + unsigned(v + 1), 0x701C);
    number(ram[fmt::ram::Progress + unsigned(w * 8 + v)], 0x7035, 10, false);
    number(ram[0x149F], 0x7040, 10, false);
    {
        unsigned pos = kArrowPos[m.row];
        if (m.frame & 0x10) pos -= 0x0100;
        put(kArrowTile, pos);
        put(kArrowTile + 1, pos + 8);
    }
    if (w == 5 && v <= 1) {                              // 4000:EDAC: the best time of EX-1 / EX-2
        const unsigned at = v == 0 ? 0x14B0 : 0x14B4;    // AF46: the word at +0 is the high one
        const std::uint32_t t = std::uint32_t(ram[at + 2] | ram[at + 3] << 8) |
                                std::uint32_t(ram[at] | ram[at + 1] << 8) << 16;
        auto bcd = [](unsigned n) { return ((n / 10) << 4 | n % 10) & 0xFF; };
        const unsigned minutes = (t / 4500) & 0xFFFF, rest = t % 4500;    // AF04: 75 frames a second
        const unsigned digits[3] = {bcd(minutes), bcd(rest / 75), rom_.bytes()[0x80080 + rest % 75]};
        const unsigned x[3] = {0x20, 0x38, 0x50};
        for (int k = 0; k < 3; ++k) {                    // F4BF: tens left of ones, the minutes' only if set
            put(0xF6F + (digits[k] & 0xF), x[k] << 8 | 0x54);
            if (k > 0 || (digits[k] >> 4)) put(0xF6F + (digits[k] >> 4), (x[k] - 8) << 8 | 0x54);
        }
        put(0xF7A, 0x2854);
        put(0xF7B, 0x4054);
    }
    auto big_star = [&](unsigned pos) {                  // 4000:F487
        pos = (pos - 0x0404) & 0xFFFF;
        const unsigned steps[4] = {0, 0x0800, 0xF808, 0x0800};
        for (unsigned k = 0; k < 4; ++k) { pos = (pos + steps[k]) & 0xFFFF; put(kBigStarTile + k, pos); }
    };
    unsigned pos = 0x1928;
    unsigned bl = bits;
    for (int c = 0; c < 6; ++c) {
        unsigned attr = kStarTile;
        if (w == 5) {
            if (c == 5 && ram[0x14A7] < 0x1F) continue;
            const bool lit = bl & 1;
            bl >>= 1;
            if (c == v && (m.frame & 0x1C)) big_star(pos);
            else put(lit ? attr - 0x200 : attr, pos);
        } else if (c == v && (m.frame & 0x1C)) big_star(pos);
        else put(stage_byte(w, c) <= furthest ? attr - 0x200 : attr, pos);
        pos += 0x1000;
    }
    room_id_ = u16(((w + 1) << 12) + ((v + 1) << 8) + 1);
    session_.poke(0x12D8, u8(room_id_));
    session_.poke(0x12D9, u8(room_id_ >> 8));
    for (unsigned si = 0; si < 6; ++si) {                // world pictures on the building
        const std::uint32_t rec = 0x90000 + rom_.u16(kLayoutTable + 2 * si);
        unsigned base = rom_.u16(rec + 2) & 0xF1FF;
        if (si == 5) {
            if (w != 5 || v > 1) continue;
            base += 0x0E00;
        } else {
            base += 0x0C00;
            if (((si + 1) << 4) <= furthest) base -= 0x0200;
            if (int(si) == w) base = (base & 0xF1FF) + 0x0800;
        }
        const unsigned at = rom_.u16(rec + 4);
        spr = put_sprite_block(spr, base & 0x1FF, rom_.bytes()[rec] / 8, rom_.bytes()[rec + 1] / 8,
                               int(at >> 8), int(at & 0xFF), u16(base & 0xFE00));
    }
    session_.set_palette(10, w == 5 ? 0x00 : 0x20);
    session_.set_palette(11, w == 5 ? 0x21 : 0x43);
    museum_sprites_ = int(spr);
}

// States 2 and 15 (4000:17E5): the museum.  A or Start leaves for the gallery (state 19), the
// world's intro story (vision 1 and world 6 go through state 9) or straight into the stage.
fmt::GameState GameDriver::do_load_story(u16, u16 pressed) {
    sound_.tick();
    if (counter_ == 1) {
        museum_init();
        museum_.ctrl = 0;
        museum_first_line_ = museum_from_gallery_ ? kMuseumFirstLineGallery : kMuseumFirstLine;
        {
            const long shared = long(bpe::decode(rom_.bytes(), 0xF0000 + rom_.u16(kSharedOperand), false).cycles);
            museum_first_line_ = std::clamp(museum_first_line_ + int((shared - kSharedStreamCycles) / 256), 0, 143);
        }
        museum_from_gallery_ = false;
        museum_quick_ = museum_after_game_over_;     // the game-over exit already blanked everything
        museum_after_game_over_ = false;
        return state_;
    }
    if (counter_ < kMuseumFirstLoop - (museum_quick_ ? 1 : 0)) return state_;
    if (!museum_.exit) {
        museum_step(pressed);
        ++museum_.frame;
        if (!(pressed & (fmt::input::A | fmt::input::Start))) return state_;
        museum_.exit = 1;                        // the sprite count was already written: sprites stay
        museum_.gallery = museum_.row == 2;
        sound_.stop_all();
    }
    const int t = museum_.exit++ - 1;
    if (t % kStoryExitStep == 0 && t < kStoryExitStep * 7)
        for (int i = 0; i < 32; ++i)
            session_.set_palette(i, step_nibbles(session_.palette(i), 0, -1));
    if (t < kMuseumExitEnd) return state_;
    museum_.ctrl = 0;
    if (museum_.gallery) return fmt::GameState::WorldGraphics;
    session_.poke(fmt::ram::StageId, u8(room_id_));
    session_.poke(fmt::ram::StageId + 1, u8(room_id_ >> 8));
    const int stage = ((room_id_ >> 12) - 1) * 6 + ((room_id_ >> 8 & 0xF) - 1);
    const bool story = (room_id_ & 0xF000) == 0x6000 || (room_id_ & 0x0F00) == 0x0100;
    // 1AE4: in world 6 only 6-1 has its own story; 6-2 to 6-6 show the EX intro (0x6000) until an
    // EX stage has been cleared (0x14A7 = cleared EX stages), then go straight to the card.
    u16 trigger = u16((room_id_ & 0xFF00) | 1);
    if ((room_id_ & 0xF000) == 0x6000 && room_id_ != 0x6101)
        trigger = session_.ram()[0x14A7] == 0 ? 0x6000 : 0xFFFE;
    if (story && lookup_story(trigger).script != 0) {
        story_id_ = trigger;
        story_ = StoryState{};
        pending_stage_ = stage;
        return fmt::GameState::StoryTrigger;
    }
    card_stage_ = stage;
    return fmt::GameState::StageEntry;
}

// 4000:1F78 -> 1E2A: F2A4 (the frame screen) ...
void GameDriver::gallery_load_screen() {
    gallery_revealed_ = 0;
    for (unsigned a = 0x2000; a < 0x4000; ++a) session_.poke(a, 0);
    load_raw_screen(0x7108, 0x0800, 1, true);
    for (int i = 0; i < 16; ++i) session_.set_palette(i, story_.palettes[unsigned(i)]);
    story_.pending_palettes = false;
}

// ... then 1D1C (the world picture) and the fixed palettes and overlay tiles.
void GameDriver::gallery_load_world() {
    static const auto graphics = world_graphics(rom_);
    const auto& g = graphics[unsigned(gallery_world_ - 1)];
    for (unsigned i = 0; i < g.data.size() && 0x21C0 + i < 0x4000; ++i) session_.poke(0x21C0 + i, g.data[i]);
    for (int i = 0; i < 10; ++i) session_.set_palette(2 + i, g.palette.ports[i]);
    session_.set_palette(0, 0x07); session_.set_palette(1, 0x63);
    session_.set_palette(12, 0x00); session_.set_palette(13, 0x74);
    session_.set_palette(30, 0x20); session_.set_palette(31, 0x64);
    for (unsigned i = 0; i < 22 * 16; ++i) session_.poke(0x2000 + 0x1EA * 16 + i, rom_.bytes()[kGalleryOverlay + i]);
}

// 4000:1E52: reveal one piece per frame up to the world's item total, then the overlay sprites.
void GameDriver::gallery_step() {
    const auto ram = session_.ram();
    const int total = ram[fmt::ram::Progress + unsigned((gallery_world_ - 1) * 8 + 6)];
    const int fresh = ram[fmt::ram::CollectCount];       // 0x13DE: items of the run just cleared
    bool reveal = false;
    if (total != gallery_revealed_) {
        const int old = (total - fresh) & 0xFF;
        if (old > gallery_revealed_ && total >= fresh) reveal = true;
        else if (gallery_frame_ >= 0xB4 && (gallery_frame_ & 7) == 7) { sound_.play(kSoundReveal); reveal = true; }
    }
    if (reveal && gallery_revealed_ < kGalleryPieceCount) {
        for (unsigned k = 0; k < 2; ++k) {               // 4000:DBE3
            const unsigned n = rom_.u16(kGalleryPieces + 4 * unsigned(gallery_revealed_) + 2 * k);
            const unsigned at = 0x0800 + (n / 20) * 64 + 2 + (n % 20) * 2;
            const u16 word = u16((n + 0x1C) | session_.ram()[0x3840 + n] << 8);
            session_.poke(at, u8(word));
            session_.poke(at + 1, u8(word >> 8));
        }
        ++gallery_revealed_;
    }
    unsigned spr = 0;
    auto put = [&](unsigned attr, int x, int y) {
        spr = put_sprite_block(spr, attr & 0x1FF, 1, 1, x, y, u16(attr & 0xFE00));
    };
    auto number = [&](unsigned value, int x, int y) {    // 4000:B78A
        const unsigned hundreds = value / 100, tens = value % 100 / 10, ones = value % 10;
        put(0x0FEA + ones, x + 16, y);
        if (hundreds || tens) put(0x0FEA + tens, x + 8, y);
        if (hundreds) put(0x0FEA + hundreds, x, y);
    };
    number(unsigned(gallery_revealed_), 0xBC, 0x30);
    if (gallery_world_ != 6) number(unsigned(gallery_world_), 0xBC, 0x10);
    else put(0x0FFF, 0xCD, 0x10);
    put(0x0FF7, 0xB4, 0x30);
    for (unsigned k = 0; k < 3; ++k) put(0x0FF8 + k, 0xBC + 8 * int(k), 0x3A);
    for (unsigned k = 0; k < 3; ++k) put(0x0FF4 + k, 0xB4 + 8 * int(k), 0x10);
    for (unsigned k = 0; k < 4; ++k) put(0x0FFB + k, 0xB4 + 8 * int(k), 0x18);
    gallery_sprites_ = int(spr);
}

// State 19 (4000:1F92).  Right/Left turn to the next or previous reached world, A/B/Start return
// to the museum; both go through the 4000:0250 fade.
fmt::GameState GameDriver::do_world_gfx(u16, u16 pressed) {
    sound_.tick();
    if (counter_ < kGalleryEntryLoop) {
        if (counter_ == 1) {
            for (unsigned a = 0x0800; a < 0x1000; ++a) session_.poke(a, 0);
            for (unsigned a = 0; a < 0x800; a += 2) write_screen2(a, 0x0E00);
            for (unsigned a = 0x1600; a < 0x1800; ++a) session_.poke(a, 0);
            gallery_world_ = museum_.world + 1;
            gallery_fade_ = 0;
            gallery_frame_ = 0;
            gallery_sprites_ = 0;
            gallery_ctrl_ = 0;
        }
        if (counter_ == kGalleryEntryScreen) gallery_load_screen();
        return fmt::GameState::WorldGraphics;
    }
    auto world_music = [&]() {                       // 4000:1F78
        session_.poke(fmt::ram::CollectCount, 0);
        if (session_.ram()[fmt::ram::Progress + unsigned((gallery_world_ - 1) * 8 + 6)] >= kGalleryPieceCount)
            sound_.play(rom_.u16(kStageMusic + 2 * unsigned(gallery_world_)));
    };
    if (counter_ == kGalleryEntryLoop) {
        gallery_load_world();
        world_music();
        gallery_ctrl_ = 0x07;
    }
    if (gallery_fade_) {
        const int t = gallery_fade_++;
        if (t % kStoryExitStep == 1 && t < kStoryExitStep * 7)
            for (int i = 0; i < 32; ++i)
                session_.set_palette(i, step_nibbles(session_.palette(i), 0, -1));
        if (t == kGalleryFadeDark) {
            gallery_ctrl_ = 0x23;
            gallery_sprites_ = 0;
            for (int i = 0; i < 16; ++i) session_.set_palette(16 + i, gallery_sprite_pal_[unsigned(i)]);
            if (!gallery_next_) { museum_from_gallery_ = true; return fmt::GameState::LoadStory; }
        }
        if (t == kGalleryReloadScreen) {
            gallery_world_ = gallery_next_;
            gallery_load_screen();
        }
        if (t == kGalleryReloadWorld) { gallery_load_world(); world_music(); }
        if (t < kGalleryReloadLoop) return fmt::GameState::WorldGraphics;
        gallery_fade_ = 0;
        gallery_ctrl_ = 0x07;
    }
    gallery_step();
    const unsigned furthest_world = session_.ram()[0x148F] & 0xF0;
    int next = 0;
    if ((pressed & fmt::input::Right) && unsigned(gallery_world_ << 4) < furthest_world) {
        next = gallery_world_ + 1;
        if (next > 6 || (next == 6 && session_.ram()[0x1497] == 0)) next = 0;
    }
    if (!next && (pressed & fmt::input::Left) && gallery_world_ != 1) next = gallery_world_ - 1;
    const bool leave = !next && (pressed & (fmt::input::Start | fmt::input::A | fmt::input::B));
    if (next || leave) {
        sound_.play(next ? kSoundPage : kSoundCancel);
        gallery_next_ = next;
        gallery_fade_ = 1;
        for (int i = 0; i < 16; ++i) gallery_sprite_pal_[unsigned(i)] = session_.palette(16 + i);
        sound_.stop_all();
    }
    ++gallery_frame_;
    return fmt::GameState::WorldGraphics;
}

// --- Stage entry: save progress ---

// 4000:2232: '-' and the stage and world glyphs of UI table 0 at a tile position on screen 2.
void GameDriver::draw_stage_number(int col, int row, unsigned stage_byte) {
    auto rom_data = rom_.bytes();
    auto copy_tiles = [&](std::uint32_t src, unsigned tile, unsigned count) {
        for (unsigned i = 0; i < count * 16; ++i) session_.poke(0x2000 + tile * 16 + i, rom_data[src + i]);
    };
    auto block = [&](unsigned tile, int w, int h, int c0, int r0) {
        for (int r = 0; r < h; ++r)
            for (int c = 0; c < w; ++c, ++tile)
                write_screen2(unsigned(((r0 + r) & 31) * 32 + ((c0 + c) & 31)) * 2, u16(tile | 0x0C00));
    };
    auto glyph = [&](unsigned entry) { return 0x30000u + rom_.u16(kCardGlyphs + 2 * entry); };
    const unsigned world = stage_byte >> 4, stage = stage_byte & 0xF;
    copy_tiles(glyph(0), 0x1D7, 1);
    block(0x1D7, 1, 1, col + 3, row + 1);
    copy_tiles(glyph(stage), 0x1D8, 6);
    block(0x1D8, 2, 3, col + 5, row);
    if (world != 6) {
        copy_tiles(glyph(world), 0x1DE, 6);
        block(0x1DE, 2, 3, col, row);
    } else {
        copy_tiles(glyph(7), 0x1DE, 6);
        block(0x1DE, 2, 3, (col - 2) & 31, row);
        copy_tiles(glyph(8), 0x1E4, 6);
        block(0x1E4, 2, 3, col, row);
    }
}

void GameDriver::card_draw() {
    auto rom_data = rom_.bytes();
    auto copy_tiles = [&](std::uint32_t src, unsigned tile, unsigned count) {   // 4000:6244
        for (unsigned i = 0; i < count * 16; ++i) session_.poke(0x2000 + tile * 16 + i, rom_data[src + i]);
    };
    auto block = [&](unsigned tile, int w, int h, int col, int row, u16 attr) {  // 4000:DC70
        for (int r = 0; r < h; ++r)
            for (int c = 0; c < w; ++c, ++tile)
                write_screen2(unsigned(((row + r) & 31) * 32 + ((col + c) & 31)) * 2, u16(tile | attr));
    };
    auto glyph = [&](unsigned entry) { return 0x30000u + rom_.u16(kCardGlyphs + 2 * entry); };
    for (int i = 0; i < 16; ++i) session_.set_palette(i, kCardPalettes[i]);
    const int world = card_stage_ / 6 + 1, stage = card_stage_ % 6 + 1;
    if (GameSession::is_vertical(rom_, card_stage_)) {
        copy_tiles(kCardHint, 0x1EA, 12);
        block(0x1EA, 12, 1, 8, 14, 0x0E00);
    }
    load_screen_bpe(kCardVision, 0x39B0);
    block(0x19B, 10, 3, 4, 6, 0x0E00);
    draw_stage_number(17, 6, unsigned(world << 4 | stage));
    (void)glyph;
}

// State 3 (4000:2409): the stage title card, then state 4 reloads the room for gameplay.
// Without a card (stage_index set elsewhere) it only saves the working copy.
// State 3's first two frames at once, for a card that follows a story inside the same state.
void GameDriver::card_setup() {
    begin_stage(card_stage_);
    sound_.stop_all();
    for (unsigned a = 0x2000; a < 0x4000; ++a) session_.poke(a, 0);
    for (unsigned a = 0x0800; a < 0x1000; ++a) session_.poke(a, 0);
    for (unsigned a = 0; a < 0x800; a += 2) write_screen2(a, 0x0E00);
    card_frame_ = 0;
    card_exit_ = 0;
    fader_ = Fader{};
    card_draw();
    card_ctrl_ = 0x07;
    fade_start(0, kCardFadeSpeed);
    fade_update();
}

fmt::GameState GameDriver::do_stage_entry(u16, u16 pressed) {
    sound_.tick();
    if (card_stage_ < 0) {
        if (counter_ == 1) {
            auto ram = session_.ram();
            Progress p = Progress::unpack(ram.data() + fmt::ram::Progress);
            p.lives = ram[fmt::ram::Lives];
            sram_.save(4, p);
            save_sram();
        }
        return fmt::GameState::Gameplay;
    }
    if (card_preset_) {                              // set up in the story's last frame: the fade
        card_preset_ = false;                        // runs on, the card's own count a frame later
        card_ready_ = true;
        fade_update();
        return fmt::GameState::StageEntry;
    }
    if (!card_ready_) {
        if (counter_ == 1) {
            begin_stage(card_stage_);
            sound_.stop_all();
            for (unsigned a = 0x2000; a < 0x4000; ++a) session_.poke(a, 0);
            for (unsigned a = 0x0800; a < 0x1000; ++a) session_.poke(a, 0);
            for (unsigned a = 0; a < 0x800; a += 2) write_screen2(a, 0x0E00);
            card_ctrl_ = 0;
            card_frame_ = 0;
            card_exit_ = 0;
            fader_ = Fader{};
            return fmt::GameState::StageEntry;
        }
        if (counter_ == 2) {
            card_draw();
            card_ctrl_ = 0x07;
            fade_start(0, kCardFadeSpeed);
            fade_update();
            card_ready_ = true;
            return fmt::GameState::StageEntry;
        }
    }
    if (!card_exit_) {
        fade_update();
        ++card_frame_;
        const int limit = GameSession::is_vertical(rom_, card_stage_) ? kCardLimitVertical : kCardLimit;
        bool end = card_frame_ >= kCardInputFrame && (pressed & kCardButtons);
        if (card_frame_ == kCardMusicFrame) sound_.play(rom_.u16(kStageMusic + 2 * unsigned(card_stage_ / 6 + 1)));
        if (card_frame_ > limit) end = true;
        if (!end) return fmt::GameState::StageEntry;
        card_exit_ = 1;                          // the input is read at the top of the loop
    }
    const int t = card_exit_++ - 1;
    if (t % kStoryExitStep == 0 && t < kStoryExitStep * 7)
        for (int i = 0; i < 16; ++i)
            session_.set_palette(i, step_nibbles(session_.palette(i), 0, -1));
    if (t == kCardExitDark) {
        card_ctrl_ = 0;
        auto ram = session_.ram();
        Progress p = Progress::unpack(ram.data() + fmt::ram::Progress);
        p.lives = ram[fmt::ram::Lives];
        sram_.save(4, p);
        save_sram();
        session_.set_entry_facing();             // start_stage's own load cleared it again
        session_.load_room();
    }
    if (t < kCardExitDark + stage_load_frames(session_.ram()[0x13FE] | session_.ram()[0x13FF] << 8))
        return fmt::GameState::StageEntry;
    card_stage_ = -1;
    card_ready_ = false;
    fader_ = Fader{};
    fade_start(0, kGameplayFadeSpeed);
    lcd_wait_ = kGameplayLcdWait;
    return fmt::GameState::Gameplay;
}

// --- Gameplay ---

fmt::GameState GameDriver::do_gameplay(u16 held, u16 pressed) {
    hud_patch_frame_ = false;
    if (lcd_wait_ > 0) --lcd_wait_;
    if (iris_ >= 0) {                                // 4000:3B5E, the game is frozen
        sound_.tick();
        if (iris_ % kIrisFadeStep == 0)
            for (int i = 16; i < 32; ++i)
                session_.set_palette(i, step_nibbles(session_.palette(i), 0, -1));
        if (iris_radius_ > 0) --iris_radius_;
        if (iris_ == kIrisFrames) {
            iris_ = -1;
            update_progress();
            return fmt::GameState::StageClear;
        }
        ++iris_;
        return fmt::GameState::Gameplay;
    }
    fade_update();                                   // the state 1 entry fade (D6AE) after a title card
    // During a fade, don't run gameplay — just tick sound
    if (fade_dir_ != 0 || pending_stage_ >= 0) {
        sound_.tick();
        return fmt::GameState::Gameplay;
    }

    if (pause_.ctrl_hold > 0 && !pause_.resume_now) --pause_.ctrl_hold;
    if (pause_.t >= 0 || pause_.close >= 0 || pause_.restart >= 0) {
        const fmt::GameState next = pause_step(console(pressed));
        if (next == fmt::GameState::ToMap) {         // 1005: progress saved, then the museum
            auto ram = session_.ram();
            Progress p = Progress::unpack(ram.data() + fmt::ram::Progress);
            p.lives = ram[fmt::ram::Lives];
            sram_.save(4, p);
            save_sram();
            session_.poke(0x14B8, u8((ram[0x14B8] & 0xF8) | (ram[0x1398] & 7)));
            museum_after_game_over_ = true;          // the fade already blanked everything
            return fmt::GameState::LoadStory;
        }
        if (!pause_.resume_now) return next;
    }
    const bool resumed = pause_.resume_now;
    pause_.resume_now = false;
    if (!resumed && ((session_.ram()[0x1398] & 0x08) || (console(pressed) & fmt::input::Start))) {
        session_.poke(0x1398, u8(session_.ram()[0x1398] | 0x08));   // 2A9F
        pause_ = PauseRun{};
        pause_.sign = session_.ram()[0x13FD] != 0;
        pause_.t = 0;
        session_.stream_tiles();                     // the game's VBlank handler ran before the loop
        sound_.play(kSoundPause);
        return pause_step(0);                        // 086A's first step comes in this frame
    }

    auto ev = session_.frame(console(held),
                              console(pressed));

    switch (ev) {
        case GameSession::Event::StageClear: {          // 4000:2B5B: stop sound, iris, state 7
            sound_.stop_all();
            iris_ = 0;
            iris_radius_ = kIrisRadius;
            return do_gameplay(held, pressed);
        }
        case GameSession::Event::GameOver:
        case GameSession::Event::LostLife:
            return fmt::GameState::LostLife;
        case GameSession::Event::RoomChange:            // 2B52: state 5 at once
            door_kind_ = session_.ram()[0x138E] & 3;
            door_bp_ = 0;
            session_.door_wipe_start();
            if (door_kind_ != 3) door_fade();           // the first step comes before the first wait
            return fmt::GameState::ExitOrDoor;
        default:
            return fmt::GameState::Gameplay;
    }
}

// State 4 (4000:24BA): the LCD is off while the room loads.
fmt::GameState GameDriver::do_reload_room(u16, u16) {
    sound_.tick();
    const auto ram = session_.ram();
    if (counter_ == 1) {
        load_frames_ = door_load_ ? door_load_frames(ram[0x13FF], ram[0x13FE], u16(ram[0x13E4] | ram[0x13E5] << 8),
                                                     u16(ram[0x13E6] | ram[0x13E7] << 8), ram[0x13E3] & 0x40)
                                  : room_load_frames(ram[0x13FE] | ram[0x13FF] << 8);
        door_load_ = false;
        if (!load_overrides_.empty()) {
            load_frames_ = load_overrides_.front();
            load_overrides_.erase(load_overrides_.begin());
        }
        fader_ = Fader{};                            // 24BA clears every object, faders included
        session_.load_room();
    }
    if (counter_ < load_frames_) return fmt::GameState::ReloadRoom;
    lcd_wait_ = kGameplayLcdWait;
    return fmt::GameState::Gameplay;
}

// State 5 (4000:25A6): one of four wipes, its VBlank handler covering the map while the main loop
// darkens the sprite palettes; then the LCD goes off and state 4 loads the room.
fmt::GameState GameDriver::do_exit_door(u16, u16) {
    static constexpr int kEnd[4] = {0x30, 0x32, 0x46, 0x28};
    static constexpr int kMask[4] = {3, 7, 7, 3};
    sound_.tick();
    if (door_kind_ < 0) return fmt::GameState::ReloadRoom;
    session_.door_wipe(door_kind_, door_bp_);
    if (door_kind_ == 3 && (door_bp_ & 3) == 0) door_fade();     // 2C37 waits first
    if (door_bp_ == kEnd[door_kind_]) {
        door_kind_ = -1;
        door_load_ = true;
        return fmt::GameState::ReloadRoom;
    }
    ++door_bp_;
    if (door_kind_ != 3 && (door_bp_ & kMask[door_kind_]) == 0) door_fade();
    return fmt::GameState::ExitOrDoor;
}

void GameDriver::door_fade() {
    for (int i = 16; i < 32; ++i) session_.set_palette(i, step_nibbles(session_.palette(i), 0, -1));
}

fmt::GameState GameDriver::do_restart_room(u16, u16) {
    return fmt::GameState::ReloadRoom;
}

// --- Stage clear: hold on last frame, then fade to next stage ---

// 4000:208E's setup: the gallery screen of the cleared world with the lettering and stage number.
void GameDriver::clear_draw() {
    load_screen_bpe(kCardVision, 0x39B0);
    load_screen_bpe(kClearLetters, 0x3B90);
    auto block = [&](unsigned tile, int w, int h, int col, int row) {
        for (int r = 0; r < h; ++r)
            for (int c = 0; c < w; ++c, ++tile)
                write_screen2(unsigned(((row + r) & 31) * 32 + ((col + c) & 31)) * 2, u16(tile | 0x0C00));
    };
    block(0x19B, 10, 3, 3, 4);
    block(0x1B9, 10, 3, 15, 4);
    draw_stage_number(11, 9, unsigned(session_.ram()[0x13FF]));
}

// HBlank handler D925 of object 0x3A (mode 2): a sine wave on screen 2's X scroll and a band
// around line 62 that closes, the lines outside it repeating the band's edge row.
void GameDriver::clear_wave(VideoRegs& r) const {
    r.line_scroll2 = true;
    const unsigned t = unsigned(clear_frame_ - wave_start_) & 0xFFFF;
    for (int y = 0; y < kLcdHeight; ++y) {
        unsigned line = y == 0 ? 0 : unsigned(y - 1);
        if (line >= 0x90) line = 0;
        const unsigned b = t >> 4, k = (b >> 1) & 7;
        const unsigned index = (line * k + b) & 0x7F;
        int v = std::int16_t(rom_.u16(kSineTable + 2 * index)) * 2;
        unsigned shift = 11 - ((t & 0xFF) >> 4);
        if ((shift & 0xFFFF) >= 10) shift = 0;
        v >>= shift;
        u8 x = u8(v), sy = 0;
        const int k2 = int(((0x10000 - t) & 0xFF) >> 2);
        bool zero;
        if (line < 0x3E) {
            int a = 0x3E - k2;
            if (a < 0) a = 0;
            zero = unsigned(a) < line;
            sy = u8(a - int(line));
        } else {
            const int a = 0x3E + k2;
            zero = unsigned(a) > line;
            sy = u8(a - int(line));
        }
        if (zero) { x = 0; sy = 0; }
        r.line_scroll2_x[std::size_t(y)] = x;
        r.line_scroll2_y[std::size_t(y)] = sy;
    }
}

// State 7 (4000:208E).  A, B or Start, or 2000 frames, lead through the fade to state 9: the
// world's ending story after a sixth stage, otherwise straight on to state 10.
fmt::GameState GameDriver::do_stage_clear(u16, u16 pressed) {
    sound_.tick();
    const unsigned id = session_.ram()[0x13FE] | session_.ram()[0x13FF] << 8;
    const int loop = kClearLoopByWorld[std::clamp(gallery_world_, 0, 6)];
    if (counter_ < loop) {
        if (counter_ == 1) {
            for (unsigned a = 0x0800; a < 0x1000; ++a) session_.poke(a, 0);
            for (unsigned a = 0; a < 0x800; a += 2) write_screen2(a, 0x0E00);
            for (unsigned a = 0x1600; a < 0x1800; ++a) session_.poke(a, 0);
            gallery_world_ = int(id >> 12);
            gallery_sprites_ = 0;
            clear_ctrl_ = 0;
            clear_frame_ = 0;
            clear_exit_ = 0;
            wave_left_ = 0;
        }
        if (counter_ == kClearScreen) gallery_load_screen();
        if (counter_ == kClearWorld) { gallery_load_world(); clear_draw(); }
        return fmt::GameState::StageClear;
    }
    if (counter_ == loop) {
        gallery_revealed_ = 0;
        clear_ctrl_ = 0x07;
        sound_.play(kSoundClear);
    }
    if (clear_exit_) {
        const int t = clear_exit_++;
        if (t % kStoryExitStep == 1 && t < kStoryExitStep * 7)
            for (int i = 0; i < 32; ++i)
                session_.set_palette(i, step_nibbles(session_.palette(i), 0, -1));
        if (t == kGalleryFadeDark) { clear_ctrl_ = 0x23; gallery_sprites_ = 0; wave_left_ = 0; }
        if (t < kClearExitEnd) return fmt::GameState::StageClear;
        u16 trigger = u16(id);
        if ((id & 0x0F00) == 0x0600) trigger = u16(id & 0xFF00);
        // 1AE4 in world 6: only 0x6101, room 1 (the EX intro) and 6-6 look a story up; any other
        // key leaves for the save prompt at once, without the fallback's wait.
        const bool ex_other = (id & 0xF000) == 0x6000 && id != 0x6101 && (id & 0xF00F) != 0x6001 &&
                              (id & 0xFF00) != 0x6600;
        if (ex_other) {
            clear_ctrl_ = 0;
            return route_after_story();
        }
        if ((id & 0xF00F) == 0x6001 && id != 0x6101 && (id & 0xF000) == 0x6000)
            trigger = session_.ram()[0x14A7] == 0 ? 0x6000 : 0xFFFE;
        for (int i = 0; i < 15; ++i)
            if (rom_.u16(kStoryTable + unsigned(i) * 6) == trigger) {
                clear_ctrl_ = 0;
                story_id_ = trigger;
                story_ = StoryState{};
                pending_stage_ = -1;
                story_after_clear_ = true;
                return fmt::GameState::StoryTrigger;
            }
        // No story: state 9's fallback (4000:1B68) runs the 0250 wait once more, the LCD left at 0x23.
        if (t < kClearExitEnd + kClearNoStoryWait) return fmt::GameState::StageClear;
        clear_ctrl_ = 0;
        return route_after_story();
    }
    if (wave_left_) {                                    // object 0x3A, updated before the loop's checks
        if (wave_left_ == 1) { wave_left_ = 0; clear_ctrl_ = 0x05; }
        else --wave_left_;
    }
    gallery_frame_ = clear_frame_;
    if (clear_frame_ == kClearWaveFrame) { wave_start_ = kClearWaveFrame; wave_left_ = kClearWaveLength; }
    if (clear_frame_ == kClearSwapFrame)
        for (unsigned i = 0; i < 60 * 16; ++i) session_.poke(0x39B0 + i, rom_.bytes()[kClearAltTiles + i]);
    if ((session_.ram()[0x1399] & 0x40) && clear_frame_ == kClearBannerFrame) {
        for (unsigned a = 0; a < 0x800; a += 2) write_screen2(a, 0x0E00);
        for (int c = 0; c < 24; ++c)
            for (int r = 0; r < 2; ++r)
                write_screen2(unsigned((8 + r) * 32 + 2 + c) * 2, u16((0x19B + unsigned(r * 24 + c)) | 0x0C00));
        const unsigned t = 0x1CB + 2 * ((session_.ram()[0x14AF] >> 4) - 1);
        write_screen2(unsigned(8 * 32 + 9) * 2, u16(t | 0x0C00));
        write_screen2(unsigned(8 * 32 + 10) * 2, u16((t + 1) | 0x0C00));
        clear_ctrl_ = 0x07;
    }
    gallery_step();
    if ((pressed & (fmt::input::Start | fmt::input::A | fmt::input::B)) || clear_frame_ + 1 > kClearLimit) {
        clear_exit_ = 1;
        sound_.stop_all();
    }
    ++clear_frame_;
    return fmt::GameState::StageClear;
}

// State 9's fallback (4000:1B68) and state 10 (4000:21CE): the room moves to the next stage, or
// after a sixth stage to the next world (with the museum's new-world flag); then the save prompt,
// or world 1's intro for a new game.
fmt::GameState GameDriver::route_after_story() {
    const auto ram = session_.ram();
    unsigned id = ram[0x13FE] | ram[0x13FF] << 8;
    auto set_room = [&](unsigned v) {
        session_.poke(0x13FE, u8(v)); session_.poke(0x13FF, u8(v >> 8));
        session_.poke(0x12D8, u8(v)); session_.poke(0x12D9, u8(v >> 8));
        room_id_ = u16(v);
    };
    if (ram[0x1399] & 0x08) return fmt::GameState::MapSelect;
    if (id && ((id >> 8) & 0xF) != 6) {
        set_room(((id & 0xFF00) + 0x0100) | 1);
        return fmt::GameState::MapSelect;
    }
    if (id) session_.poke(0x1399, u8(ram[0x1399] | 0x80));
    id = (id & 0xF000) + 0x1101;
    set_room(id);
    if (id == 0x1101) {
        story_id_ = 0x1101;
        story_ = StoryState{};
        pending_stage_ = 0;
        story_restarts_game_ = true;
        return fmt::GameState::StoryTrigger;
    }
    return fmt::GameState::MapSelect;
}

// 4000:AD5F, run after the goal iris.
void GameDriver::update_progress() {
    const auto ram = session_.ram();
    auto get = [&](unsigned a) { return unsigned(ram[a]); };
    auto put = [&](unsigned a, unsigned v) { session_.poke(a, u8(v)); };
    unsigned flags = (get(0x1399) & ~0x20u) | 0x08;
    const unsigned id = get(0x13FE) | get(0x13FF) << 8, hi = id >> 8;
    if (get(0x148F) == 0xFF) {
        if ((hi & 0xF0) == 0x60) put(0x14A7, get(0x14A7) | 1u << ((hi & 0xF) - 1));
    } else {
        unsigned next = (hi + 1) & 0xFF;
        if ((hi & 0xF) >= 6) next = ((next & 0xF0) + 0x11) & 0xFF;
        if (next >= 0x60) { next = 0xFF; flags |= 0x20; }
        if (next > get(0x148F)) { put(0x148F, next); flags &= ~0x08u; }
    }
    put(0x149F, get(fmt::ram::Lives));
    const unsigned row = fmt::ram::Progress + ((hi & 0xF0) - 0x10) / 2;
    const unsigned cell = row + (hi & 0xF) - 1;
    if (get(fmt::ram::CollectCount) > get(cell)) put(cell, get(fmt::ram::CollectCount));
    unsigned sum = 0;
    for (unsigned s6 = 0; s6 < 6; ++s6) {
        const unsigned keep = get(row + s6) < 0x1F ? 0xFF : 0x00;
        put(row + s6, get(row + s6) & keep);
        put(row + 6, get(row + 6) & keep);
        sum = (sum + (get(row + s6) & keep)) & 0xFF;
    }
    if (sum > get(row + 6)) put(row + 6, sum);
    if (get(0x148F) == 0xFF) {
        if (get(0x1497) != 0x1F) {
            const unsigned before = get(0x1497);
            for (unsigned w = 0; w < 5; ++w)
                if (get(fmt::ram::Progress + 6 + 8 * w) >= 0xB4) put(0x1497, get(0x1497) | 1u << w);
            if (get(0x1497) != before) { if (!(flags & 0x20)) flags |= 0x40; flags |= 0x80; }
        }
        if (get(0x14A7) == 0x1F && get(0x1497) != 0x3F) { put(0x1497, get(0x1497) | 0x20); flags |= 0xC0; }
    }
    auto better = [&](unsigned at) {                     // the world 6 time records
        const unsigned lo = get(0x1440) | get(0x1441) << 8, hiw = get(0x1442) | get(0x1443) << 8;
        const unsigned rlo = get(at) | get(at + 1) << 8, rhi = get(at + 2) | get(at + 3) << 8;
        if (lo > rlo || (lo == rlo && hiw >= rhi)) return;
        put(at, lo); put(at + 1, lo >> 8); put(at + 2, hiw); put(at + 3, hiw >> 8);
        flags |= 0x80;
    };
    if (hi == 0x61) better(0x14B0);
    else if (hi == 0x62) better(0x14B4);
    put(0x14B8, (get(0x14B8) & 0xF8) | (get(0x1398) & 7));
    put(0x14AF, hi);
    put(0x1399, flags);
    story_id_ = u16(id);
}

// --- Game over: hold darkened, then fade and restart ---

// 4000:1480: LCD off, tiles, maps and sprites cleared, the game's sprite palettes, scrolls 0,
// the frame counter 0x138E reset.
void GameDriver::screen_reset() {
    for (unsigned a = 0x0800; a < 0x1000; ++a) session_.poke(a, 0);
    for (unsigned a = 0x1600; a < 0x1800; ++a) session_.poke(a, 0);
    for (unsigned a = 0; a < 0x800; a += 2) write_screen2(a, 0x0E00);   // 1405: see-through (palette 7)
    for (unsigned a = 0x2000; a < 0x4000; ++a) session_.poke(a, 0);
    for (unsigned i = 0; i < 16; ++i) session_.set_palette(16 + int(i), kGameSpritePalettes[i]);
    session_.poke(0x138E, 0);
    session_.poke(0x138F, 0);
    fader_ = Fader{};
}

// 4000:1D8E: a number as two 1 x 3 digits on screen 1 (tens from 3000:8877, ones from 3000:884F).
void GameDriver::draw_big_number(unsigned value, int col, int row) {
    const bool vert = session_.vertical();
    const unsigned turned = vert ? 0x14 : 0;
    auto put = [&](unsigned table, unsigned digit, unsigned tile) {
        const std::uint32_t src = 0x30000u + rom_.u16(table + 2 * digit + turned);
        for (unsigned i = 0; i < 3 * 16; ++i) session_.poke(0x2000 + tile * 16 + i, rom_.bytes()[src + i]);
    };
    put(0x38877, (value / 10) & 0xF, 0x1EA);
    put(0x3884F, (value % 10) & 0xF, 0x1F0);
    auto block = [&](unsigned tile, int w, int h, int c0, int r0) {           // DC70 on screen 1
        for (int r = 0; r < h; ++r)
            for (int c = 0; c < w; ++c, ++tile) {
                const unsigned a = 0x800 + unsigned(((r0 + r) & 31) * 32 + ((c0 + c) & 31)) * 2;
                session_.poke(a, u8(tile));
                session_.poke(a + 1, u8(tile >> 8));
            }
    };
    if (vert) { block(0x1EA, 3, 1, col, row); block(0x1F0, 3, 1, col, row + 1); }
    else { block(0x1EA, 1, 3, col, row); block(0x1F0, 1, 3, col + 1, row); }
}

// State 13 (4000:27A4): the lives left, counting down from the old number at frame 0x96; after
// frame 0xE6 or a button, state 6 restores the checkpoint and state 4 reloads the room.
fmt::GameState GameDriver::do_lost_life(u16, u16 pressed) {
    sound_.tick();
    const auto ram = session_.ram();
    const int lives = std::int8_t(ram[fmt::ram::Lives]);
    if (lives < 0) return do_game_over(console(pressed));
    const bool vert = session_.vertical();
    if (counter_ == 1) {
        screen_reset();
        lost_ctrl_ = 0;
        const std::uint32_t src = vert ? 0x38119 : 0x38089;
        for (unsigned i = 0; i < 9 * 16; ++i) session_.poke(0x39B0 + i, rom_.bytes()[src + i]);
        const int col = vert ? 0x00 : 0x15, row = vert ? 0x0C : 0x0F;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) {
                const unsigned a = 0x800 + unsigned((row + r) * 32 + col + c) * 2, tile = 0x19B + unsigned(r * 3 + c);
                session_.poke(a, u8(tile));
                session_.poke(a + 1, u8(tile >> 8));
            }
        static constexpr u8 kPal[16] = {0x07, 0x63, 0x20, 0x64, 0x32, 0x64, 0x44, 0x44,
                                        0x10, 0x42, 0x77, 0x77, 0x00, 0x00, 0x00, 0x63};
        for (int i = 0; i < 16; ++i) session_.set_palette(i, kPal[i]);
        session_.set_palette(20, 0x26); session_.set_palette(21, 0x43);
        session_.set_palette(22, 0x20); session_.set_palette(23, 0x64);
        fade_start(0, 8);
        lost_ctrl_ = 0x07;
        sound_.play(0x1C);
    } else {
        fade_update();
    }
    const unsigned frame = ram[0x138E] | ram[0x138F] << 8;
    draw_big_number(unsigned(lives) + (frame < 0x96 ? 1 : 0), vert ? 0x0F : 0x18, vert ? 0x00 : 0x0F);
    if (frame == 0x96) sound_.play(0x19);
    if (frame > 0xE6 || (pressed & 0xEF0)) {
        sound_.stop_all();
        lost_ctrl_ = 0;
        session_.restart_room();
        return fmt::GameState::ReloadRoom;
    }
    session_.poke(0x138E, u8(frame + 1));
    session_.poke(0x138F, u8((frame + 1) >> 8));
    return fmt::GameState::LostLife;
}

// State 13 with no lives left (4000:27AE): "VISION OVER" and two buttons, continue (back to the
// museum, progress saved) or quit (state 17).  The letter decode takes the first frame.
void GameDriver::game_over_buttons() {                       // 26BC
    const unsigned c = game_over_choice_ ? 0xFF : 0;
    auto load = [&](unsigned table, unsigned tile, unsigned bp) {
        const std::uint32_t src = 0x30000u + rom_.u16(table + 2 * bp);
        for (unsigned i = 0; i < (10 + bp) * 16; ++i) session_.poke(0x2000 + tile * 16 + i, rom_.bytes()[src + i]);
    };
    load(0x39737, 0x1E8, (~c) & 2);
    load(0x39739, 0x1F4, c & 2);
}

fmt::GameState GameDriver::do_game_over(u16 pressed) {
    if (counter_ == 1) {
        screen_reset();
        lost_ctrl_ = 0;
        lost_sprites_ = 0;
        load_screen_bpe(kCardVision, 0x39B0);
        load_screen_bpe(0x37697, 0x3B90);
        auto block = [&](unsigned tile, int w, int h, int col, int row) {          // DC70, screen 2
            for (int r = 0; r < h; ++r)
                for (int c = 0; c < w; ++c, ++tile)
                    write_screen2(unsigned((row + r) * 32 + col + c) * 2, u16(tile | 0x0E00));
        };
        block(0x19B, 10, 3, 3, 5);
        block(0x1B9, 9, 3, 15, 5);
        session_.poke(0x1398, u8(session_.ram()[0x1398] & ~1));
        return fmt::GameState::LostLife;
    }
    if (counter_ == 2) {
        static constexpr u8 kPal[16] = {0x07, 0x63, 0x20, 0x64, 0x32, 0x64, 0x44, 0x44,
                                        0x10, 0x42, 0x77, 0x77, 0x00, 0x00, 0x00, 0x63};
        for (int i = 0; i < 16; ++i) session_.set_palette(i, kPal[i]);
        session_.set_palette(20, 0x26); session_.set_palette(21, 0x43);
        session_.set_palette(22, 0x20); session_.set_palette(23, 0x64);
        game_over_choice_ = 0;
        game_over_buttons();
        fade_start(0, 8);
        lost_ctrl_ = 0x07;
        sound_.play(0x1C);
    }
    fade_update();
    if (pressed & (fmt::input::Left | fmt::input::Right)) {                   // 270A
        game_over_choice_ = !game_over_choice_;
        game_over_buttons();
    }
    unsigned at = 0x1600;
    auto block = [&](unsigned tile, int w, int h, int x, int y, unsigned attr) {   // DD05
        for (int r = 0; r < h; ++r)
            for (int c = 0; c < w; ++c, ++tile, at += 4) {
                const unsigned a = tile | attr | 0x2000;
                session_.poke(at, u8(a));
                session_.poke(at + 1, u8(a >> 8));
                session_.poke(at + 2, u8(y + 8 * r));
                session_.poke(at + 3, u8(x + 8 * c));
            }
    };
    if (!game_over_choice_) {
        block(0x1E8, 6, 2, 0x3C, 0x70, 0x600);
        block(0x1F4, 5, 2, 0x78, 0x70, 0x400);
    } else {
        block(0x1E8, 5, 2, 0x40, 0x70, 0x400);
        block(0x1F4, 6, 2, 0x74, 0x70, 0x600);
    }
    lost_sprites_ = int(at - 0x1600) / 4;
    const auto ram = session_.ram();
    const unsigned frame = ram[0x138E] | ram[0x138F] << 8;
    session_.poke(0x138E, u8(frame + 1));
    session_.poke(0x138F, u8((frame + 1) >> 8));
    if (!(pressed & (fmt::input::Start | fmt::input::A | fmt::input::B)))
        return fmt::GameState::LostLife;
    sound_.stop_all();
    lost_ctrl_ = 0;
    lost_sprites_ = 0;
    if (game_over_choice_) return fmt::GameState::QuitAfterGameOver;
    Progress p = Progress::unpack(ram.data() + fmt::ram::Progress);              // F302
    p.lives = ram[fmt::ram::Lives];
    sram_.save(4, p);
    save_sram();
    museum_after_game_over_ = true;
    return fmt::GameState::LoadStory;
}

// --- Quit: fade to black, restart 1-1 ---

// State 17 (4000:2960): the farewell after quitting at game over.  At frame 2000 the text waves
// away (object 0x3A), at 2160 the screen fades out, after 2250 or A/B/Start the title follows.
fmt::GameState GameDriver::do_quit_after_game_over(u16 pressed) {
    sound_.tick();
    if (counter_ == 1) {
        screen_reset();
        quit_ctrl_ = 0;
        wave_left_ = 0;
        load_screen_bpe(0x3782F, 0x39B0);
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 18; ++c)
                write_screen2(unsigned((6 + r) * 32 + 5 + c) * 2, u16((0x19B + unsigned(r * 18 + c)) | 0x0E00));
        return fmt::GameState::QuitAfterGameOver;
    }
    if (counter_ == 2) {
        static constexpr u8 kPal[16] = {0x07, 0x63, 0x20, 0x64, 0x32, 0x64, 0x44, 0x44,
                                        0x10, 0x42, 0x77, 0x77, 0x00, 0x00, 0x00, 0x63};
        for (int i = 0; i < 16; ++i) session_.set_palette(i, kPal[i]);
        fade_start(0, 8);
        quit_ctrl_ = 0x07;
        sound_.play(0x1B);
    }
    fade_update();
    if (wave_left_) {                                // object 0x3A
        if (wave_left_ == 1) { wave_left_ = 0; quit_ctrl_ = 0x05; }
        else --wave_left_;
    }
    const auto ram = session_.ram();
    const unsigned frame = ram[0x138E] | ram[0x138F] << 8;
    clear_frame_ = int(frame);
    if (frame == 0x7D0) { wave_start_ = 0x7D0; wave_left_ = kClearWaveLength; }
    if (frame == 0x870) fade_start(2, 16);
    const bool leave = pressed & (fmt::input::Start | fmt::input::A | fmt::input::B);
    if (!leave) {
        session_.poke(0x138E, u8(frame + 1));
        session_.poke(0x138F, u8((frame + 1) >> 8));
        if (frame + 1 <= 0x8CA) return fmt::GameState::QuitAfterGameOver;
    }
    sound_.stop_all();
    quit_ctrl_ = 0;
    wave_left_ = 0;
    return fmt::GameState::Title;
}

fmt::GameState GameDriver::do_quit(u16, u16) {
    sound_.tick();
    if (counter_ == 1) {
        pending_stage_ = 0;
        save_palettes();
        fade_dir_ = 1;
    }
    return fmt::GameState::Gameplay;
}

// --- To map: fade to current world ---

fmt::GameState GameDriver::do_to_map(u16, u16) {
    int world = session_.stage_index() / 6;
    pending_stage_ = world * 6;
    save_palettes();
    fade_dir_ = 1;
    return fmt::GameState::Gameplay;
}

// --- Ending: hold then restart ---

// State 18 (4000:1995): the staff roll.  Object 0x39 counts frames and spawns, from the ROM
// table at 3000:00DC (spawn frame, x, y, entry, palette slot, lifetime), fading objects 0x38
// into the first free slot from 0x400.  Each fades its sprite palette one shade toward 0x7420
// every 8 frames, from its lifetime on back to 0, then is removed (C1D0).  After frame 0x1A5E or
// Start, 0250 fades out and state 9 runs the closing story 0xFFFF.
void GameDriver::credits_spawn(unsigned record) {                // C009, C062
    const auto rom = rom_.bytes();
    const std::uint32_t a = 0x300DC + 16 * record;
    auto f = [&](unsigned k) { return unsigned(rom[a + 2 * k] | rom[a + 2 * k + 1] << 8); };
    for (auto& o : credits_.objects) {
        if (o.active) continue;
        o = CreditObject{};
        o.active = true;
        o.x = int(f(1)); o.y = int(f(2));
        o.entry = f(3);
        o.life = int(f(5));
        const unsigned slot = f(4) & 7;
        o.palette = int(slot);
        o.attr = u16(slot << 9);
        o.tile = rom_.u16(0x3002C + 2 * slot);
        if (o.entry >= 6) {                                      // its tiles into the slot's area
            const unsigned count = o.entry < 0x10 ? 24 : 12;
            const std::uint32_t src = 0x30000u + rom_.u16(0x39D00 + 2 * o.entry);
            for (unsigned i = 0; i < count * 16; ++i) session_.poke(0x2000 + o.tile * 16 + i, rom[src + i]);
        }
        return;
    }
}

void GameDriver::credits_update() {
    ++credits_.counter;                                          // C254, state 1 (C242)
    for (unsigned r = 6; r <= 0x4B; ++r)
        if (rom_.u16(0x300DC + 16 * r) == unsigned(credits_.counter)) credits_spawn(r);
    unsigned spr = 0;
    for (auto& o : credits_.objects) {
        if (!o.active) continue;
        ++o.counter;
        const int port = 16 + 2 * o.palette;
        u16 pal = u16(session_.palette(port) | session_.palette(port + 1) << 8);
        if ((o.counter & 7) == 0) {
            u16 out = 0;
            for (int n = 0; n < 16; n += 4) {
                unsigned v = (pal >> n) & 0xF;
                if (o.counter < o.life) v += v < ((kNamcoTarget >> n) & 0xFu) ? 1 : 0;   // C0CF
                else if (v) --v;                                                       // C15D
                out = u16(out | v << n);
            }
            pal = out;
            session_.set_palette(port, u8(pal));
            session_.set_palette(port + 1, u8(pal >> 8));
            if (o.counter >= o.life && pal == 0) { o.active = false; continue; }
        }
    }
    for (auto& o : credits_.objects) {                           // 05AE: the draws, slot by slot
        if (!o.active) continue;
        const unsigned tile = o.entry < 6 ? rom_.u16(0x30020 + 2 * o.entry) : o.tile;
        const u16 attr = u16(o.attr | 0x2000);
        if (o.entry < 5) spr = put_sprite_block(spr, tile, 4, 3, o.x - 16, o.y - 12, attr);        // D00A
        else if (o.entry == 5) spr = put_sprite_block(spr, tile, 1, 1, o.x - 8, o.y - 4, attr);    // D037
        else if (o.entry < 0x0F) spr = put_sprite_block(spr, tile, 12, 2, o.x - 48, o.y - 8, attr); // D062
        else spr = put_sprite_block(spr, tile, 12, 1, o.x - 48, o.y - 4, attr);                     // D07D
    }
    credits_.sprites = int(spr);
}

fmt::GameState GameDriver::do_ending(u16, u16 pressed) {
    sound_.tick();
    if (counter_ == 1) return fmt::GameState::Ending;            // the story's exit takes a frame more
    if (counter_ == 2) {
        screen_reset();                                          // 1480
        session_.poke(0x1398, u8(session_.ram()[0x1398] & ~1));
        setup_namco_logo();                                      // C046 (and C267: sprite palettes 0)
        static constexpr u8 kPal[16] = {0x07, 0x63, 0x20, 0x64, 0x32, 0x64, 0x44, 0x44,
                                        0x10, 0x42, 0x77, 0x77, 0x00, 0x00, 0x00, 0x63};
        for (int i = 0; i < 16; ++i) session_.set_palette(i, kPal[i]);
        for (unsigned a = 0; a < 0x800; a += 2) write_screen2(a, 0x0200);
        credits_ = Credits{};
        credits_.ctrl = 0x04;
        sound_.play(0x3D);
    }
    if (credits_.fade > 0) {                                     // 0250, then the closing story
        const int t = credits_.fade++;
        if (t % kStoryExitStep == 0 && t < kStoryExitStep * 7)
            for (int i = 0; i < 32; ++i) session_.set_palette(i, step_nibbles(session_.palette(i), 0, -1));
        if (t == kFade0250End) { credits_.ctrl = 0x23; credits_.sprites = 0; sound_.stop_all(); }
        if (t <= kFade0250End) return fmt::GameState::Ending;
        credits_.ctrl = 0;
        session_.poke(0x13FE, 0xFF);
        session_.poke(0x13FF, 0xFF);
        story_id_ = 0xFFFF;
        story_ = StoryState{};
        pending_stage_ = -1;
        return fmt::GameState::StoryTrigger;
    }
    credits_update();
    const auto ram = session_.ram();
    const unsigned frame = ram[0x138E] | ram[0x138F] << 8;
    if ((pressed & fmt::input::Start) || frame + 1 > 0x1A5E) {
        credits_.fade = 1;
        for (int i = 0; i < 32; ++i) session_.set_palette(i, step_nibbles(session_.palette(i), 0, -1));
        return fmt::GameState::Ending;
    }
    session_.poke(0x138E, u8(frame + 1));
    session_.poke(0x138F, u8((frame + 1) >> 8));
    return fmt::GameState::Ending;
}

}  // namespace mmr
