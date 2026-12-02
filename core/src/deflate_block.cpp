#include "deflate_block.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include "shrinkr/huffman.hpp"

namespace shrinkr::detail {
namespace {

using namespace deflate;

// length 3-258 -> index 0-28 into kLengthBase.
constexpr std::array<std::uint8_t, 259> make_length_code() {
    std::array<std::uint8_t, 259> lc{};
    for (std::uint8_t c = 0; c < 28; ++c) {
        for (unsigned k = 0; k < (1u << kLengthExtra[c]); ++k) {
            const unsigned len = kLengthBase[c] + k;
            if (len <= 258) lc[len] = c;
        }
    }
    lc[258] = 28;
    return lc;
}
constexpr auto kLengthCode = make_length_code();

// distance -> code, in two tables (the zlib method): distances 1-256 by
// value, larger ones by (distance - 1) >> 7.
constexpr std::array<std::uint8_t, 512> make_dist_code() {
    std::array<std::uint8_t, 512> t{};
    for (std::uint8_t c = 0; c < 30; ++c) {
        for (unsigned d = kDistBase[c]; d < kDistBase[c] + (1u << kDistExtra[c]); ++d) {
            if (d <= 256) t[d - 1] = c;
            else t[256 + ((d - 1) >> 7)] = c;
        }
    }
    return t;
}
constexpr auto kDistCode = make_dist_code();

// Fixed Huffman code lengths (RFC 1951 section 3.2.6).
unsigned fixed_litlen_bits(unsigned sym) {
    if (sym < 144) return 8;
    if (sym < 256) return 9;
    if (sym < 280) return 7;
    return 8;
}

// A code-length symbol (0-18) and its extra bits, for the dynamic header.
struct ClSymbol {
    std::uint8_t sym;
    std::uint8_t extra;
};

// Run-length encode code lengths with symbols 16 (repeat previous 3-6),
// 17 (3-10 zeros) and 18 (11-138 zeros).
std::vector<ClSymbol> rle_code_lengths(const std::vector<std::uint8_t>& lens) {
    std::vector<ClSymbol> out;
    for (std::size_t i = 0; i < lens.size();) {
        const std::uint8_t cur = lens[i];
        std::size_t run = 1;
        while (i + run < lens.size() && lens[i + run] == cur) ++run;
        i += run;
        if (cur == 0) {
            while (run >= 11) {
                const std::size_t n = std::min<std::size_t>(run, 138);
                out.push_back({18, static_cast<std::uint8_t>(n - 11)});
                run -= n;
            }
            if (run >= 3) {
                out.push_back({17, static_cast<std::uint8_t>(run - 3)});
                run = 0;
            }
        } else {
            out.push_back({cur, 0});
            --run;
            while (run >= 3) {
                const std::size_t n = std::min<std::size_t>(run, 6);
                out.push_back({16, static_cast<std::uint8_t>(n - 3)});
                run -= n;
            }
        }
        for (; run > 0; --run) out.push_back({cur, 0});
    }
    return out;
}

unsigned cl_extra_bits(unsigned sym) { return sym == 16 ? 2 : sym == 17 ? 3 : sym == 18 ? 7 : 0; }

// Make sure at least two symbols are used, so every code is complete.
template <std::size_t N>
std::vector<std::uint32_t> with_two_symbols(const std::array<std::uint32_t, N>& counts) {
    std::vector<std::uint32_t> freqs(counts.begin(), counts.end());
    std::size_t used = 0;
    for (auto f : freqs) used += (f > 0);
    for (std::size_t s = 0; used < 2 && s < freqs.size(); ++s) {
        if (freqs[s] == 0) {
            freqs[s] = 1;
            ++used;
        }
    }
    return freqs;
}

// Everything a dynamic block header holds, and its size in bits.
struct DynamicHeader {
    std::vector<std::uint8_t> lit_len, dist_len, cl_len;
    std::vector<ClSymbol> cl_syms;
    std::size_t hlit = 0, hdist = 0, hclen = 0;
    std::uint64_t bits = 0;
};

DynamicHeader make_dynamic_header(const SymbolCounts& c) {
    DynamicHeader h;
    h.lit_len = package_merge_lengths(with_two_symbols(c.lit), 15);
    h.dist_len = package_merge_lengths(with_two_symbols(c.dist), 15);
    h.hlit = kNumLitLen;
    while (h.hlit > 257 && h.lit_len[h.hlit - 1] == 0) --h.hlit;
    h.hdist = kNumDist;
    while (h.hdist > 1 && h.dist_len[h.hdist - 1] == 0) --h.hdist;
    std::vector<std::uint8_t> all(h.lit_len.begin(), h.lit_len.begin() + static_cast<std::ptrdiff_t>(h.hlit));
    all.insert(all.end(), h.dist_len.begin(), h.dist_len.begin() + static_cast<std::ptrdiff_t>(h.hdist));
    h.cl_syms = rle_code_lengths(all);
    std::array<std::uint32_t, kNumCodeLen> cl_freq{};
    for (auto s : h.cl_syms) ++cl_freq[s.sym];
    h.cl_len = package_merge_lengths(with_two_symbols(cl_freq), 7);
    h.hclen = kNumCodeLen;
    while (h.hclen > 4 && h.cl_len[kCodeLenOrder[h.hclen - 1]] == 0) --h.hclen;
    h.bits = 3 + 5 + 5 + 4 + 3 * h.hclen;
    for (auto s : h.cl_syms) h.bits += h.cl_len[s.sym] + cl_extra_bits(s.sym);
    return h;
}

template <typename LitBits, typename DistBits>
std::uint64_t data_bits(const SymbolCounts& c, LitBits lit_bits, DistBits dist_bits) {
    std::uint64_t bits = c.extra_bits;
    for (unsigned s = 0; s < kNumLitLen; ++s) bits += std::uint64_t{c.lit[s]} * lit_bits(s);
    for (unsigned s = 0; s < kNumDist; ++s) bits += std::uint64_t{c.dist[s]} * dist_bits(s);
    return bits;
}

}  // namespace

unsigned length_code(unsigned len) { return kLengthCode[len]; }

unsigned dist_code(unsigned dist) { return dist <= 256 ? kDistCode[dist - 1] : kDistCode[256 + ((dist - 1) >> 7)]; }

SymbolCounts count_symbols(std::span<const LzToken> tokens) {
    SymbolCounts c;
    for (const LzToken& t : tokens) {
        if (t.dist == 0) {
            ++c.lit[t.litlen];
        } else {
            const unsigned lc = kLengthCode[t.litlen];
            const unsigned dc = dist_code(t.dist);
            ++c.lit[257 + lc];
            ++c.dist[dc];
            c.extra_bits += kLengthExtra[lc] + kDistExtra[dc];
        }
    }
    c.lit[kEndOfBlock] = 1;
    return c;
}

std::uint64_t dynamic_block_bits(const SymbolCounts& c) {
    const DynamicHeader h = make_dynamic_header(c);
    return h.bits + data_bits(c, [&](unsigned s) { return h.lit_len[s]; }, [&](unsigned s) { return h.dist_len[s]; });
}

std::uint64_t fixed_block_bits(const SymbolCounts& c) {
    return 3 + data_bits(c, fixed_litlen_bits, [](unsigned) { return 5u; });
}

std::uint64_t stored_block_bits(std::uint64_t raw_len) {
    const std::uint64_t pieces = std::max<std::uint64_t>(1, (raw_len + 65534) / 65535);
    return pieces * (3 + 7 + 32) + 8 * raw_len;
}

std::uint64_t best_block_bits(std::span<const LzToken> tokens, std::uint64_t raw_len) {
    const SymbolCounts c = count_symbols(tokens);
    return std::min({dynamic_block_bits(c), fixed_block_bits(c), stored_block_bits(raw_len)});
}

void write_stored(BitWriter& bits, std::vector<std::uint8_t>& out, const std::uint8_t* raw, std::uint64_t raw_len,
                  bool final, DeflateStats& stats) {
    std::uint64_t done = 0;
    do {
        const std::uint64_t n = std::min<std::uint64_t>(raw_len - done, 65535);
        const bool last = final && done + n == raw_len;
        bits.put(last ? 1u : 0u, 1);
        bits.put(0, 2);  // BTYPE 00
        bits.align();
        bits.put(static_cast<std::uint32_t>(n), 16);
        bits.put(static_cast<std::uint32_t>(~n & 0xFFFFu), 16);
        out.insert(out.end(), raw + done, raw + done + n);
        done += n;
        ++stats.stored_blocks;
    } while (done < raw_len);
}

void write_block(BitWriter& bits, std::vector<std::uint8_t>& out, std::span<const LzToken> tokens,
                 const std::uint8_t* raw, std::uint64_t raw_len, bool final, DeflateStats& stats) {
    const SymbolCounts c = count_symbols(tokens);
    const DynamicHeader h = make_dynamic_header(c);
    const std::uint64_t dyn_bits =
        h.bits + data_bits(c, [&](unsigned s) { return h.lit_len[s]; }, [&](unsigned s) { return h.dist_len[s]; });
    const std::uint64_t fix_bits = fixed_block_bits(c);
    // Without the raw bytes (fast mode: the window slid past the block's
    // start) a stored block is not possible.
    const std::uint64_t sto_bits = raw ? stored_block_bits(raw_len) : std::numeric_limits<std::uint64_t>::max();

    if (sto_bits <= fix_bits && sto_bits <= dyn_bits) {
        write_stored(bits, out, raw, raw_len, final, stats);
        return;
    }
    const bool dynamic = dyn_bits < fix_bits;
    std::vector<std::uint8_t> ll(kNumLitLen + 2), dl(kNumDist);
    if (dynamic) {
        std::copy(h.lit_len.begin(), h.lit_len.end(), ll.begin());
        std::copy(h.dist_len.begin(), h.dist_len.end(), dl.begin());
    } else {
        for (unsigned s = 0; s < ll.size(); ++s) ll[s] = static_cast<std::uint8_t>(fixed_litlen_bits(s));
        std::fill(dl.begin(), dl.end(), 5);
    }
    const auto lc = canonical_codes(ll);
    const auto dc = canonical_codes(dl);

    bits.put(final ? 1u : 0u, 1);
    bits.put(dynamic ? 2u : 1u, 2);
    if (dynamic) {
        const auto clc = canonical_codes(h.cl_len);
        bits.put(static_cast<std::uint32_t>(h.hlit - 257), 5);
        bits.put(static_cast<std::uint32_t>(h.hdist - 1), 5);
        bits.put(static_cast<std::uint32_t>(h.hclen - 4), 4);
        for (std::size_t k = 0; k < h.hclen; ++k) bits.put(h.cl_len[kCodeLenOrder[k]], 3);
        for (auto s : h.cl_syms) {
            bits.put_code(clc[s.sym], h.cl_len[s.sym]);
            if (const unsigned eb = cl_extra_bits(s.sym)) bits.put(s.extra, eb);
        }
        ++stats.dynamic_blocks;
    } else {
        ++stats.fixed_blocks;
    }
    for (const LzToken& t : tokens) {
        if (t.dist == 0) {
            bits.put_code(lc[t.litlen], ll[t.litlen]);
        } else {
            const unsigned l = kLengthCode[t.litlen];
            bits.put_code(lc[257 + l], ll[257 + l]);
            if (kLengthExtra[l]) bits.put(t.litlen - kLengthBase[l], kLengthExtra[l]);
            const unsigned d = dist_code(t.dist);
            bits.put_code(dc[d], dl[d]);
            if (kDistExtra[d]) bits.put(t.dist - kDistBase[d], kDistExtra[d]);
        }
    }
    bits.put_code(lc[kEndOfBlock], ll[kEndOfBlock]);
}

bool looks_incompressible(const std::uint8_t* data, std::uint64_t len) {
    constexpr std::uint64_t kSample = 4096;
    if (len < 8 * kSample) return false;
    std::array<std::uint32_t, 256> hist{};
    const std::uint64_t step = len / 8;
    for (std::uint64_t s = 0; s < 8; ++s) {
        const std::uint8_t* p = data + s * step;
        for (std::uint64_t i = 0; i < kSample; ++i) ++hist[p[i]];
    }
    double bits = 0;
    const double total = 8.0 * kSample;
    for (auto h : hist) {
        if (h > 0) {
            const double q = h / total;
            bits -= q * std::log2(q);
        }
    }
    return bits > 7.97;
}

}  // namespace shrinkr::detail
