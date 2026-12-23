// Stage / room data model, the collision builder and the camera bias layer.
#pragma once

#include <optional>
#include <vector>

#include "../formats/stage.hpp"
#include "rom.hpp"

namespace mmr {

constexpr std::uint16_t stage_id(int world, int stage, int room = 1) {
    return std::uint16_t((world << 12) | (stage << 8) | room);
}

struct Room {
    std::uint32_t addr = 0;
    int number = 0;                         // 1-based slot = room nibble of the stage ID
    int width = 0, height = 0;              // in 256x256 screens
    Bytes cells;                            // width*height*64 metatile indices
    std::optional<std::uint32_t> layer;     // camera-bias layer, same shape

    /// Metatile index at 32-px cell coordinates.
    std::uint8_t cell(int cx, int cy) const {
        const int s = (cy >> 3) * width + (cx >> 3);
        return cells.at(std::size_t(s) * fmt::kScreenCells + (cy & 7) * 8 + (cx & 7));
    }
    int pixel_width() const { return width * 256; }
    int pixel_height() const { return height * 256; }
};

struct Stage {
    int index = 0;                          // 0-35
    std::uint32_t record_addr = 0;
    fmt::StageRecordHead record{};
    std::uint32_t header_addr = 0;
    fmt::StageHeader header{};
    std::uint32_t layer_list = 0;           // per-room far pointer list (9000:01E0[i])
    std::vector<Room> rooms;

    int world() const { return index / 6 + 1; }
    int stage() const { return index % 6 + 1; }
    std::uint16_t id() const { return stage_id(world(), stage(), 0); }
    std::uint32_t tiles_addr() const { return fmt::lin(record.segment, record.tiles_offset); }
    std::uint32_t metatile_addr() const { return header_addr + sizeof(fmt::StageHeader); }
    const Room* room(int number) const {
        for (auto& r : rooms) if (r.number == number) return &r;
        return nullptr;
    }

    fmt::Metatile metatile(const Rom& rom, int index) const {
        return rom.get<fmt::Metatile>(metatile_addr() + std::uint32_t(index) * sizeof(fmt::Metatile));
    }
    fmt::TileClass tile_class(unsigned tile, std::uint16_t sid) const;
    /// Unpacked tile set (RAM 0x2000 = tile 0).
    Bytes tiles(const Rom& rom) const;
    /// Highest metatile used by any room or the background map, plus 1.
    int metatile_count(const Rom& rom) const;
    /// Metatile count stored in header byte +1 (includes unused trailing metatiles).
    int stored_metatile_count() const { return header.metatile_count; }
};

/// All 36 stages with their rooms (room-list rules in formats/stage.hpp).
std::vector<Stage> load_stages(const Rom& rom);

/// Per-stage 1x1 background map (screen 1), 9000:0090[i] -> far -> far -> room.
Room background_screen(const Rom& rom, int stage_index);

/// RAM 0xC80 collision map, reconstructed from 4000:4335.
class CollisionMap {
public:
    CollisionMap(int width, int height);
    static CollisionMap build(const Rom& rom, const Stage& st, const Room& room);

    int width() const { return width_; }
    int height() const { return height_; }
    const Bytes& data() const { return data_; }
    /// Class of tile (tx, ty); outside the room counts as solid.
    unsigned tile(int tx, int ty) const;
    void set_tile(int tx, int ty, unsigned v);
    /// Pixel query as 4000:43E5: nonzero blocks movement.
    unsigned query(int x, int y) const { return tile(x >> 3, y >> 3); }
    /// Runtime setter used by gates and blocks (4000:4436 / 445B).
    void fill_rect(int x, int y, int w, int h, unsigned v);

private:
    std::size_t index(int tx, int ty, int& shift) const;
    int width_, height_;
    Bytes data_;
};

/// Camera bias easing (RAM 0x13AE / 0x13AC).
struct CameraBias {
    int a = fmt::kCameraNeutral;
    int b = fmt::kCameraNeutral;
    void step(std::uint8_t layer_byte);
};

/// Layer byte under pixel (x, y); rooms without a layer act as 0x88.
std::uint8_t camera_byte(const Rom& rom, const Room& room, int x, int y);

}  // namespace mmr
