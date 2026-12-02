#pragma once
// DEFLATE compressor, max mode. The output is a standard DEFLATE stream
// (any gunzip opens it); only the encoder spends more time.
//
// 1. Binary-tree match finder: every earlier position in the 32 KB window
//    sits in a binary search tree ordered by the bytes that follow it. One
//    walk down the tree inserts the current position and reports the
//    longest match for each new length on the way.
// 2. Optimal parsing: each input position is a node of a DAG, each literal
//    or match an edge weighted by its cost in bits; the cheapest path is
//    found by dynamic programming. The costs come from the symbol counts of
//    the previous parse, so the parse is repeated a few times ("passes").
// 3. Block splitting: a split point is kept when two blocks with their own
//    Huffman tables cost less than one.

#include <cstdint>
#include <span>
#include <vector>

#include "shrinkr/deflate.hpp"

namespace shrinkr {

struct MaxParams {
    unsigned passes = 5;            // cost-model passes per block
    unsigned max_depth = 64;        // tree nodes visited per position
    unsigned max_blocks = 16;       // blocks per segment, at most
    std::size_t segment = 1 << 20;  // input bytes parsed at a time
};

// A match found by the match finder.
struct Match {
    std::uint16_t len;   // 3-258
    std::uint16_t dist;  // 1-32767
};

// Binary-tree match finder (the "bt" method of LZMA) over one buffer.
// Call find() for consecutive positions, starting at 0 or after reset().
class BinaryTreeMatcher {
public:
    BinaryTreeMatcher(std::span<const std::uint8_t> data, unsigned max_depth);

    // Insert `pos` into the tree and append its matches to `out`, in order
    // of increasing length; each one is the closest match the walk saw with
    // that length. Positions with fewer than 3 bytes left get no matches
    // and are not inserted.
    void find(std::uint32_t pos, std::vector<Match>& out);

    // Forget every earlier position (after a part that was not searched).
    void reset();

    static constexpr std::uint32_t kWindow = 32768;  // dist < kWindow

private:
    static constexpr std::uint32_t kNone = 0xFFFFFFFFu;
    static constexpr unsigned kHashBits = 16;

    std::span<const std::uint8_t> data_;
    unsigned max_depth_;
    std::vector<std::uint32_t> head_;  // hash of 3 bytes -> root position
    std::vector<std::uint32_t> son_;   // 2 per window slot: smaller, larger child
};

// Raw DEFLATE stream (RFC 1951) of `input`, max mode.
[[nodiscard]] std::vector<std::uint8_t> deflate_max(std::span<const std::uint8_t> input, const MaxParams& params = {},
                                                    DeflateStats* stats = nullptr);

// gzip file (RFC 1952) of `input`, max mode.
[[nodiscard]] std::vector<std::uint8_t> gzip_compress_max(std::span<const std::uint8_t> input,
                                                          const MaxParams& params = {});

}  // namespace shrinkr
