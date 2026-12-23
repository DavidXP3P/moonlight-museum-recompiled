// Wind bullet (boomerang) capture/throw chain (4000:6074 interaction handler).
//
// The wind bullet is Klonoa's core mechanic: press A to launch a boomerang
// (type 0x02) that captures enemies on contact.  Captured enemies orbit
// the player until thrown (A again) or used as a double-jump platform.
//
// Type chains (from BANK_MAP.md / gameplay_logic.md §3):
//   Enemy  03/04/2E → 09 caught → 0A held → 0B thrown → 3E respawn → 1B delay
//   Bomb   07       → 0F caught → 0E held → 10 thrown → 0D → 11 → 29 blast
//   Block  12       → 13 hit    → 14 held → 15 thrown → 12
//
// Player flag bits (+0x0C):
//   0x2000  boomerang in flight
//   0x0400  enemy caught / being captured
//   0x0600  holding an enemy (0x0400 | 0x0200)
//   0x0800  throw in progress
//
// The original type is preserved in the slot's +1E field (original) so
// the respawn chain can restore it.
#pragma once

#include <cstdint>

#include "../formats/objects.hpp"
#include "object_system.hpp"

namespace mmr {

struct CaptureChain {
    std::uint8_t caught;
    std::uint8_t held;
    std::uint8_t thrown;
};

namespace wind {

inline constexpr std::uint8_t kBoomerangType = 0x02;
inline constexpr std::uint8_t kRespawnerType = 0x3E;
inline constexpr std::uint8_t kDelayedType   = 0x1B;

inline constexpr CaptureChain kEnemy = {0x09, 0x0A, 0x0B};
inline constexpr CaptureChain kBomb  = {0x0F, 0x0E, 0x10};
inline constexpr CaptureChain kBlock = {0x13, 0x14, 0x15};

inline constexpr std::uint16_t kFlagBoomerang = 0x2000;
inline constexpr std::uint16_t kFlagCaught    = 0x0400;
inline constexpr std::uint16_t kFlagHolding   = 0x0600;
inline constexpr std::uint16_t kFlagThrown    = 0x0800;

inline constexpr int kBoomerangSpeed  = 32;
inline constexpr int kThrowSpeed      = 40;
inline constexpr int kDoubleJumpVel   = -36;

const CaptureChain* chain_for(std::uint8_t enemy_type);

bool is_capturable(std::uint8_t enemy_type);

int launch(fmt::ObjectSlot& boomerang, fmt::ObjectSlot& player,
           bool facing_right);

void capture(fmt::ObjectSlot& enemy, fmt::ObjectSlot& player,
             const CaptureChain& chain);

void hold(fmt::ObjectSlot& enemy, fmt::ObjectSlot& player,
          const CaptureChain& chain);

void throw_held(fmt::ObjectSlot& held, fmt::ObjectSlot& player,
                const CaptureChain& chain, bool facing_right);

void defeat(fmt::ObjectSlot& enemy);

}  // namespace wind
}  // namespace mmr
