#include "shrinkr/deflate.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "shrinkr/deflate_tables.hpp"
#include "shrinkr/huffman.hpp"

namespace shrinkr {
namespace {

using namespace deflate;

constexpr unsigned kHashBits = 15;
constexpr std::uint32_t kHashSize = 1u << kHashBits;
constexpr std::uint64_t kTooFar = 4096;  // a 3-byte match farther than this costs more than 3 literals

std::uint32_t hash3(const std::uint8_t* p) {
    return ((std::uint32_t{p[0]} << 10) ^ (std::uint32_t{p[1]} << 5) ^ std::uint32_t{p[2]}) & (kHashSize - 1);
}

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

unsigned dist_code(unsigned dist) {
    const auto it = std::upper_bound(kDistBase.begin(), kDistBase.end(), dist);
    return static_cast<unsigned>(it - kDistBase.begin()) - 1;
}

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
void ensure_two_symbols(std::vector<std::uint32_t>& freqs) {
    std::size_t used = 0;
    for (auto f : freqs) used += (f > 0);
    for (std::size_t s = 0; used < 2 && s < freqs.size(); ++s) {
        if (freqs[s] == 0) {
            freqs[s] = 1;
            ++used;
        }
    }
}

}  // namespace

Deflater::Deflater(MatchParams params)
    : params_(params), head_(kHashSize, -1), prev_(kWindow, -1) {
    tokens_.reserve(kMaxTokens);
}

void Deflater::insert(std::uint64_t pos) {
    const std::uint32_t h = hash3(at(pos));
    prev_[pos & (kWindow - 1)] = head_[h];
    head_[h] = static_cast<std::int64_t>(pos);
}

std::uint32_t Deflater::longest_match(std::uint64_t pos, std::uint64_t data_end, unsigned prev_len,
                                      std::uint32_t& dist) const {
    const unsigned max_len = static_cast<unsigned>(std::min<std::uint64_t>(kMaxMatch, data_end - pos));
    if (max_len < kMinMatch) return 0;
    unsigned chain = params_.max_chain;
    if (prev_len >= params_.good_length) chain >>= 2;
    const unsigned nice = std::min(params_.nice_length, max_len);
    const std::uint64_t limit = std::max<std::uint64_t>(base_, pos > kWindow ? pos - kWindow : 0);
    const std::uint8_t* cur = at(pos);

    unsigned best = std::max(prev_len, kMinMatch - 1);
    // No longer match can fit in the bytes left (and cur[best] below would
    // read past the end of the data).
    if (best >= max_len) return 0;
    std::uint32_t best_dist = 0;
    std::int64_t cand = head_[hash3(cur)];
    while (cand >= 0 && static_cast<std::uint64_t>(cand) >= limit && chain-- > 0) {
        const std::uint64_t c = static_cast<std::uint64_t>(cand);
        if (c >= pos) break;
        const std::uint8_t* p = at(c);
        // Quick check of the byte that would make this match longer.
        if (p[best] == cur[best] && p[0] == cur[0] && p[1] == cur[1]) {
            unsigned len = 2;
            while (len < max_len && p[len] == cur[len]) ++len;
            if (len > best) {
                best = len;
                best_dist = static_cast<std::uint32_t>(pos - c);
                if (len >= nice) break;
            }
        }
        const std::int64_t next = prev_[c & (kWindow - 1)];
        if (next >= cand) break;  // stale entry from an older window
        cand = next;
    }
    if (best_dist == 0) return 0;
    if (best == kMinMatch && best_dist > kTooFar) return 0;
    dist = best_dist;
    return best;
}

void Deflater::push_literal(std::uint64_t pos) {
    tokens_.push_back({*at(pos), 0});
    token_end_ = pos + 1;
    if (tokens_.size() == kMaxTokens) flush_block(false);
}

void Deflater::push_match(std::uint64_t pos, unsigned len, unsigned dist) {
    tokens_.push_back({static_cast<std::uint16_t>(len), static_cast<std::uint16_t>(dist)});
    token_end_ = pos + len;
    if (tokens_.size() == kMaxTokens) flush_block(false);
}

bool Deflater::looks_incompressible(std::uint64_t start, std::uint64_t end) const {
    // Order-0 entropy of up to 8 samples of 4 KB spread over the range.
    constexpr std::uint64_t kSample = 4096;
    if (end - start < 8 * kSample) return false;
    std::array<std::uint32_t, 256> hist{};
    const std::uint64_t step = (end - start) / 8;
    for (int s = 0; s < 8; ++s) {
        const std::uint8_t* p = at(start + static_cast<std::uint64_t>(s) * step);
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

void Deflater::compress_until(std::uint64_t end, bool final) {
    const std::uint64_t data_end = base_ + buf_.size();
    if (!final && looks_incompressible(pos_, end)) {
        if (!tokens_.empty()) flush_block(false);
        write_stored(pos_, end, false);
        ++stats_.entropy_skips;
        pos_ = end;
        block_start_ = token_end_ = end;
        return;
    }

    std::uint64_t i = pos_;
    unsigned prev_len = 0;
    std::uint32_t prev_dist = 0;
    bool have_prev = false;  // the byte at i - 1 is waiting for a decision
    while (i < end) {
        std::uint32_t dist = 0;
        unsigned len = 0;
        if (i + kMinMatch <= data_end) {
            if (prev_len < params_.max_lazy) len = longest_match(i, data_end, have_prev ? prev_len : 0, dist);
            insert(i);
        }
        if (have_prev && prev_len >= kMinMatch && len <= prev_len) {
            // The match that starts at i - 1 is at least as good: take it.
            const std::uint64_t start = i - 1;
            push_match(start, prev_len, prev_dist);
            for (std::uint64_t p = i + 1; p < start + prev_len; ++p) {
                if (p + kMinMatch <= data_end) insert(p);
            }
            i = start + prev_len;
            have_prev = false;
            prev_len = 0;
        } else {
            if (have_prev) push_literal(i - 1);
            have_prev = true;
            prev_len = len;
            prev_dist = dist;
            ++i;
        }
    }
    if (have_prev) {
        if (prev_len >= kMinMatch) {
            const std::uint64_t start = i - 1;
            push_match(start, prev_len, prev_dist);
            for (std::uint64_t p = i; p < start + prev_len; ++p) {
                if (p + kMinMatch <= data_end) insert(p);
            }
            i = start + prev_len;
        } else {
            push_literal(i - 1);
        }
    }
    pos_ = i;
    if (final) flush_block(true);
}

void Deflater::write_stored(std::uint64_t start, std::uint64_t end, bool final) {
    do {
        const std::uint64_t n = std::min<std::uint64_t>(end - start, 65535);
        const bool last = final && start + n == end;
        bits_.put(last ? 1u : 0u, 1);
        bits_.put(0, 2);  // BTYPE 00
        bits_.align();
        bits_.put(static_cast<std::uint32_t>(n), 16);
        bits_.put(static_cast<std::uint32_t>(~n & 0xFFFFu), 16);
        out_.insert(out_.end(), at(start), at(start) + n);
        start += n;
        ++stats_.stored_blocks;
    } while (start < end);
}

void Deflater::flush_block(bool final) {
    const std::uint64_t start = block_start_;
    const std::uint64_t end = token_end_;

    std::vector<std::uint32_t> lit_freq(kNumLitLen, 0), dist_freq(kNumDist, 0);
    for (const Token& t : tokens_) {
        if (t.dist == 0) {
            ++lit_freq[t.litlen];
        } else {
            ++lit_freq[257 + kLengthCode[t.litlen]];
            ++dist_freq[dist_code(t.dist)];
        }
    }
    lit_freq[kEndOfBlock] = 1;

    // Bits for the token data under given code lengths (extra bits included).
    auto data_bits = [&](auto lit_bits, auto dist_bits) {
        std::uint64_t bits = lit_bits(kEndOfBlock);
        for (const Token& t : tokens_) {
            if (t.dist == 0) {
                bits += lit_bits(t.litlen);
            } else {
                const unsigned lc = kLengthCode[t.litlen];
                const unsigned dc = dist_code(t.dist);
                bits += lit_bits(257 + lc) + kLengthExtra[lc] + dist_bits(dc) + kDistExtra[dc];
            }
        }
        return bits;
    };

    // Dynamic block: package-merge lengths, then the header.
    std::vector<std::uint32_t> lf = lit_freq, df = dist_freq;
    ensure_two_symbols(lf);
    ensure_two_symbols(df);
    const auto lit_len = package_merge_lengths(lf, 15);
    const auto dist_len = package_merge_lengths(df, 15);
    std::size_t hlit = kNumLitLen;
    while (hlit > 257 && lit_len[hlit - 1] == 0) --hlit;
    std::size_t hdist = kNumDist;
    while (hdist > 1 && dist_len[hdist - 1] == 0) --hdist;
    std::vector<std::uint8_t> all_lens(lit_len.begin(), lit_len.begin() + static_cast<std::ptrdiff_t>(hlit));
    all_lens.insert(all_lens.end(), dist_len.begin(), dist_len.begin() + static_cast<std::ptrdiff_t>(hdist));
    const auto cl_syms = rle_code_lengths(all_lens);
    std::vector<std::uint32_t> cl_freq(kNumCodeLen, 0);
    for (auto s : cl_syms) ++cl_freq[s.sym];
    ensure_two_symbols(cl_freq);
    const auto cl_len = package_merge_lengths(cl_freq, 7);
    std::size_t hclen = kNumCodeLen;
    while (hclen > 4 && cl_len[kCodeLenOrder[hclen - 1]] == 0) --hclen;

    std::uint64_t dyn_bits = 3 + 5 + 5 + 4 + 3 * hclen;
    for (auto s : cl_syms) dyn_bits += cl_len[s.sym] + cl_extra_bits(s.sym);
    dyn_bits += data_bits([&](unsigned s) { return lit_len[s]; }, [&](unsigned s) { return dist_len[s]; });

    const std::uint64_t fixed_bits = 3 + data_bits(fixed_litlen_bits, [](unsigned) { return 5u; });

    const std::uint64_t n = end - start;
    const std::uint64_t pieces = std::max<std::uint64_t>(1, (n + 65534) / 65535);
    const std::uint64_t stored_bits = pieces * (3 + 7 + 32) + 8 * n;

    if (stored_bits <= fixed_bits && stored_bits <= dyn_bits) {
        write_stored(start, end, final);
    } else {
        const bool dynamic = dyn_bits < fixed_bits;
        std::vector<std::uint8_t> ll(kNumLitLen + 2), dl(kNumDist);
        if (dynamic) {
            std::copy(lit_len.begin(), lit_len.end(), ll.begin());
            std::copy(dist_len.begin(), dist_len.end(), dl.begin());
        } else {
            for (unsigned s = 0; s < ll.size(); ++s) ll[s] = static_cast<std::uint8_t>(fixed_litlen_bits(s));
            std::fill(dl.begin(), dl.end(), 5);
        }
        const auto lc = canonical_codes(ll);
        const auto dc = canonical_codes(dl);

        bits_.put(final ? 1u : 0u, 1);
        bits_.put(dynamic ? 2u : 1u, 2);
        if (dynamic) {
            const auto clc = canonical_codes(cl_len);
            bits_.put(static_cast<std::uint32_t>(hlit - 257), 5);
            bits_.put(static_cast<std::uint32_t>(hdist - 1), 5);
            bits_.put(static_cast<std::uint32_t>(hclen - 4), 4);
            for (std::size_t k = 0; k < hclen; ++k) bits_.put(cl_len[kCodeLenOrder[k]], 3);
            for (auto s : cl_syms) {
                bits_.put_code(clc[s.sym], cl_len[s.sym]);
                if (const unsigned eb = cl_extra_bits(s.sym)) bits_.put(s.extra, eb);
            }
            ++stats_.dynamic_blocks;
        } else {
            ++stats_.fixed_blocks;
        }
        for (const Token& t : tokens_) {
            if (t.dist == 0) {
                bits_.put_code(lc[t.litlen], ll[t.litlen]);
            } else {
                const unsigned l = kLengthCode[t.litlen];
                bits_.put_code(lc[257 + l], ll[257 + l]);
                if (kLengthExtra[l]) bits_.put(t.litlen - kLengthBase[l], kLengthExtra[l]);
                const unsigned d = dist_code(t.dist);
                bits_.put_code(dc[d], dl[d]);
                if (kDistExtra[d]) bits_.put(t.dist - kDistBase[d], kDistExtra[d]);
            }
        }
        bits_.put_code(lc[kEndOfBlock], ll[kEndOfBlock]);
    }
    tokens_.clear();
    block_start_ = end;
}

void Deflater::slide_window() {
    // Keep the last 32 KB before pos_ for matches; drop the rest once it is
    // at least one chunk, so the copy cost stays O(1) per input byte.
    if (pos_ < base_ + kWindow) return;
    const std::uint64_t drop = pos_ - kWindow - base_;
    if (drop < kChunk) return;
    buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(drop));
    base_ += drop;
}

void Deflater::update(std::span<const std::uint8_t> input, std::vector<std::uint8_t>& out) {
    if (finished_) throw std::logic_error("Deflater::update after finish");
    buf_.insert(buf_.end(), input.begin(), input.end());
    // Compress a chunk only when a full match's worth of bytes follows it.
    while (base_ + buf_.size() >= pos_ + kChunk + kMaxMatch) {
        compress_until(pos_ + kChunk, false);
        slide_window();
    }
    out.insert(out.end(), out_.begin(), out_.end());
    out_.clear();
}

void Deflater::finish(std::vector<std::uint8_t>& out) {
    if (finished_) throw std::logic_error("Deflater::finish called twice");
    const std::uint64_t end = base_ + buf_.size();
    while (end - pos_ > kChunk) compress_until(pos_ + kChunk, false);
    compress_until(end, true);
    bits_.align();
    finished_ = true;
    out.insert(out.end(), out_.begin(), out_.end());
    out_.clear();
}

}  // namespace shrinkr
