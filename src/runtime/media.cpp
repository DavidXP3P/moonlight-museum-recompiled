#include "media.hpp"

#include <fstream>

namespace mmr {

// ---- audio -----------------------------------------------------------------

std::vector<SoundEntry> sound_table(const Rom& rom) {
    const auto hdr = rom.get<fmt::AudioBankHeader>(fmt::kAudioBank);
    const int n = (hdr.wave_table.get() - 8) / 3;
    std::vector<SoundEntry> out;
    for (int i = 0; i < n; ++i) {
        const auto e = rom.get<fmt::SoundEntry>(fmt::kAudioBank + 8 + 3 * i);
        out.push_back({i, e.priority_channel, e.stream});
    }
    return out;
}

std::vector<Sample> samples(const Rom& rom) {
    const auto hdr = rom.get<fmt::AudioBankHeader>(fmt::kAudioBank);
    const std::uint32_t t = fmt::kAudioBank + hdr.sample_table.get();
    std::uint32_t lin[10];
    for (int i = 0; i < 10; ++i) {
        const auto e = rom.get<fmt::SampleEntry>(t + 3 * i);
        lin[i] = fmt::kAudioBank + (std::uint32_t(e.seg_add) << 12) + e.offset.get();
    }
    std::vector<Sample> out;
    for (int i = 1; i <= 8; ++i) {
        if (lin[i + 1] < lin[i]) throw FormatError("sample table not ascending");
        out.push_back({i, lin[i], lin[i + 1] - lin[i]});
    }
    return out;
}

std::array<std::array<std::uint8_t, 32>, 4> wave_shapes(const Rom& rom) {
    const std::uint32_t a = fmt::kAudioBank + rom.u16(fmt::kAudioBank);
    std::array<std::array<std::uint8_t, 32>, 4> out{};
    for (int w = 0; w < 4; ++w) {
        const auto ws = rom.get<fmt::WaveShape>(a + 16 * w);
        for (int i = 0; i < 32; ++i) out[w][i] = std::uint8_t(ws.sample(i));
    }
    return out;
}

std::vector<std::uint16_t> note_table(const Rom& rom) {
    std::vector<std::uint16_t> out;
    for (int i = 0; i < fmt::kNoteCount; ++i) out.push_back(rom.u16(fmt::kNoteTable + 2 * i));
    return out;
}

namespace {
void put16(std::ofstream& f, std::uint16_t v) { f.put(char(v & 0xFF)); f.put(char(v >> 8)); }
void put32(std::ofstream& f, std::uint32_t v) { put16(f, std::uint16_t(v)); put16(f, std::uint16_t(v >> 16)); }
}  // namespace

void write_wav(const std::filesystem::path& path, ByteView pcm, int rate) {
    std::ofstream f(path, std::ios::binary);
    if (!f) throw FormatError("cannot write " + path.string());
    f.write("RIFF", 4); put32(f, 36 + std::uint32_t(pcm.size())); f.write("WAVE", 4);
    f.write("fmt ", 4); put32(f, 16); put16(f, 1); put16(f, 1); put32(f, std::uint32_t(rate));
    put32(f, std::uint32_t(rate)); put16(f, 1); put16(f, 8);
    f.write("data", 4); put32(f, std::uint32_t(pcm.size()));
    f.write(reinterpret_cast<const char*>(pcm.data()), std::streamsize(pcm.size()));
}

// ---- story -----------------------------------------------------------------

std::string ScriptToken::name() const {
    switch (op) {
        case -1: return "text";
        case 0xF1: return "wait";
        case 0xF2: return "wait_button";
        case 0xF3: return "portrait";
        case 0xF4: return "panel";
        case 0xF5: return "effect";
        case 0xF6: return "sound";
        case 0xFE: return "clear";
        case 0xFF: return "end";
        default: return "newline";  // 0xF0, 0xF7-0xFD
    }
}

std::size_t Script::size() const { return assemble().size(); }

Bytes Script::assemble() const {
    Bytes out;
    for (auto& t : tokens) {
        if (t.op >= 0) out.push_back(std::uint8_t(t.op));
        out.insert(out.end(), t.args.begin(), t.args.end());
    }
    return out;
}

Script parse_script(const Rom& rom, std::uint32_t addr, int index, std::size_t limit) {
    Script s;
    s.index = index;
    s.addr = addr;
    ScriptToken text;
    for (std::uint32_t a = addr; a - addr < limit;) {
        const std::uint8_t c = rom.u8(a);
        if (c < 0xF0) { text.args.push_back(c); ++a; continue; }
        if (!text.args.empty()) { s.tokens.push_back(text); text = {}; }
        ScriptToken t;
        t.op = c;
        for (int k = 0; k < fmt::script_op_args(c); ++k) t.args.push_back(rom.u8(a + 1 + k));
        a += 1 + fmt::script_op_args(c);
        s.tokens.push_back(t);
        if (c == 0xFF) return s;
    }
    throw FormatError("story script did not end");
}

std::vector<Script> scripts(const Rom& rom) {
    std::vector<Script> out;
    for (int i = 0; i < fmt::kScriptCount; ++i)
        out.push_back(parse_script(rom, 0x20000 + rom.u16(fmt::kScriptPointers + 2 * i), i));
    return out;
}

std::vector<fmt::TriggerEntry> triggers(const Rom& rom) {
    std::vector<fmt::TriggerEntry> out;
    for (int i = 0; i < fmt::kTriggerCount; ++i) out.push_back(rom.get<fmt::TriggerEntry>(fmt::kTriggerTable + 6 * i));
    return out;
}

std::string decode_text(const std::vector<std::uint8_t>& codes) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (auto c : codes) {
        if (c < fmt::kFontGlyphs && c != 0xAF) out += fmt::kCharset[c];
        else { out += '<'; out += hex[c >> 4]; out += hex[c & 15]; out += '>'; }
    }
    return out;
}

// ---- graphics --------------------------------------------------------------

std::vector<std::uint8_t> tiles_to_indices(ByteView tiles, int columns, int& width, int& height) {
    const int count = int(tiles.size() / 16);
    const int rows = (count + columns - 1) / columns;
    width = columns * 8;
    height = rows * 8;
    std::vector<std::uint8_t> img(std::size_t(width) * height, 0);
    for (int t = 0; t < count; ++t) {
        const auto tile = view<fmt::Tile2bpp>(tiles, std::size_t(t) * 16);
        const int ox = (t % columns) * 8, oy = (t / columns) * 8;
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x) img[std::size_t(oy + y) * width + ox + x] = std::uint8_t(tile.pixel(x, y));
    }
    return img;
}

void write_pgm(const std::filesystem::path& path, const std::vector<std::uint8_t>& gray, int width, int height) {
    std::ofstream f(path, std::ios::binary);
    if (!f) throw FormatError("cannot write " + path.string());
    f << "P5\n" << width << ' ' << height << "\n255\n";
    f.write(reinterpret_cast<const char*>(gray.data()), std::streamsize(gray.size()));
}

}  // namespace mmr
