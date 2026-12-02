#include "shrinkr/deflate_max.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>

#include "deflate_block.hpp"
#include "shrinkr/crc32.hpp"
#include "shrinkr/deflate_tables.hpp"

namespace shrinkr {
namespace {

using namespace deflate;
using detail::dist_code;
using detail::length_code;

std::uint32_t hash3(const std::uint8_t* p, unsigned bits) {
    const std::uint32_t v = std::uint32_t{p[0]} | (std::uint32_t{p[1]} << 8) | (std::uint32_t{p[2]} << 16);
    return (v * 2654435761u) >> (32 - bits);
}

}  // namespace

// ---- Binary-tree match finder ----------------------------------------------
//
// Each window slot holds two links: son_[2k] to the subtree of positions
// whose suffix is smaller than position k's, son_[2k + 1] to the larger
// ones. A new position becomes the root of its hash bucket's tree; the walk
// down splits the old tree into its new left and right subtrees, like an
// insertion at the root of a binary search tree.
//
// All comparisons stop at 258 bytes, so the tree is ordered by the first 258
// bytes of each suffix. len_small and len_large are the bytes the current
// suffix shares with the last smaller and larger node seen: every node
// further down lies between those two, so it shares at least the smaller of
// the two and the comparison can start there.

BinaryTreeMatcher::BinaryTreeMatcher(std::span<const std::uint8_t> data, unsigned max_depth)
    : data_(data), max_depth_(max_depth), head_(std::size_t{1} << kHashBits, kNone), son_(2 * std::size_t{kWindow}, kNone) {
    if (data.size() >= kNone) throw std::length_error("input too large for max mode");
}

void BinaryTreeMatcher::reset() { std::fill(head_.begin(), head_.end(), kNone); }

void BinaryTreeMatcher::find(std::uint32_t pos, std::vector<Match>& out) {
    const std::size_t avail = data_.size() - pos;
    if (avail < kMinMatch) return;
    const std::uint8_t* cur = data_.data() + pos;
    std::uint32_t& root = head_[hash3(cur, kHashBits)];
    std::uint32_t cand = root;
    std::uint32_t best = kMinMatch - 1;
    std::uint32_t len_small = 0, len_large = 0;
    unsigned depth = max_depth_;

    if (avail < kMaxMatch) {
        // The last 257 positions: comparisons would stop early and change
        // the tree's order, so only search, never insert.
        const auto limit = static_cast<std::uint32_t>(avail);
        while (cand != kNone && pos - cand < kWindow && depth-- > 0) {
            const std::uint32_t delta = pos - cand;
            const std::uint32_t* pair = &son_[2 * (cand & (kWindow - 1))];
            const std::uint8_t* pb = cur - delta;
            std::uint32_t len = std::min(len_small, len_large);
            while (len < limit && pb[len] == cur[len]) ++len;
            if (len > best) {
                best = len;
                out.push_back({static_cast<std::uint16_t>(len), static_cast<std::uint16_t>(delta)});
            }
            if (len == limit) break;
            if (pb[len] < cur[len]) {
                cand = pair[1];
                len_small = len;
            } else {
                cand = pair[0];
                len_large = len;
            }
        }
        return;
    }

    root = pos;
    std::uint32_t* ptr_small = &son_[2 * (pos & (kWindow - 1))];  // where the next smaller node goes
    std::uint32_t* ptr_large = ptr_small + 1;                      // where the next larger node goes
    for (;;) {
        if (cand == kNone || pos - cand >= kWindow || depth-- == 0) {
            *ptr_small = *ptr_large = kNone;
            return;
        }
        const std::uint32_t delta = pos - cand;
        std::uint32_t* pair = &son_[2 * (cand & (kWindow - 1))];
        const std::uint8_t* pb = cur - delta;
        std::uint32_t len = std::min(len_small, len_large);
        while (len < kMaxMatch && pb[len] == cur[len]) ++len;
        if (len > best) {
            best = len;
            out.push_back({static_cast<std::uint16_t>(len), static_cast<std::uint16_t>(delta)});
        }
        if (len == kMaxMatch) {
            // Equal in the first 258 bytes: the new node takes the old
            // node's place and children, and the old node leaves the tree.
            *ptr_small = pair[0];
            *ptr_large = pair[1];
            return;
        }
        if (pb[len] < cur[len]) {
            *ptr_small = cand;
            ptr_small = &pair[1];
            cand = *ptr_small;
            len_small = len;
        } else {
            *ptr_large = cand;
            ptr_large = &pair[0];
            cand = *ptr_large;
            len_large = len;
        }
    }
}

// ---- Optimal parsing ---------------------------------------------------------

namespace {

// Bits for each literal, each match length (code + extra bits) and each
// distance code (code + extra bits).
struct CostModel {
    std::array<double, 256> lit{};
    std::array<double, kMaxMatch + 1> len{};
    std::array<double, kNumDist> dist{};
};

// The fixed Huffman code: a first guess before any counts exist.
CostModel fixed_model() {
    CostModel m;
    for (unsigned s = 0; s < 256; ++s) m.lit[s] = s < 144 ? 8 : 9;
    for (unsigned l = kMinMatch; l <= kMaxMatch; ++l) {
        const unsigned lc = length_code(l);
        m.len[l] = (257 + lc < 280 ? 7 : 8) + kLengthExtra[lc];
    }
    for (unsigned d = 0; d < kNumDist; ++d) m.dist[d] = 5 + kDistExtra[d];
    return m;
}

// Costs from the symbol counts of a parse: a symbol used c times out of n
// costs log2(n / c) bits (its information content). An unused symbol is
// priced as if it were used once.
CostModel model_from(const detail::SymbolCounts& c) {
    auto bits_of = [](auto& counts, double fallback) {
        double total = 0;
        for (auto v : counts) total += v;
        std::array<double, std::tuple_size_v<std::remove_reference_t<decltype(counts)>>> b{};
        for (std::size_t s = 0; s < b.size(); ++s) {
            b[s] = total == 0 ? fallback : std::log2(total / std::max<double>(counts[s], 1));
        }
        return b;
    };
    const auto lit = bits_of(c.lit, 8);
    const auto dist = bits_of(c.dist, 5);
    CostModel m;
    for (unsigned s = 0; s < 256; ++s) m.lit[s] = lit[s];
    for (unsigned l = kMinMatch; l <= kMaxMatch; ++l) {
        const unsigned lc = length_code(l);
        m.len[l] = lit[257 + lc] + kLengthExtra[lc];
    }
    for (unsigned d = 0; d < kNumDist; ++d) m.dist[d] = dist[d] + kDistExtra[d];
    return m;
}

// The matches of every position of one segment, found once and reused by
// every pass: matches[offs[i] .. offs[i + 1]) belong to segment byte i.
struct SegmentMatches {
    std::vector<Match> matches;
    std::vector<std::uint32_t> offs;
};

// Shortest path from byte `a` to byte `b` of the segment. Node i = "the
// first i bytes are coded"; a literal is an edge i -> i + 1, a match of
// length L an edge i -> i + L. Forward dynamic programming in byte order
// visits the nodes in topological order, so one sweep finds the cheapest
// path; walking the stored choices back from b gives the tokens.
std::vector<LzToken> optimal_parse(const std::uint8_t* seg, const SegmentMatches& sm, std::size_t a, std::size_t b,
                                   const CostModel& m) {
    const std::size_t n = b - a;
    std::vector<double> cost(n + 1, std::numeric_limits<double>::infinity());
    std::vector<LzToken> choice(n + 1);
    cost[0] = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const double here = cost[i];
        const std::uint8_t byte = seg[a + i];
        if (here + m.lit[byte] < cost[i + 1]) {
            cost[i + 1] = here + m.lit[byte];
            choice[i + 1] = {byte, 0};
        }
        const std::size_t left = n - i;
        unsigned prev_len = kMinMatch - 1;
        for (std::uint32_t k = sm.offs[a + i]; k < sm.offs[a + i + 1] && prev_len < left; ++k) {
            const Match mt = sm.matches[k];
            const double dcost = m.dist[dist_code(mt.dist)];
            const unsigned top = static_cast<unsigned>(std::min<std::size_t>(mt.len, left));
            // Every length up to this match's length can use its distance.
            for (unsigned l = prev_len + 1; l <= top; ++l) {
                const double c = here + m.len[l] + dcost;
                if (c < cost[i + l]) {
                    cost[i + l] = c;
                    choice[i + l] = {static_cast<std::uint16_t>(l), mt.dist};
                }
            }
            prev_len = mt.len;
        }
    }
    std::vector<LzToken> tokens;
    for (std::size_t i = n; i > 0;) {
        const LzToken t = choice[i];
        tokens.push_back(t);
        i -= t.dist == 0 ? 1 : t.litlen;
    }
    std::reverse(tokens.begin(), tokens.end());
    return tokens;
}

std::size_t token_bytes(const LzToken& t) { return t.dist == 0 ? 1 : t.litlen; }

// ---- Block splitting ---------------------------------------------------------

class Splitter {
public:
    Splitter(std::span<const LzToken> tokens, unsigned max_blocks) : tokens_(tokens), max_blocks_(max_blocks) {
        start_.resize(tokens.size() + 1);
        for (std::size_t k = 0; k < tokens.size(); ++k) start_[k + 1] = start_[k] + token_bytes(tokens[k]);
    }

    // Byte offsets (relative to the tokens' first byte) where blocks start,
    // after the first block. Sorted.
    std::vector<std::size_t> split() {
        blocks_ = 1;
        cuts_.clear();
        split_range(0, tokens_.size());
        std::sort(cuts_.begin(), cuts_.end());
        return cuts_;
    }

private:
    std::uint64_t cost(std::size_t l, std::size_t r) const {
        return detail::best_block_bits(tokens_.subspan(l, r - l), start_[r] - start_[l]);
    }

    // Find the split point p in (l, r) with the smallest cost(l, p) +
    // cost(p, r): sample 9 points, narrow to the best one's neighbours,
    // repeat. The cost is not convex in p, so this finds a good point, not
    // always the best one; it needs O(log) evaluations instead of O(r - l).
    void split_range(std::size_t l, std::size_t r) {
        constexpr std::size_t kMinTokens = 64;
        constexpr std::size_t kProbes = 9;
        if (blocks_ >= max_blocks_ || r - l < 2 * kMinTokens) return;
        std::size_t lo = l + kMinTokens, hi = r - kMinTokens;
        std::size_t best_p = lo;
        std::uint64_t best = std::numeric_limits<std::uint64_t>::max();
        auto eval = [&](std::size_t p) {
            const std::uint64_t v = cost(l, p) + cost(p, r);
            if (v < best) {
                best = v;
                best_p = p;
            }
        };
        while (hi - lo > kProbes) {
            const std::size_t step = (hi - lo) / kProbes;
            for (std::size_t j = 0; j <= kProbes; ++j) eval(lo + j * step);
            lo = best_p > lo + step ? best_p - step : lo;
            hi = std::min(hi, best_p + step);
        }
        for (std::size_t p = lo; p <= hi; ++p) eval(p);
        if (best >= cost(l, r)) return;
        ++blocks_;
        cuts_.push_back(start_[best_p]);
        split_range(l, best_p);
        split_range(best_p, r);
    }

    std::span<const LzToken> tokens_;
    unsigned max_blocks_;
    unsigned blocks_ = 1;
    std::vector<std::size_t> start_;  // byte offset of each token
    std::vector<std::size_t> cuts_;
};

}  // namespace

std::vector<std::uint8_t> deflate_max(std::span<const std::uint8_t> input, const MaxParams& params,
                                      DeflateStats* stats_out) {
    std::vector<std::uint8_t> out;
    BitWriter bits(out);
    DeflateStats stats;
    BinaryTreeMatcher finder(input, params.max_depth);
    const std::size_t n = input.size();
    if (n == 0) detail::write_block(bits, out, {}, nullptr, 0, true, stats);

    SegmentMatches sm;
    for (std::size_t seg_start = 0; seg_start < n;) {
        const std::size_t seg_len = std::min(params.segment, n - seg_start);
        const bool last_segment = seg_start + seg_len == n;
        const std::uint8_t* seg = input.data() + seg_start;

        if (detail::looks_incompressible(seg, seg_len)) {
            detail::write_stored(bits, out, seg, seg_len, last_segment, stats);
            ++stats.entropy_skips;
            finder.reset();  // the tree has no nodes for this part
            seg_start += seg_len;
            continue;
        }

        sm.matches.clear();
        sm.offs.assign(seg_len + 1, 0);
        for (std::size_t i = 0; i < seg_len; ++i) {
            sm.offs[i] = static_cast<std::uint32_t>(sm.matches.size());
            finder.find(static_cast<std::uint32_t>(seg_start + i), sm.matches);
        }
        sm.offs[seg_len] = static_cast<std::uint32_t>(sm.matches.size());

        // First parse with fixed-code costs, only to place the block splits.
        const std::vector<LzToken> first = optimal_parse(seg, sm, 0, seg_len, fixed_model());
        std::vector<std::size_t> bounds = Splitter(first, params.max_blocks).split();
        bounds.insert(bounds.begin(), 0);
        bounds.push_back(seg_len);

        // Each block: repeat the parse with costs from the previous parse,
        // and keep the parse whose block is smallest.
        std::size_t tok = 0;
        for (std::size_t k = 0; k + 1 < bounds.size(); ++k) {
            const std::size_t a = bounds[k], b = bounds[k + 1];
            const std::size_t tok_start = tok;
            for (std::size_t covered = 0; covered < b - a; ++tok) covered += token_bytes(first[tok]);
            std::vector<LzToken> best(first.begin() + static_cast<std::ptrdiff_t>(tok_start),
                                      first.begin() + static_cast<std::ptrdiff_t>(tok));
            std::uint64_t best_bits = detail::best_block_bits(best, b - a);
            CostModel model = model_from(detail::count_symbols(best));
            for (unsigned pass = 0; pass < params.passes; ++pass) {
                std::vector<LzToken> t = optimal_parse(seg, sm, a, b, model);
                const std::uint64_t t_bits = detail::best_block_bits(t, b - a);
                model = model_from(detail::count_symbols(t));
                if (t_bits < best_bits) {
                    best_bits = t_bits;
                    best = std::move(t);
                }
            }
            detail::write_block(bits, out, best, seg + a, b - a, last_segment && b == seg_len, stats);
        }
        seg_start += seg_len;
    }
    bits.align();
    if (stats_out) *stats_out = stats;
    return out;
}

std::vector<std::uint8_t> gzip_compress_max(std::span<const std::uint8_t> input, const MaxParams& params) {
    // XFL = 2: "compressor used maximum compression, slowest algorithm".
    std::vector<std::uint8_t> out = {0x1f, 0x8b, 0x08, 0x00, 0, 0, 0, 0, 0x02, 0xff};
    const auto body = deflate_max(input, params);
    out.insert(out.end(), body.begin(), body.end());
    const std::uint32_t trailer[2] = {crc32(input), static_cast<std::uint32_t>(input.size() & 0xFFFFFFFFu)};
    for (std::uint32_t v : trailer) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>((v >> (8 * i)) & 0xFFu));
    }
    return out;
}

}  // namespace shrinkr
