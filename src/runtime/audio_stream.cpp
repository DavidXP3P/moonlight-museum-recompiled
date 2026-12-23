#include "audio_stream.hpp"

#include <bit>
#include <cstdio>
#include <set>

namespace mmr::audio {

namespace {

constexpr std::uint32_t kBank = fmt::kAudioBank;

const char* high_name(int hi) {
    static const char* n[16] = {"set_len_a", "set_len_b", "jump", "call", "loop_a", "loop_a", "start_sound", "return",
                                "set_channels", "set_flags", "loop_b", "loop_b", nullptr, nullptr, nullptr, nullptr};
    return n[hi];
}
const char* low_name(int lo) {
    static const char* n[16] = {nullptr, "set_channels", "attenuation", "transpose", "detune", "volume_env",
                                "pitch_env", "pan", "skip_retrigger", "release_after", "noise", "noise", "noise",
                                nullptr, "notes", nullptr};
    return n[lo];
}

std::vector<Envelope> env_table(const Rom& rom, std::uint16_t table, std::uint16_t data_end) {
    const std::uint16_t first = rom.u16(kBank + table);
    const int n = (first - table) / 2;
    std::vector<std::uint16_t> ptrs;
    for (int i = 0; i < n; ++i) ptrs.push_back(rom.u16(kBank + table + 2 * i));
    std::set<std::uint16_t> starts(ptrs.begin(), ptrs.end());
    starts.insert(data_end);
    std::vector<Envelope> out;
    for (int i = 0; i < n; ++i) {
        // A pointer may equal data_end (one pitch envelope points at 0x0630): an empty envelope.
        const auto it = starts.upper_bound(ptrs[i]);
        const std::uint16_t end = it == starts.end() ? data_end : *it;
        auto b = rom.slice(kBank + ptrs[i], end - ptrs[i]);
        out.push_back({i, ptrs[i], {b.begin(), b.end()}});
    }
    return out;
}

}  // namespace

std::size_t Command::size() const { return 1 + args.size() + (has_target ? 2 : 0); }

Command decode_command(const Rom& rom, std::uint16_t p) {
    const std::uint32_t a = kBank + p;
    Command c;
    c.addr = p;
    c.op = rom.u8(a);
    const int lo = c.op & 0xF, hi = c.op >> 4;
    char fallback[16];
    if (lo == 0) {
        const char* n = high_name(hi);
        if (!n) { std::snprintf(fallback, sizeof fallback, "op_%02x", c.op); n = fallback; }
        c.name = n;
        if (hi == 2 || hi == 3) { c.has_target = true; c.target = rom.u16(a + 1); }
        else if (hi == 4 || hi == 5 || hi == 10 || hi == 11) { c.args = {rom.u8(a + 1)}; c.has_target = true; c.target = rom.u16(a + 2); }
        else if (hi != 7) c.args = {rom.u8(a + 1)};
        return c;
    }
    if (lo == 0xD || lo == 0xF) throw FormatError("undefined sound command");
    c.name = low_name(lo);
    const int n = lo == 1 ? 1 : std::popcount(unsigned(hi));
    for (int i = 0; i < n; ++i) c.args.push_back(rom.u8(a + 1 + i));
    return c;
}

std::map<std::uint16_t, Command> disassemble(const Rom& rom, std::uint16_t start) {
    std::map<std::uint16_t, Command> seen;
    std::vector<std::uint16_t> work{start};
    while (!work.empty()) {
        std::uint16_t p = work.back();
        work.pop_back();
        while (!seen.count(p)) {
            if (p < kStreamStart || p >= kStreamEnd) throw FormatError("sound stream leaves its area");
            Command c = decode_command(rom, p);
            const std::uint16_t next = std::uint16_t(p + c.size());
            const std::string name = c.name;
            const bool tgt = c.has_target;
            const std::uint16_t target = c.target;
            seen.emplace(p, std::move(c));
            if (name == "jump") { p = target; continue; }
            if (tgt && (name == "call" || name.rfind("loop", 0) == 0)) work.push_back(target);
            if (name == "return") break;
            p = next;
        }
    }
    return seen;
}

std::vector<Envelope> volume_envelopes(const Rom& rom) { return env_table(rom, 0x0227, 0x03DD); }
std::vector<Envelope> pitch_envelopes(const Rom& rom) { return env_table(rom, 0x03DD, kStreamStart); }

std::vector<std::vector<std::uint8_t>> all_wave_shapes(const Rom& rom) {
    const std::uint32_t a = kBank + rom.u16(kBank);
    std::vector<std::vector<std::uint8_t>> out;
    for (int w = 0; w < 20; ++w) {
        const auto ws = rom.get<fmt::WaveShape>(a + 16 * w);
        std::vector<std::uint8_t> s;
        for (int i = 0; i < 32; ++i) s.push_back(std::uint8_t(ws.sample(i)));
        out.push_back(std::move(s));
    }
    return out;
}

}  // namespace mmr::audio
