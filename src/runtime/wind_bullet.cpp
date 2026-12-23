#include "wind_bullet.hpp"

namespace mmr {
namespace wind {

const CaptureChain* chain_for(std::uint8_t enemy_type) {
    switch (enemy_type) {
    case 0x03: case 0x04: case 0x2E:
        return &kEnemy;
    case 0x07:
        return &kBomb;
    case 0x12:
        return &kBlock;
    default:
        return nullptr;
    }
}

bool is_capturable(std::uint8_t enemy_type) {
    return chain_for(enemy_type) != nullptr;
}

int launch(fmt::ObjectSlot& boomerang, fmt::ObjectSlot& player,
           bool facing_right) {
    boomerang.type = kBoomerangType;
    boomerang.active = 1;
    set16(boomerang.x, player.x.get());
    set16(boomerang.y, player.y.get());
    boomerang.vx = std::int8_t(facing_right ? kBoomerangSpeed : -kBoomerangSpeed);
    boomerang.vy = 0;
    boomerang.ax = 0;
    boomerang.ay = 0;

    auto flags = player.flags.get();
    flags |= kFlagBoomerang;
    set16(player.flags, flags);

    return 0;
}

void capture(fmt::ObjectSlot& enemy, fmt::ObjectSlot& player,
             const CaptureChain& chain) {
    enemy.original = enemy.type;
    enemy.type = chain.caught;
    enemy.vx = 0;
    enemy.vy = 0;
    enemy.ax = 0;
    enemy.ay = 0;

    auto flags = player.flags.get();
    flags &= ~kFlagBoomerang;
    flags |= kFlagCaught;
    set16(player.flags, flags);
}

void hold(fmt::ObjectSlot& enemy, fmt::ObjectSlot& player,
          const CaptureChain& chain) {
    enemy.type = chain.held;
    set16(enemy.x, player.x.get());
    set16(enemy.y, player.y.get());

    auto flags = player.flags.get();
    flags &= ~kFlagCaught;
    flags |= kFlagHolding;
    set16(player.flags, flags);
}

void throw_held(fmt::ObjectSlot& held, fmt::ObjectSlot& player,
                const CaptureChain& chain, bool facing_right) {
    held.type = chain.thrown;
    held.vx = std::int8_t(facing_right ? kThrowSpeed : -kThrowSpeed);
    held.vy = 0;

    auto flags = player.flags.get();
    flags &= ~kFlagHolding;
    flags |= kFlagThrown;
    set16(player.flags, flags);
}

void defeat(fmt::ObjectSlot& enemy) {
    enemy.type = kRespawnerType;
    enemy.vx = 0;
    enemy.vy = 0;
    enemy.ax = 0;
    enemy.ay = 0;
}

}  // namespace wind
}  // namespace mmr
