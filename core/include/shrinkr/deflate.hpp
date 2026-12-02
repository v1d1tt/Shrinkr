#pragma once
// DEFLATE compressor, fast mode (RFC 1951).
//
// LZ77: hash chains on 3-byte prefixes over a 32 KB window, with lazy
// matching (the zlib level-6 method). Each block is written in whichever
// of the three block types is smallest: stored, fixed Huffman, or dynamic
// Huffman with package-merge code lengths. A chunk whose sampled byte
// entropy is near 8 bits per byte (already compressed data) skips the
// match search and is stored.

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "shrinkr/bit_writer.hpp"

namespace shrinkr {

struct DeflateStats {
    std::uint32_t stored_blocks = 0;
    std::uint32_t fixed_blocks = 0;
    std::uint32_t dynamic_blocks = 0;
    std::uint32_t entropy_skips = 0;  // chunks stored without a match search
};

// Tuning of the match finder (defaults = zlib level 6).
struct MatchParams {
    unsigned max_chain = 128;   // candidates checked per position
    unsigned good_length = 8;   // above this previous match, check 1/4 of the chain
    unsigned max_lazy = 16;     // do not look for a better match above this length
    unsigned nice_length = 128; // stop at a match this long
};

class Deflater {
public:
    explicit Deflater(MatchParams params = {});
    Deflater(const Deflater&) = delete;
    Deflater& operator=(const Deflater&) = delete;

    // Append input; compressed bytes that are ready are appended to `out`.
    void update(std::span<const std::uint8_t> input, std::vector<std::uint8_t>& out);
    // Compress the rest and write the final block.
    void finish(std::vector<std::uint8_t>& out);

    [[nodiscard]] const DeflateStats& stats() const noexcept { return stats_; }

    // Input bytes per LZ77 chunk (the unit of the entropy check).
    static constexpr std::size_t kChunk = 256 * 1024;
    // Most tokens in one block; each block gets its own Huffman tables.
    static constexpr std::size_t kMaxTokens = 16384;

private:
    struct Token {
        std::uint16_t litlen;  // literal byte, or match length 3-258
        std::uint16_t dist;    // 0 for a literal, else 1-32768
    };

    void compress_until(std::uint64_t end, bool final);
    std::uint32_t longest_match(std::uint64_t pos, std::uint64_t data_end, unsigned prev_len,
                                std::uint32_t& dist) const;
    void insert(std::uint64_t pos);
    void push_literal(std::uint64_t pos);
    void push_match(std::uint64_t pos, unsigned len, unsigned dist);
    void flush_block(bool final);
    void write_stored(std::uint64_t start, std::uint64_t end, bool final);
    bool looks_incompressible(std::uint64_t start, std::uint64_t end) const;
    void slide_window();
    [[nodiscard]] const std::uint8_t* at(std::uint64_t pos) const { return buf_.data() + (pos - base_); }

    MatchParams params_;
    std::vector<std::uint8_t> out_;
    BitWriter bits_{out_};
    std::vector<std::uint8_t> buf_;  // window + not yet compressed input
    std::uint64_t base_ = 0;         // stream position of buf_[0]
    std::uint64_t pos_ = 0;          // next position to compress
    std::vector<std::int64_t> head_; // hash -> last position with that hash
    std::vector<std::int64_t> prev_; // position % window -> previous position, same hash
    std::vector<Token> tokens_;
    std::uint64_t block_start_ = 0;  // first input position of the current block
    std::uint64_t token_end_ = 0;    // position after the last token
    bool finished_ = false;
    DeflateStats stats_;
};

}  // namespace shrinkr
