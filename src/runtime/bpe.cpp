#include "bpe.hpp"

#include <array>

#include "../formats/bpe.hpp"

namespace mmr::bpe {

namespace {

constexpr std::size_t kMaxOutput = 0x20000;  // safety cap; the largest stream unpacks to 0x17E8

struct Reader {
    ByteView src;
    std::size_t p;
    std::size_t end;
    std::uint8_t next() {
        if (p >= end) throw FormatError("BPE block runs past the stream end");
        return src[p++];
    }
};

}  // namespace

Stream decode(ByteView src, std::uint32_t offset, bool strict) {
    const auto h = view<fmt::BpeHeader>(src, offset);
    if (strict && (h.reserved0.get() || h.reserved1.get())) throw FormatError("nonzero reserved header words");
    if (h.total.get() <= sizeof(fmt::BpeHeader) || std::size_t(offset) + h.total.get() > src.size())
        throw FormatError("bad total length");

    Stream s;
    s.offset = offset;
    s.total = h.total;
    s.unpacked_size = h.unpacked_size;
    const std::size_t end = std::size_t(offset) + s.total;
    const std::size_t limit = strict ? s.unpacked_size : kMaxOutput;
    Reader r{src, offset + sizeof(fmt::BpeHeader), end};

    long runs = 0, literal_entries = 0, pair_entries = 0, packed = 0;
    std::array<std::uint8_t, 256> left{}, right{};
    std::vector<std::uint8_t> stack;
    stack.reserve(256);
    while (true) {
        // Pair table (run-length coded over codes 0..255).
        for (int i = 0; i < 256; ++i) { left[i] = std::uint8_t(i); right[i] = 0; }
        int b = 0;
        int c = r.next();
        ++runs;
        while (true) {
            if (c > fmt::kBpeSkipBase) { b += c - fmt::kBpeSkipBase; c = 0; }
            if (b == 256) break;
            if (b > 256) throw FormatError("BPE pair table overflow");
            for (int k = 0; k <= c; ++k) {
                if (b >= 256) throw FormatError("BPE pair table overflow");
                std::uint8_t x = r.next();
                left[b] = x;
                if (x != b) { right[b] = r.next(); ++pair_entries; }
                else ++literal_entries;
                ++b;
            }
            if (b == 256) break;
            c = r.next();
            ++runs;
        }
        // Packed size (big endian) and the packed bytes.
        std::size_t n = std::size_t(r.next()) << 8;
        n |= r.next();
        if (r.p + n > end) throw FormatError("BPE block overruns the stream");
        for (std::size_t i = 0; i < n; ++i) {
            // Explicit-stack expansion, as the original routine does.
            stack.assign(1, src[r.p + i]);
            while (!stack.empty()) {
                std::uint8_t x = stack.back();
                stack.pop_back();
                if (left[x] == x) {
                    s.data.push_back(x);
                    if (s.data.size() > limit) throw FormatError("BPE output exceeds the stated size");
                } else {
                    if (stack.size() > 512) throw FormatError("cyclic BPE pair table");
                    stack.push_back(right[x]);
                    stack.push_back(left[x]);
                }
            }
        }
        r.p += n;
        packed += long(n);
        ++s.blocks;
        if (r.p == end) break;
    }
    if (strict && s.data.size() != s.unpacked_size)
        throw FormatError("BPE output length differs from the header");
    s.cycles = std::uint32_t(9 + 2079L * s.blocks + 20 * runs + 19 * literal_entries + 21 * pair_entries +
                             50L * long(s.data.size()) - 21 * packed);
    return s;
}

std::vector<Stream> scan(ByteView src, std::uint32_t start, std::uint32_t stop) {
    std::vector<Stream> out;
    std::uint32_t a = start;
    while (std::size_t(a) + sizeof(fmt::BpeHeader) <= stop) {
        const auto h = view<fmt::BpeHeader>(src, a);
        if (!h.reserved0.get() && !h.reserved1.get() && h.total.get() > sizeof(fmt::BpeHeader) &&
            h.unpacked_size.get() && std::size_t(a) + h.total.get() <= stop) {
            try {
                out.push_back(decode(src, a, true));
                a = out.back().end();
                continue;
            } catch (const FormatError&) {
            }
        }
        ++a;
    }
    return out;
}

}  // namespace mmr::bpe
