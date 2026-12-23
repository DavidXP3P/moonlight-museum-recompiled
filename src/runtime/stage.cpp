#include "stage.hpp"

#include <algorithm>
#include <map>

#include "bpe.hpp"

namespace mmr {

namespace {

constexpr std::uint16_t kStageSegments[] = {0x9000, 0xA000, 0xB000, 0xC000, 0xD000, 0xE000};

bool is_stage_segment(std::uint16_t s) {
    return std::find(std::begin(kStageSegments), std::end(kStageSegments), s) != std::end(kStageSegments);
}

Room read_room(const Rom& rom, std::uint32_t a, int number) {
    Room r;
    r.addr = a;
    r.number = number;
    const auto h = rom.get<fmt::RoomHeader>(a);
    r.width = h.width_screens;
    r.height = h.height_screens;
    auto cells = rom.slice(a + 2, std::size_t(r.width) * r.height * fmt::kScreenCells);
    r.cells.assign(cells.begin(), cells.end());
    return r;
}

}  // namespace

fmt::TileClass Stage::tile_class(unsigned tile, std::uint16_t sid) const {
    if (tile < header.solid_first) return fmt::TileClass::Passable;
    if (tile < unsigned(header.solid_first) + header.solid_count) return fmt::TileClass::Solid;
    const unsigned ws = sid >> 8;
    return (ws == 0x61 || ws == 0x64) ? fmt::TileClass::Lethal : fmt::TileClass::Hurt;
}

Bytes Stage::tiles(const Rom& rom) const { return bpe::decode(rom.bytes(), tiles_addr()).data; }

int Stage::metatile_count(const Rom& rom) const {
    int hi = -1;
    for (auto& r : rooms)
        for (auto c : r.cells) hi = std::max(hi, int(c));
    for (auto c : background_screen(rom, index).cells) hi = std::max(hi, int(c));
    return hi + 1;
}

std::vector<Stage> load_stages(const Rom& rom) {
    std::vector<Stage> out;
    for (int i = 0; i < fmt::kStageCount; ++i) {
        Stage st;
        st.index = i;
        st.record_addr = rom.far(fmt::kStageTable + 4 * i);
        st.record = rom.get<fmt::StageRecordHead>(st.record_addr);
        st.header_addr = fmt::lin(st.record.segment, st.record.header_offset);
        st.header = rom.get<fmt::StageHeader>(st.header_addr);
        st.layer_list = rom.far(fmt::kLayerTable + 4 * i);

        // Room slots: FFFF:FFFF is an empty slot; the list ends at the first
        // entry that is neither a room pointer nor an empty slot.
        const std::uint32_t list = st.record_addr + sizeof(fmt::StageRecordHead);
        for (int slot = 0; slot < fmt::kMaxRoomSlots; ++slot) {
            const auto fp = rom.get<fmt::FarPtr>(list + 4 * slot);
            if (fp.empty()) continue;
            if (!is_stage_segment(fp.segment)) break;
            const std::uint32_t x = fp.linear();
            if (rom.u8(x) > 16 || rom.u8(x + 1) > 16) break;
            Room r = read_room(rom, x, slot + 1);
            const std::uint32_t la = st.layer_list + 4 * slot;
            if (rom.u16(la + 2) != 0xFFFF) r.layer = rom.far(la);
            st.rooms.push_back(std::move(r));
        }
        out.push_back(std::move(st));
    }
    return out;
}

Room background_screen(const Rom& rom, int stage_index) {
    const std::uint32_t a = rom.far(rom.far(fmt::kBackgroundTable + 4 * stage_index));
    return read_room(rom, a, 1);
}

// ---------------------------------------------------------------- collision --

CollisionMap::CollisionMap(int width, int height)
    : width_(width), height_(height), data_(std::size_t(width) * height * fmt::kCollisionBytesPerScreen) {}

CollisionMap CollisionMap::build(const Rom& rom, const Stage& st, const Room& room) {
    CollisionMap m(room.width, room.height);
    const std::uint16_t sid = std::uint16_t(st.id() | room.number);
    std::map<int, fmt::Metatile> cache;
    for (int ty = 0; ty < room.height * 32; ++ty) {
        for (int tx = 0; tx < room.width * 32; ++tx) {
            const int mt = room.cell(tx >> 2, ty >> 2);
            auto it = cache.find(mt);
            if (it == cache.end()) it = cache.emplace(mt, st.metatile(rom, mt)).first;
            const unsigned tile = it->second.at(tx & 3, ty & 3).tile();
            m.set_tile(tx, ty, unsigned(st.tile_class(tile, sid)));
        }
    }
    return m;
}

std::size_t CollisionMap::index(int tx, int ty, int& shift) const {
    const int s = (ty >> 5) * width_ + (tx >> 5);
    shift = (tx & 3) * 2;
    return std::size_t(s) * 256 + (ty & 31) * 8 + ((tx & 31) >> 2);
}

unsigned CollisionMap::tile(int tx, int ty) const {
    if (tx < 0 || ty < 0 || tx >= width_ * 32 || ty >= height_ * 32) return 1;
    int sh;
    const auto i = index(tx, ty, sh);
    return (data_[i] >> sh) & 3;
}

void CollisionMap::set_tile(int tx, int ty, unsigned v) {
    int sh;
    const auto i = index(tx, ty, sh);
    data_[i] = std::uint8_t((data_[i] & ~(3u << sh)) | ((v & 3u) << sh));
}

void CollisionMap::fill_rect(int x, int y, int w, int h, unsigned v) {
    for (int ty = y >> 3; ty < (y + h) >> 3; ++ty)
        for (int tx = x >> 3; tx < (x + w) >> 3; ++tx) set_tile(tx, ty, v);
}

// ------------------------------------------------------------------- camera --

namespace {
int approach(int v, int t, int s) { return v < t ? std::min(v + s, t) : std::max(v - s, t); }
}  // namespace

void CameraBias::step(std::uint8_t byte) {
    a = approach(a, (byte & 0xF) * 0x80, fmt::kCameraStep);
    b = approach(b, (byte >> 4) * 0x80, fmt::kCameraStep);
}

std::uint8_t camera_byte(const Rom& rom, const Room& room, int x, int y) {
    if (!room.layer) return fmt::kCameraNeutralByte;
    const int cx = x >> 5, cy = y >> 5;
    const int s = (cy >> 3) * room.width + (cx >> 3);
    return rom.u8(*room.layer + std::uint32_t(s) * fmt::kScreenCells + (cy & 7) * 8 + (cx & 7));
}

}  // namespace mmr
