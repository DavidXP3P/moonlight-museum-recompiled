#include "object_system.hpp"

#include <cstdlib>

namespace mmr {

ObjectSystem::ObjectSystem(const Rom& rom) {
    std::memset(slots_.data(), 0, sizeof(slots_));

    for (int a = 0; a < 64; ++a)
        for (int t = 0; t < 64; ++t) {
            int idx = a * 64 + t;
            reach_[idx] = rom.u16(fmt::interaction_cell(fmt::kInteractionReach, a, t));
            handlers_[idx] = rom.u16(fmt::interaction_cell(fmt::kInteractionHandler, a, t));
        }
}

// ---------------------------------------------------------------------------
// Allocation
// ---------------------------------------------------------------------------

int ObjectSystem::find_free(int from, int to, int step) const {
    for (int i = from; step > 0 ? i <= to : i >= to; i += step)
        if (!is_live(slots_[i])) return i;
    return -1;
}

int ObjectSystem::alloc_system() { return find_free(0, kSystemSlots - 1, 1); }

int ObjectSystem::alloc_player() { return find_free(kPlayerIndex, kBoomerangIndex, 1); }

int ObjectSystem::alloc_up() { return find_free(kFirstObjectIndex, kSlotCount - 1, 1); }

int ObjectSystem::alloc_down() { return find_free(kSlotCount - 1, kFirstObjectIndex, -1); }

void ObjectSystem::kill(int i) {
    std::memset(&slots_[i], 0, sizeof(fmt::ObjectSlot));
}

// ---------------------------------------------------------------------------
// Contact flag latch (tail of the update loop at 056A)
// ---------------------------------------------------------------------------

void ObjectSystem::latch_contacts() {
    for (auto& s : slots_) {
        s.scratch_10[0] = (s.scratch_10[0] & 0xF0) | (s.scratch_10[1] & 0x0F);
        s.scratch_10[1] &= 0xF0;
    }
}

// ---------------------------------------------------------------------------
// Motion (622B): v += a, pos += v
// ---------------------------------------------------------------------------

void ObjectSystem::step_motion(fmt::ObjectSlot& s) {
    s.vx = std::int8_t(int(s.vx) + int(s.ax));
    s.vy = std::int8_t(int(s.vy) + int(s.ay));
    set16(s.x, std::uint16_t(int(s.x.get()) + int(s.vx)));
    set16(s.y, std::uint16_t(int(s.y.get()) + int(s.vy)));
}

// ---------------------------------------------------------------------------
// Interactions (06D6)
// ---------------------------------------------------------------------------

std::uint16_t ObjectSystem::interaction_reach(int at, int tt) const {
    if (unsigned(at) >= 64 || unsigned(tt) >= 64) return 0;
    return reach_[at * 64 + tt];
}

std::uint16_t ObjectSystem::interaction_handler(int at, int tt) const {
    if (unsigned(at) >= 64 || unsigned(tt) >= 64) return 0;
    return handlers_[at * 64 + tt];
}

bool ObjectSystem::reach_check(int ai, int ti, std::uint16_t reach) const {
    if (reach == 0xFFFF) return true;
    if (reach == 0) return false;
    int dx = std::abs(int(slots_[ai].x.get()) - int(slots_[ti].x.get()));
    int dy = std::abs(int(slots_[ai].y.get()) - int(slots_[ti].y.get()));
    return (dx + dy) <= int(reach);
}

std::vector<ObjectSystem::Hit>
ObjectSystem::check_interactions(unsigned frame) const {
    std::vector<Hit> hits;

    auto check = [&](int ai, int ti) {
        const auto& a = slots_[ai];
        const auto& t = slots_[ti];
        if (!is_live(a) || !is_live(t)) return;
        int at = a.type & 0x3F, tt = t.type & 0x3F;
        std::uint16_t h = handlers_[at * 64 + tt];
        if (h == 0) return;
        std::uint16_t r = reach_[at * 64 + tt];
        if (reach_check(ai, ti, r))
            hits.push_back({ai, ti, h});
    };

    // Pass 1: player vs every live slot.
    for (int i = 0; i < kSlotCount; ++i) {
        if (i == kPlayerIndex) continue;
        check(kPlayerIndex, i);
    }

    // Pass 2: held object (player +0x16) vs every live slot.
    int held_idx = slot_index(slots_[kPlayerIndex].script.get());
    if (held_idx >= 0 && is_live(slots_[held_idx])) {
        for (int i = 0; i < kSlotCount; ++i) {
            if (i == held_idx || i == kPlayerIndex) continue;
            check(held_idx, i);
        }
    }

    // Pass 3: every 4th slot from 0x3E0 (index 7), rotating with the
    // frame counter, vs all later slots.  This means each object-object
    // pair is tested once every four frames.
    for (int i = kBoomerangIndex + int(frame & 3); i < kSlotCount; i += 4)
        for (int j = i + 1; j < kSlotCount; ++j)
            check(i, j);

    return hits;
}

// ---------------------------------------------------------------------------
// Camera culling (05AE / 063B)
// ---------------------------------------------------------------------------

std::vector<int> ObjectSystem::visible(int cam_x, int cam_y) const {
    std::vector<int> out;
    for (int i = 0; i < kSlotCount; ++i) {
        const auto& s = slots_[i];
        if (!is_live(s)) continue;
        if (is_always_visible(s)) { out.push_back(i); continue; }
        int dx = int(s.x.get()) - cam_x;
        int dy = int(s.y.get()) - cam_y;
        if (dx >= -16 && dx <= 240 && dy >= -16 && dy <= 160)
            out.push_back(i);
    }
    return out;
}

// ---------------------------------------------------------------------------
// Spawn initialisation
// ---------------------------------------------------------------------------

void ObjectSystem::init_slot(int i, std::uint8_t type, int x, int y,
                              std::uint8_t param, std::uint16_t link) {
    auto& s = slots_[i];
    std::memset(&s, 0, sizeof(s));
    s.type = type;
    s.active = 1;
    set16(s.x, std::uint16_t(x));
    set16(s.y, std::uint16_t(y));
    set16(s.param, param);
    set16(s.link, link);
}

}  // namespace mmr
