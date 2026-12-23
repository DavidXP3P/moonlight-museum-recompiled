// Runtime object system (4000:056A update, 06D6 interactions, 05AE draw cull).
//
// This manages the 40 RAM slots, provides the three slot allocators, runs the
// per-frame contact flag latch, the enemy motion step (622B), the three
// interaction passes (06D6) with the cached 64x64 reach/handler matrices,
// and the camera culling test (05AE).
//
// Individual per-type update and draw handlers (8000:01EA, 8000:026A) are not
// part of this module; they will be added as each object type is ported.
#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

#include "../formats/objects.hpp"
#include "rom.hpp"

namespace mmr {

/// Write a 16-bit value into a le16 field (RAM-layout helper).
inline void set16(fmt::le16& v, std::uint16_t x) {
    v.b[0] = std::uint8_t(x);
    v.b[1] = std::uint8_t(x >> 8);
}

// ---------------------------------------------------------------------------
// Object system
// ---------------------------------------------------------------------------

class ObjectSystem {
public:
    explicit ObjectSystem(const Rom& rom);

    static constexpr int kSlotCount        = fmt::kSlotCount;          // 40
    static constexpr int kSystemSlots      = fmt::kSystemSlotCount;    // 6
    static constexpr int kPlayerIndex      = 6;                        // 0x3C0
    static constexpr int kBoomerangIndex   = 7;                        // 0x3E0
    static constexpr int kFirstObjectIndex = 8;                        // 0x400

    // ---- slot access --------------------------------------------------------
    fmt::ObjectSlot&       slot(int i)       { return slots_[i]; }
    const fmt::ObjectSlot& slot(int i) const { return slots_[i]; }
    fmt::ObjectSlot&       player()          { return slots_[kPlayerIndex]; }
    const fmt::ObjectSlot& player() const    { return slots_[kPlayerIndex]; }

    // ---- slot predicates ----------------------------------------------------
    static bool is_live(const fmt::ObjectSlot& s)           { return s.active & 1; }
    static bool is_updatable(const fmt::ObjectSlot& s)      { return (s.active & 3) == 1; }
    static bool is_always_visible(const fmt::ObjectSlot& s) { return s.active & 8; }

    // ---- allocation (returns slot index, -1 if full) ------------------------
    int alloc_system();     // B585: indices 0-5
    int alloc_player();     // B53D: first free from index 6-7
    int alloc_up();         // B555: indices 8-39, low to high
    int alloc_down();       // B56D: indices 8-39, high to low

    /// Clear a slot to zero (dead).
    void kill(int i);

    // ---- per-frame contact flag latch (056A tail) ---------------------------
    // After all update handlers have run: low nibble of +0x11 is copied into
    // the low nibble of +0x10, then +0x11's low nibble is cleared.
    void latch_contacts();

    // ---- motion (622B): v += a, pos += v on both axes -----------------------
    static void step_motion(fmt::ObjectSlot& s);

    // ---- interaction (06D6) -------------------------------------------------
    struct Hit {
        int actor;                  // slot index
        int target;                 // slot index
        std::uint16_t handler;      // bank-4 offset from the 64x64 handler matrix
    };

    /// Run all three interaction passes for the given frame counter.
    /// Returns every pair that passes the reach check and has a nonzero handler.
    std::vector<Hit> check_interactions(unsigned frame) const;

    /// Raw matrix lookups (by object type 0-63).
    std::uint16_t interaction_reach(int actor_type, int target_type) const;
    std::uint16_t interaction_handler(int actor_type, int target_type) const;

    // ---- camera culling (05AE) ----------------------------------------------
    /// Visible: live and within -16..+240 px (x), -16..+160 px (y) of the
    /// camera, unless bit 3 of +01 (always visible) is set.
    std::vector<int> visible(int cam_x, int cam_y) const;

    // ---- spawn --------------------------------------------------------------
    /// Set up a slot: type, position, param, link, active bit 0.
    void init_slot(int i, std::uint8_t type, int x, int y,
                   std::uint8_t param = 0, std::uint16_t link = 0);

    // ---- address helpers ----------------------------------------------------
    static constexpr std::uint16_t slot_address(int i) {
        return std::uint16_t(fmt::kFirstSlot + i * 32);
    }
    static constexpr int slot_index(std::uint16_t addr) {
        if (addr < fmt::kFirstSlot || addr > fmt::kLastSlot) return -1;
        int idx = (addr - fmt::kFirstSlot) / 32;
        return (slot_address(idx) == addr) ? idx : -1;
    }

private:
    int find_free(int from, int to, int step) const;
    bool reach_check(int ai, int ti, std::uint16_t reach) const;

    std::array<fmt::ObjectSlot, kSlotCount> slots_{};

    // Cached 64x64 interaction matrices (read from ROM banks 7)
    std::array<std::uint16_t, 64 * 64> reach_{};
    std::array<std::uint16_t, 64 * 64> handlers_{};
};

}  // namespace mmr
