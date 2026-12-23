#include "rom_patch.hpp"

#include <array>
#include <cstring>

namespace mmr {

std::uint32_t crc32(const std::uint8_t* data, std::size_t size) {
    static const auto table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    std::uint32_t c = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < size; ++i) c = table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

namespace {

struct Reader {
    const std::vector<std::uint8_t>& p;
    std::size_t at = 0, end = 0;
    bool fail = false;
    std::uint8_t byte() {
        if (at >= end) { fail = true; return 0; }
        return p[at++];
    }
    // The variable-length numbers of BPS and UPS.
    std::uint64_t number() {
        std::uint64_t data = 0, shift = 1;
        for (int guard = 0; guard < 10; ++guard) {
            const std::uint8_t x = byte();
            data += (x & 0x7F) * shift;
            if (x & 0x80) return data;
            shift <<= 7;
            data += shift;
        }
        fail = true;
        return 0;
    }
};

std::uint32_t le32(const std::vector<std::uint8_t>& p, std::size_t at) {
    return std::uint32_t(p[at] | p[at + 1] << 8 | p[at + 2] << 16) | std::uint32_t(p[at + 3]) << 24;
}

PatchResult ips(const std::vector<std::uint8_t>& rom, const std::vector<std::uint8_t>& patch) {
    PatchResult r{false, "IPS", {}, rom};
    std::size_t at = 5;
    auto need = [&](std::size_t n) { return at + n <= patch.size(); };
    for (;;) {
        if (!need(3)) { r.error = "IPS patch ends without EOF"; return r; }
        const std::size_t offset = std::size_t(patch[at] << 16 | patch[at + 1] << 8 | patch[at + 2]);
        if (std::memcmp(&patch[at], "EOF", 3) == 0) {
            at += 3;
            if (need(3)) r.data.resize(std::size_t(patch[at] << 16 | patch[at + 1] << 8 | patch[at + 2]));   // truncation
            break;
        }
        at += 3;
        if (!need(2)) { r.error = "IPS record cut short"; return r; }
        std::size_t size = std::size_t(patch[at] << 8 | patch[at + 1]);
        at += 2;
        if (size == 0) {                                     // run of one byte
            if (!need(3)) { r.error = "IPS RLE record cut short"; return r; }
            size = std::size_t(patch[at] << 8 | patch[at + 1]);
            const std::uint8_t value = patch[at + 2];
            at += 3;
            if (r.data.size() < offset + size) r.data.resize(offset + size, 0);
            std::memset(&r.data[offset], value, size);
        } else {
            if (!need(size)) { r.error = "IPS record cut short"; return r; }
            if (r.data.size() < offset + size) r.data.resize(offset + size, 0);
            std::memcpy(&r.data[offset], &patch[at], size);
            at += size;
        }
    }
    r.ok = true;
    return r;
}

PatchResult bps(const std::vector<std::uint8_t>& rom, const std::vector<std::uint8_t>& patch) {
    PatchResult r{false, "BPS", {}, {}};
    if (patch.size() < 4 + 12) { r.error = "BPS patch too short"; return r; }
    const std::size_t footer = patch.size() - 12;
    if (crc32(patch.data(), patch.size() - 4) != le32(patch, footer + 8)) { r.error = "BPS patch file is damaged"; return r; }
    if (crc32(rom.data(), rom.size()) != le32(patch, footer)) {
        r.error = "This patch is for a different version of the ROM";
        return r;
    }
    Reader in{patch, 4, footer};
    const std::uint64_t source_size = in.number(), target_size = in.number(), meta = in.number();
    in.at += std::size_t(meta);
    if (in.fail || source_size != rom.size() || target_size > (64u << 20)) { r.error = "BPS header is invalid"; return r; }
    r.data.assign(std::size_t(target_size), 0);
    std::size_t out = 0;
    std::int64_t source_rel = 0, target_rel = 0;
    while (in.at < footer && !in.fail) {
        const std::uint64_t data = in.number();
        const std::size_t length = std::size_t(data >> 2) + 1;
        if (out + length > r.data.size()) { r.error = "BPS writes past the end"; return r; }
        switch (data & 3) {
            case 0:                                          // SourceRead
                if (out + length > rom.size()) { r.error = "BPS reads past the ROM"; return r; }
                std::memcpy(&r.data[out], &rom[out], length);
                out += length;
                break;
            case 1:                                          // TargetRead
                for (std::size_t i = 0; i < length; ++i) r.data[out++] = in.byte();
                break;
            case 2:
            case 3: {                                        // SourceCopy / TargetCopy
                const std::uint64_t o = in.number();
                const std::int64_t delta = (o & 1) ? -std::int64_t(o >> 1) : std::int64_t(o >> 1);
                std::int64_t& rel = (data & 3) == 2 ? source_rel : target_rel;
                rel += delta;
                const std::vector<std::uint8_t>& from = (data & 3) == 2 ? rom : r.data;
                for (std::size_t i = 0; i < length; ++i) {
                    if (rel < 0 || std::size_t(rel) >= from.size()) { r.error = "BPS copies from outside"; return r; }
                    r.data[out++] = from[std::size_t(rel++)];
                }
                break;
            }
        }
    }
    if (in.fail || out != r.data.size()) { r.error = "BPS patch is incomplete"; return r; }
    if (crc32(r.data.data(), r.data.size()) != le32(patch, footer + 4)) { r.error = "BPS result does not match"; return r; }
    r.ok = true;
    return r;
}

PatchResult ups(const std::vector<std::uint8_t>& rom, const std::vector<std::uint8_t>& patch) {
    PatchResult r{false, "UPS", {}, {}};
    if (patch.size() < 4 + 12) { r.error = "UPS patch too short"; return r; }
    const std::size_t footer = patch.size() - 12;
    if (crc32(patch.data(), patch.size() - 4) != le32(patch, footer + 8)) { r.error = "UPS patch file is damaged"; return r; }
    if (crc32(rom.data(), rom.size()) != le32(patch, footer)) {
        r.error = "This patch is for a different version of the ROM";
        return r;
    }
    Reader in{patch, 4, footer};
    const std::uint64_t in_size = in.number(), out_size = in.number();
    if (in.fail || in_size != rom.size() || out_size > (64u << 20)) { r.error = "UPS header is invalid"; return r; }
    r.data = rom;
    r.data.resize(std::size_t(out_size), 0);
    std::size_t at = 0;
    while (in.at < footer && !in.fail) {
        at += std::size_t(in.number());
        for (;;) {
            const std::uint8_t x = in.byte();
            if (in.fail || x == 0) break;
            if (at < r.data.size()) r.data[at] ^= x;
            ++at;
        }
        ++at;
    }
    if (in.fail) { r.error = "UPS patch is incomplete"; return r; }
    if (crc32(r.data.data(), r.data.size()) != le32(patch, footer + 4)) { r.error = "UPS result does not match"; return r; }
    r.ok = true;
    return r;
}

}  // namespace

PatchResult apply_patch(const std::vector<std::uint8_t>& rom, const std::vector<std::uint8_t>& patch) {
    auto magic = [&](const char* m, std::size_t n) { return patch.size() >= n && std::memcmp(patch.data(), m, n) == 0; };
    if (magic("PATCH", 5)) return ips(rom, patch);
    if (magic("BPS1", 4)) return bps(rom, patch);
    if (magic("UPS1", 4)) return ups(rom, patch);
    PatchResult r;
    if (patch.size() >= 4 && patch[0] == 0xD6 && patch[1] == 0xC3 && patch[2] == 0xC4) {
        r.format = "xdelta";
        r.error = "xdelta patches are not supported yet";
    } else {
        r.error = "Unknown patch format (IPS, BPS and UPS work)";
    }
    return r;
}

}  // namespace mmr
