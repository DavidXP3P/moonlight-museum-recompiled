// Object types beyond stage 1-1 (GameSession members): blocks, bombs, lifts, wind, switches,
// gates, platforms, projectiles.  Addresses are the bank 4 routines each function ports.
#include <algorithm>
#include <cstdlib>
#include <utility>

#include "../formats/objects.hpp"
#include "game_session.hpp"

namespace mmr {

namespace {
constexpr unsigned kPlayer = 0x3C0, kFrame = 0x138E, kHeldSlot = 0x3D6, kPFlags = 0x3CC, kPState = 0x3D2;
constexpr unsigned kSwitches = 0x13D4, kLever = 0x13D6, kBreakable = 0x13D8;
constexpr int sgn(int v) { return (v > 0) - (v < 0); }
}  // namespace

// ---------------------------------------------------------------- helpers --

int GameSession::grid_dx(unsigned a, unsigned c) const { return s16((w(a + 2) & 0xFFF0) - (w(c + 2) & 0xFFF0)); }
int GameSession::grid_dy(unsigned a, unsigned c) const { return s16((w(a + 4) & 0xFFF0) - (w(c + 4) & 0xFFF0)); }

// Keep the sub-pixel of `from`, the pixel of `slot`.
void GameSession::align_x(unsigned slot, unsigned from) {
    setw(slot + 2, (w(slot + 2) & 0xFFF0) | (w(from + 2) & 0xF));
}

void GameSession::mark(unsigned a, u8 bits_a, unsigned c, u8 bits_c) {
    b(a + 0x11) |= bits_a;
    b(c + 0x11) |= bits_c;
}

// 6124
bool GameSession::in_box(unsigned di, unsigned si, int bx, int cx) const {
    return std::abs(s16(w(di + 4) - w(si + 4))) <= cx && std::abs(s16(w(di + 2) - w(si + 2))) < bx;
}

// Reverse a patrol whose speed (+12) points towards `other`; the facing is stored only when it turns.
void GameSession::turn_x(unsigned e, unsigned other) {
    if (b(e + 6) == 0) return;
    const bool right = sw(e + 2) >= sw(other + 2);
    if (right ? sb(e + 0x12) < 0 : sb(e + 0x12) >= 0) {
        b(e + 0x12) = u8(-b(e + 0x12));
        setw(e + 0xC, (w(e + 0xC) & 0xFFFC) | (right ? 2 : 1));
    }
}

void GameSession::turn_y(unsigned e, unsigned other) {
    if (b(e + 8) == 0) return;
    const bool above = s16(w(e + 4) - w(other + 4)) < 0;
    if (above ? sb(e + 0x12) >= 0 : sb(e + 0x12) < 0) b(e + 0x12) = u8(-b(e + 0x12));
}

// Landing on an object (tail shared by 5719, 5906, 5B40).
void GameSession::land_on(unsigned si) {
    const unsigned di = kPlayer;
    u16 bp = w(di + 0xC) & 0xFF2F;
    setw(di + 8, 0x0100);
    if (!(bp & 0x8000) && !(b(di + 0x10) & 0x44)) {
        bp |= 8;
        b(di + 0x14) = 0;
        sound(5);
    }
    setw(di + 0xC, bp);
    b(si + 0x11) |= 0x80;
    setw(di + 0xE, si);
}

// 812F
void GameSession::explode_at(u16 x, u16 y, u8 id) {
    const unsigned p = find_slot(0x300, 6, 0x20);
    if (!p) return;
    clear_slot(p);
    setw(p + 2, x);
    setw(p + 0x18, x);
    setw(p + 4, y);
    setw(p + 0x1A, y);
    b(p + 0x15) = id;
    setw(p, 0x0911);
}

void GameSession::explode(unsigned di) {
    b(di) = 0;
    explode_at(w(di + 2), w(di + 4), b(di + 0x15));
}

// A326
void GameSession::blast(u16 x, u16 y) {
    const unsigned p = find_slot(0x7E0, 32, -0x20);
    if (!p) return;
    clear_slot(p);
    setw(p + 2, x);
    setw(p + 4, y);
    setw(p, 0x0129);
}

// A296
void GameSession::block_burst(unsigned block) {
    const unsigned p = find_slot(0x300, 6, 0x20);
    if (!p) return;
    clear_slot(p);
    setw(p + 2, w(block + 2));
    setw(p + 4, w(block + 4));
    b(p + 0x1F) = b(block + 0x1F);
    b(p + 0x15) = b(block + 0x15);
    setw(p, 0x093C);
}

// AB82
void GameSession::fire(unsigned from) {
    const u16 x = w(from + 2), y = w(from + 4), flags = w(from + 0xC);
    const unsigned p = find_slot(0x400, 32, 0x20);
    if (!p) return;
    clear_slot(p);
    setw(p + 2, x);
    setw(p + 4, y - 0x20);
    setw(p, 0x012F);
    b(p + 0x15) = 0xFF;
    b(p + 6) = (flags & 2) ? 0x10 : 0xF0;
    sound(0x16);
}

// 6026
void GameSession::settle(unsigned di, u8 type) {
    b(di) = type;
    if (w(di + 0xC) & 0x20) b(di + 0x1E) = 3;
    setw(di + 0xC, 0);
    setw(di + 6, 0);
    b(di + 0x14) = 0;
    setw(di + 8, 0x0100);
    if (std::abs(s16(w(0x3C2) - w(di + 2))) < 0x170 && std::abs(s16(w(0x3C4) - w(di + 4))) < 0x170) {
        b(di + 0x1E) = 3;
        setw(kPState, w(kPState) | 0x100);
    }
}

// 5FC7
void GameSession::drop_bomb(unsigned di) {
    b(di) = 0x0D;
    setw(di + 0xC, 0);
    setw(di + 6, 0);
    setw(di + 8, 0x0100);
    b(di + 0x14) = 0;
}

// 7CE2
void GameSession::fuse(unsigned di) {
    if (w(di + 0x1C) & 0x3F) return;
    if (--b(di + 0x1F) < 5) sound(0x38);
}

// 6074
void GameSession::boomerang_capture(unsigned di, unsigned si, u8 becomes) {
    if ((b(si + 0x10) | b(si + 0x11)) & 0x80) return;
    if (w(si + 0xC) & 0x20) return;
    const u8 type = b(si);
    if (type != 0x12 && type != 0x0D) b(0x3DE) = type;
    b(si) = becomes;
    b(si + 0x14) = 0;
    setw(si + 0xE, 0);
    setw(si + 0x10, 0);
    setw(si + 0xC, w(si + 0xC) | 0x400);
    setw(kPFlags, (w(kPFlags) & 0xDEBF) | 0x600);
    setw(kHeldSlot, si);
    b(0x3D5) = 1;
    sound(0x0A);
    sparkle(w(di + 2), w(di + 4), 1);
    b(di) = 0;
}

// 5F50: wall probes of thrown objects
void GameSession::thrown_walls(unsigned di) {
    const u8 bl = b(di + 0x10);
    u8 bh = b(di + 0x11), cl = 0;
    if (b(di + 6) != 0) {
        const bool right = sb(di + 6) > 0;
        const u16 px = u16(w(di + 2) + (right ? 0xC0 : -0xC0));
        for (int off : {0xA0, 0, -0xA0}) {
            const Probe p = probe(px, u16(w(di + 4) + off), right ? 1 : 2, bh);
            cl = p.cls;
            if (p.hit) break;
        }
    }
    if (bh & 3) {
        setw(di + 2, (w(di + 2) & 0xFF80) + 0x40);
        if (cl >= 2) setw(di + 0xC, w(di + 0xC) | 0x1000);
    }
    b(di + 0x10) = bl;
    b(di + 0x11) = bh;
}

// 6B20: gravity, carrier and collision of blocks and platforms
void GameSession::block_motion(unsigned di) {
    u8 keep_vx = 0;
    if (const unsigned si = w(di + 0xE)) {
        if (!(b(si + 1) & 2)) update(b(si), si);
        const u8 contact = b(di + 0x10) | b(di + 0x11);
        u8 al = contact;
        bool detach = true;
        if (sb(si + 8) < 0 || !(contact & 4)) {
            setw(di + 4, w(si + 4) - (b(si + 0xA) + b(di + 0xA)));
            setw(di + 8, w(si + 8));
            al = b(si + 8);
            if (!(w(di + 0xC) & 0x1000)) {
                al = b(si + 6);
                setw(di + 6, al);
            }
            addw(di + 2, s8(al));
            detach = !(contact & 0x40);
        }
        if (detach) {
            setw(di + 0xE, 0);
            setw(di + 8, 0x0100);
        }
        // AL at 6B94 is the sign extension's low byte, i.e. the speed just applied.
        if ((al & 8) && b(si + 8) != 0) b(si + 0x12) = u8(-b(si + 0x12));
        keep_vx = b(di + 6);
    } else {
        if (sb(di + 8) >= 0x18) b(di + 8) = 0x18;
        b(di + 8) = u8(b(di + 8) + b(di + 9));
        addw(di + 4, sb(di + 8));
    }
    const u8 bl = b(di + 0x10);
    u8 bh = b(di + 0x11);
    if (b(di + 6) != 0) {
        const bool right = sb(di + 6) > 0;
        const u16 px = u16(w(di + 2) + (right ? 0xC0 : -0xC0));
        for (int off : {-0xA0, 0, 0xA0})
            if (probe(px, u16(w(di + 4) + off), right ? 1 : 2, bh).hit) break;
    }
    if (b(di + 8) != 0) {
        const bool down = sb(di + 8) > 0;
        const u16 py = u16(w(di + 4) + (down ? 0xC0 : -0xC0));
        for (int off : {-0xB0, 0xB0})
            if (probe(u16(w(di + 2) + off), py, down ? 4 : 8, bh).hit) break;
    }
    if (bh & 3) {
        setw(di + 2, (w(di + 2) & 0xFF80) + 0x40);
        setw(di + 6, 0);
    }
    if (bh & 4) {
        setw(di + 4, (w(di + 4) & 0xFF80) + 0x40);
        setw(di + 0xC, w(di + 0xC) & 0xFFCF);
        setw(di + 8, 0x0100);
    }
    b(di + 0x10) = bl;
    b(di + 0x11) = bh;
    b(di + 6) = keep_vx;
}

// ----------------------------------------------------------------- updates --

bool GameSession::update_more(unsigned type, unsigned di) {
    auto tick = [&] { b(di + 1) |= 2; };
    auto scripted = [&] {
        script(di);
        if (b(di + 0x13) == 0) motion(di);
    };
    switch (type) {
        case 0x05: {                                              // 6932
            tick();
            ++b(di + 0x14);
            addw(di + 0x1C, 1);
            scripted();
            if (b(di + 0x1F) == 0) break;
            const u8 bl = b(di + 0x10);
            u8 bh = b(di + 0x11);
            if (b(di + 6) != 0) {
                const bool right = sb(di + 6) > 0;
                probe(u16(w(di + 2) + (right ? 0xC0 : -0xC0)), w(di + 4), right ? 1 : 2, bh);
            }
            if (b(di + 8) != 0) {
                const bool down = sb(di + 8) > 0;
                probe(w(di + 2), u16(w(di + 4) + (down ? 0xC0 : -0xC0)), down ? 4 : 8, bh);
            }
            const u8 fresh = u8(~bl & bh);
            if ((fresh & 3) && b(di + 6) != 0) {
                setw(di + 0xC, w(di + 0xC) ^ 3);
                b(di + 0x12) = u8(-b(di + 0x12));
            }
            if ((fresh & 0xC) && b(di + 8) != 0) b(di + 0x12) = u8(-b(di + 0x12));
            b(di + 0x11) = bh;
            break;
        }
        case 0x06:                                                // 69D2
            tick();
            ++b(di + 0x14);
            if (w(di + 0xC) & 0x800) {
                const s16 d = s16(w(di + 0x1A) - w(di + 4));
                if (std::abs(d) < 0x40) {
                    b(di) = 0x05;
                    setw(di + 4, w(di + 0x1A));
                    setw(di + 6, b(di + 0x1E));
                    setw(di + 8, b(di + 0x1F));
                    setw(di + 0xC, w(di + 0xC) & 0xF7FF);
                } else {
                    b(di + 8) = u8(sgn(d) * 8);
                    motion(di);
                }
                break;
            }
            motion(di);
            enemy_collision(di);
            if (!((b(di + 0x10) | b(di + 0x11)) & 0x80)) setw(di + 0xC, w(di + 0xC) | 0x800);
            break;
        case 0x07:                                                // 7BC8
            tick();
            addw(di + 0x1C, 1);
            ++b(di + 0x14);
            setw(di + 0xC, w(di + 0xC) | 0x10);
            scripted();
            enemy_collision(di);
            break;
        case 0x08:                                                // 74E2
            tick();
            ++b(di + 0x14);
            addw(di + 0x1C, 1);
            scripted();
            setw(di + 0x18, w(di + 2));
            setw(di + 0x1A, w(di + 4) + 0x180);
            if (w(di + 0xC) & 0x3000) {
                if (b(di + 0x14) > 0x40) setw(di + 0xC, w(di + 0xC) & 0xDFFF);
                else if (b(di + 0x14) > 0x10) setw(di + 0xC, w(di + 0xC) & 0xEFFF);
            }
            break;
        case 0x0D:                                                // 7CFE
            tick();
            addw(di + 0x1C, 1);
            setw(di + 0xC, w(di + 0xC) | 0x10);
            fuse(di);
            motion(di);
            enemy_collision(di);
            if ((w(di + 0xC) & 0x1000) || b(di + 0x1F) == 0) explode(di);
            break;
        case 0x0F: {                                              // 7D36
            tick();
            addw(di + 0x1C, 1);
            fuse(di);
            caught_motion(di, 0x0E);
            break;
        }
        case 0x0E:                                                // 7E08
            tick();
            setw(di + 6, 0);
            setw(di + 8, 0);
            if (w(di + 0xC) & 0x20) {
                b(di) = 0x0D;
                setw(di + 8, 0x0108);
                setw(di + 6, 0);
                setw(di + 0x10, 0);
            } else if (w(di + 0xC) & 0x800) {
                b(di) = 0x10;
                setw(di + 6, (w(di + 0xC) & 1) ? 0x00E0 : 0x0020);
                setw(di + 8, 0);
            } else {
                bool boom = b(di + 0x1F) == 0;
                if (!boom) {
                    addw(di + 0x1C, 1);
                    fuse(di);
                    held_follow(di);
                    boom = w(di + 0xC) & 0x1000;
                }
                if (boom) {
                    release_held();
                    explode(di);
                }
            }
            break;
        case 0x10:                                                // 7E7C
            tick();
            addw(di + 0x1C, 1);
            fuse(di);
            motion(di);
            thrown_walls(di);
            if (w(di + 0xC) & 0x1000) explode(di);
            else if (b(di + 0x11) & 3) drop_bomb(di);
            else if (b(di + 0x1F) == 0) explode(di);
            break;
        case 0x11: {                                              // 8175
            b(di + 1) |= 0xA;
            addw(di + 0x1C, 1);
            if (w(di + 0x1C) <= 3) {
                if (b(di + 0x14) == 0x12) despawn(di);
                break;
            }
            if ((b(di + 0x14) & 3) == 0) sound(0x14);
            const u16 off = rom_.u16(0x48151 + 2u * b(di + 0x14));
            blast(u16(w(di + 2) + s8(off >> 8) * 16), u16(w(di + 4) + s8(off & 0xFF) * 16));
            ++b(di + 0x14);
            setw(di + 0x1C, 0);
            break;
        }
        case 0x12: {                                              // 6D64
            tick();
            ++b(di + 0x14);
            setw(di + 0xC, w(di + 0xC) | 0x10);
            block_motion(di);
            const u8 lo = b(di + 0x10), hi = b(di + 0x11);
            if ((lo & 0x44) || !(~lo & hi & 0x44)) break;
            settle(di, 0x12);
            sound(0x29);
            break;
        }
        case 0x13: {                                              // 6D9A
            tick();
            const u8 n = u8(b(di + 0x14) + 1);
            if (n > 0x0C) {
                b(di) = 0x14;
                setw(kPFlags, w(kPFlags) & 0xFDFF);
                setw(di + 0xE, 0);
                break;
            }
            if (n < 0x0C) {
                b(di + 8) = seek(u16(w(0x3C4) - 0x170), w(di + 4), n, 5);
                b(di + 6) = seek(w(0x3C2), w(di + 2), n, 5);
                b(di + 0x14) = n;
                motion(di);
            } else {
                setw(di + 2, w(0x3C2));
                setw(di + 4, (w(0x3C4) & 0xFFF0) - 0x178);
                b(di + 0x14) = n;
                b(di + 0x12) = 3;
            }
            u8 bh = b(di + 0x11);
            const u16 x = w(di + 2), y = u16(w(di + 4) - 0xA0);
            if (!probe(x, y, 8, bh).hit)
                probe(u16(x + (s16(w(0x3C2) - x) > 0 ? 0xA0 : -0xA0)), y, 8, bh);
            b(di + 0x11) = bh;
            if (bh & 0xB8) {
                b(di) = 0x12;
                setw(di + 2, w(di + 0x18));
                setw(di + 4, w(di + 0x1A));
                setw(di + 6, 0);
                setw(di + 8, 0x0100);
                release_held();
            } else if (w(di + 0xC) & 0x800) {
                b(di) = 0x14;
                setw(kPFlags, w(kPFlags) & 0xFDFF);
                setw(di + 0xE, 0);
            }
            break;
        }
        case 0x14: {                                              // 6F2A
            tick();
            const u16 bp = w(di + 0xC);
            setw(di + 6, 0);
            setw(di + 8, 0);
            if (bp & 0x20) {
                settle(di, 0x12);
                setw(di + 0x10, 0);
                break;
            }
            if (bp & 0x800) {
                b(di) = 0x15;
                setw(di + 6, (bp & 1) ? 0x00E0 : 0x0020);
                setw(di + 8, 0);
                break;
            }
            ++b(di + 0x14);
            setw(di + 2, w(0x3C2));
            setw(di + 4, (w(0x3C4) & 0xFFF0) - 0x178);
            u8 bh = b(di + 0x11);                                 // 6E84
            const u16 y = u16(w(di + 4) - 0xA0);
            if (!probe(u16(w(di + 2) - 0xA0), y, 8, bh).hit) probe(u16(w(di + 2) + 0xA0), y, 8, bh);
            if ((bh & 8) && sb(0x3C8) <= 0) {
                addw(0x3C4, s8(-b(0x3C8)));
                b(0x3C8) = 1;
            }
            if (b(0x3C6) != 0) {
                const bool right = sb(0x3C6) > 0;
                const u16 px = u16(w(di + 2) + (right ? 0xC0 : -0xC0));
                for (int off : {-0x90, 0, 0xA0})
                    if (probe(px, u16(w(di + 4) + off), right ? 1 : 2, bh).hit) break;
            }
            if (bh & 3) {
                setw(0x3C2, (w(0x3C2) & 0xFF80) + 0x40);
                setw(di + 2, (w(di + 2) & 0xFF80) + 0x40);
            }
            b(di + 0x11) = bh;
            break;
        }
        case 0x15:                                                // 6F86
            tick();
            ++b(di + 0x14);
            motion(di);
            thrown_walls(di);
            if (!(b(di + 0x11) & 3)) {
                if (b(di + 0x13)) ++b(di + 0x13);
                if (b(di + 0x13) != 4) break;
            }
            settle(di, 0x12);
            b(di + 0x13) = 0;
            setw(di + 8, 0x0200);
            sound(0x29);
            break;
        case 0x18: case 0x26:                                     // 8390
            tick();
            ++b(di + 0x14);
            addw(di + 0x1C, 1);
            scripted();
            break;
        case 0x19: updraft_update(di); break;
        case 0x1F:                                                // 9080
            tick();
            if (b(di + 0x14) & 1) {
                addw(di + 0x1C, 1);
                if (w(di + 0x1C) > 0x10) b(di + 0x14) = (b(di + 0x14) + 1) & 3;
            }
            break;
        case 0x20: case 0x21: {                                   // 9264, 9510
            tick();
            const u16 bit = u16(1u << (b(di + 0x1E) & 0x1F));
            switch (b(di + 0x14)) {
                case 0: addw(di + 0x1C, 1); break;
                case 1:
                    addw(di + 0x1C, 1);
                    if (w(di + 0x1C) >= 0x20) { b(di + 0x14) = 2; setw(di + 0x1C, 0); }
                    break;
                case 2:
                    if (type == 0x21) {
                        if (w(kSwitches) & bit) break;
                        const unsigned si = w(di + 0x1A);
                        if (si && b(si + 0x14) == 2) {
                            const unsigned bx = w(si + 0x1A);
                            if (bx && b(bx + 0x14) == 2) { setw(kSwitches, w(kSwitches) | bit); break; }
                        }
                    }
                    addw(di + 0x1C, 1);
                    if (w(di + 0x1C) >= w(di + 0x18)) { b(di + 0x14) = 3; setw(di + 0x1C, 0); }
                    break;
                case 3:
                    addw(di + 0x1C, 1);
                    if (w(di + 0x1C) >= 0x20) {
                        b(di + 0x14) = 0;
                        setw(di + 0x1C, 0);
                        setw(kSwitches, w(kSwitches) & ~bit);
                    }
                    break;
                default: break;
            }
            break;
        }
        case 0x22:                                                // 9710
            tick();
            addw(di + 0x1C, 1);
            if (b(di + 0x14) & 1) {
                if (w(di + 0x1C) == 2) {
                    setw(kLever, ~w(kLever));
                    sound(0x26);
                } else if (w(di + 0x1C) >= 0x20) {
                    b(di + 0x14) = 0;
                    setw(di + 0x1C, 0);
                }
            }
            break;
        case 0x23: {                                              // 97FE
            tick();
            const u16 bit = u16(1u << (b(di + 0x1E) & 0x1F));
            if (b(di + 0x1F) == 0) {
                b(di + 0x14) = 0;
                setw(kSwitches, w(kSwitches) & ~bit);
                setw(di + 4, w(di + 0x18));
            } else {
                b(di + 0x14) = 2;
                --b(di + 0x1F);
                setw(kSwitches, w(kSwitches) | bit);
                if (w(di + 0x18) == w(di + 4)) addw(di + 4, 0x40);
            }
            break;
        }
        case 0x24: {                                              // 996A
            tick();
            addw(di + 0x1C, 1);
            const bool on = (w(kSwitches) >> (b(di + 0x1E) & 0xF)) & 1;
            const bool late = w(di + 0x1C) >= 0x20;
            auto next = [&](u8 s) { b(di + 0x14) = s; setw(di + 0x1C, 0); };
            switch (b(di + 0x14)) {
                case 0:
                    if (!on) break;
                    next(1);
                    set_collision(w(di + 2), w(di + 0x1A), 2, 4, 0);
                    sound(0x11);
                    break;
                case 1: if (late) next(2); break;
                case 2: if (!on) { next(3); sound(0x12); } break;
                case 3: if (late) { next(0); set_collision(w(di + 2), w(di + 0x1A), 2, 4, 1); } break;
                default: break;
            }
            break;
        }
        case 0x25: {                                              // 9C0E
            tick();
            addw(di + 0x1C, 1);
            const u16 t = w(di + 0x1C);
            auto next = [&](u8 s) { b(di + 0x14) = s; setw(di + 0x1C, 0); };
            auto wall = [&](unsigned v) { set_collision(u16(w(di + 2) - 0x100), u16(w(di + 4) - 0x80), 4, 2, v); };
            switch (b(di + 0x14)) {
                case 0: if (b(di + 0x1E) && t >= 0xF) next(1); break;
                case 1: if (t >= 0x4B) { next(2); wall(0); } break;
                case 2: if (t >= w(di + 0x18)) next(3); break;
                case 3: if (t >= 0x4B) { next(0); b(di + 0x1E) = 0; wall(1); } break;
                default: break;
            }
            break;
        }
        case 0x27: {                                              // 9D8C
            tick();
            ++b(di + 0x14);
            setw(di + 0xC, w(di + 0xC) | 0x10);
            if (b(di + 0x1E)) --b(di + 0x1E);
            const u16 carrier = w(di + 0xE);
            block_motion(di);
            const u8 any = b(di + 0x10) | b(di + 0x11);
            if (!carrier || (any & 4)) setw(di + 6, 0);
            setw(di + 0xC, w(di + 0xC) & 0xEFFF);
            const u8 lo = b(di + 0x10), hi = b(di + 0x11);
            if (!(lo & 0x44) && (~lo & hi & 0x44)) sound(0x28);
            break;
        }
        case 0x28: {                                              // 9FF8
            tick();
            addw(di + 0x1C, 1);
            const bool on = (w(kLever) >> b(di + 0x1E)) & 1;
            const bool late = w(di + 0x1C) >= 0x10;
            auto next = [&](u8 s) { b(di + 0x14) = s; setw(di + 0x1C, 0); };
            auto wall = [&](unsigned v) { set_collision(u16(w(di + 2) - 0x100), u16(w(di + 4) - 0x100), 4, 4, v); };
            switch (b(di + 0x14)) {
                case 0: if (!on) { next(1); wall(0); } break;
                case 1: if (late) next(2); break;
                case 2: if (on) next(3); break;
                case 3: if (late) { next(0); wall(1); } break;
                default: break;
            }
            break;
        }
        case 0x29:                                                // A372
            tick();
            if (++b(di + 0x14) > 7) b(di) = 0;
            break;
        case 0x2A:                                                // A44A
            tick();
            if (!(w(di + 0xC) & 0x1000)) break;
            addw(di + 0x1C, 1);
            if (w(di + 0x1C) < 0x60) break;
            set_collision(u16(w(di + 2) - 0x100), u16(w(di + 4) - 0x100), 4, 4, 0);
            sound(0x13);
            sparkle(w(di + 2), w(di + 4), 3);
            b(di) = 0;
            break;
        case 0x2C: {                                              // A66C
            tick();
            const u8 n = b(di + 0x14);
            if (n == 8) {
                set_collision(w(di + 0x18), w(di + 0x1A), 1, 4, 0);
                if (b(di + 0x1F) == 0) { sound(0x27); b(di + 0x1F) = 1; }
            } else if (n == 1) {
                set_collision(w(di + 0x18), w(di + 0x1A), 1, 4, 1);
                b(di + 0x1F) = 0;
            }
            if (n) b(di + 0x14) = u8(n - 1);
            break;
        }
        case 0x2D:                                                // A77C
            tick();
            ++b(di + 0x14);
            addw(di + 0x1C, 1);
            setw(di + 0xC, w(di + 0xC) | 0x10);
            scripted();
            break;
        case 0x2E: shooter_update(di); break;
        case 0x2F: {                                              // ABB6
            tick();
            ++b(di + 0x14);
            addw(di + 0x1C, 1);
            if (w(di + 0x1C) <= 0xC8) {
                motion(di);
                u8 bh = b(di + 0x11);
                probe(w(di + 2), w(di + 4), 1, bh);
                b(di + 0x11) = bh;
                if (!(bh & 3)) break;
            }
            defeat(di);
            break;
        }
        case 0x30:                                                // AC1F
            tick();
            if (++b(di + 0x14) >= 0x0C) b(di) = 0;
            break;
        case 0x35: {                                              // DAFC
            tick();
            if (vertical()) window_right_ = 0xCF;
            else window_top_ = 8;
            if (b(di + 0x1E) != 0) break;
            const std::uint32_t t = std::uint32_t(w(0x1440)) << 16 | w(0x1442);
            if (u16(t >> 4) < 0x41EB) {
                setw(0x1442, t + 1);
                setw(0x1440, (t + 1) >> 16);
            }
            break;
        }
        case 0x36:                                                // AC47
            tick();
            setw(kPState, w(kPState) | 4);
            addw(di + 0x1C, -1);
            if (w(di + 0x1C) == 0) b(di) = 0;
            break;
        case 0x3A:                                                // D9D8
            tick();
            addw(di + 0x1C, 1);
            if (!vertical()) b(di + 0x1E) = 0xFF;
            break;
        case 0x3C: {                                              // A2B5
            b(di + 1) |= 0xA;
            addw(di + 0x1C, 1);
            if (w(di + 0x1C) <= 6) {
                if (b(di + 0x14) == 6) despawn(di);
                break;
            }
            if ((b(di + 1) & 1) && !(b(di + 0x14) & 1)) sound(0x1D);
            ++b(di + 0x14);
            setw(di + 0x1C, 0);
            if (b(di + 0x1F) == 1) addw(di + 4, -0xC0);
            else addw(di + 2, b(di + 0x1F) == 2 ? 0xC0 : -0xC0);
            blast(w(di + 2), w(di + 4));
            break;
        }
        default: return false;
    }
    return true;
}

// 89A4
void GameSession::updraft_update(unsigned di) {
    b(di + 1) |= 2;
    ++b(di + 0x14);
    const u16 top = w(di + 0x18);
    u8 v = u8(b(di + 8) + b(di + 9));
    if (s8(v) < s8(0xC0)) v = 0xC0;
    b(di + 8) = v;
    s16 t = s16(top + s8(v));
    const s16 lowest = s16(w(di + 0x1A) - 0x190);
    if (t >= lowest) t = lowest;
    setw(di + 0x18, u16(t));
    s16 y;
    if (s16(w(0x3C4) + 0x600) <= t) {
        y = sw(di + 0x1A);
    } else {
        const u16 wobble = (b(di + 0x14) & 1) ? 0xC : 0;
        y = s16(w(di + 0x12) - 4 - wobble);
        const int view = vertical() ? 0xC00 : 0x600;
        const s16 below = s16(w(0x3C4) + view), above = s16(w(0x3C4) - view);
        if (y < s16(t + 0x200) || y < above || y >= below) {
            y = s16(w(di + 0x1A) - 0x80);
            if (y >= below) y = below;
        }
    }
    const u16 old = w(di + 4);
    setw(di + 4, u16(y));
    setw(di + 0x12, old);
    if (b(di + 8) != 0) {
        u8 bh = b(di + 0x11);
        probe(w(di + 2), w(di + 0x18), 8, bh);
        if (bh & 8) {
            addw(di + 0x18, s8(-b(di + 8)));
            setw(di + 8, 0xFF00);
        }
        b(di + 0x11) = bh;
    }
    u8 bh = 0;
    probe(w(di + 2), w(di + 0x1C), 8, bh);
    if (bh & 8) {
        setw(di + 0x18, (w(di + 0x1C) & 0xFF80) + 8);
        setw(di + 0x1C, w(di + 0x1A) - 0x180);
    }
    addw(di + 0x1C, -0x20);
    if (sw(di + 0x1C) <= sw(di + 0x18)) setw(di + 0x1C, w(di + 0x1A) - 0x180);
}

// AB34: patrol, turn, aim and shoot
void GameSession::shooter_update(unsigned di) {
    b(di + 1) |= 2;
    switch (b(di + 0x1E) & 3) {
        case 0:                                                   // AA7E
            addw(di + 0x1C, 1);
            if (manhattan_to_player(di) <= w(di + 0x18) && ((b(di + 0x10) | b(di + 0x11)) & 4)) {
                ++b(di + 0x1E);
                b(di + 0x1F) = 0;
                b(di + 0x14) = 0;
            }
            script(di);
            if (b(di + 0x13) == 0) motion(di);
            enemy_collision(di);
            break;
        case 2:                                                   // AB14
            if (b(di + 0x14) < 0x40) ++b(di + 0x14);
            script(di);
            setw(di + 6, 0);
            motion(di);
            enemy_collision(di);
            break;
        default: {                                                // AAC4
            if (++b(di + 0x1F) <= 0x32) {
                setw(di + 6, 0);
                motion(di);
                enemy_collision(di);
                break;
            }
            b(di + 0x1F) = 0;
            b(di + 0x14) = 0;
            b(di + 0x1E) = (b(di + 0x1E) + 1) & 3;
            if (b(di + 0x1E) == 0) break;
            setw(di + 0xC, (w(di + 0xC) & 0xFFFC) | (s16(w(0x3C2) - w(di + 2)) > 0 ? 2 : 1));
            const u16 a = w(di + 0x16);
            setw(di + 0x16, w(di + 0x1A));
            setw(di + 0x1A, a);
        }
    }
}

// 63AC: the shooting step of a 2E
void GameSession::script_fire(unsigned di, u16 si) {
    if ((b(di + 0x1E) >> 2) < list8(si + 3)) {
        if (++b(di + 0x1F) <= list8(si + 2)) return;
        fire(di);
        b(di + 0x1E) += 4;
        b(di + 0x1F) = 0;
        b(di + 0x14) = 0;
        return;
    }
    if (manhattan_to_player(di) > w(di + 0x18)) {
        b(di + 0x14) = 0;
        b(di + 0x1E) = (b(di + 0x1E) + 1) & 3;
        const u16 a = w(di + 0x1A);
        setw(di + 0x1A, si);
        setw(di + 0x16, a);
        return;
    }
    if (++b(di + 0x1F) < list16(si + 6)) return;
    b(di + 0x1E) &= 3;
    setw(di + 0xC, (w(di + 0xC) & 0xFFFC) | (s16(w(0x3C2) - w(di + 2)) > 0 ? 2 : 1));
}

// -------------------------------------------------------------- contacts --

// 565A: player against a block
void GameSession::player_block(unsigned di, unsigned si) {
    if ((w(si + 0xC) & 0x20) || (w(di + 0xC) & 0x4000)) return;
    b(si + 0x1E) >>= 1;
    const int cx = grid_dx(di, si), bx = std::abs(cx);
    if (bx >= 0x180) return;
    const int bp = grid_dy(di, si), ay = std::abs(bp);
    if (ay > 0x180) return;
    const bool carry = b(si + 0x1E) & 1;
    b(si + 0x1E) >>= 1;
    if (carry) {
        b(si + 0x1E) = 3;
        setw(kPState, w(kPState) | 0x100);
        return;
    }
    const s8 vy = sb(di + 8);
    if (ay < bx) {
        b(di + 0x1F) = 8;
        setw(di + 6, 0);
        const u8 contact = b(di + 0x10) | b(di + 0x11);
        if (cx >= 0) {
            // The flags are set before the contact test reads them.
            const u8 now = contact | 0x20;
            mark(di, 0x20, si, 0x10);
            if (!(now & 0x11)) setw(di + 2, w(si + 2) + 0x180);
            else setw(si + 2, w(di + 2) - 0x180);
        } else {
            const u8 now = contact | 0x10;
            mark(di, 0x10, si, 0x20);
            if (!(now & 0x22)) setw(di + 2, w(si + 2) - 0x180);
            else setw(si + 2, w(di + 2) + 0x180);
        }
        return;
    }
    if (bp <= 0) {
        if (vy < 0) return;
        setw(di + 4, (w(si + 4) & 0xFFF0) - 0x180);
        if (b(di + 6) == 0) align_x(di, si);
        b(di + 0x11) |= 0x40;
        land_on(si);
        return;
    }
    if (w(di + 0x12) & 0x10) setw(di + 4, (w(si + 4) & 0xFFF0) + 0x1A0);
    else setw(si + 4, (w(di + 4) & 0xFFF0) - 0x180);
    if (vy > 8) return;
    b(di + 0x11) |= 0x80;
    setw(di + 8, 0x0100);
    setw(si + 8, 0x0100);
    setw(si + 0xE, 0);
    b(si + 0x11) |= 0x40;
}

// 5832: player against the moving platforms 18 / 26
void GameSession::player_lift(unsigned di, unsigned si) {
    if (b(si) == 0x18) {
        const unsigned held = w(kHeldSlot);
        bool wind = held && b(held) == 0x14;
        if (!wind) {
            const s16 d = s16(w(di + 4) - w(si + 4));
            wind = d >= 0 && d <= 0x280;
        }
        if (wind) {
            setw(di + 0xC, w(di + 0xC) & 0x7FFF);
            setw(di + 0x12, w(di + 0x12) | 0xC0);
        }
    }
    const int cx = grid_dx(di, si), bx = std::abs(cx);
    if (bx >= 0x1C0) return;
    const int bp = grid_dy(di, si), ay = std::abs(bp);
    if (ay > 0x140) return;
    const s8 vy = sb(di + 8);
    if (bx > 0x80 && ay * 2 < bx) {
        u16 f = w(si + 0xC) & 0xFFFC;                             // 57CA
        if (b(si + 6) != 0) {
            const bool left = s16(w(si + 2) - w(di + 2)) < 0;
            f |= left ? 1 : 2;
            if (left ? sb(si + 0x12) >= 0 : sb(si + 0x12) < 0) b(si + 0x12) = u8(-b(si + 0x12));
        }
        setw(si + 0xC, f);
        setw(di + 2, (w(si + 2) & 0xFFF0) + (cx >= 0 ? 0x1B0 : -0x1B0));
        if (cx >= 0) mark(di, 0x20, si, 0x10);
        else mark(di, 0x10, si, 0x20);
        setw(di + 6, 0);
        return;
    }
    setw(di + 0xE, 0);
    if (bp <= 0) {
        if (vy < 0) return;
        setw(di + 4, (w(si + 4) & 0xFFF0) - 0x140);
        if (b(di + 6) == 0) align_x(di, si);
        if (w(di + 0xC) & 0x8000) return;
        b(di + 0x11) |= 0x40;
        land_on(si);
        return;
    }
    turn_y(si, di);
    if (vy > 0) return;
    b(di + 0x11) |= 0x80;
    setw(di + 8, 0x0100);
    setw(si + 0xE, 0);
    b(si + 0x11) |= 0x40;
}

// 5986: player in an updraft
void GameSession::player_updraft(unsigned di, unsigned si) {
    if (w(di + 0x12) & 0xC0) return;
    const s16 top = sw(si + 0x18), bottom = sw(si + 0x1A);
    if (s16(bottom - top) < 0x280) return;
    if (std::abs(s16(w(di + 2) - w(si + 2))) >= 0x140) return;
    if (sw(di + 4) <= top || sw(di + 4) >= bottom) return;
    setw(di + 0xC, w(di + 0xC) | 0x8000);
    const unsigned held = w(di + 0x16);
    if (held && b(held) == 0x14) {                                // 5A44
        if (sb(di + 8) >= 8) b(di + 8) = 8;
        const u16 y = u16(w(di + 4) + 0xD0);
        if (s16(y) >= top) setw(si + 0x18, y);
        setw(si + 8, 0xFF00);
        return;
    }
    if (w(di + 0xE)) {
        addw(di + 4, -0x20);
        setw(di + 0xE, 0);
    }
    if (sb(di + 8) <= s8(0xE4)) b(di + 8) = 0xE4;
    if (!((b(di + 0x10) | b(di + 0x11)) & 0x88)) {
        b(di + 9) = 0xFF;
        const s16 d = s16(w(di + 4) - top);
        if (d >= 0x180) {
            if (d < 0x240) return;
            const s16 dx = s16(w(si + 2) - w(di + 2));
            if (std::abs(dx) >= 0x40) addw(di + 2, dx >> 3);
            return;
        }
    }
    setw(di + 0xC, w(di + 0xC) & 0xFF3F);
    b(di + 9) = 1;
    if ((b(di + 0x14) & 0x1F) == 0) sound(8);
}

// 5A64: player against a solid platform
void GameSession::player_platform(unsigned di, unsigned si) {
    if (w(di + 0xC) & 0x4000) return;
    const int reach = u16(w(si + 4) + 0x40) < w(di + 4) ? 0x160 : 0x180;
    const int cx = grid_dx(di, si), bx = std::abs(cx);
    if (bx >= reach) return;
    const int bp = grid_dy(di, si), ay = std::abs(bp);
    if (ay > 0x180) return;
    const s8 vy = sb(di + 8);
    b(si + 0x1E) = 0x10;
    if (ay < bx) {
        setw(si + 0xC, w(si + 0xC) | 0x1000);
        setw(si + 6, b(di + 6));
        setw(di + 6, 0);
        const u8 contact = b(si + 0x10) | b(si + 0x11);
        const bool push = (contact & 0x44) && !(w(di + 0xC) & 0x10);
        if (cx >= 0) {
            mark(di, 0x20, si, 0x10);
            if (push && !(contact & 0x22)) {
                addw(di + 2, sw(si + 0x18));
                setw(si + 2, w(di + 2) - 0x188);
            } else {
                setw(di + 2, w(si + 2) + 0x180);
            }
        } else {
            mark(di, 0x10, si, 0x20);
            if (push && !(contact & 0x11)) {
                addw(di + 2, -sw(si + 0x18));
                setw(si + 2, w(di + 2) + 0x188);
            } else {
                setw(di + 2, w(si + 2) - 0x180);
            }
        }
        return;
    }
    if (bp <= 0) {
        if (vy < 0) return;
        setw(di + 4, (w(si + 4) & 0xFFF0) - 0x180);
        if (b(di + 6) == 0) align_x(di, si);
        b(di + 0x11) |= 0x40;
        land_on(si);
        return;
    }
    if (w(di + 0x12) & 6) setw(di + 4, (w(si + 4) & 0xFFF0) + 0x190);
    else setw(si + 4, (w(di + 4) & 0xFFF0) - 0x180);
    if (vy > 8) return;
    b(di + 0x11) |= 0x80;
    setw(di + 8, 0x0100);
    setw(si + 8, 0x0100);
    setw(si + 0xE, 0);
    b(si + 0x11) |= 0x40;
}

// 6A36: block against the pressed enemy 06
void GameSession::block_on_pressed(unsigned di, unsigned si) {
    const s16 cx = s16(w(si + 2) - w(di + 2));
    const int bx = std::abs(cx);
    if (bx >= 0x180) return;
    const s16 bp = s16(w(si + 4) - w(di + 4));
    const int ay = std::abs(bp);
    if (ay > 0x190) return;
    setw(si + 8, 0);
    const bool caught = b(di) == 0x13;
    if (caught || ay >= bx) {
        if (bp <= 0) {
            setw(si + 4, (w(di + 4) & 0xFFF0) - 0x180);
            mark(si, 0x40, di, 0x80);
        } else if (!caught) {
            setw(di + 4, w(si + 4) - 0x180);
            setw(si + 0xC, w(si + 0xC) & 0xF7FF);
            setw(si + 0x1C, 0);
            setw(di + 0xC, w(di + 0xC) & 0xFFDF);
            mark(si, 0x80, di, 0x40);
            setw(si + 6, 0);
            setw(si + 8, 0x0200);
            setw(di + 0xE, si);
        }
        return;
    }
    setw(di + 6, 0);
    if (b(di + 0x13) == 0) b(di + 0x13) = 1;
    if (cx == 0) return;
    setw(di + 2, w(si + 2) + (cx > 0 ? -0x180 : 0x180));
    if (cx > 0) mark(si, 0x20, di, 0x10);
    else mark(si, 0x10, di, 0x20);
}

// 7014: block on block
void GameSession::block_on_block(unsigned di, unsigned si) {
    const int bp = grid_dy(di, si);
    if (std::abs(bp) > 0x180 || std::abs(grid_dx(di, si)) >= 0x180) return;
    const bool same = b(di) == b(si);
    const unsigned top = bp <= 0 ? di : si, base = bp <= 0 ? si : di;
    if (same) {
        setw(top + 4, (w(base + 4) & 0xFFF0) - 0x180);
        align_x(top, base);
        setw(top + 0xE, base);
    }
    if (!(b(top + 0x11) & 4)) b(top + 0x11) |= 0x40;
    b(base + 0x11) |= 0x80;
    setw(top + 0xC, w(top + 0xC) & 0xFFDF);
    setw(top + 8, 0x0100);
}

// 70D4: thrown block against a block or platform
void GameSession::thrown_on_block(unsigned di, unsigned si) {
    const int cx = grid_dx(di, si);
    if (std::abs(cx) >= 0x180 || std::abs(grid_dy(di, si)) >= 0x180) return;
    setw(di + 6, 0);
    if (b(di + 0x13) == 0) b(di + 0x13) = 1;
    setw(di + 2, w(si + 2) + (cx >= 0 ? 0x180 : -0x180));
    if (cx >= 0) mark(di, 0x20, si, 0x10);
    else mark(di, 0x10, si, 0x20);
}

// 718E / 7C30: enemies meeting blocks and platforms
void GameSession::enemy_on_block(unsigned di, unsigned si, bool bomb) {
    if ((w(si + 0xC) & 0x10) || (b(si) == 0x27 && b(si + 6) != 0)) {
        if (bomb) explode(di);
        else defeat(di);
        return;
    }
    const bool climbs = bomb || b(di) == 0x03 || b(di) == 0x07;
    if (climbs && sw(si + 4) > sw(di + 4)) {
        b(di + 8) = 0xE0;
        return;
    }
    turn_x(di, si);
}

// 7232: block against enemy 05
void GameSession::block_on_mover(unsigned di, unsigned si) {
    const int cx = grid_dx(si, di), bx = std::abs(cx);
    if (bx >= 0x180) return;
    const int bp = grid_dy(si, di), ay = std::abs(bp);
    if (ay > 0x180) return;
    if (ay >= bx) {
        turn_y(si, di);
        if (bp <= 0) {
            mark(si, 0x40, di, 0x80);
            return;
        }
        // 72A4 tests AL & ~AH of the distance, not of the contact flags.
        if (!(ay & ~(ay >> 8) & 0x80)) return;
        setw(si + 0x1A, w(si + 4));
        b(si + 0x1E) = b(si + 6);
        b(si + 0x1F) = b(si + 8);
        b(si) = 0x06;
        setw(di + 0xE, si);
        setw(si + 8, 0x0100);
        setw(di + 0xC, w(di + 0xC) & 0xFFDF);
        setw(di + 4, (w(si + 4) - 0x180) & 0xFFF0);
        mark(si, 0x80, di, 0x40);
        return;
    }
    if (cx == 0) return;
    turn_x(si, di);
    if (cx > 0) mark(si, 0x20, di, 0x10);
    else mark(si, 0x10, di, 0x20);
}

// 7370: thrown block against enemy 05
void GameSession::thrown_on_mover(unsigned di, unsigned si) {
    const int cx = grid_dx(si, di), bx = std::abs(cx);
    if (bx >= 0x180) return;
    const int bp = grid_dy(si, di), ay = std::abs(bp);
    if (ay > 0x180) return;
    if (ay >= bx) {
        turn_y(si, di);
        if (bp <= 0) {
            mark(si, 0x40, di, 0x80);
        } else {
            setw(di + 4, (w(si + 4) - 0x180) & 0xFFF0);
            mark(si, 0x80, di, 0x40);
        }
        return;
    }
    turn_x(si, di);
    setw(di + 6, 0);
    if (b(di + 0x13) == 0) b(di + 0x13) = 1;
    if (cx == 0) return;
    setw(di + 2, w(si + 2) + (cx > 0 ? -0x180 : 0x180));
    if (cx > 0) mark(si, 0x20, di, 0x10);
    else mark(si, 0x10, di, 0x20);
}

// 7EF8: thrown bomb against a block
void GameSession::bomb_on_block(unsigned di, unsigned si) {
    if (std::abs(grid_dy(di, si)) >= 0x17C) return;
    const int bp = grid_dx(di, si);
    if (std::abs(bp) >= 0x180) return;
    drop_bomb(di);
    setw(di + 2, w(si + 2) + (bp > 0 ? 0x180 : -0x180));
    if (bp > 0) mark(di, 0x20, si, 0x10);
    else mark(di, 0x10, si, 0x20);
}

// 7F68: bomb landing on a block (only the bomb's y is put on the 16-unit grid)
void GameSession::bomb_lands(unsigned di, unsigned si) {
    const s16 bp = s16((w(di + 4) & 0xFFF0) - w(si + 4));
    if (std::abs(bp) > 0x160) return;
    if (std::abs(s16(w(di + 2) - w(si + 2))) >= 0x180) return;
    if (b(si + 6) != 0 || bp > 0) {
        explode(di);
        return;
    }
    setw(di + 4, (w(si + 4) & 0xFFF0) - 0x160);
    align_x(di, si);
    setw(di + 0xE, si);
    mark(di, 0x40, si, 0x80);
    setw(di + 0xC, w(di + 0xC) & 0xFFDF);
    setw(di + 8, 0x0100);
}

// 83D8: lift 18/26 against blocks
void GameSession::lift_block(unsigned di, unsigned si) {
    const int cx = grid_dx(di, si), bx = std::abs(cx);
    if (bx >= 0x1C0) return;
    const int bp = grid_dy(di, si), ay = std::abs(bp);
    if (ay > 0x140) return;
    if (ay * 2 < bx) {
        const u16 x = w(di + 2);
        const u8 contact = b(si + 0x10) | b(si + 0x11);
        u16 target;
        if (cx >= 0) {
            mark(di, 0x20, si, 0x10);
            if (contact & 0x22) { turn_x(di, si); return; }
            target = u16((x & 0xFFF0) - 0x1C0 + (x & 0xF));
        } else {
            mark(di, 0x10, si, 0x20);
            if (contact & 0x11) { turn_x(di, si); return; }
            target = u16((x & 0xFFF0) + 0x1C0 + (x & 0xF));
        }
        const u16 moved = u16(target - w(si + 2));
        setw(si + 2, target);
        if (w(0x3CE) == si) addw(0x3C2, s16(moved));
        return;
    }
    setw(si + 0xC, w(si + 0xC) & 0xFFDF);
    if (bp <= 0) {
        turn_y(di, si);
        b(si + 0x11) |= 0x80;
        return;
    }
    setw(si + 4, (w(di + 4) & 0xFFF0) - 0x140);
    align_x(si, di);
    setw(si + 0xE, di);
    if (!(b(si + 0x11) & 4)) b(si + 0x11) |= 0x40;
    b(di + 0x11) |= 0x80;
}

// 852C: thrown block against a lift
void GameSession::thrown_on_lift(unsigned di, unsigned si) {
    const int cx = grid_dx(si, di), bx = std::abs(cx);
    if (bx >= 0x1C0) return;
    const int bp = grid_dy(si, di), ay = std::abs(bp);
    if (ay >= 0x140) return;
    if (ay < bx >> 1) {
        if (cx >= 0 ? sb(di + 6) < 0 : sb(di + 6) > 0) return;
        setw(di + 2, (w(si + 2) & 0xFFF0) + (cx >= 0 ? -0x1C0 : 0x1C0));
        if (cx >= 0) mark(si, 0x20, di, 0x10);
        else mark(si, 0x10, di, 0x20);
        setw(di + 6, 0);
        if (b(di + 0x13) == 0) b(di + 0x13) = 1;
        return;
    }
    if (bp <= 0) {
        turn_y(si, di);
        setw(di + 0xC, w(di + 0xC) & 0xFFDF);
        return;
    }
    setw(di + 4, (w(si + 4) & 0xFFF0) - 0x140);
    align_x(di, si);
}

// Push the player out of a ceiling the held object hit.
void GameSession::push_player_down() {
    const s8 v = sb(0x3C8);
    if (v > 0) return;
    addw(0x3C4, s8(-v));
    b(0x3C8) = 0;
}

// 860A: lift against a held object
void GameSession::lift_held(unsigned di, unsigned si) {
    const int cx = grid_dx(di, si), bx = std::abs(cx);
    if (bx >= 0x1C0) return;
    const int bp = grid_dy(di, si), ay = std::abs(bp);
    if (ay > 0x140) return;
    if (ay * 2 < bx) {
        const u16 x = u16((w(di + 2) & 0xFFF0) + (cx >= 0 ? -0x1D0 : 0x1D0));
        setw(si + 2, x);
        setw(0x3C2, x);
        if (cx >= 0) mark(di, 0x20, si, 0x10);
        else mark(di, 0x10, si, 0x20);
        return;
    }
    setw(si + 0xC, w(si + 0xC) & 0xFFDF);
    if (bp > 0) return;
    if (b(si) == 0x0A) {
        mark(di, 0x40, si, 0x80);
        setw(si + 4, (w(di + 4) & 0xFFF0) + 0x140);
        return;
    }
    turn_y(di, si);
    push_player_down();
}

// 86E6: block or platform against a held object
void GameSession::block_held(unsigned di, unsigned si) {
    const int cx = grid_dx(di, si), bx = std::abs(cx);
    if (bx >= 0x180) return;
    const int bp = grid_dy(di, si), ay = std::abs(bp);
    if (ay > 0x180) return;
    const bool light = b(si) == 0x0A || b(si) == 0x0E;
    if (ay < bx) {
        if (!light) turn_x(di, si);
        const u16 x = u16((w(di + 2) & 0xFFF0) + (cx >= 0 ? -0x180 : 0x180));
        setw(si + 2, x);
        setw(0x3C2, x);
        if (cx >= 0) mark(di, 0x20, si, 0x10);
        else mark(di, 0x10, si, 0x20);
        return;
    }
    setw(si + 0xC, w(si + 0xC) & 0xFFDF);
    if (bp >= 0) {
        b(si + 0x12) = 3;
        return;
    }
    if (light) {
        setw(si + 4, w(di + 4) + 0x180);
        mark(di, 0x40, si, 0x80);
    } else if (b(di) == 0x05) {
        turn_y(di, si);
    } else {
        setw(di + 4, w(si + 4) - 0x180);
        push_player_down();
    }
}

// 8834: enemy 05/06 against a held block
void GameSession::mover_held(unsigned di, unsigned si) {
    if (w(kPFlags) & 0x1000) {
        b(si + 0x12) = 3;
        return;
    }
    b(si + 0x12) >>= 1;
    const int cx = grid_dx(di, si), bx = std::abs(cx);
    if (bx >= 0x190) return;
    const int bp = grid_dy(di, si), ay = std::abs(bp);
    if (ay > 0x180) return;
    const bool carry = b(si + 0x12) & 1;
    b(si + 0x12) >>= 1;
    if (carry) {
        b(si + 0x12) = 3;
        return;
    }
    if (ay < bx) {
        turn_x(di, si);
        const u16 x = u16((w(di + 2) & 0xFFF0) + (cx >= 0 ? -0x180 : 0x180));
        setw(si + 2, x);
        setw(0x3C2, x);
        if (cx >= 0) mark(di, 0x20, si, 0x10);
        else mark(di, 0x10, si, 0x20);
        return;
    }
    setw(si + 0xC, w(si + 0xC) & 0xFFDF);
    if (bp > 0) {
        b(si + 0x12) = 3;
        return;
    }
    turn_y(di, si);
    setw(di + 4, w(si + 4) - 0x180);
    push_player_down();
}

// 8B7E (blocks, reach 0x140, rise 0xD0) and 8BE0 (lift 26, 0x180, 0x90)
void GameSession::updraft_carry(unsigned di, unsigned si, int reach, int rise) {
    if (sw(si + 4) <= sw(di + 0x18) || sw(si + 4) >= sw(di + 0x1A)) return;
    if (std::abs(grid_dx(di, si)) >= reach) return;
    setw(si + 0xC, w(si + 0xC) & 0xFFDF);
    if (sb(si + 8) >= 8) b(si + 8) = 8;
    const u16 y = u16(w(si + 4) + rise);
    if (y >= w(di + 0x18)) setw(di + 0x18, y);
    setw(di + 8, 0xFF00);
}

// 9E02: platform against blocks and platforms
void GameSession::platform_block(unsigned di, unsigned si) {
    const int cx = grid_dx(di, si), bx = std::abs(cx);
    if (bx >= 0x180) return;
    const int bp = grid_dy(di, si), ay = std::abs(bp);
    if (ay > 0x190) return;
    if (b(si + 8) == 0 && ay < bx) {
        const bool pushed = b(di + 0x1E) != 0;
        if (cx >= 0) mark(di, 0x20, si, 0x10);
        else mark(di, 0x10, si, 0x20);
        const int side = cx >= 0 ? 0x180 : -0x180;
        if (pushed) setw(di + 2, w(si + 2) + side);
        else setw(si + 2, w(di + 2) - side);
        return;
    }
    if (bp <= 0) {
        mark(di, 0x40, si, 0x80);
        setw(di + 4, (w(si + 4) & 0xFFF0) - 0x180);
        setw(di + 0xE, si);
        return;
    }
    setw(si + 4, (w(di + 4) & 0xFFF0) - 0x180);
    mark(di, 0x80, si, 0x40);
    setw(si + 0xE, di);
    setw(si + 0xC, w(si + 0xC) & 0xFFDF);
}

// 9C8C: stepping on a timed block
void GameSession::timed_block_step(unsigned di, unsigned si) {
    if (std::abs(grid_dx(di, si)) >= 0x1C0) return;
    const int bp = grid_dy(di, si);
    if (std::abs(bp) > 0x140 || sw(di + 4) > sw(si + 4) || bp > 0) return;
    if (sb(di + 8) < 0 || b(si + 0x1E) != 0) return;
    setw(di + 4, (w(si + 4) & 0xFFF0) - 0x140);
    b(si + 0x1E) = 1;
    setw(si + 0x1C, 0);
    sparkle(w(si + 2), w(si + 4), 0);
}

// 6000
void GameSession::hit_switch(unsigned si) {
    if (b(si + 0x14) == 0) {
        b(si + 0x14) = 1;
        setw(kSwitches, w(kSwitches) | (1u << (b(si + 0x1E) & 0x1F)));
    } else if (b(si + 0x14) != 2) {
        return;
    }
    setw(si + 0x1C, 0);
}

// 5FDB
void GameSession::toggle_switch(unsigned si) {
    if (b(si + 0x14) == 0) {
        if (b(si) != 0x21 && w(si + 0x1C) < 0x64) return;
        b(si + 0x14) = 1;
    } else if (b(si + 0x14) != 2) {
        return;
    }
    setw(si + 0x1C, 0);
}

bool GameSession::interact_more(u16 handler, unsigned di, unsigned si) {
    // Mirrored handlers: same routine with actor and target exchanged.
    static constexpr std::pair<u16, u16> kMirrors[] = {
        {0x6AF8, 0x6A36}, {0x6FEE, 0x6FF6}, {0x717E, 0x70D4}, {0x722A, 0x718E}, {0x7368, 0x7232},
        {0x7470, 0x7370}, {0x760C, 0x7614}, {0x7C1C, 0x7C24}, {0x7C96, 0x7C30}, {0x7EEA, 0x7EF2},
        {0x7F60, 0x7EF8}, {0x7FE2, 0x7F68}, {0x7FFC, 0x7FEA}, {0x801A, 0x8004}, {0x81E4, 0x81D4},
        {0x8210, 0x81EC}, {0x825B, 0x8234}, {0x8286, 0x8264}, {0x82A8, 0x82B0}, {0x851C, 0x83D8},
        {0x8524, 0x852C}, {0x86DE, 0x860A}, {0x882C, 0x86E6}, {0x8952, 0x8834}, {0x8BD8, 0x8B7E},
        {0x8C3A, 0x8BE0}, {0x919E, 0x919A}, {0x91AC, 0x91A6}, {0x91C6, 0x91B4}, {0x91D2, 0x91CE},
        {0x968E, 0x968A}, {0x969C, 0x9696}, {0x96B6, 0x96A4}, {0x96C2, 0x96BE}, {0x9879, 0x9854},
        {0x9ED4, 0x9E02}, {0xA4C1, 0xA4A2}, {0xA6F5, 0xA6D7}, {0xA7BE, 0xA7C6}, {0x75DC, 0x75F4},
        {0x7956, 0x7950}, {0x7960, 0x795C}, {0x7186, 0x718A}, {0x7CAE, 0x7C9E}, {0x9DF8, 0x9DEE},
    };
    for (auto& [from, to] : kMirrors)
        if (handler == from) {
            handler = to;
            std::swap(di, si);
            break;
        }
    switch (handler) {
        case 0x565A: player_block(di, si); break;
        case 0x5832: player_lift(di, si); break;
        case 0x5986: player_updraft(di, si); break;
        case 0x5A64: player_platform(di, si); break;
        case 0x6A36: block_on_pressed(di, si); break;
        case 0x6FF6:
            if (b(si + 0x1E) != 0) break;
            boomerang_capture(di, si, 0x13);
            setw(si + 0x18, w(si + 2));
            setw(si + 0x1A, w(si + 4));
            if (const unsigned p = find_slot(0x7E0, 32, -0x20)) { // AC04
                clear_slot(p);
                setw(p + 2, w(si + 2));
                setw(p + 4, w(si + 4));
                b(p + 0x1E) = b(si + 0x1E);
                setw(p, 0x0830);
            }
            break;
        case 0x7014: block_on_block(di, si); break;
        case 0x70D4: thrown_on_block(di, si); break;
        case 0x718A: defeat(di); break;
        case 0x718E: enemy_on_block(di, si, false); break;
        case 0x7232: block_on_mover(di, si); break;
        case 0x7370: thrown_on_mover(di, si); break;
        case 0x75F4:
            if (w(si + 0xC) & 0x3000) break;
            b(si + 0x14) = 0;
            setw(si + 0xC, w(si + 0xC) | 0x3000);
            sound(9);
            break;
        case 0x7614:
            setw(kPFlags, (w(kPFlags) & 0xDEBF) | 0x4680);
            setw(si + 0xC, w(si + 0xC) | 0x1400);
            setw(0x3C6, 0);
            setw(0x3C8, 0);
            b(0x3D8) = 0;
            b(si + 0x14) = 0;
            b(di) = 0;
            setw(kHeldSlot, si);
            b(0x3D5) = 1;
            sound(0x0A);
            break;
        case 0x7950: defeat(di); release_held(); break;
        case 0x795C: defeat(di); break;
        case 0x7C24: capture(di, si, 0x0F); setw(si + 0x1C, 0); break;
        case 0x7C30: enemy_on_block(di, si, true); break;
        case 0x7C9E: explode(di); break;
        case 0x7CBE: explode(di); defeat(si); break;
        case 0x7CD0: defeat(di); explode(si); break;
        case 0x7EF2: boomerang_capture(di, si, 0x0F); break;
        case 0x7EF8: bomb_on_block(di, si); break;
        case 0x7F68: bomb_lands(di, si); break;
        case 0x7FEA: explode(di); release_held(); break;
        case 0x8004: explode(di); defeat(si); release_held(); break;
        case 0x8022: explode(di); explode(si); break;
        case 0x8042: explode(di); explode(si); release_held(); break;
        case 0x8064:
            if ((w(di + 0xC) | w(si + 0xC)) & 0x20) { explode(di); explode(si); }
            break;
        case 0x81D4: if (in_box(di, si, 0x130, 0x130)) defeat(si); break;
        case 0x81EC:
            if (b(si + 0x1F) != 0 && in_box(di, si, 0x170, 0x170)) { b(si) = 0; block_burst(si); }
            break;
        case 0x8234:
            if (b(si + 0x1F) != 0 && in_box(di, si, 0x170, 0x170)) {
                block_burst(si);
                b(si) = 0;
                release_held();
            }
            break;
        case 0x8264:
            if (w(di + 0x1C) == 0 && in_box(di, si, 0x130, 0x130)) explode(si);
            break;
        case 0x82B0: if (in_box(di, si, 0x170, 0x170)) contact_damage(si); break;
        case 0x83D8: lift_block(di, si); break;
        case 0x852C: thrown_on_lift(di, si); break;
        case 0x860A: lift_held(di, si); break;
        case 0x86E6: block_held(di, si); break;
        case 0x8834: mover_held(di, si); break;
        case 0x8B7E: updraft_carry(di, si, 0x140, 0xD0); break;
        case 0x8BE0: updraft_carry(di, si, 0x180, 0x90); break;
        case 0x919A: case 0x91CE: hit_switch(si); break;
        case 0x91A6: hit_switch(si); defeat(di); break;
        case 0x91B4: hit_switch(si); explode(di); break;
        case 0x968A: case 0x96BE: toggle_switch(si); break;
        case 0x9696: toggle_switch(si); defeat(di); break;
        case 0x96A4: toggle_switch(si); explode(di); break;
        case 0x9854:
            if (std::abs(s16(w(si + 2) - w(di + 2))) <= 0x100 && std::abs(s16(w(si + 4) - w(di + 4))) <= 0x140)
                b(di + 0x1F) = 8;
            break;
        case 0x9C8C: timed_block_step(di, si); break;
        case 0x9DEE:
            setw(kPFlags, w(kPFlags) & 0xDEBF);
            b(di) = 0;
            break;
        case 0x9E02: platform_block(di, si); break;
        case 0xA4A2:
            if (in_box(di, si, 0x1B0, 0x1B0)) {
                setw(kBreakable, w(kBreakable) & ~(1u << (b(di + 0x1E) & 0x1F)));
                setw(di + 0xC, w(di + 0xC) | 0x1000);
            }
            break;
        case 0xA6D7: {
            const bool right = b(di + 0x1E) != 0;
            if (right ? sw(si + 2) >= sw(di + 2) : sw(si + 2) <= sw(di + 2)) b(di + 0x14) = 8;
            break;
        }
        case 0xA7C6:
            setw(kPState, w(kPState) | 1);
            b(0x3C9) = 0xFF;
            capture(di, si, 0x09);
            break;
        default: return false;
    }
    return true;
}

// ----------------------------------------------------------------- drawing --

// CDB6: eight sprites on a ring
void GameSession::ring(unsigned base, u8 x, u8 y, u8 ch, u8 cl) {
    sprite(base + 0, u8(x - cl), u8(y - cl));
    sprite(base + 1, x, u8(y - ch));
    sprite(base + 2, u8(x + cl), u8(y - cl));
    sprite(base + 3, u8(x - ch), y);
    sprite(base + 5, u8(x + ch), y);
    sprite(base + 6, u8(x - cl), u8(y + cl));
    sprite(base + 7, x, u8(y + ch));
    sprite(base + 8, u8(x + cl), u8(y + cl));
}

bool GameSession::draw_more(unsigned type, unsigned di, u8 x, u8 y) {
    constexpr unsigned kKnob = 0x2DDE, kBody = 0x29DA;
    const bool up = vertical();
    auto body = [&](unsigned sine_index) {
        quad(kBody, u8(x + (s8(u8(sine(sine_index))) >> 2)), y);
    };
    auto half = [&](unsigned i) { return u8(sine(i) >> 1); };
    const u16 t = w(di + 0x1C);
    // The four knob positions around a body; the second of each pair is drawn last.
    auto knob = [&](int dx, int dy) { sprite(kKnob, u8(x + dx), u8(y + dy)); };
    auto knobs_side = [&] {
        if (up) { knob(-3, 4); knob(-3, -0xC); }
        else { knob(-0xB, -4); knob(5, -4); }
    };
    auto knobs_upright = [&] {
        if (up) { knob(5, -4); knob(-0xB, -4); }
        else { knob(-3, -0xC); knob(-3, 4); }
    };
    // (along, across) in the unturned picture, relative to the knob's rest position (-3, -4)
    auto knob_at = [&](int along, int across) { up ? knob(-3 - across, -4 + along) : knob(-3 + along, -4 + across); };
    switch (type) {
        case 0x05: case 0x06: draw_enemy(0x2800 | w(0x1416), di, x, y); break;
        case 0x07: draw_enemy(0x2800 | w(0x1412), di, x, y); break;
        case 0x17: draw_enemy(0x2800 | w(0x1414), di, x, y); break;
        case 0x2D: draw_enemy(0x2800 | w(0x1418), di, x, y); break;
        case 0x2E: draw_enemy(0x2800 | w(0x141C), di, x, y); break;
        case 0x08: {                                              // 758A
            if (!sprite_room(0x17C8)) break;
            if ((w(di + 0xC) & 0x1000) && !(w(kPFlags) & 0x4000))
                bob(x, y, s8(u8(sine(((b(di + 0x14) << 4) & 0x7F) >> 1))) >> 2);
            const unsigned base = 0x2800 | w(0x1404);
            if (w(di + 0xC) & 0x400) {
                block3(0x29AA, x, y);
                tiles(base + ((b(di + 0x14) & 8) ? 9 : 0), x, y, 3, 1, -0xC, -0x12, 0xA, -0xC);
            } else {
                tiles(base + ((b(di + 0x14) & 0x10) ? 9 : 0), x, y, 3, 3, -0xC, -0xC, 4, -0xC);
            }
            break;
        }
        case 0x0D: case 0x0E: case 0x0F: case 0x10: {             // 809E
            if (!sprite_room(0x17B0)) break;
            unsigned bp = 0x2800;
            u8 n = b(di + 0x1F);
            if (n) {
                if (n < 4 && !(t & 0x10)) bp = 0x2C00;
                u8 px = u8(x + (up ? 0x0E : 0xFC)), py = u8(y + (up ? 0xFC : 0xEA));
                u8& along = up ? py : px;
                if (n >= 10) {
                    along = u8(along + 0xFC);
                    sprite(0x2D4E, px, py);
                    along = u8(along + 8);
                    n = u8(n - 10);
                }
                sprite(0x2D4D + n, px, py);
            }
            bp |= b(di + 0x1E) == b(0x3DE) ? 0x1C3 : w(0x140A);
            block4(bp, x, y);
            break;
        }
        case 0x12: case 0x13: case 0x14: case 0x15:               // 6FC0
            if (!sprite_room(0x17D4)) break;
            block3(b(di + 0x1F) == 0 ? 0x2800 | w(0x1400) : 0x2400 | (w(0x1408) + (b(di + 0x1F) - 1) * 9u), x, y);
            break;
        case 0x18: if (sprite_room(0x17D8)) plank(0x2C00 | w(0x1422), x, y, 2); break;
        case 0x26: if (sprite_room(0x17D8)) plank(0x2800 | w(0x1424), x, y, 2); break;
        case 0x19: {                                              // 8A9E
            if (!sprite_room(0x17EC)) break;
            const u8 n = b(di + 0x14);
            const unsigned sh = n & 1;
            u8 ch = u8(s8(u8(sine((unsigned(n) << sh) & 0x7F))) >> 1);
            u8 px[3], py[3];
            for (int i = 0; i < 3; ++i) {
                const u8 al = u8(sine((((n + 0x30u * i) << sh) & 0x7F) + 32) >> 1);
                px[i] = u8(al + (s8(al) >> 1));
                py[i] = i == 2 ? u8(-ch) : ch;
                ch = u8(ch - 0xC);
            }
            for (int i = 0; i < 3; ++i)
                sprite(0x2BD4, u8(x - 4 + (up ? py[i] : px[i])), u8(y - 4 + (up ? px[i] : py[i])));
            break;
        }
        case 0x1F:                                                // 9184
            if (!sprite_room(0x17E0)) break;
            switch (b(di + 0x14)) {
                case 0: knobs_side(); quad(kBody, x, y); break;
                case 1: {
                    const u8 c = u8(t & 0xFF) >> 1;
                    if (up) { knob(-3, -0xE + c); knob(-3, 8 - c); }
                    else { knob(7 - c, -4); knob(-0xE + c, -4); }
                    body(t * 8u);
                    break;
                }
                case 2: sprite(kKnob, u8(x - 4), u8(y - 4)); quad(kBody, x, y); break;
                default: break;
            }
            break;
        case 0x20:                                                // 93C8
            if (!sprite_room(0x17D8)) break;
            knobs_side();
            switch (b(di + 0x14)) {
                case 0: knobs_upright(); quad(kBody, x, y); break;
                case 2: knobs_side(); quad(kBody, x, y); break;
                default: {
                    const unsigned i = t & 0x7F;
                    const bool opening = b(di + 0x14) == 1;
                    const u8 ch = half(opening ? i : i + 32), cl = half(opening ? i + 32 : i);
                    knob_at(ch, cl);
                    knob_at(-ch, -cl);
                    body(t * 4u);
                }
            }
            break;
        case 0x21: {                                              // 9664
            if (!sprite_room(0x17E0)) break;
            if (w(kSwitches) & (1u << (b(di + 0x1E) & 0x1F))) {
                sprite(kKnob, u8(x - 4), u8(y - 4));
                quad(kBody, x, y);
                break;
            }
            const unsigned i = (t & 0x7F) * 2;
            switch (b(di + 0x14)) {
                case 0: up ? knob(5, -4) : knob(-3, -0xC); quad(kBody, x, y); break;
                case 1: knob_at(-half(i), -half(i + 32)); body(t * 4u); break;
                case 2: up ? knob(-0xB, -4) : knob(-3, 4); quad(kBody, x, y); break;
                case 3: knob_at(half(i), half(i + 32)); body(t * 4u); break;
                default: break;
            }
            break;
        }
        case 0x22: {                                              // 97B4
            if (!sprite_room(0x17E0)) break;
            if (!(b(di + 0x14) & 1)) { knobs_upright(); quad(kBody, x, y); break; }
            const unsigned i = (t & 0x7F) * 2;
            const u8 ch = half(i), cl = half(i + 32);
            knob_at(ch, cl);
            knob_at(-ch, -cl);
            body(t * 4u);
            break;
        }
        case 0x23: if (sprite_room(0x17E8)) plank(0x29DF, x, y, 1); break;
        case 0x24: {                                              // 9AFA
            if (!sprite_room(0x17E8)) break;
            const u8 c = u8(t >> 2);
            const unsigned state = b(di + 0x14);
            if (state == 2) {                                     // 9A4C
                sprite(0x25D6, u8(up ? x + 0x10 : x), u8(up ? y : y - 0x18));
                sprite(0x25D6, u8(up ? x + 0x10 : x + 8), u8(up ? y + 8 : y - 0x18));
                break;
            }
            for (int r = 0; r < 4; ++r) {
                // Distance of the row below the gate's top edge.
                int down = 8 * r;
                if (state == 1) down -= c * (r + 1);
                if (state == 3) down = -8 + c * (r + 1);
                if (up) {
                    const u8 px = u8(x + 8 - down);
                    sprite(0x25D6, px, y);
                    sprite(0x25D6, px, u8(y + 8));
                } else {
                    const u8 py = u8(y - 0x10 + down);
                    sprite(0x25D6, x, py);
                    sprite(0x25D6, u8(x + 8), py);
                }
            }
            break;
        }
        case 0x25: {                                              // 9C76
            if (!sprite_room(0x17E0) || b(di + 0x14) == 2) break;
            unsigned bp = 0x2C00 | w(0x1420);
            if (b(di + 0x14) == 0) bob(x, y, s8(rom_.u8(0x49C21 + ((t >> 3) & 7))));
            else bp += (((t & 0xFF) >> 3) & 3) * 6;
            tiles(bp, x, y, 3, 2, -0xC, -8, 0, -0xC);
            break;
        }
        case 0x27: if (sprite_room(0x17D4)) block3(0x2400 | w(0x1402), x, y); break;
        case 0x28: draw_lever_gate(di, x, y); break;
        case 0x29: {                                              // A388
            if (!sprite_room(0x17D8)) break;
            const u8 al = u8((b(di + 0x14) >> b(di + 0x1E)) & 7);
            ring(0x29E3, x, y, u8((al >> 1) + 4), u8(al + 4));
            break;
        }
        case 0x2A:                                                // A487
            if ((w(di + 0xC) & 0x1000) && (t & 8)) break;
            block4(0x2800 | w(0x142C), x, y);
            break;
        case 0x2C: {                                              // A6AE
            if (!sprite_room(0x17D8)) break;
            const unsigned bp = (0x2800 | (w(0x142E) + 8)) - (b(di + 0x14) ? 0 : 8);
            if (b(di + 0x1E) == 0) tiles(bp, x, y, 2, 4, -8, -0x10, 8, -8);
            else if (up) sprite_turned(bp | 0x8000, u8(x + 8), u8(y + 8), 2, 4, true);
            else sprite_grid(bp | 0x4000, u8(x + 8), u8(y - 0x10), 2, 4, true);
            break;
        }
        case 0x2F:
            if (sprite_room(0x17E8)) quad((0x2800 | w(0x141E)) + ((b(di + 0x14) >> 1) & 0xC), x, y);
            break;
        case 0x35: draw_timer(); break;
        default: return false;
    }
    return true;
}

// A28A: frame of 12 tiles that folds into its corners
void GameSession::draw_lever_gate(unsigned di, u8 x, u8 y) {
    const unsigned state = b(di + 0x14);
    if (state == 2 || state > 3 || !sprite_room(0x17C8)) return;
    const unsigned bp = 0x2400 | w(0x142A);
    const u8 c = u8(w(di + 0x1C) >> 1);
    if (state == 0) {
        const u8 x0 = u8(x - 0x10), y0 = u8(y - 0x10);
        unsigned n = bp;
        for (int i = 0; i < 4; ++i) sprite(n++, u8(x0 + 8 * i), y0);
        for (int r = 1; r <= 2; ++r) {
            sprite(n++, x0, u8(y0 + 8 * r));
            sprite(n++, u8(x0 + 0x18), u8(y0 + 8 * r));
        }
        for (int i = 0; i < 4; ++i) sprite(n++, u8(x0 + 8 * i), u8(y0 + 0x18));
        return;
    }
    // State 1 moves the outline inwards from 32x32, state 3 outwards from 16x16.
    const bool open = state == 1;
    const u8 x0 = u8(x - (open ? 0x10 : 8)), y0 = u8(y - (open ? 0x10 : 8));
    const u8 far = open ? 0x18 : 8;
    const u8 in = open ? c : u8(-c);
    const u8 left = u8(x0 + in), right = u8(x0 + far - in), top = u8(y0 + in), bottom = u8(y0 + far - in);
    const u8 mid0 = open ? 8 : 0, mid1 = open ? 0x10 : 8;
    sprite(bp + 0, left, top);
    sprite(bp + 3, right, top);
    sprite(bp + 8, left, bottom);
    sprite(bp + 11, right, bottom);
    sprite(bp + 1, u8(x0 + mid0), top);
    sprite(bp + 2, u8(x0 + mid1), top);
    sprite(bp + 4, left, u8(y0 + mid0));
    sprite(bp + 5, right, u8(y0 + mid0));
    sprite(bp + 6, left, u8(y0 + mid1));
    sprite(bp + 7, right, u8(y0 + mid1));
    sprite(bp + 9, u8(x0 + mid0), bottom);
    sprite(bp + 10, u8(x0 + mid1), bottom);
}

// DBB0: running and best time (minutes, seconds, hundredths) and the capture count
void GameSession::draw_timer() {
    const bool up = vertical();
    // `at` runs along the timer strip: LCD x, or LCD y in upright play (column 0xD8, best time 0xD0).
    auto digit = [&](unsigned v, u8 at, u8 column) { hud_digit(v, up ? column : at, up ? at : 0); };
    auto two = [&](unsigned v, u8 at, u8 column) {
        digit(v / 10, at, column);
        digit(v % 10, u8(at + 8), column);
    };
    auto clock = [&](std::uint32_t t, u8 at, u8 column) {
        const unsigned rest = t % 0x1194;
        two(t / 0x1194, at, column);
        two(rest / 75, u8(at + 0x18), column);
        const u8 hundredths = rom_.u8(0x80080 + rest % 75);        // BCD
        digit(hundredths >> 4, u8(at + 0x30), column);
        digit(hundredths, u8(at + 0x38), column);
        const unsigned n = w(0x13C0);
        if (n >= 10) digit(n / 10, 0x80, 0xD8);
        digit(n % 10, n >= 10 ? 0x88 : 0x80, 0xD8);
    };
    // DB43 writes the strip's map late in the loop, after the LCD has shown it: the new digits
    // appear a frame later (runtime).
    patch_hud_ = true;
    clock(std::uint32_t(w(0x1440)) << 16 | w(0x1442), 0x20, 0xD8);
    const u8 stage = b(0x13FF);
    if (stage == 0x61 || stage == 0x62) {
        const unsigned best = stage == 0x61 ? 0x14B0 : 0x14B4;
        clock(std::uint32_t(w(best)) << 16 | w(best + 2), up ? 0x50 : 0xA0, 0xD0);
    }
    patch_hud_ = false;
}

// ---------------------------------------------------------------- spawning --

bool GameSession::spawn_more(unsigned st, unsigned di, u16 x, u16 y, u8 param, u16 link) {
    auto place = [&](u16 px, u16 py, u8 type, u8 ext_y = 0, u8 ext_x = 0) {
        setw(di + 2, px);
        setw(di + 4, py);
        setw(di, 0x0100u | type);
        b(di + 0xB) = ext_x;
        b(di + 0xA) = ext_y;
    };
    auto delayed = [&](u8 becomes, u8 delay, u8 ey, u8 ex, u8 ay, u16 flags) {
        place(x, y, 0x1B, ey, ex);
        b(di + 0x1E) = becomes;
        b(di + 0x14) = delay;
        b(di + 9) = ay;
        setw(di + 0xC, w(di + 0xC) | flags);
    };
    const u16 gx = x & 0xFF80, gy = y & 0xFF80;
    switch (st) {
        case 2:                                                   // 6CB2
            place(x, y, 0x12, 0xC0, 0xC0);
            b(di + 9) = 1;
            setw(di + 0xC, w(di + 0xC) | 0x10);
            b(di + 0x10) = b(di + 0x11) = 0x44;
            break;
        case 3:                                                   // 74B8
            place(x, y, 0x08, 0xA0, 0xA0);
            setw(di + 0x18, x);
            setw(di + 0x1A, y + 0x180);
            setw(di + 0xC, w(di + 0xC) | 0x10);
            break;
        case 4: case 36:                                          // 6906
            delayed(0x05, param, 0xC0, 0xC0, 0, 0x12);
            if (st == 36) b(di + 0x1F) = 1;
            break;
        case 5: case 31:                                          // 7B64
            delayed(0x07, param, 0x80, 0x80, 1, 0x02);
            b(di + 0x1F) = st == 31 ? 0x0D : 7;
            break;
        case 6: case 32:                                          // 7B9C
            delayed(0x17, param, 0x80, 0x80, 0, 0x12);
            b(di + 0x1F) = st == 32 ? 0x0D : 7;
            break;
        case 7: delayed(0x18, param, 0x80, 0xFF, 0, 0x12); break; // 8340
        case 23: delayed(0x26, param, 0x80, 0xFF, 0, 0x12); break;
        case 8:                                                   // 8976
            place(gx, y, 0x19);
            setw(di + 0x1A, y);
            for (unsigned f : {0x18u, 0x1Cu, 0x12u}) setw(di + f, y - 0x180);
            setw(di + 8, 0xFF00);
            break;
        case 16:                                                  // 9056
            place(x, y, 0x1F);
            b(di + 0x1E) = param & 0xF;
            if (w(kSwitches) & (1u << (param & 0xF))) b(di + 0x14) = 2;
            break;
        case 17:                                                  // 91DA
            place(x, y, 0x20);
            setw(di + 0x18, link);
            b(di + 0x1E) = param & 0xF;
            setw(kSwitches, w(kSwitches) & ~(1u << (param & 0xF)));
            break;
        case 18:                                                  // 9420
            place(x, y, 0x21);
            setw(di + 0x18, link);
            b(di + 0x1E) = param & 0xF;
            if (w(kSwitches) & (1u << (param & 0xF))) b(di + 0x14) = 2;
            for (unsigned si = 0x3E0; si <= 0x7E0; si += 0x20) {
                if (si == di || b(si) != 0x21 || b(si + 0x1E) != b(di + 0x1E)) continue;
                if (w(si + 0x1A) == 0) setw(si + 0x1A, di);
                else setw(di + 0x1A, si);
            }
            break;
        case 19: place(x, y, 0x22); setw(di + 0x1C, 0x64); break; // 96CA
        case 20:                                                  // 97CE
            place(gx, gy, 0x23);
            setw(di + 0x18, gy);
            b(di + 0x1E) = param & 0xF;
            setw(kSwitches, w(kSwitches) & ~(1u << (param & 0xF)));
            break;
        case 21: {                                                // 989E
            place(gx, u16(gy + 0x100), 0x24);
            setw(di + 0x1A, gy);
            b(di + 0x1E) = param & 0xF;
            const bool on = (w(kSwitches) >> (param & 0xF)) & 1;
            b(di + 0x14) = on ? 2 : 0;
            set_collision(gx, gy, 2, 4, on ? 0 : 1);
            break;
        }
        case 22:                                                  // 9B50
            place(gx, gy, 0x25, 0x80, 0xFF);
            setw(di + 0xC, w(di + 0xC) | 0x12);
            setw(di + 0x18, link);
            set_collision(u16(gx - 0x100), u16(gy - 0x80), 4, 2, 1);
            break;
        case 24:                                                  // 9D5A
            place(x, y, 0x27, 0xC0, 0xC0);
            setw(di + 0x18, 8);
            b(di + 9) = 1;
            setw(di + 0xC, w(di + 0xC) | 0x10);
            b(di + 0x10) = b(di + 0x11) = 0x44;
            break;
        case 25: {                                                // 9F1C
            place(gx, gy, 0x28);
            setw(di + 0x18, link);
            b(di + 0x1E) = param & 1;
            const bool on = (w(kLever) >> (param & 1)) & 1;
            b(di + 0x14) = on ? 0 : 2;
            set_collision(u16(gx - 0x100), u16(gy - 0x100), 4, 4, on ? 1 : 0);
            break;
        }
        case 26:                                                  // 6D22
            delayed(0x12, u8(link), 0xC0, 0xC0, 1, 0x10);
            b(di + 0x10) = b(di + 0x11) = 0x44;
            b(di + 0x1F) = u8((param & 3) + ((param & 3) < 3 ? 1 : 0));
            break;
        case 27: {                                                // A3F0
            setw(di + 2, gx);
            setw(di + 4, gy);
            b(di + 0x1E) = param & 0xF;
            const bool intact = (w(kBreakable) >> (param & 0xF)) & 1;
            b(di + 0x14) = intact ? 0 : 2;
            if (intact) setw(di, 0x012A);
            set_collision(u16(gx - 0x100), u16(gy - 0x100), 4, 4, intact ? 1 : 0);
            break;
        }
        case 29: {                                                // A62C
            place(gx, gy, 0x2C);
            b(di + 0x1E) = param;
            setw(di + 0x18, gx + (param ? 0x80 : -0x80));
            setw(di + 0x1A, gy - 0x100);
            set_collision(w(di + 0x18), w(di + 0x1A), 1, 4, 1);
            break;
        }
        case 30: delayed(0x2D, param, 0x80, 0x80, 0, 0x02); break;  // A754
        case 37: delayed(0x2E, param, 0x80, 0x80, 1, 0x02); break;  // AA52
        case 41: case 42: break;                                  // DAE0: the timer is created at room load
        default: return false;
    }
    return true;
}

}  // namespace mmr
