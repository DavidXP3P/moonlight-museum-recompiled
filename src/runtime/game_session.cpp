#include "game_session.hpp"

#include <algorithm>
#include <cstdlib>

#include "../formats/game_state.hpp"
#include "../formats/objects.hpp"
#include "bpe.hpp"

namespace mmr {

namespace {
constexpr unsigned kPlayer = 0x3C0, kSpritePtr = 0x1382, kSpriteList = 0x1600;
constexpr unsigned kHeld = 0x1390, kPressed = 0x1392, kFrame = 0x138E, kHeldSlot = 0x3D6;
constexpr unsigned kPFlags = 0x3CC, kPState = 0x3D2;
constexpr std::uint32_t kSpawnAlloc = 0x80136;
constexpr std::uint32_t kMusicTable = 0x800CC;
constexpr int kDeathFrames = 0x61;          // 3F18's loop, bp 0 to 0x60
constexpr int kLcdTotalLines = 159;
constexpr std::uint32_t kVerticalTable = 0x423FB;
constexpr std::uint32_t kEntryFacingTable = 0x42402;
constexpr std::uint32_t kSineTable = 0x4B5CA;

constexpr int sgn(int v) { return (v > 0) - (v < 0); }
}  // namespace

// ---------------------------------------------------------------- access --

GameSession::GameSession(const Rom& rom, SoundDriver& sound)
    : rom_(rom), sound_(sound), stages_(std::make_shared<const std::vector<Stage>>(load_stages(rom))) {}

GameSession::u8 GameSession::list8(unsigned off) const {
    return rom_.u8(std::uint32_t(w(0x13C4)) * 16 + (off & 0xFFFF));
}

GameSession::s16 GameSession::sine(unsigned i) const { return rom_.s16(kSineTable + 2 * i); }

void GameSession::copy_rom(std::uint32_t linear, unsigned dest, unsigned bytes) {
    const auto s = rom_.slice(linear, bytes);
    std::copy(s.begin(), s.end(), ram_.begin() + dest);
}

bool GameSession::is_vertical(const Rom& rom, int stage_index) {
    const int world = stage_index / 6 + 1, stage = stage_index % 6 + 1;
    return (rom.u8(kVerticalTable + world) >> stage) & 1;
}

// -------------------------------------------------------------- collision --

// 43E5 on the RAM image: coordinates outside the room read whatever RAM the address lands on, as on
// the console.  Addresses past the 16 KB of RAM read as 0x90.
GameSession::Probe GameSession::probe(u16 x, u16 y, u8 flag, u8& bh) const {
    const u8 screen = u8((y >> 12) * b(0x12F6) + (x >> 12));
    const u16 a = u16(0xC80 + (screen << 8) + ((x & 0xFFF) >> 9) + ((y & 0xF80) >> 4));
    const u8 byte = a < 0x4000 ? ram_[a] : 0x90;
    const unsigned cls = (byte >> ((x >> 6) & 6)) & 3;
    const u8 hit = cls ? flag : 0;
    bh |= hit;
    return {hit, u8(cls)};
}

// 4436 / 445B
void GameSession::set_collision(u16 x, u16 y, int wtiles, int htiles, unsigned v) {
    for (int j = 0; j < htiles; ++j)
        for (int i = 0; i < wtiles; ++i) {
            const int tx = (s16(x) >> 7) + i, ty = (s16(y) >> 7) + j;
            if (tx < 0 || ty < 0 || tx >= collision_.width() * 32 || ty >= collision_.height() * 32) continue;
            collision_.set_tile(tx, ty, v);
            const unsigned a = 0xC80 + (((ty >> 5) * collision_.width() + (tx >> 5)) << 8) + (ty & 31) * 8 + ((tx & 31) >> 2);
            const int sh = (tx & 3) * 2;
            b(a) = u8((b(a) & ~(3u << sh)) | (v << sh));
        }
}

// ------------------------------------------------------------------ slots --

void GameSession::clear_slot(unsigned di) { std::fill_n(ram_.begin() + di, 32, u8(0)); }

unsigned GameSession::find_slot(unsigned first, int count, int step) const {
    for (int i = 0; i < count; ++i, first += unsigned(step))
        if (b(first) == 0) return first;
    return 0;
}

void GameSession::motion(unsigned di) {
    b(di + 6) = u8(b(di + 6) + b(di + 7));
    addw(di + 2, sb(di + 6));
    b(di + 8) = u8(b(di + 8) + b(di + 9));
    addw(di + 4, sb(di + 8));
}

void GameSession::despawn(unsigned di) {
    const u8 id = b(di + 0x15);
    if (id < 0x10) setw(0x13C8, w(0x13C8) & ~(1u << id));
    else if (id < 0x20) setw(0x13CA, w(0x13CA) & ~(1u << (id - 0x10)));
    b(di) = 0;
}

unsigned GameSession::manhattan_to_player(unsigned di) const {
    return u16(std::abs(s16(w(0x3C2) - w(di + 2))) + std::abs(s16(w(0x3C4) - w(di + 4))));
}

void GameSession::defeat(unsigned di) {
    b(di) = 0x3E;
    setw(di + 0x1C, 0);
    const unsigned p = find_slot(0x300, 6, 0x20);
    if (!p) return;
    clear_slot(p);
    setw(p + 2, w(di + 2));
    setw(p + 4, w(di + 4));
    setw(p, 0x0116);
    if (manhattan_to_player(p) >= 0xC00) b(p) = 0;
}

void GameSession::sparkle(u16 x, u16 y, unsigned kind) {
    const unsigned p = find_slot(0x300, 6, 0x20);
    if (!p) return;
    clear_slot(p);
    setw(p + 2, x);
    setw(p + 4, y);
    setw(p, 0x013F);
    setw(p + 0xC, (kind & 3) << 1);
}

void GameSession::release_held() {
    b(0x3D5) = 0;
    setw(kHeldSlot, 0);
    setw(kPFlags, w(kPFlags) & 0xB9FF);
    setw(kPState, w(kPState) & 0xFFFE);
}

GameSession::u8 GameSession::seek(u16 target, u16 from, u8 count, int shift) const {
    return u8(s16(u16(s16(target - from) * int(count))) >> shift);
}

// ----------------------------------------------------------------- player --

void GameSession::face(u16 bx, u16& bp) {
    bp &= 0xFFFC;
    if (bx & 0x20) bp |= 2;
    if (bx & 0x80) bp |= 1;
    bp |= 4;
}

// 4FF6 / 4F02
void GameSession::attack(u16& bp) {
    if (bp & 0x2900) return;
    if (!(w(kPState) & 0x100)) {
        const unsigned di = find_slot(kPlayer, 0x22, 0x20);
        if (!di) return;
        clear_slot(di);
        setw(di, 0x0102);
        setw(di + 2, w(0x3C2));
        setw(di + 4, w(0x3C4));
        b(di + 0xB) = 0x80;
        b(di + 0xA) = 0x80;
        const u16 dir = u16((w(kPFlags) & 3) | 0x100);
        setw(di + 0xC, w(di + 0xC) | dir);
        setw(di + 6, (dir & 1) ? 0x08A8 : 0xF858);
        if (bp & 0x40) bp |= 0x80;
        bp &= 0xFFBF;
        b(kPlayer + 9) = 1;
        bp |= 0x2100;
        b(kPlayer + 0x1A) = 0;
    }
    sound(3);
}

// 503C
void GameSession::throw_held(unsigned di, u16& bp) {
    if (bp & 0x920) return;
    const unsigned si = w(di + 0x16);
    if (b(si) == 0x13 || b(si) == 0x08) return;
    b(di + 0x15) = 0;
    bp = u16((bp & 0xFB7F) | 0x800);
    setw(di + 0x12, w(di + 0x12) & 0xFFFE);
    b(di + 0x1A) = 0;
    setw(di + 0x16, 0);
    b(si + 0x14) = 0;
    setw(si + 2, w(di + 2));
    setw(si + 4, w(di + 4));
    setw(si + 0x10, 0);
    setw(si + 0xC, (w(si + 0xC) & 0xFBFC) | 0x800 | (bp & 3));
    sound(6);
}

// 509B
void GameSession::climb(u16 bx, u16 dx, u16& bp) {
    setw(0x3CE, 0);
    setw(0x3C8, 0);
    setw(0x3C9, 0);
    --b(0x3D4);
    if (bx & 0x50) {
        ++b(0x3D4);
        if (dx & 0x50) b(0x3D4) += 4;
        if ((bx & 0x10) && !(b(0x3D0) & 0x80)) {
            setw(kPState, w(kPState) | 0x10);
            b(0x3C8) -= 0x10;
        }
        if (bx & 0x40) {
            setw(kPState, w(kPState) | 0x20);
            b(0x3C8) += 0x10;
        }
    }
    bp &= 0xFFEF;
}

// 50FA
void GameSession::jump(u16 dx, u16& bp) {
    if (!(bp & 0x10)) {
        if ((dx & 0x800) && !((b(0x3D0) | b(0x3D1)) & 0x88)) {
            setw(kPState, w(kPState) & 0xFFFD);
            bp |= 0x10;
            setw(0x3C8, 0x01DE);
            setw(0x3CE, 0);
            sound(4);
        }
    } else if (bp & 0x400) {
        if ((dx & 0x800) && !(bp & 0x20)) {
            bp |= 0x20;
            b(kPlayer + 0x1B) = 0;
        }
    } else if (!(bp & 0xC0) && sb(0x3C8) >= 0) {
        setw(0x3C8, 0x1010);
        bp |= 0x40;
        b(kPlayer + 0x18) = 0;
    }
}

// 4E60
void GameSession::tile_damage(u8 cls) {
    u16 bp = w(kPFlags);
    if (bp & 0x1000) return;
    bp |= 0x1000;
    b(0x3D9) = 0x64;
    b(0x13E0) = cls < 3 ? u8(b(0x13E0) - 1) : 0;
    hud_hearts();
    if (bp & 0x4000) return;
    bp &= 0xFF3F;
    setw(0x3C6, (bp & 1) ? 0xFF18 : 0x01E8);
    setw(0x3C8, 0x01EF);
    setw(kPFlags, bp);
    sound(1);
}

// 55F6
void GameSession::contact_damage(unsigned si) {
    u16 bp = w(kPFlags);
    if (!(bp & 0x1000) && (b(si) == 0x2F || !(bp & 0x100))) {
        bp |= 0x1000;
        b(0x3D9) = 0x64;
        --b(0x13E0);
        hud_hearts();
        if (!(bp & 0x4000)) {
            bp = u16((bp & 0xFF3C) | 1);
            u16 v = 0xFF18;
            if (sw(0x3C2) <= sw(si + 2)) {
                v = 0x01E8;
                bp &= 0xFFFE;
            }
            setw(0x3C6, v);
            setw(0x3C8, 0x01EF);
            sound(1);
        }
    }
    setw(kPFlags, bp);
}

// 516A
void GameSession::player_update() {
    const unsigned di = kPlayer;
    ++b(di + 0x14);
    if (b(di + 0x1F) < 9) --b(di + 0x1F);
    u16 bx = w(kHeld), dx = w(kPressed);
    u16 bp = w(di + 0xC) & 0xFFFB;
    if (bp & 0x8000) setw(di + 0xE, 0);

    bool skip_flag_reset = false;
    if (!(bp & 0x8000)) {
        if (w(kPState) & 1) {
            b(di + 9) = (w(kFrame) & 1) ? 0xFF : 0;
            setw(di + 0xE, 0);
            if (sb(di + 8) <= s8(0xF4)) b(di + 8) = 0xF4;
        } else if (w(di + 0x12) & 6) {
            skip_flag_reset = true;
        } else {
            b(di + 9) = 1;
        }
    }
    bool input = true;
    if (!skip_flag_reset) {
        setw(kPState, w(kPState) & 0xFFCF);
        input = bx != 0;
    }
    if (input) {                                                  // 51D1
        if (w(kPState) & 6) {
            climb(bx, dx, bp);
        } else {
            if (dx & 0x400) {
                if (bp & 0x400) throw_held(di, bp);
                else attack(bp);
            }
            if (bx & 0xA0) {
                if (dx & 0xA0) b(di + 0x1D) = 0;
                face(bx, bp);
            }
        }
        if (!(w(di + 0x12) & 4) && (bx & 0x800) && !(w(kPState) & 1)) jump(dx, bp);
    }

    if (bp & 0x900) {                                             // 521F
        const u8 al = ++b(di + 0x1A);
        if (((bp & 0x10) && al > 7) || al >= 0x20) bp &= 0xF6FF;
    }
    u16 st = w(di + 0x12);
    if (!(st & 6) && b(di + 8) != 0) bp |= 0x10;
    st &= 0xFFF9;
    if (st & 0x40) st &= (st & 0x80) ? 0xFF7F : 0xFFBF;
    st &= 0xFEFF;
    setw(di + 0x12, st);
    if ((bp & 0x1000) && --b(di + 0x19) == 0) bp &= 0xEFFF;
    if ((bp & 8) && ((bp & 4) || w(kPressed) != 0 || b(di + 0x14) >= 0x20)) bp &= 0xFFF7;

    if (bp & 0x40) {                                              // 52A0: hover
        u8 al = b(di + 0x18);
        if ((al & 0x1F) == 0) sound(8);
        b(di + 0x18) = ++al;
        b(di + 9) = (al & 1) ? 0 : 0xFF;
        if (!(w(kHeld) & 0x800) || al == 0x40) {
            setw(di + 8, 0x0100);
            bp = u16((bp & 0xFFBF) | 0x90);
        }
    }

    if (bp & 0x200) {                                             // 52EC: being pulled to a lift
        const unsigned si = w(di + 0x16);
        if (b(si) == 0x08) {
            const u8 n = ++b(di + 0x18);
            addw(di + 4, s8(seek(w(si + 0x1A), w(di + 4), n, 6)));
            addw(di + 2, s8(seek(w(si + 0x18), w(di + 2), n, 6)));
            if (((bp & 0x20) && n > 0x0E) || n >= 0x38) {
                setw(di + 6, 0);
                setw(di + 8, 0);
                bp &= 0xFD7F;
            }
        }
    } else if ((bp & 0x4000) && !(bp & 0x20)) {
        const unsigned si = w(di + 0x16);
        setw(di + 2, w(si + 0x18));
        setw(di + 4, w(si + 0x1A));
    }

    if ((bp & 0x20) && !(bp & 0x200)) {                           // 5372: jump off the held enemy
        const unsigned si = w(di + 0x16);
        if (++b(di + 0x1B) != 0x10) {
            setw(si + 0xC, (w(si + 0xC) & 0xFBFF) | 0x20);
            setw(di + 8, 0x00F0);
        } else {
            setw(di + 8, b(si) == 0x08 ? 0x01DC : 0x01E4);
            bp &= 0xBB5F;
            b(di + 0x15) = 0;
            b(di + 0x1B) = 0;
            setw(di + 0x16, 0);
            setw(kPState, w(kPState) & 0xFFFE);
            sound(0);
        }
    }

    u8 run = b(di + 0x1D);                                        // 53C3: walking speed
    if (b(di + 0x19) <= 0x41) {
        if ((bp & 4) && !(bp & 0x4120) && !(w(kPState) & 6) && b(di + 0x1F) > 8) {
            int v = (b(di + 0x10) & 0x44) ? 0x11 : 0x0E;
            if (bp & 0x40) v = 5;
            b(di + 6) = u8((bp & 1) ? -v : v);
            ++run;
        } else if (run <= 0x14) {
            b(di + 6) = 0;
        }
    }
    b(di + 7) = u8(-sgn(sb(di + 6)));
    if (s8(run) >= 0x64) run = 0x64;
    b(di + 0x1D) = run;

    if (const unsigned si = w(di + 0xE)) {                        // 5430: riding a carrier
        if (!(b(si + 1) & 2)) update(b(si), si);
        setw(di + 4, w(si + 4) - (b(si + 0xA) + 0xC0));
        addw(di + 2, sb(si + 6));
        b(di + 6) = u8(b(di + 6) + b(di + 7));
        addw(di + 2, sb(di + 6));
    } else {
        b(di + 8) = u8(std::clamp<int>(sb(di + 8), s8(0xD8), 0x1C));
        motion(di);
    }
    setw(di + 0xC, bp);

    u8 bl = b(di + 0x10), bh = b(di + 0x11), cl = 0;              // 54AA: collision
    bool stop_x = false;
    if (const unsigned si = w(di + 0xE)) {
        setw(di + 8, w(si + 8));
        if (b(di + 6) == 0) {
            setw(di + 6, w(si + 6));
            stop_x = true;
        }
    }
    if (b(di + 6) != 0) {
        const bool right = sb(di + 6) > 0;
        const u16 px = u16(w(di + 2) + (right ? 0xC0 : -0xC0)), y = w(di + 4);
        const u8 flag = right ? 1 : 2;
        for (int off : {-0xC0, 0, 0xBC}) {
            const Probe p = probe(px, u16(y + off), flag, bh);
            cl = p.cls;
            if (p.hit) break;
        }
    }
    if (bh & 3) {
        setw(di + 2, (w(di + 2) & 0xFF80) + 0x40);
        if (cl >= 2) tile_damage(cl);
    }
    if (b(di + 8) != 0) {
        const bool down = sb(di + 8) > 0;
        const u16 py = u16(w(di + 4) + (down ? 0xC0 : -0xC0)), x = w(di + 2);
        for (int off : {-0xB0, 0xB0}) {
            const Probe p = probe(u16(x + off), py, down ? 4 : 8, bh);
            cl = p.cls;
            if (p.hit) break;
        }
    }
    bool damage = false, floor_done = false;
    if (bh & 4) {
        setw(di + 4, (w(di + 4) & 0xFF80) + 0x40);
        if (!(w(di + 0x12) & 1)) {
            bp = w(di + 0xC) & 0xFF2F;
            setw(di + 8, 0x0100);
            if (!(bp & 0x8000) && !(bl & 0x44)) {
                bp |= 8;
                b(di + 0x14) = 0;
                sound(5);
            }
            setw(di + 0xC, bp);
            damage = floor_done = true;
        }
    }
    if (!floor_done && (bh & 8)) {
        setw(di + 4, (w(di + 4) & 0xFF80) + 0x4F);
        setw(di + 8, 0x0100);
        damage = true;
    }
    if (damage && cl >= 2) tile_damage(cl);
    b(di + 0x10) = bl;
    b(di + 0x11) = bh;
    if (stop_x) setw(di + 6, 0);
    if (const unsigned si = w(di + 0xE)) {
        setw(di + 8, 0x0100);
        if (bh & 0x88) turn_y(si, di);
    }
    setw(di + 0xC, w(di + 0xC) & 0x7FFF);
    setw(di + 0xE, 0);
}

// 4F40
void GameSession::boomerang_update(unsigned di) {
    ++b(di + 0x14);
    u16 bp = w(di + 0xC);
    if (bp & 0x100) {
        const int v = sb(di + 6);
        const bool turned = (bp & 1) ? v > 0 : v <= 0;
        if (turned) {
            b(di + 0x14) = 0;
            setw(di + 6, 0);
            bp = u16((bp & 0xFEFF) | 0x800);
        }
    }
    setw(di + 0xC, bp);
    if (bp & 0x800) {
        const u8 n = b(di + 0x14);
        b(di + 8) = seek(w(0x3C4), w(di + 4), n, 4);
        b(di + 6) = seek(w(0x3C2), w(di + 2), n, 4);
        if (n >= 0x0C) {
            setw(kPFlags, w(kPFlags) & 0xDEFF);
            b(di) = 0;
        }
    }
    motion(di);
}

// ---------------------------------------------------------------- enemies --

void GameSession::script_enter(unsigned di, u16 si) {
    switch (list8(si + 1)) {
        case 1: {                                                 // 651C
            u8 v = list8(si);
            if (list8(si + 0xA) == 0 && !((w(0x3C2) + w(kFrame)) & 1)) v = u8(-v);
            b(di + 6) = v;
            b(di + 0x12) = v;
            b(di + 8) = 0;
            setw(di + 0xC, (w(di + 0xC) & 0xFFFC) | (s8(v) < 0 ? 1 : 2));
            setw(di + 0x1C, 0);
            break;
        }
        case 2:                                                   // 6448
            b(di + 8) = list8(si);
            b(di + 0x12) = list8(si);
            b(di + 6) = 0;
            setw(di + 0xC, w(di + 0xC) | 0x10);
            setw(di + 0x1C, 0);
            break;
        case 3: {                                                 // 6380
            setw(di + 0x18, list16(si + 4) << 4);
            setw(di + 0x1A, si);
            const u16 next = u16(list16(si + 0xE) + w(0x13C6));
            setw(di + 0x16, next);
            script_enter(di, next);
            break;
        }
        default: break;
    }
}

void GameSession::script_tail(unsigned di, u16 si) {
    const u16 leash = list16(si + 6);
    if (leash && manhattan_to_player(di) >> 4 > leash) {
        defeat(di);
        return;
    }
    const u16 duration = list16(si + 8);
    if (duration && duration < w(di + 0x1C)) {
        const u16 next = u16(list16(si + 0xE) + w(0x13C6));
        setw(di + 0x16, next);
        script_enter(di, next);
    }
}

void GameSession::patrol_x(unsigned di, u16 si) {
    const s8 speed = sb(di + 0x12);
    const s16 x = sw(di + 2);
    if (b(di + 0x13)) --b(di + 0x13);
    if (b(di + 0x13) == 0) {
        b(di + 6) = u8(speed);
        const bool left = speed < 0;
        u16 dir = left ? 1 : 2;
        const s16 bound = s16(list16(si + (left ? 2 : 4)) << 4);
        if (left ? x <= bound : x >= bound) {
            dir = left ? 2 : 1;
            b(di + 0x12) = u8(-speed);
            b(di + 6) = 0;
            b(di + 0x13) = list8(si + 0xB);
        }
        setw(di + 0xC, (w(di + 0xC) & 0xFFFC) | dir);
    }
    script_tail(di, si);
}

void GameSession::patrol_y(unsigned di, u16 si) {
    const s8 speed = sb(di + 0x12);
    const s16 y = sw(di + 4);
    if (b(di + 0x13)) --b(di + 0x13);
    if (b(di + 0x13) == 0) {
        b(di + 8) = u8(speed);
        const bool up = speed < 0;
        const s16 bound = s16(list16(si + (up ? 2 : 4)) << 4);
        if (up ? y <= bound : y >= bound) {
            b(di + 0x12) = u8(-speed);
            b(di + 8) = 0;
            b(di + 0x13) = list8(si + 0xB);
        }
    }
    script_tail(di, si);
}

void GameSession::script(unsigned di) {
    const u16 si = w(di + 0x16);
    switch (list8(si + 1)) {
        case 0: {                                                 // 663C
            const unsigned wait = list8(si + 3) * 4u;
            if (wait && wait > w(di + 0x1C)) return;
            const u16 next = u16(list16(si + 0xE) + w(0x13C6));
            if (next == si) return;
            setw(di + 0x16, next);
            script_enter(di, next);
            break;
        }
        case 1: patrol_x(di, si); break;
        case 2: patrol_y(di, si); break;
        case 3: script_fire(di, si); break;
        default: break;
    }
}

// 6146
void GameSession::enemy_collision(unsigned di) {
    u8 bh = b(di + 0x11), cl = 0;
    const u8 bl = b(di + 0x10);
    if (b(di + 6) != 0) {
        const bool right = sb(di + 6) > 0;
        cl = probe(u16(w(di + 2) + (right ? 0xC0 : -0xC0)), u16(w(di + 4) + 0x90), right ? 1 : 2, bh).cls;
    }
    if (bh & 3) {
        if (b(di + 6) != 0) {
            setw(di + 0xC, w(di + 0xC) ^ 3);
            b(di + 0x12) = u8(-b(di + 0x12));
        }
        if (cl >= 2) setw(di + 0xC, w(di + 0xC) | 0x1000);
    }
    if (b(di + 8) != 0) {
        const u16 y = u16(w(di + 4) + 0xC0);
        Probe p = probe(u16(w(di + 2) - 0xC0), y, 4, bh);
        if (!p.hit) p = probe(u16(w(di + 2) + 0xB0), y, 4, bh);
        cl = p.cls;
    }
    if (bh & 4) {
        setw(di + 4, (w(di + 4) & 0xFF80) + 0x40);
        setw(di + 0xC, w(di + 0xC) & 0xFFCF);
        setw(di + 8, 0x0100);
        if (cl >= 2) setw(di + 0xC, w(di + 0xC) | 0x1000);
    }
    b(di + 0x10) = bl;
    b(di + 0x11) = bh;
}

// 60D4
void GameSession::capture(unsigned di, unsigned si, u8 becomes) {
    const u8 original = b(si);
    b(si + 0x1E) = original;
    b(si) = becomes;
    b(si + 0x14) = 0;
    setw(si + 0xC, w(si + 0xC) | 0x400);
    b(0x3DE) = original;
    setw(kPFlags, (w(kPFlags) & 0xDEBF) | 0x600);
    setw(kHeldSlot, si);
    b(0x3D5) = 1;
    sound(0x0A);
    sparkle(w(di + 2), w(di + 4), 1);
    b(di) = 0;
    if (w(0x13C0) < 0x63) addw(0x13C0, 1);
}

// 7662 and 7D36: the caught object flies to the player, rises over the head, then becomes `becomes`
void GameSession::caught_motion(unsigned di, u8 becomes) {
    b(di + 1) |= 2;
    const u8 n = u8(b(di + 0x14) + 1);
    b(di + 0x14) = n;
    if (n <= 0x0C) {
        b(di + 8) = seek(w(0x3C4), w(di + 4), n, 4);
        b(di + 6) = seek(w(0x3C2), w(di + 2), n, 4);
        motion(di);
        return;
    }
    if (n <= 0x20) {
        setw(di + 2, w(0x3C2));
        const u16 y = u16(sb(0x3C8) + w(di + 4) - 0xA0);
        u8 bh = b(di + 0x11);
        if (!probe(u16(w(di + 2) - 0xA0), y, 8, bh).hit) probe(u16(w(di + 2) + 0xA0), y, 8, bh);
        b(di + 0x11) = bh;
        if (!(w(kPFlags) & 0x20) && !(bh & 8) && !(w(di + 0xC) & 0x800)) {
            setw(di + 4, sb(0x3C8) + w(di + 4) - 0x10);
            return;
        }
    }
    b(di) = becomes;
    setw(kPFlags, w(kPFlags) & 0xFDFF);
}

// 7712
void GameSession::held_follow(unsigned di) {
    u8 bl = b(di + 0x10), bh = b(di + 0x11), cl = 0;
    setw(di + 2, w(0x3C2));
    {
        const u16 y = u16(w(di + 4) - 0xA0);
        Probe p = probe(u16(w(di + 2) - 0xA0), y, 8, bh);
        if (!p.hit) p = probe(u16(w(di + 2) + 0xA0), y, 8, bh);
        cl = p.cls;
    }
    const s16 gap = s16((w(0x3C4) & 0xFFF0) - (w(di + 4) & 0xFFF0));
    bool follow = true;
    if ((bh | bl) & 0x88) {
        if (cl >= 2) setw(di + 0xC, w(di + 0xC) | 0x1000);
        if (gap > 0x178) bh &= 0xF3;
        else follow = false;
    }
    if (follow) {
        if (gap < 0x130) {
            setw(di + 4, sb(0x3C8) + w(di + 4) - 0x10);
        } else {
            int bob = 0;
            if (b(di + 0x1E) != 0x2D) bob = sine((b(di + 0x14) * 2u) & 0x7F) * 2;
            setw(di + 4, ((bob + w(0x3C4)) & 0xFFF0) - 0x150);
        }
    }
    if (b(0x3C6) != 0) {
        const bool right = sb(0x3C6) > 0;
        const u16 px = u16(w(di + 2) + (right ? 0xC0 : -0xC0));
        for (int off : {-0x60, 0, 0xA0}) {
            const Probe p = probe(px, u16(w(di + 4) + off), right ? 1 : 2, bh);
            cl = p.cls;
            if (p.hit) break;
        }
    }
    if (bh & 3) {
        setw(0x3C2, (w(0x3C2) & 0xFF80) + 0x40);
        setw(di + 2, (w(di + 2) & 0xFF80) + 0x40);
        if (cl >= 2) setw(di + 0xC, w(di + 0xC) | 0x1000);
    }
    b(di + 0x10) = bl;
    b(di + 0x11) = bh;
}

// 7836
void GameSession::held_update(unsigned di) {
    const u16 bp = w(di + 0xC);
    b(di + 1) |= 2;
    setw(di + 6, 0);
    setw(di + 8, 0);
    if (bp & 0x20) {
        b(di) = 0x0C;
        setw(di + 8, 0x0108);
        setw(di + 6, 0);
        setw(di + 0x10, 0);
        b(di + 0x14) = 0;
    } else if (bp & 0x800) {
        b(di) = 0x0B;
        setw(di + 6, (bp & 1) ? 0x00E0 : 0x0020);
        setw(di + 8, 0);
    } else {
        ++b(di + 0x14);
        held_follow(di);
        if (b(di + 0x1E) != 0x2D) return;                         // 788C: 2D carries the player up
        bool gone = b(di + 0x14) > 0xC8;
        if (!gone) {
            u8 bh = b(di + 0x11);
            probe(w(di + 2), u16(w(di + 4) - 0xC), 8, bh);
            gone = (bh & 8) && (b(0x3D0) & 8);
        }
        if (gone) {
            defeat(di);
            release_held();
            setw(0x3C8, 0x0100);
            setw(kPFlags, w(kPFlags) & 0xFF7F);
            setw(kPState, w(kPState) & 0xFFFE);
        }
    }
}

// 78CC
void GameSession::thrown_update(unsigned di) {
    b(di + 1) |= 2;
    ++b(di + 0x14);
    thrown_walls(di);
    if ((b(di + 0x11) & 3) || b(di + 0x14) > 0x60) defeat(di);
    else motion(di);
}

// A5C9: parameter 0 = climb from anywhere (A558), 1 = grab with Up/Down (A4EB)
void GameSession::ladder_update(unsigned di) {
    b(di + 1) |= 2;
    const u16 flags = w(kPFlags);
    if ((flags & 0x400) || ((flags & 0x10) && sb(0x3C8) < s8(0xF0))) return;
    const u16 held = w(kHeld);
    const u8 contact = b(0x3D0) | b(0x3D1);
    const unsigned kind = w(di + 0x1A);
    if (kind == 1 && !(held & 0x10)) {
        if (contact & 0x44) return;
        if (!(held & 0x40) && (held & 0xA0)) return;
    }
    if (u16((w(0x3C2) & 0xFFF0) - (w(di + 2) & 0xFFF0) + 0x40) > 0x90) return;
    const s16 y = s16(w(0x3C4) & 0xFFF0), top = s16(w(di + 0x18) & 0xFFF0), bottom = s16(w(di + 4) & 0xFFF0);
    if (y < top || y > bottom) return;
    if (kind == 0) {
        if (u16(y - top) <= 0x140 && (held & 0xA0)) return;
        if ((held & 0xA0) && (b(0x3D0) & 0x80)) return;
    }
    setw(kPFlags, flags & 0xFF3F);
    setw(kPState, w(kPState) | (kind == 0 ? 2 : 4));
    setw(0x3C2, w(di + 2));
    setw(0x3C6, 0);
}

// ----------------------------------------------------------- update / hits --

void GameSession::update(unsigned type, unsigned di) {
    switch (type) {
        case 0x01: player_update(); break;
        case 0x02: boomerang_update(di); break;
        case 0x03:
            b(di + 1) |= 2;
            ++b(di + 0x14);
            addw(di + 0x1C, 1);
            setw(di + 0xC, w(di + 0xC) | 0x10);
            script(di);
            if (b(di + 0x13) == 0) motion(di);
            enemy_collision(di);
            break;
        case 0x04: case 0x17: {
            b(di + 1) |= 2;
            ++b(di + 0x14);
            addw(di + 0x1C, 1);
            const bool right = sw(0x3C2) > sw(di + 2);
            setw(di + 0xC, (w(di + 0xC) & 0xFFFC) | (right ? 2 : 1));
            if ((b(di + 1) & 1) && (b(di + 0x14) & 0x3F) == 0) sound(0x0C);
            script(di);
            if (b(di + 0x13) == 0) motion(di);
            break;
        }
        case 0x09: caught_motion(di, 0x0A); break;
        case 0x0A: held_update(di); break;
        case 0x0B: thrown_update(di); break;
        case 0x0C:
            b(di + 1) |= 2;
            ++b(di + 0x14);
            if (sb(di + 8) >= 0x18) b(di + 8) = 0x18;
            motion(di);
            enemy_collision(di);
            if (b(di + 0x11) & 4) defeat(di);
            break;
        case 0x16: {
            b(di + 1) |= 2;
            const u8 n = ++b(di + 0x14);
            if (n > 0x1F) b(di) = 0;
            else if (n == 3) sound(7);
            break;
        }
        case 0x1A: case 0x1D: case 0x1E:
            b(di + 1) |= 2;
            addw(di + 0x1C, 1);
            break;
        case 0x1B:
            b(di + 1) |= 2;
            addw(di + 0x1C, 1);
            if (b(di + 0x14) * 4u < w(di + 0x1C)) {
                setw(di, 0x0100u | b(di + 0x1E));
                b(di + 0x1E) = 0;
            }
            break;
        case 0x1C: case 0x32: case 0x33: case 0x34:
            b(di + 1) |= 2;
            break;
        case 0x2B: ladder_update(di); break;
        case 0x31: {                                 // DA5E: signboard, Up within 0xC0 (|dx| + |dy|)
            b(di + 1) |= 2;
            ++b(di + 0x14);
            const int d = std::abs(int(s16(u16(w(0x3C2) - w(di + 2))))) + std::abs(int(s16(u16(w(0x3C4) - w(di + 4)))));
            if (u16(d) <= 0xC0 && (w(kPressed) & fmt::input::Up)) {
                b(0x1398) |= 0x08;                   // the main loop runs 11B6 for it next frame
                b(fmt::ram::SignIndex) = b(di + 0x1E);
            }
            break;
        }
        case 0x3B: fade_update(di); break;
        case 0x3E:
            b(di + 1) |= 2;
            addw(di + 0x1C, 1);
            if (w(di + 0x1C) > 0x14) despawn(di);
            break;
        case 0x3F: {
            b(di + 1) |= 2;
            const bool shrink = w(di + 0xC) == 2;
            const u16 n = u16(w(di + 0x1C) + (shrink ? -1 : 1));
            setw(di + 0x1C, n);
            const u16 limit = w(di + 0xC) >= 4 ? 0x3C : 0x1E;
            if (u16(shrink ? -n : n) >= limit) b(di) = 0;
            break;
        }
        default: update_more(type, di); break;
    }
}

void GameSession::update_objects() {
    for (unsigned di = 0x300; di <= 0x7E0; di += 0x20) {
        if (b(di) != 0 && !(b(di + 1) & 2)) update(b(di), di);
        const u8 lo = b(di + 0x10), hi = b(di + 0x11);
        b(di + 0x10) = u8((lo & 0xF0) | (hi & 0x0F));
        b(di + 0x11) = hi & 0xF0;
    }
}

void GameSession::interact(u16 handler, unsigned di, unsigned si) {
    switch (handler) {
        case 0x55F6: contact_damage(si); break;
        case 0x5652: contact_damage(di); break;
        case 0x6728: case 0x6746: {                  // boomerang meets a delayed spawner: spawn now
            if (handler == 0x6746) std::swap(di, si);
            b(si) = b(si + 0x1E);
            const u16 next = rom_.u16(fmt::interaction_cell(fmt::kInteractionHandler, b(di), b(si)));
            if (next) interact(next, di, si);
            break;
        }
        case 0x67DA: capture(si, di, 0x09); break;
        case 0x67E2: capture(di, si, 0x09); break;
        case 0x7930: defeat(di); defeat(si); release_held(); break;
        case 0x793A:
            if (u16(w(di + 2) - w(si + 2) + 0x120) <= 0x240) { defeat(di); defeat(si); }
            break;
        case 0x8CEC:                                 // key
            b(0x13D1) |= u8(1u << (b(si + 0x14) & 0x1F));
            hud_keys();
            b(si) = 0;
            sparkle(w(si + 2), w(si + 4), 2);
            sound(0x23);
            break;
        case 0x8EB6:                                 // locked block
            if (b(si + 0x1F) == 0 && (b(0x13D1) & (1u << b(si + 0x1E)))) {
                setw(0x13D2, w(0x13D2) | (1u << b(si + 0x14)));
                set_collision(u16(w(si + 2) - 0x100), u16(w(si + 4) - 0x100), 4, 4, 0);
                sound(0x21);
                b(si + 0x1F) = 0xFF;
                sparkle(w(si + 2), w(si + 4), 2);
            }
            break;
        case 0x8F4A:                                 // stage piece
            b(0x13D0) |= u8(1u << b(si + 0x14));
            b(si) = 0;
            sparkle(w(si + 2), w(si + 4), 3);
            hud_pieces();
            sound((b(0x13D0) & 7) == 7 ? 0x25 : 0x24);
            if ((b(0x13D0) & 7) == 7) fade_start(8, 0);
            break;
        case 0x8FFE:                                 // piece gate
            if (std::abs(s16(w(di + 4) - w(si + 4))) <= 0x280 && std::abs(s16(w(di + 2) - w(si + 2))) < 0x280 &&
                (b(0x13D0) & 7) == 7) {
                b(0x13D0) |= 0x80;
                set_collision(u16(w(si + 2) - 0x100), u16(w(si + 4) - 0x100), 4, 4, 0);
                sound(0x22);
                b(si) = 0;
            }
            break;
        case 0xA89E: {                               // dream stone
            if (u16(w(di + 2) - w(si + 2) + 0xC0) > 0x180) break;
            const u8 id = b(si + 0x14);
            if (id < 0x10) setw(0x13DA, w(0x13DA) | (1u << id));
            else setw(0x13DC, w(0x13DC) | (1u << (id - 0x10)));
            const u8 big = b(si + 0x1E);
            b(0x13DE) += u8(big * 4 + 1);
            b(si) = 0;
            sparkle(w(si + 2), w(si + 4), 0);
            sound(0x0E + big);
            break;
        }
        case 0xA942:                                 // extra life
            b(0x13E9) |= u8(1u << b(si + 0x14));
            if (b(0x13E1) < 0x63) ++b(0x13E1);
            b(si) = 0;
            sound(0x19);
            sparkle(w(si + 2), w(si + 4), 2);
            hud_lives();
            break;
        case 0xA9B6:                                 // heart
            b(0x13E8) |= u8(1u << b(si + 0x14));
            if (b(0x13E0) < 3) ++b(0x13E0);
            sound(0x10);
            b(si) = 0;
            sparkle(w(si + 2), w(si + 4), 2);
            hud_hearts();
            break;
        default: interact_more(handler, di, si); break;
    }
}

void GameSession::interact_row(unsigned di, unsigned first, bool stop_on_change) {
    const u8 type = b(di);
    for (unsigned si = first; si <= 0x7E0; si += 0x20) {
        if (b(si) == 0 || si == di) continue;
        const u16 h = rom_.u16(fmt::interaction_cell(fmt::kInteractionHandler, type, b(si)));
        if (!h) continue;
        const u16 reach = rom_.u16(fmt::interaction_cell(fmt::kInteractionReach, type, b(si)));
        const u16 d = u16(std::abs(s16(w(si + 2) - w(di + 2))) + std::abs(s16(w(si + 4) - w(di + 4))));
        if (d > reach) continue;
        interact(h, di, si);
        if (stop_on_change && b(di) != type) return;
    }
}

// 06D6
void GameSession::interactions() {
    auto latch = [&](unsigned di) {
        const u8 lo = b(di + 0x10), hi = b(di + 0x11);
        b(di + 0x10) = u8((lo & 0x0F) | (hi & 0xF0));
        b(di + 0x11) = hi & 0x0F;
    };
    if (b(kPlayer)) {
        latch(kPlayer);
        interact_row(kPlayer, 0x400, false);
    }
    if (const unsigned held = w(kHeldSlot); held && b(held)) {
        latch(held);
        interact_row(held, 0x400, false);
    }
    for (unsigned di = 0x3E0 + (w(kFrame) & 3) * 0x20; di <= 0x7E0; di += 0x80) {
        if (b(di) == 0) continue;
        latch(di);
        if (di < 0x7E0) interact_row(di, di + 0x20, true);
    }
}

// ----------------------------------------------------------------- camera --

void GameSession::camera_bias() {
    if ((b(0x1398) ^ b(0x1399)) & 1) return;
    const u8 layer = camera_byte(rom_, *room_, w(0x3C2) >> 4, w(0x3C4) >> 4);
    setw(0x13AE, w(0x13AE) + 4 * sgn(s16((layer & 0xF) * 0x80 - w(0x13AE))));
    setw(0x13AC, w(0x13AC) + 4 * sgn(s16((layer >> 4) * 0x80 - w(0x13AC))));
}

// 4AAA; snap = room entry (4A89)
void GameSession::camera(bool snap) {
    auto target = [](s16 pos, int offset, int view, int limit) {
        const s16 v = s16(pos - offset);
        if (v < 0) return u16(0);
        return s16(v + view) >= s16(limit) ? u16(limit - view) : u16(v);
    };
    if (vertical()) {                                             // 4B9C
        const u16 h = u16(room_->height << 12);
        const s16 up = s16(h - w(0x3C4) - (0xB00 - w(0x13AC)));
        s16 tx = s16(0xFF00);
        if (up >= tx) tx = s16(up + 0xE00) >= s16(h - 0x10) ? s16(h - 0x10 - 0xE00) : up;
        setw(0x13A4, u16(tx));
        setw(0x13A6, target(sw(0x3C2), w(0x13AE) + 0x80, 0x900, room_->width << 12));
        if (snap) {
            setw(0x13A0, w(0x13A4));
            setw(0x13A2, w(0x13A6));
            return;
        }
        const s16 dx = s16(u16(w(0x13A4) - w(0x13A0)) & 0xFFF0);
        setw(0x13A8, u16(dx));
        addw(0x13A0, sgn(dx) * (std::abs(dx) < 0x180 ? 16 : 32));
        u16 dy = u16(w(0x13A6) - w(0x13A2));
        if (dy >= 0x40) {
            dy &= 0xFFF0;
            setw(0x13AA, dy);
            addw(0x13A2, sgn(s16(dy)) * 16);
        }
        if (w(0x13A2) >= 0x8000) setw(0x13A2, 0);
        return;
    }
    setw(0x13A4, target(sw(0x3C2), w(0x13AE) + 0x300, 0xE00, room_->width << 12));
    setw(0x13A6, target(sw(0x3C4), w(0x13AC) + 0x80, 0x880, room_->height << 12));
    if (snap) {
        setw(0x13A0, w(0x13A4));
        setw(0x13A2, w(0x13A6));
        return;
    }
    u16 d = u16(w(0x13A4) - w(0x13A0));
    if (d >= 0x40) {
        d &= 0xFFF0;
        setw(0x13A8, d);
        addw(0x13A0, sgn(s16(d)) * 16);
    }
    const s16 dy = s16(u16(w(0x13A6) - w(0x13A2)) & 0xFFF0);
    setw(0x13AA, u16(dy));
    const bool fast = s16(w(0x3C4) - w(0x13A2)) < 0x180 || u16(std::abs(dy)) >= 0x280;
    addw(0x13A2, sgn(dy) * (fast ? 32 : 16));
    if (w(0x13A0) >= 0x8000) setw(0x13A0, 0);
    if (w(0x13A2) >= 0x8000) setw(0x13A2, 0);
}

// ---------------------------------------------------------------- sprites --

void GameSession::sprite(unsigned attr, u8 x, u8 y) {
    const unsigned p = w(kSpritePtr);
    if (p >= kSpriteList + 0x200) return;
    setw(p, attr);
    b(p + 2) = y;
    b(p + 3) = x;
    setw(kSpritePtr, p + 4);
}

// Tiles row-major; hflip starts at the right column and walks left.
void GameSession::sprite_grid(unsigned attr, u8 x, u8 y, int cols, int rows, bool hflip) {
    for (int j = 0; j < rows; ++j)
        for (int i = 0; i < cols; ++i)
            sprite(attr++, u8(x + (hflip ? -8 * i : 8 * i)), u8(y + 8 * j));
}

// Upright play: the block's rows run towards smaller x, its columns down the LCD.
void GameSession::sprite_turned(unsigned attr, u8 x, u8 y, int cols, int rows, bool vflip) {
    for (int j = 0; j < rows; ++j)
        for (int i = 0; i < cols; ++i)
            sprite(attr++, u8(x - 8 * j), u8(y + (vflip ? -8 * i : 8 * i)));
}

void GameSession::tiles(unsigned attr, u8 x, u8 y, int cols, int rows, int hx, int hy, int vx, int vy) {
    if (vertical()) sprite_turned(attr, u8(x + vx), u8(y + vy), cols, rows);
    else sprite_grid(attr, u8(x + hx), u8(y + hy), cols, rows);
}

void GameSession::outline(unsigned attr, u8 x, u8 y) {
    const bool v = vertical();
    const u8 x0 = u8(v ? x + 8 : x - 0x10), y0 = u8(y - 0x10);
    // (i along a row, r across rows) -> LCD
    auto put = [&](int i, int r) { sprite(attr++, u8(v ? x0 - 8 * r : x0 + 8 * i), u8(v ? y0 + 8 * i : y0 + 8 * r)); };
    for (int i = 0; i < 4; ++i) put(i, 0);
    for (int r = 1; r <= 2; ++r) { put(0, r); put(3, r); }
    for (int i = 0; i < 4; ++i) put(i, 3);
}

// 5CBC (free hands) and 5BF6 (holding): animation number and frame
void GameSession::pick_animation() {
    const unsigned di = kPlayer;
    const u16 bp = w(di + 0xC), cx = w(di + 0x12);
    const unsigned t = b(di + 0x14) >> 3, t1a = (b(di + 0x1A) >> 3) & 3;
    unsigned anim, f;
    if (b(di + 0x15) == 0) {
        if (b(di + 0x19) > 0x41) { anim = 3; f = 0; }
        else if (cx & 2) { anim = 1; f = t & 3; }
        else if (cx & 4) { anim = 2; f = t & 3; }
        else if (bp & 8) { anim = 4; f = (t & 3) + 4; }
        else if (bp & 0x100) { anim = 5; f = t1a; }
        else if (bp & 0x800) { anim = 6; f = t1a; }
        else if (bp & 0x40) { anim = 7; f = t & 3; }
        else if (bp & 0x8000) { anim = 8; f = t & 1; }
        else if (bp & 0x10) { if (sb(di + 8) > 0) { anim = 8; f = t & 1; } else { anim = 9; f = t & 3; } }
        else if (bp & 4) { anim = 10; f = t & 7; }
        else { anim = 0; f = t & 3; }
    } else {
        const unsigned t18 = b(di + 0x18) >> 3;
        if (b(di + 0x19) > 0x41) { anim = 0x11; f = 0; }
        else if (b(di + 0x1B) != 0) { anim = 0x12; f = (b(di + 0x1B) >> 3) & 3; }
        else if (b(w(di + 0x16)) == 0x08) { anim = 0x13; f = (bp & 0x200) ? t18 & 7 : (t18 & 1) + 6; }
        else if (bp & 8) { anim = 0x14; f = (t & 3) + 4; }
        else if (bp & 0x10) { if (sb(di + 8) > 0) { anim = 0x16; f = t & 1; } else { anim = 0x15; f = 0; } }
        else if (bp & 4) { anim = 0x17; f = t & 7; }
        else { anim = 0x10; f = t & 3; }
    }
    setw(0x139C, f << 8);
    setw(0x139A, anim + (vertical() ? 0x20 : 0));
}

void GameSession::player_draw(u8 x, u8 y) {
    const u16 bp = w(kPFlags);
    if ((bp & 0x1000) && !(b(0x3D9) & 8)) return;
    if (vertical()) {                                             // 5E71: the frames are stored turned
        const bool left = bp & 1;
        for (int j = 0; j < 4; ++j)
            for (int i = 0; i < 4; ++i)
                sprite((left ? 0xAFF0 : 0x2FF0) + unsigned(4 * j + i), u8(x - 0xD + 8 * i),
                       u8(left ? y + 8 - 8 * j : y - 0x10 + 8 * j));
    } else if (bp & 1) sprite_grid(0x6FF0, u8(x - 0x10 + 0x18), u8(y - 0x14), 4, 4, true);
    else sprite_grid(0x2FF0, u8(x - 0x10), u8(y - 0x14), 4, 4);
    pick_animation();
}

// D326
void GameSession::draw_enemy(unsigned base, unsigned di, u8 x, u8 y) {
    static constexpr u8 kFrames[4] = {0, 9, 18, 27};
    if (!sprite_room(0x17D4)) return;
    const unsigned attr = base + kFrames[(b(di + 0x14) >> 4) & 3];
    const bool right = w(di + 0xC) & 2;
    if (vertical()) {                                             // D3B7
        if (right) sprite_turned(attr | 0x8000, u8(x + 4), u8(y + 4), 3, 3, true);
        else sprite_turned(attr, u8(x + 4), u8(y - 0xC), 3, 3);
    } else if (right) {
        sprite_grid(attr | 0x4000, u8(x - 0xC + 0x10), u8(y - 0xC), 3, 3, true);
    } else {
        sprite_grid(attr, u8(x - 0xC), u8(y - 0xC), 3, 3);
    }
}

void GameSession::draw(unsigned type, unsigned di, u8 x, u8 y) {
    switch (type) {
        case 0x01: player_draw(x, y); break;
        case 0x02: quad(0x29EC, x, y); break;
        case 0x03: draw_enemy(0x2800 | 0x186, di, x, y); break;
        case 0x04: draw_enemy(0x2800 | w(0x1410), di, x, y); break;
        case 0x09: case 0x0A: case 0x0B: case 0x0C:
            if (!sprite_room(0x17B8)) break;
            if (b(di + 0x1E) == b(0x3DE)) block4(0x2800 | 0x1C3, x, y);
            else block3(0x2800 | 0x1AA, x, y);
            break;
        case 0x16: {                                              // 7A1A + CDB6
            if (!sprite_room(0x17D0)) break;
            const unsigned base = 0x2C00 | 0x1E3;
            const u8 n = b(di + 0x14), s = u8((n >> 2) + 8);
            sprite(base + 4, u8(x - s), u8(y - s));
            sprite(base + 4, u8(x + s), u8(y + s));
            ring(base, x, y, (n >> 1) & 0xF, ((n >> 1) & 0xF) >> 1);
            break;
        }
        case 0x1A:
            if (sprite_room(0x17F0)) {
                bob(x, y, s8(rom_.u8(0x48CAA + ((w(di + 0x1C) >> 3) & 7))));
                quad((b(di + 0x14) * 4u + 0x172) | 0x2800, x, y);
            }
            break;
        case 0x1B: {
            if (!sprite_room(0x17E8)) break;
            unsigned t = w(kFrame);
            const u16 left = u16(b(di + 0x14) * 4u - w(di + 0x1C));
            if (left <= 0x32) t *= 2;
            else if (left > 0x64) t >>= 1;
            const s8 v = s8(s8(u8(sine(t & 0x7F))) >> 1);
            sprite(0x29E7, u8(x + v), y);
            sprite(0x29E7, u8(x - v), y);
            sprite(0x29E7, x, u8(y + v));
            sprite(0x29E7, x, u8(y - v));
            break;
        }
        case 0x1C:
            if (b(di + 0x1F) == 0) {
                if (!sprite_room(0x17B8)) break;
                outline(w(0x1428) | 0x2C00, x, y);
            } else if (!sprite_room(0x17E8)) {
                break;
            }
            quad(b(di + 0x1E) * 4u + w(0x1428) + 0x260C, x, y);
            break;
        case 0x1D: if (sprite_room(0x17E8)) quad(0x2DB7, x, y); break;
        case 0x1E:
            if (!sprite_room(0x17B8)) break;
            outline(w(0x1428) | 0x2C00, x, y);
            quad(w(0x1428) + 0x261C, x, y);
            break;
        case 0x31:
            if (sprite_room(0x17F4)) {
                bob(x, y, s8(rom_.u8(0x4DA98 + ((b(di + 0x14) >> 3) & 7))));
                sprite(0x2D4C, u8(x - 4), u8(y - 4));
            }
            break;
        case 0x32:
            if (b(di + 0x1E) == 0) {
                if (sprite_room(0x17F4)) sprite(0x2FBD, u8(x - 3), u8(y - 3));
            } else if (sprite_room(0x17F0)) {
                if (vertical()) {
                    sprite(0x2FBB, x, u8(y - 4));
                    sprite(0x2FBC, u8(x - 8), u8(y - 4));
                } else {
                    sprite(0x2FBB, u8(x - 3), u8(y - 8));
                    sprite(0x2FBC, u8(x - 3), y);
                }
            }
            break;
        case 0x33: if (sprite_room(0x17E8)) quad(0x29BF, x, y); break;
        case 0x34: if (sprite_room(0x17E8)) quad(0x2DB3, x, y); break;
        case 0x3F: {
            const unsigned kind = w(di + 0xC) >> 1;
            auto diagonal = [&] {                                 // D508
                if (!sprite_room(0x17E8)) return;
                const u8 c = u8(s16(w(di + 0x1C)) >> 1) & 0xF;
                sprite(0x29E7, u8(x + c), u8(y + c));
                sprite(0x29E7, u8(x + c), u8(y - c));
                sprite(0x29E7, u8(x - c), u8(y + c));
                sprite(0x29E7, u8(x - c), u8(y - c));
            };
            auto circle = [&] {                                   // D55C
                if (!sprite_room(0x17E8)) return;
                const unsigned i = (w(di + 0x1C) * 2u) & 0x7F;
                const u8 s = u8(sine(i)), c = u8(sine(i + 32));
                sprite(0x29E7, u8(x + s), u8(y + c));
                sprite(0x29E7, u8(x + c), u8(y - s));
                sprite(0x29E7, u8(x - c), u8(y + s));
                sprite(0x29E7, u8(x - s), u8(y - c));
            };
            if (kind != 2) diagonal();
            if (kind >= 2) circle();
            break;
        }
        default: draw_more(type, di, x, y); break;
    }
}

// 05AE
void GameSession::draw_objects() {
    for (unsigned di = 0x300; di <= 0x7E0; di += 0x20) {
        const u8 type = b(di);
        u8 flags = b(di + 1);
        bool visible = type != 0;
        u8 sx = 0, sy = 0;
        if (visible && !(flags & 8)) {
            flags &= 0xFE;
            // Upright (063B): LCD x is the distance from the room's bottom edge, LCD y the room x.
            const bool v = vertical();
            const s16 x = v ? s16((room_->height << 12) - w(di + 4)) : sw(di + 2);
            const s16 y = v ? sw(di + 2) : sw(di + 4);
            const s16 cx = s16(w(0x13A0) - 0x100), cy = s16(w(0x13A2) - 0x100);
            visible = x >= cx && x <= s16(cx + 0x1000) && y >= cy && y <= s16(cy + 0xB00);
            sx = u8((u16(x) >> 4) - (w(0x13A0) >> 4));
            sy = u8((u16(y) >> 4) - (w(0x13A2) >> 4));
        }
        if (visible) {
            draw(type, di, sx, sy);
            flags |= 1;
        }
        b(di) = type;
        b(di + 1) = flags & 0xFD;
    }
}

std::uint16_t GameSession::room_word(int tx, int ty, bool repeat_edges) const {
    if (!room_) return kWideNone;
    // Upright: tiles in the LCD's frame, as refresh_map2 lays them out (turned).
    const bool up = vertical();
    int rx = up ? ty : tx;
    const int ry = up ? room_->height * 32 - 1 - tx : ty;
    if (repeat_edges) {                                  // the edge's metatile column, over and over
        const int last = room_->width * 32;
        if (rx < 0) rx &= 3;
        else if (rx >= last) rx = last - 4 + (rx & 3);
    }
    if (rx < 0 || ry < 0 || rx >= room_->width * 32 || ry >= room_->height * 32) return kWideNone;
    const Stage& st = (*stages_)[stage_index_];
    const u16 word = st.metatile(rom_, room_->cell(rx >> 2, ry >> 2)).at(rx & 3, ry & 3).raw;
    return up ? turned(word) : word;
}

void GameSession::collect_wide_sprites(unsigned drawn_before) {
    auto& out = wide_sprites_;
    const int margin = wide_margin_;
    out.clear();
    if (!room_) return;
    const bool up = vertical();
    // Drawing writes the sprite list, object flags and HUD cells: run it on the RAM, then put
    // everything back.
    const auto saved_ram = ram_;
    const auto saved_patches = death_patches_;
    const int saved_patch_count = death_patch_count_;
    const bool saved_patch_hud = patch_hud_;
    // Each object is drawn at the middle of the screen's wide axis (x sideways, y upright) and
    // its sprites moved to where it is: past the screen's edge the console's byte would wrap.
    auto take = [&](int base, int anchor) {
        for (unsigned p = kSpriteList; p < w(kSpritePtr); p += 4) {
            const int x = up ? int(b(p + 3)) : base + int(std::int8_t(std::uint8_t(b(p + 3) - anchor)));
            const int y = up ? base + int(std::int8_t(std::uint8_t(b(p + 2) - anchor))) : int(b(p + 2));
            out.push_back({w(p), x, y});
        }
        setw(kSpritePtr, kSpriteList);
    };
    // What the frame put in the list before its draw pass (the HUD hearts) stays as it is.
    for (unsigned p = kSpriteList; p < drawn_before; p += 4) out.push_back({w(p), int(b(p + 3)), int(b(p + 2))});
    setw(kSpritePtr, kSpriteList);
    const s16 cam_x = sw(0x13A0), cam_y = s16(w(0x13A2));
    for (unsigned di = 0x300; di <= 0x7E0; di += 0x20) {
        const u8 type = b(di);
        if (type == 0 || (b(di + 1) & 8)) continue;
        if (up) {
            // As draw_objects (063B), with the lines beside the screen in reach.
            const s16 x = s16((room_->height << 12) - w(di + 4)), y = sw(di + 2);
            const s16 cx = s16(w(0x13A0) - 0x100);
            const int ly = (y >> 4) - (cam_y >> 4);
            const bool visible = x >= cx && x <= s16(cx + 0x1000) && ly >= -16 - margin && ly <= kLcdHeight + 16 + margin;
            if (!visible) continue;
            constexpr int kAnchor = 72;
            draw(type, di, u8((u16(x) >> 4) - (w(0x13A0) >> 4)), u8(kAnchor));
            take(ly, kAnchor);
        } else {
            constexpr int kAnchor = 112;
            const s16 x = sw(di + 2), y = sw(di + 4);
            const int lx = (x >> 4) - (cam_x >> 4);
            const bool visible = lx >= -16 - margin && lx <= kLcdWidth + 16 + margin && y >= s16(cam_y - 0x100) &&
                                 y <= s16(cam_y - 0x100 + 0xB00);
            if (!visible) continue;
            const u8 sy = u8((u16(y) >> 4) - (w(0x13A2) >> 4));
            draw(type, di, u8(kAnchor), sy);
            take(lx, kAnchor);
        }
    }
    ram_ = saved_ram;
    death_patches_ = saved_patches;
    death_patch_count_ = saved_patch_count;
    patch_hud_ = saved_patch_hud;
}

// -------------------------------------------------------------------- HUD --

void GameSession::hud_put(unsigned attr, u8 x, u8 y) {
    const unsigned addr = 0x800 + (y >> 3) * 64u + (x >> 3) * 2u;
    if (patch_hud_ && w(addr) != attr && death_patch_count_ < int(death_patches_.size()))
        death_patches_[std::size_t(death_patch_count_++)] = {u16(addr), w(addr), u8(kLcdHeight - 1)};
    setw(addr, attr);
}

void GameSession::hud_digit(unsigned v, u8 x, u8 y) {
    v &= 0xF;
    hud_put(0x1C00 | (v + (v >= 10 ? 7 : 0) + 0x15B), x, y);
}

void GameSession::hud_hearts() {
    if (vertical()) {                                             // C5A9
        for (unsigned i = 0; i < 6; ++i) {
            setw(0x800 + 0x40 * i, 0x114B);
            setw(0x802 + 0x40 * i, 0x114B);
        }
        for (unsigned i = 0; i < b(0x13E0) && i < 8; ++i) {
            const unsigned a = 0x800 + 0x80 * i;
            setw(a + 0x02, 0x3DB3);
            setw(a + 0x42, 0x3DB4);
            setw(a + 0x00, 0x3DB5);
            setw(a + 0x40, 0x3DB6);
        }
        return;
    }
    for (int i = 0; i < 6; ++i) setw(0xC40 + 2u * i, 0x114B);
    for (unsigned i = 0; i < b(0x13E0) && i < 16; ++i) {
        setw(0xC40 + 4 * i, 0x3DB5);
        setw(0xC42 + 4 * i, 0x3DB6);
    }
}

void GameSession::hud_heart_sprites() {
    if (vertical()) return;
    for (unsigned i = 0; i < b(0x13E0); ++i) {
        sprite(0x2DB3, u8(i * 16), 0x80);
        sprite(0x2DB4, u8(i * 16 + 8), 0x80);
    }
}

void GameSession::hud_keys() {
    for (int i = 0; i < 4; ++i)
        if (b(0x13D1) & (1 << i)) {
            if (vertical()) hud_put(0x3982 + i, 0, u8(0x48 + 8 * i));
            else hud_put(0x3982 + i, u8(0x38 + 8 * i), 0x88);
        }
}

void GameSession::hud_pieces() {
    int n = 0;
    for (int i = 0; i < 3; ++i) n += (b(0x13D0) >> i) & 1;
    for (int i = 0; i < n; ++i) {
        if (vertical()) hud_put(0x3DD7, 8, u8(0x38 + 8 * i));
        else hud_put(0x3DBE, u8(0x60 + 8 * i), 0x88);
    }
}

void GameSession::hud_count(u8 v) {
    if (vertical()) {
        if (v >= 10) hud_digit(v / 10, 8, 0x60);
        hud_digit(v % 10, 8, 0x68);
        return;
    }
    if (v >= 10) hud_digit(v / 10, 0x88, 0x88);
    hud_digit(v % 10, 0x90, 0x88);
}

void GameSession::hud_lives() {
    const u8 v = b(0x13E1);
    const bool up = vertical();
    u8 at = up ? 0x80 : 0xD0;
    auto digit = [&](unsigned n) { hud_digit(n, up ? 0 : at, up ? at : 0x88); };
    if (v >= 10) {
        digit(v / 10);
        at += 8;
    }
    digit(v % 10);
}

// C370: blank the HUD strip (and the timer strip of 6-1 / 6-2).
void GameSession::hud_clear() {
    const bool up = vertical();
    const bool timed = b(0x13FF) == 0x61 || b(0x13FF) == 0x62;
    auto strip = [&](unsigned horizontal, unsigned turned_at) {
        if (!up) {
            for (unsigned i = 0; i < 32; ++i) setw(horizontal + 2 * i, 0x174B);
        } else {
            for (unsigned i = 0; i < 18; ++i) {
                setw(turned_at + 0x40 * i, 0x174B);
                setw(turned_at + 0x40 * i + 2, 0x174B);
            }
        }
    };
    strip(0xC40, 0x800);
    if (timed) strip(0x800, 0x834);
}

// C370 + C4DE + C3DE
void GameSession::hud_setup() {
    const bool up = vertical();
    const bool timed = b(0x13FF) == 0x61 || b(0x13FF) == 0x62;
    hud_clear();
    hud_hearts();
    hud_keys();
    hud_pieces();
    hud_lives();
    if (timed) {
        struct Mark { u16 h, v; char c; };
        static constexpr Mark kMarks[] = {{0x0C, 0x1B6, ':'}, {0x12, 0x276, '.'}, {0x2C, 0x334, ':'}, {0x32, 0x3F4, '.'},
                                          {0x1E, 0x3F6, ','}};
        for (unsigned i = 0; i < 3; ++i) setw(up ? 0x836 + 0x40 * i : 0x800 + 2 * i, 0x3D67 + i);
        for (auto& m : kMarks) setw(0x800u + (up ? m.v : m.h), 0x114Bu + unsigned(m.c - ' '));
    }
    if (up) {
        hud_put(0x3FBD, 8, 0x58);
        hud_put(0x3D5A, 8, 0x70);
        hud_digit(3, 8, 0x78);
        hud_digit(0, 8, 0x80);
        hud_put(0x3FD8, 0, 0x70);
        hud_put(0x3FD9, 0, 0x78);
    } else {
        hud_put(0x3FBD, 0x80, 0x88);
        hud_put(0x3D5A, 0x98, 0x88);
        hud_digit(3, 0xA0, 0x88);
        hud_digit(0, 0xA8, 0x88);
        hud_put(0x3FD8, 0xB8, 0x88);
        hud_put(0x3FD9, 0xC0, 0x88);
    }
    hud_count(b(0x13DF));
}

// ---------------------------------------------------------------- spawning --

bool GameSession::spawn_init(unsigned st, unsigned di, u16 x, u16 y, u8 param, u16 link) {
    x = u16(x << 4);
    y = u16(y << 4);
    auto place = [&](u16 px, u16 py, u8 type) {
        setw(di + 2, px);
        setw(di + 4, py);
        setw(di, 0x0100u | type);
    };
    switch (st) {
        case 0: case 1:                                           // 676A / 6828
            place(x, y, 0x1B);
            b(di + 0x1E) = st == 0 ? 3 : 4;
            b(di + 0x14) = param;
            b(di + 0xB) = b(di + 0xA) = 0x80;
            if (st == 0) b(di + 9) = 1;
            setw(di + 0xC, w(di + 0xC) | (st == 0 ? 0x02 : 0x12));
            break;
        case 9:                                                   // 8C72
            place(x & 0xFFF8, y & 0xFFF8, 0x1A);
            b(di + 0x14) = param & 3;
            if (b(0x13D1) & (1 << (param & 3))) b(di) = 0;
            break;
        case 10: case 11: case 12: case 13:                       // 8D52
            place(x & 0xFF80, y & 0xFF80, 0x1C);
            b(di + 0x1E) = u8(st - 10);
            b(di + 0x14) = param & 0xF;
            if ((w(0x13D2) >> (param & 0xF)) & 1) b(di + 0x1F) = 0xFF;
            else set_collision(u16(w(di + 2) - 0x100), u16(w(di + 4) - 0x100), 4, 4, 1);
            break;
        case 14:                                                  // 8F02
            place(x & 0xFFF8, y & 0xFFF8, 0x1D);
            b(di + 0x14) = param & 3;
            if (b(0x13D0) & (1 << (param & 3))) b(di) = 0;
            break;
        case 15:                                                  // 8F94
            place(x & 0xFF80, y & 0xFF80, 0x1E);
            if (b(0x13D0) & 0x80) b(di) = 0;
            else set_collision(u16(w(di + 2) - 0x100), u16(w(di + 4) - 0x100), 4, 4, 1);
            break;
        case 28:                                                  // A4CA
            place(x, y, 0x2B);
            setw(di + 0x18, y - (link << 4));
            setw(di + 0x1A, param);
            break;
        case 33: case 34: {                                       // A7E6 / A7DD
            const u8 id = param & 0x1F;
            setw(di + 2, x);
            setw(di + 4, y);
            b(di + 0x14) = id;
            const u16 mask = id < 0x10 ? w(0x13DA) : w(0x13DC);
            if (!((mask >> (id & 0xF)) & 1)) {
                place(x, y, 0x32);
                b(di + 0xB) = b(di + 0xA) = 4;
            }
            if (st == 34) b(di + 0x1E) = 1;
            break;
        }
        case 35:                                                  // DA40
            place(x & 0xFFC0, u16(y - 0x20), 0x31);
            b(di + 0x1E) = param;
            break;
        case 38: case 39:                                         // A8FE / A8F2
            if (st == 39 && b(0x13E1) >= 3) break;
            setw(di + 2, x);
            setw(di + 4, y);
            b(di + 0x14) = param & 7;
            if (!((b(0x13E9) >> (param & 7)) & 1)) {
                place(x, y, 0x33);
                b(di + 0xB) = b(di + 0xA) = 4;
            }
            break;
        case 40:                                                  // A974
            setw(di + 2, x);
            setw(di + 4, y);
            b(di + 0x14) = param & 7;
            if (!((b(0x13E8) >> (param & 7)) & 1)) {
                place(x, y, 0x34);
                b(di + 0xB) = b(di + 0xA) = 4;
            }
            break;
        default: return spawn_more(st, di, x, y, param, link);
    }
    return true;
}

// B431
void GameSession::spawn(unsigned rec) {
    const unsigned st = list8(rec + 2) & 0x7F;
    const bool once = list8(rec + 2) & 0x80;
    const bool down = rom_.u16(kSpawnAlloc + 2 * st) == 0xB56D;
    const unsigned di = down ? find_slot(0x7E0, 32, -0x20) : find_slot(0x400, 32, 0x20);
    if (!di) return;
    clear_slot(di);
    const u8 id = list8(rec);
    b(di + 0x15) = id;
    setw(di + 0x16, rec);
    if (!spawn_init(st, di, list16(rec + 4), list16(rec + 6), list8(rec + 3), list16(rec + 0xE))) {
        clear_slot(di);
        ++skipped_;
    }
    const unsigned hi = id < 0x10 ? 0 : 2;
    const u16 bit = u16(1u << (id & 0xF));
    if (id < 0x20) {
        setw(0x13C8 + hi, w(0x13C8 + hi) | bit);
        if (once) setw(0x13CC + hi, w(0x13CC + hi) | bit);
    }
}

// B3A0
void GameSession::spawn_scan() {
    const u16 px = w(0x3C2) >> 4, py = w(0x3C4) >> 4;
    for (unsigned rec = w(0x13C6) + (w(kFrame) & 3) * 16u; list8(rec + 1) == 0; rec += 0x40) {
        const u8 id = list8(rec);
        const unsigned hi = id < 0x10 ? 0 : 2;
        if (id < 0x20 && (((w(0x13C8 + hi) | w(0x13CC + hi)) >> (id & 0xF)) & 1)) continue;
        if (u16(std::abs(s16(list16(rec + 8) - px))) > list8(rec + 0xD) + activation_margin_) continue;
        if (u16(std::abs(s16(list16(rec + 0xA) - py))) > list8(rec + 0xC)) continue;
        spawn(rec);
    }
}

// ------------------------------------------------------------------ exits --

void GameSession::exit_scan() {
    const int px = w(0x3C2) >> 4, py = w(0x3C4) >> 4;
    const u16 table = w(0x13C2);
    auto rec = [&](unsigned i) { return rom_.get<fmt::ExitRecord>(0x80000u + table + 8 * i); };
    for (unsigned i = 0; i < 0x23; ++i) {
        const auto e = rec(i);
        if (e.room == 0xFF && e.partner == 0xFF) return;
        if (e.room != b(0x13FE)) continue;
        if (std::abs(int(e.x.get()) - px) + std::abs(int(e.y.get()) - py) > fmt::kExitTriggerDistance) continue;
        const unsigned h = e.handler.get();
        static constexpr u16 kMask[4] = {0x10, 0x40, 0x80, 0x20};
        if (h == 4) {
            if (!(w(kPressed) & 0x10)) continue;
            b(0x1398) |= 0x20;
            return;
        }
        if (h > 5 || !(h == 5 ? w(kPressed) & 0x10 : w(kHeld) & kMask[h])) continue;
        if (h == 5) sound(0x20);
        const auto p = rec(e.partner);
        b(0x13FE) = p.room;
        setw(0x13E4, (p.x.get() << 4) & 0xFF80);
        setw(0x13E6, p.y.get() << 4);
        b(0x13E3) = u8((b(0x13E3) & 0x7F) | ((w(kPFlags) & 2) ? 0 : 0x80) | (h == 1 ? 0x40 : 0));
        b(0x1398) |= 0x10;
        return;
    }
}

// ----------------------------------------------------------------- loading --

void GameSession::preload_enemy_tiles() {
    setw(0x1396, 0x14B);
    for (unsigned a = 0x1400; a < 0x1430; ++a) b(a) = 0;
    auto load = [&](unsigned var, unsigned tiles, std::uint32_t src) {
        if (w(var)) return;
        const u16 base = u16(w(0x1396) - tiles);
        if (base < 0x96) return;
        setw(0x1396, base);
        setw(var, base);
        copy_rom(src, 0x2000 + base * 16u, tiles * 16);
    };
    for (unsigned rec = w(0x13C6); list8(rec + 1) == 0; rec += 16) {
        switch (list8(rec + 2) & 0x7F) {
            case 1: load(0x1410, 0x24, 0x76420); break;
            case 2: load(0x1400, 0x09, 0x76F60); break;
            case 3: load(0x1404, 0x12, 0x771A0); break;
            case 4: case 36: load(0x1416, 0x24, 0x76660); break;
            case 5: case 31: load(0x1412, 0x24, 0x77340); load(0x140A, 0x10, 0x711A0); break;
            case 6: case 32: load(0x1414, 0x24, 0x76D20); load(0x140A, 0x10, 0x711A0); break;
            case 7: load(0x1422, 0x08, 0x78FC0); break;
            case 10: case 11: case 12: case 13: case 15: load(0x1428, 0x20, 0x78C60); break;
            case 22: load(0x1420, 0x18, 0x79040); break;
            case 23: load(0x1424, 0x08, 0x772C0); break;
            case 24: load(0x1402, 0x09, 0x78F30); break;
            case 25: load(0x142A, 0x0C, 0x791C0); break;
            case 26: load(0x1408, 0x1B, 0x76FF0); break;
            case 27: load(0x142C, 0x10, 0x79280); break;
            case 29: load(0x142E, 0x10, 0x79382); break;
            case 30: load(0x1418, 0x24, 0x76AE0); break;
            case 37: load(0x141C, 0x24, 0x77580); load(0x141E, 0x10, 0x77A00); break;
            case 41: case 42:                                     // DAEE: timer object
                if (const unsigned di = find_slot(0x300, 6, 0x20)) {
                    setw(di, 0x0935);
                    if ((list8(rec + 2) & 0x7F) == 42) b(di + 0x1E) = 1;
                }
                break;
            default: break;
        }
    }
}

// 1426
void GameSession::load_tiles() {
    std::fill_n(ram_.begin() + 0x2000, 0x2000, u8(0));
    copy_sprite_tiles();
    animated_tiles(true, true, false);
    pick_animation();
    animated_tiles(false, false, true);
}

// 1426 after the pause menu: the sprite and HUD tiles again (turned on turned stages), the
// animated icons and held item (6274, 62E1), the player's animation and tiles (5CBC, 5DA6).
void GameSession::reload_sprite_tiles() {
    copy_sprite_tiles();
    animated_tiles(true, true, false);
    pick_animation();
    animated_tiles(false, false, true);
}

void GameSession::copy_sprite_tiles() {
    struct Copy { std::uint32_t src; u16 dest, words; };
    static constexpr Copy kCopies[] = {
        {0x2E9DF, 0x34B0, 0x400}, {0x761E0, 0x3860, 0x120}, {0x70080, 0x3E30, 0x48}, {0x70110, 0x3AA0, 0x48},
        {0x78C20, 0x3820, 0x20},  {0x78B20, 0x3720, 0x80},  {0x78E60, 0x3DA0, 0x48}, {0x78EF0, 0x3D60, 0x20},
        {0x78B00, 0x3D40, 0x10},  {0x21840, 0x3F00, 0x80},  {0x761A0, 0x3EC0, 0x20},
    };
    for (auto& c : kCopies) copy_rom(c.src, c.dest, c.words * 2u);
    if (vertical()) turn_tiles(0x14B, 0x200 - 0x14B);
}

// Turn 8x8 tiles by 90 degrees: source column k becomes row k, source row 0 its rightmost pixel.
void GameSession::turn_tiles(unsigned first, unsigned count) {
    for (unsigned n = first; n < first + count; ++n) {
        const unsigned a = 0x2000 + n * 16;
        std::array<u8, 16> out{};
        for (unsigned row = 0; row < 8; ++row)
            for (unsigned col = 0; col < 8; ++col)
                for (unsigned plane = 0; plane < 2; ++plane)
                    out[col * 2 + plane] |= u8(((ram_[a + row * 2 + plane] >> (7 - col)) & 1) << row);
        std::copy(out.begin(), out.end(), ram_.begin() + a);
    }
}

void GameSession::animated_tiles(bool icons, bool held, bool player) {
    const u16 t = w(kFrame);
    const unsigned set = vertical() ? 2 : 0;
    if (icons) copy_rom(0x70000u + rom_.u16(0x4626F + set) + (((t >> 4) & 7) << 8), 0x3B30, 0x100);
    if (held) {
        unsigned e = 0;
        while (e < 7 && rom_.u8(0x462B1 + e * 6) != b(0x3DE)) ++e;
        copy_rom(0x70000u + rom_.u16(0x462B1 + e * 6 + 2 + set) + (((t >> 3) & 7) << 8), 0x3C30, 0x100);
    }
    if (player) copy_rom(0x20000u + u16(rom_.u16(0x80000 + 2u * w(0x139A)) + w(0x139C)), 0x3F00, 0x100);
}

// 1C68 / 42F9 / 46D5
void GameSession::load_maps() {
    const Stage& st = (*stages_)[stage_index_];
    const Bytes tiles = st.tiles(rom_);
    std::copy_n(tiles.begin(), std::min<std::size_t>(tiles.size(), 0x2000), ram_.begin() + 0x2000);
    const auto* pal = reinterpret_cast<const u8*>(&st.header.palette);
    for (unsigned i = 0; i < 16; ++i) {
        // 3-bit shades; colour 0 of the transparent palettes 4-7 reads back as 0.
        palettes_[i] = u8(pal[i] & ((i & 8) && !(i & 1) ? 0x70 : 0x77));
    }
    collision_ = CollisionMap::build(rom_, st, *room_);
    std::copy(collision_.data().begin(), collision_.data().end(), ram_.begin() + 0xC80);
    b(0x12F6) = u8(room_->width);
    b(0x12F7) = u8(room_->height);
    draw_room_maps();
    if (vertical()) turn_tiles(0, 0x14B);                         // 2555
}

// Screen 1's background picture and screen 2's view of the room, turned on turned stages.
void GameSession::draw_room_maps() {
    const Stage& st = (*stages_)[stage_index_];
    const Room bg = background_screen(rom_, stage_index_);
    auto bg_word = [&](int tx, int ty) { return st.metatile(rom_, bg.cell(tx >> 2, ty >> 2)).at(tx & 3, ty & 3).raw; };
    if (vertical()) {                                             // 474B: rows become columns, right to left
        for (int ty = 0; ty < 26; ++ty)
            for (int tx = 0; tx < 18; ++tx) setw(0x800 + tx * 64u + (0x1B - ty) * 2u, turned(bg_word(tx, ty)));
    } else {
        for (int ty = 0; ty < 18; ++ty)
            for (int tx = 0; tx < 32; ++tx) setw(0x800 + ty * 64u + tx * 2u, bg_word(tx, ty));
    }
    refresh_map2();
}

// The original streams one row or column per VBlank; the visible window is the same.
void GameSession::refresh_map2() {
    const Stage& st = (*stages_)[stage_index_];
    const bool up = vertical();
    const int cx = sw(0x13A0) >> 7, cy = w(0x13A2) >> 7;
    for (int ty = cy; ty < cy + 19; ++ty)
        for (int tx = cx; tx < cx + 29; ++tx) {
            const int rx = up ? ty : tx, ry = up ? room_->height * 32 - 1 - tx : ty;
            u16 word = 0;
            if (rx >= 0 && ry >= 0 && rx < room_->width * 32 && ry < room_->height * 32)
                word = st.metatile(rom_, room_->cell(rx >> 2, ry >> 2)).at(rx & 3, ry & 3).raw;
            setw(0x1800 + (ty & 31) * 64u + unsigned(tx & 31) * 2u, up ? turned(word) : word);
        }
}

// D6AE, kinds 0 (screen palettes, blanked first) and 1 (sprite palettes)
void GameSession::fade_start(u16 ax, u16 dx) {
    if (b(0x1385) & 3) return;
    const unsigned di = find_slot(0x300, 6, 0x20);
    if (!di) return;
    clear_slot(di);
    setw(di + 0x1A, ax - 1);
    setw(di + 0x18, dx);
    setw(di, 0x093B);
    const unsigned base = (dx & 1) ? 16 : 0;
    for (unsigned i = 0; i < 8; ++i) {
        b(di + (i < 7 ? 2 + 2 * i : 0x12)) = palettes_[base + 2 * i];
        b(di + (i < 7 ? 3 + 2 * i : 0x13)) = palettes_[base + 2 * i + 1];
        palettes_[base + 2 * i] = palettes_[base + 2 * i + 1] = 0;
    }
    b(0x1385) |= (dx & 1) ? 2 : 1;
}

// D84F
void GameSession::fade_update(unsigned di) {
    b(di + 1) |= 2;
    addw(di + 0x1C, 1);
    const unsigned base = (w(di + 0x18) & 1) ? 16 : 0;
    const bool done = w(di + 0x1C) > u16(w(di + 0x1A) << 3);
    if ((w(di + 0x1C) & w(di + 0x1A)) == 0) {
        // In world 5 the HBlank handler runs on every line and the main loop is late: D75A writes
        // the eight palette words from line 1 on, about three every four lines (runtime fit).
        if ((b(0x13FF) >> 4) == 5 && !vertical()) {
            fade_shown_ = palettes_;
            fade_lines_ = 1;
            for (unsigned i = 0; i < 16; ++i) fade_line_[base + i] = u8(1 + 3 * (i >> 1) / 4);
        }
        for (unsigned i = 0; i < 16; ++i) {
            const u8 want = b(di + (i < 14 ? 2 + i : 0x12 + (i - 14)));
            u8& cur = palettes_[base + i];
            if ((cur & 0xF) < (want & 0xF)) cur += 0x01;
            if ((cur >> 4) < (want >> 4)) cur += 0x10;
        }
    }
    if (!done) return;
    for (unsigned i = 0; i < 16; ++i) palettes_[base + i] = b(di + (i < 14 ? 2 + i : 0x12 + (i - 14)));
    b(0x1385) &= 0xFC;
    b(di) = 0;
}

void GameSession::checkpoint_backup() {
    for (unsigned i = 0; i < 10; ++i) b(0x13EA + i) = b(0x13D0 + i);
    b(0x13F4) = b(0x13E8);
    b(0x13F5) = b(0x13E9);
    setw(0x13F8, w(0x13DA));
    setw(0x13FA, w(0x13DC));
    b(0x13FC) = b(0x13DE);
    b(0x13F6) = b(0x13E0);
    b(0x13F7) = b(0x13E1);
    b(0x13E3) = u8((b(0x13E3) & 0xF8) | (b(0x1398) & 0x87));
}

// 0FAF, the pause menu's fifth item: play turned (or upright again).  1C68 sets the room up again
// (4A60: camera reset, room size) and redraws the maps; 4230 turns tiles 0-0x1C8 (426A turns them
// back); C370 blanks the HUD strip.
void GameSession::switch_orientation() {
    const bool up = !vertical();
    b(0x1398) = u8(up ? b(0x1398) | 1 : b(0x1398) & ~1);
    for (unsigned a = 0x13A0; a < 0x13A8; ++a) b(a) = 0;
    b(0x13B0) = b(0x13B1) = 0;
    b(0x13B2) = u8(room_->height << 4);
    b(0x13B3) = u8(room_->width << 4);
    setw(0x13AE, 0x400);
    setw(0x13AC, 0x400);
    camera(true);
    draw_room_maps();
    turn_tiles(0, 0x1C9);
    if (!up) { turn_tiles(0, 0x1C9); turn_tiles(0, 0x1C9); }   // three quarter turns undo one
    hud_clear();
}

// State 6: back to the checkpoint (B11A), the world's music (1C4B); state 4 reloads the room.
void GameSession::restart_room() {
    checkpoint_restore();
    b(0x1398) &= u8(~0x40);
    sound(rom_.u16(kMusicTable + 2u * (b(0x13FF) >> 4)));
}

void GameSession::checkpoint_restore() {
    for (unsigned i = 0; i < 10; ++i) b(0x13D0 + i) = b(0x13EA + i);
    b(0x13E8) = b(0x13F4);
    b(0x13E9) = b(0x13F5);
    setw(0x13DA, w(0x13F8));
    setw(0x13DC, w(0x13FA));
    b(0x13DE) = b(0x13DF) = b(0x13FC);
    b(0x13E0) = b(0x13F6);
    b(0x13E1) = b(0x13F7);
}

void GameSession::rebase_room(const GameSession& from) {
    // Copies share the stages, so room_ already points at the right room; a session built on
    // its own (other stages) looks the room up by its place in the list.
    if (stages_ == from.stages_) return;
    room_ = nullptr;
    for (std::size_t i = 0; i < from.stages_->size() && i < stages_->size(); ++i)
        for (std::size_t j = 0; j < (*from.stages_)[i].rooms.size() && j < (*stages_)[i].rooms.size(); ++j)
            if (&(*from.stages_)[i].rooms[j] == from.room_) {
                room_ = &(*stages_)[i].rooms[j];
                return;
            }
}

bool GameSession::start_stage(int index) {
    if (index < 0 || index >= int(stages_->size())) return false;
    stage_index_ = index;
    const Stage& st = (*stages_)[index];
    const u16 scratch = w(fmt::ram::Scratch);
    ram_.fill(0);
    setw(fmt::ram::Scratch, scratch);
    // The museum's selection.  A new game starts 1-1 without the museum; the original then keeps
    // the last selection of this session there.
    b(fmt::ram::World) = u8(index / 6);
    b(fmt::ram::Vision) = u8(index % 6);
    setw(0x13FE, st.id() | 1);
    setw(0x12D8, st.id() | 1);
    if (is_vertical(rom_, index)) b(0x1398) = b(0x1399) = 1;      // 2443
    b(0x13E3) = b(0x1398);
    setw(0x13D6, 2);                                              // AF67
    setw(0x13D8, 0xFFFF);
    for (unsigned a : {0x14B0u, 0x14B4u}) {                       // AD39: best times 270,000 frames
        setw(a, 0x0004);
        setw(a + 2, 0x1EB0);
    }
    b(0x13E0) = 3;
    b(0x13E1) = 3;
    checkpoint_backup();
    setw(0x13C4, rom_.u16(fmt::kPlacementSegments + 2 * st.world()));
    const u16 lookup = rom_.u16(fmt::kPlacementLookup + 2 * st.world());
    const u16 rooms = rom_.u16(0x80000 + lookup + 2 * st.stage());
    setw(0x13C6, rom_.u16(0x80000 + rooms + 2));
    setw(0x13E4, list16(w(0x13C6) - 4u) << 4);
    setw(0x13E6, list16(w(0x13C6) - 2u) << 4);
    setw(0x13C2, rom_.u16(fmt::kExitTable + 2 * (((st.world() - 1) << 3) | st.stage())));
    set_entry_facing();
    sound_.stop_all();
    sound(rom_.u16(kMusicTable + 2 * st.world()));
    skipped_ = 0;
    rng_.state = 0x01FF;                                              // 2A68
    death_timer_ = 0;
    load_room();
    return true;
}

void GameSession::set_entry_facing() {
    const Stage& st = (*stages_)[stage_index_];
    b(0x13E3) &= 0x7F;
    if ((rom_.u8(kEntryFacingTable + st.world()) >> st.stage()) & 1) b(0x13E3) |= 0x80;
}

void GameSession::warp(int room, int x, int y) {
    set_entry_facing();
    b(0x13FE) = u8(room);
    setw(0x13E4, unsigned(x) << 4);
    setw(0x13E6, unsigned(y) << 4);
    load_room();
}

// 24BA - 2595
void GameSession::load_room() {
    const Stage& st = (*stages_)[stage_index_];
    const int number = b(0x13FE);
    const Room* room = st.room(number);
    if (!room) throw FormatError("stage " + std::to_string(stage_index_) + " has no room " + std::to_string(number));
    room_ = room;
    setw(0x12D8, w(0x13FE));
    const u16 lookup = rom_.u16(fmt::kPlacementLookup + 2 * st.world());
    const u16 rooms = rom_.u16(0x80000 + lookup + 2 * st.stage());
    setw(0x13C6, rom_.u16(0x80000 + rooms + 2u * number));

    for (unsigned di = 0x300; di <= 0x7E0; di += 0x20) clear_slot(di);
    setw(kPlayer, 0x0101);
    b(kPlayer + 0xA) = b(kPlayer + 0xB) = 0xC0;
    b(kPlayer + 9) = 1;
    setw(kPFlags, (b(0x13E3) & 0x80) ? 1 : 2);
    setw(kPlayer + 0x10, 0x0404);
    if (b(0x13E3) & 0x40) {                                       // entered downwards: AC30 holds the climb state
        setw(kPState, w(kPState) | 4);
        setw(0x400, 0x0836);
        setw(0x41C, 6);
        setw(kPlayer + 0x10, 0);
    }
    b(0x13E3) &= 0x3F;
    setw(0x3C2, w(0x13E4));
    setw(0x3C4, w(0x13E6));

    load_tiles();
    for (unsigned a = 0x13C8; a < 0x13D0; ++a) b(a) = 0;
    preload_enemy_tiles();
    static constexpr u16 kSpritePalettes[8] = {0x7000, 0x4200, 0x5427, 0x5420, 0x6410, 0x7400, 0x6200, 0x6400};
    for (int i = 0; i < 8; ++i) {                                 // 13BA
        palettes_[16 + 2 * i] = u8(kSpritePalettes[i]);
        palettes_[17 + 2 * i] = u8(kSpritePalettes[i] >> 8);
    }
    window_top_ = 0;
    window_right_ = 0xE0;
    b(0x13B0) = b(0x13B1) = 0;                                    // 4A60: the room's size in 16-px rows
    b(0x13B2) = u8(room_->height << 4);
    b(0x13B3) = u8(room_->width << 4);
    setw(0x13AE, 0x400);
    setw(0x13AC, 0x400);
    camera(true);
    load_maps();
    b(0x1398) &= 7;
    hud_setup();
    setw(kSpritePtr, kSpriteList);
    b(0x1385) = 0;
    fade_start(4, 0);
    if ((b(0x13FF) >> 4) == 5)                                    // D892: world 5 wave effect
        if (const unsigned di = find_slot(0x300, 6, 0x20)) setw(di, 0x093A);
}

// ------------------------------------------------------------- death effect --

// 3EE5 waits (HLT) for the next interrupt before its first step: the raster chain's next line
// compare after the gameplay loop (0450: 55; 050D: 135), else VBlank (runtime).
int GameSession::death_wake_line() const {
    if (vertical()) return kLcdHeight;
    switch (b(0x13FF) >> 4) {
        case 1: case 4: case 5: return 55;
        case 2: case 3: return 135;
        default: return kLcdHeight;
    }
}

// 3F18: scatter 12 random map words 0x11D3 over screen 2 and fade sprite palettes.
// One frame of 3F18 (frame death_timer_ - 1): the sprite palettes step every 16 frames, and 12
// random screen 2 cells are blanked (2BA3, values over 0x3FF drawn again).
void GameSession::death_scatter() {
    // Frame death_timer_ - 1 of the effect.  With a late first wake (death_slip_) its first
    // iteration fades the palettes in the detection frame but blanks the cells after VBlank,
    // missing it, so every later iteration comes a frame later.
    const int frame = death_timer_++ - 1;
    const bool mid = frame == 0 && !death_slip_;                 // iteration 0 drawn mid-frame
    const int bp = death_slip_ ? frame - 1 : frame;
    const bool fade = bp < 0 || (!(death_slip_ && bp == 0) && (bp & 0xF) == 0);
    if (fade) {
        for (int i = 16; i < 32; ++i) {
            u8& p = palettes_[i];
            u8 lo = p & 0xF, hi = p >> 4;
            if (lo > 0) --lo;
            if (hi > 0) --hi;
            p = u8((hi << 4) | lo);
        }
    }
    if (bp < 0) return;
    // The loop starts at VBlank (line 144; the first frame at the interrupt after the gameplay
    // loop, death_wake_line) and each draw costs about 39.3 cycles, each write 7 more (runtime).
    // A cell written while the frame is drawn shows its old tile on the lines already drawn.
    const double start = mid ? death_wake_line() * 256 + 113 : 144 * 256 + 235;
    const double base = mid ? 591 : fade ? 606 : 16;
    death_patch_count_ = 0;
    int calls = 0;
    for (int i = 0; i < 12; ++i) {
        u16 v;
        do { v = u16(rng_.next() - 1); ++calls; } while (v >= 0x400);
        const unsigned addr = 0x1800 + v * 2u;
        const int pos = int(start + base + 39.3 * (calls - 1) + 7 * i);
        int line = pos / 256;
        if (!mid) line = line >= kLcdTotalLines ? line - kLcdTotalLines : (line >= kLcdHeight ? -1 : kLcdHeight);
        if (line >= 0 && death_patch_count_ < int(death_patches_.size()))
            death_patches_[std::size_t(death_patch_count_++)] = {u16(addr), w(addr), u8(std::min(line, kLcdHeight - 1))};
        setw(addr, 0x11D3);
    }
}

// ------------------------------------------------------------------- frame --

// 03F0: sprite tile streaming by frame counter, then the sound tick
void GameSession::vblank() {
    stream_tiles();
    sound_.tick();
}

void GameSession::stream_tiles() {
    const u16 t = w(kFrame);
    if (t & 1) animated_tiles(false, false, true);
    else if (t & 2) {
        animated_tiles(true, false, false);
        if (b(0x13FF) == 0x36) copy_rom(0x70000u + (t & 0x30) + (vertical() ? 0x40 : 0), 0x28E0, 16);   // 6338: stage 3-6
    }
    else animated_tiles(false, true, false);
}

GameSession::Event GameSession::frame(std::uint16_t held, std::uint16_t pressed) {
    death_patch_count_ = 0;
    fade_lines_ = 0;
    fade_line_.fill(0);
    shown_cam_ = w(0x13A0);
    // 3EE5: the death effect, 97 frames, then state 13.  Its VBlank handler leaves the scroll
    // registers alone.
    if (death_timer_ > 0) {
        sound_.tick();
        if (death_timer_ > kDeathFrames + (death_slip_ ? 1 : 0)) {
            death_timer_ = 0;
            return s8(b(0x13E1)) < 0 ? Event::GameOver : Event::LostLife;
        }
        death_scatter();
        return Event::None;
    }
    shown_scroll_x_ = u8(w(0x13A0) >> 4);
    shown_scroll_y_ = u8(w(0x13A2) >> 4);

    setw(kHeld, remap(held));
    setw(kPressed, remap(pressed));
    setw(kSpritePtr, kSpriteList);

    if ((w(kFrame) & 0x1F) == 0 && b(0x13DF) != b(0x13DE)) {      // C6F6
        if (b(0x13DF) < b(0x13DE)) ++b(0x13DF);
        hud_count(b(0x13DF));
    }
    hud_heart_sprites();
    // The VBlank handler streams tiles with the counter before this frame's increment; its copies
    // show from this frame on.
    vblank();
    addw(kFrame, 1);
    update_objects();
    interactions();
    camera_bias();
    camera(false);
    const unsigned drawn_before = w(kSpritePtr);
    draw_objects();
    if (wide_margin_ >= 0) collect_wide_sprites(drawn_before);
    spawn_scan();
    exit_scan();
    sprite(0x2D4B, 0xF8, 0x88);
    refresh_map2();

    if (b(0x1398) & 0x10) {
        checkpoint_backup();
        if (!defer_room_change_) load_room();
        return Event::RoomChange;
    }
    if (b(0x1398) & 0x20) return Event::StageClear;
    if (b(0x13E0) == 0 && b(0x3D9) < 0x3C) {                      // 2B7F: death -> death effect
        sound_.stop_all();
        --b(0x13E1);                                              // 2762
        b(0x13E0) = 3;
        b(0x13F5) = b(0x13E9);
        b(0x13F6) = b(0x13E0);
        b(0x13F7) = b(0x13E1);
        copy_rom(0x22440, 0x3F00, 0x100);                         // 4EE6: the player's death pose
        rng_.state = u16((w(kFrame) & 0x7FFE) + 1);                // 3F05
        death_timer_ = 1;                                         // its first frame is this one
        death_slip_ = death_wake_line() >= 135;
        fade_shown_ = palettes_;                                  // its first fade step comes at
        fade_lines_ = std::min(death_wake_line() + 1, kLcdHeight); // the next interrupt
        death_scatter();
        return Event::None;
    }
    return Event::None;
}

// BFD6.  Bits 1-2 of 0x1398 choose the button layout set in the pause menu.
GameSession::u16 GameSession::remap(u16 raw) const {
    static constexpr u8 kLayout[8] = {0, 1, 2, 1, 0, 5, 2, 5};
    const unsigned layout = kLayout[b(0x1398) & 7];
    if (layout == 0) return raw;
    if (layout == 2)
        return u16((raw & 0x2F0) | (raw & fmt::input::B ? fmt::input::A : 0) | (raw & fmt::input::A ? fmt::input::B : 0));
    u16 out = raw & fmt::input::Start;
    if (raw & fmt::input::YUp) out |= fmt::input::Left;
    if (raw & fmt::input::YDown) out |= fmt::input::Right;
    if (raw & fmt::input::YRight) out |= fmt::input::Up;
    if (raw & fmt::input::YLeft) out |= fmt::input::Down;
    const bool vert = raw & (fmt::input::Up | fmt::input::Down), side = raw & (fmt::input::Left | fmt::input::Right);
    if (layout == 1 ? vert : side) out |= fmt::input::A;
    if (layout == 1 ? side : vert) out |= fmt::input::B;
    return out;
}

std::uint16_t GameSession::console_buttons(std::uint16_t wanted) const {
    if (!vertical()) return wanted;
    u16 out = wanted & fmt::input::Start;
    if (wanted & fmt::input::Left) out |= fmt::input::YUp;
    if (wanted & fmt::input::Right) out |= fmt::input::YDown;
    if (wanted & fmt::input::Up) out |= fmt::input::YRight;
    if (wanted & fmt::input::Down) out |= fmt::input::YLeft;
    if (wanted & fmt::input::A) out |= fmt::input::Down;
    if (wanted & fmt::input::B) out |= fmt::input::Right;
    return out;
}

void GameSession::room_pixel(int x, int y, int& room_x, int& room_y) const {
    const int cx = sw(0x13A0) >> 4, cy = w(0x13A2) >> 4;
    room_x = vertical() ? y + cy : x + cx;
    room_y = vertical() ? room_->height * 256 - 1 - (x + cx) : y + cy;
}

void GameSession::lcd_pixel(int room_x, int room_y, int& x, int& y) const {
    const int cx = sw(0x13A0) >> 4, cy = w(0x13A2) >> 4;
    x = vertical() ? room_->height * 256 - room_y - cx : room_x - cx;
    y = vertical() ? room_x - cy : room_y - cy;
}

VideoRegs GameSession::video() const {
    VideoRegs r;
    r.palettes = palettes_;
    const bool up = vertical();
    for (auto* win : {r.scr2_window, r.sprite_window}) {          // 1CD6
        win[0] = up ? 0x10 : 0;
        win[1] = window_top_;
        win[2] = window_right_;
        win[3] = up ? 0x8F : 0x87;
    }
    r.sprite_count = std::min(128, (int(w(kSpritePtr)) - int(kSpriteList)) / 4);
    r.map_patch_count = death_patch_count_;
    r.early_palette_lines = fade_lines_;
    r.early_palettes = fade_shown_;
    r.early_palette_line = fade_line_;
    for (int i = 0; i < death_patch_count_; ++i) r.map_patches[std::size_t(i)] = death_patches_[std::size_t(i)];
    // 03BF writes the scroll at VBlank from the camera the previous frame left: the picture shows
    // the camera as it was before this frame's update (runtime).
    r.scroll2_x = present_current_ ? u8(w(0x13A0) >> 4) : shown_scroll_x_;
    r.scroll2_y = present_current_ ? u8(w(0x13A2) >> 4) : shown_scroll_y_;
    // Line-compare chains 0450 / 050D: the new scroll takes effect one line after the compare.
    const u16 cam = w(0x13A0), t = w(kFrame);                     // the bands use this frame's camera
    const u16 shown_cam = present_current_ ? cam : shown_cam_;
    const int world = b(0x13FF) >> 4;
    for (int y = 0; y < kLcdHeight; ++y) {
        const int line = y - 1;
        unsigned s = 0;
        if (up)                                                   // no raster interrupts (0311)
            s = 0;
        else if (world == 1 || world == 4)
            // 0450 runs at line 31 before the loop has moved the camera (the counter already
            // has): the top band shows last frame's camera (runtime).
            s = line < 0 ? 0 : line < 31 ? u16((shown_cam >> 1) + t) >> 3
                : line < 55 ? u16((cam >> 1) + t) >> 4
                : line < 135 ? cam >> 6 : 0;
        else if (world == 5) {                                    // D8B9 on every line: the wave from 0x46,
            if (line >= 0 && line < 0x87) {                       // 0 from 0x87 (also on line 0, written at 158)
                s = cam >> 6;
                if (line >= 0x46)
                    s += u16(sine((unsigned(line) * 8u + t) & 0x7F) >> (line < 0x4C ? 5 : line < 0x50 ? 4 : 3));
            }
        } else if (world != 6)                                    // 050D at line 0, before the loop
            s = line < 0 || line >= 135 ? 0 : shown_cam >> 6;    // has moved the camera

        r.scroll1_x[y] = u8(s);
    }
    return r;
}


void GameSession::door_wipe_start() {
    for (unsigned a = 0x3D30; a < 0x3D40; ++a) b(a) = 0;
}

// The VBlank handlers of state 5's wipes (picked by 0x138E & 3: 3726, 33A9, 3011, 2C37) cover the
// screen 1 map with the blank tile 0x1D3, from the tile 16 pixels up and left of the camera.
void GameSession::door_wipe(int kind, int bp) {
    const unsigned col = (((w(0x13A0) >> 4) - 16u) & 0xFF) >> 3;
    const unsigned row = (((w(0x13A2) >> 4) - 16u) & 0xFF) >> 3;
    auto put = [&](unsigned r, unsigned c) { setw(0x1800 + (r & 31) * 64u + (c & 31) * 2u, 0x11D3); };
    const unsigned t = unsigned(bp);
    switch (kind) {
        case 0:                                    // 36DB: one anti-diagonal more each frame
            for (unsigned k = 0; k <= (t & 0x3F); ++k) put(row + k, col + (t & 0x3F) - k);
            break;
        case 1:                                    // 3341: a row each frame, every other tile at first
            for (unsigned c = 0; c < 32; c += t <= 0x15 ? 2 : 1) put(row + t, c);
            break;
        case 2:                                    // 2F67: columns rightwards on every other row,
            if (t <= 0x20)                         // then leftwards on 24 rows
                for (unsigned k = 0; k < 12; ++k) put(row + (t & 1) + 2 * k, col + t);
            else
                for (unsigned k = 0; k < 24; ++k) put(row + (t & 1) + k, col - t);
            break;
        default:                                   // 2BE4: the column bp right on even rows,
            for (unsigned k = 0; k < 32; ++k)      // bp left on odd ones
                put(row + k, k & 1 ? col - t : col + t);
            break;
    }
}

}  // namespace mmr
