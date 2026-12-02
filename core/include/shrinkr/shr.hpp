#pragma once
// The .shr format: Shrinkr's own lossless format (BWT + MTF + zero runs +
// rANS). Layout (all numbers little-endian), see docs/adr/0004:
//
//   header   89 'S' 'H' 'R'  magic
//            u8              version (1)
//            u8              log2 of the block size (10-24)
//   block    u32 raw_len     bytes this block decodes to (1 .. block size)
//            u32 crc32       CRC-32 of those bytes
//            u32 primary     BWT row of the end marker (1 .. raw_len)
//            u32 symbols     zero-run symbols in the block (1 .. raw_len)
//            u32 payload_len bytes that follow
//            payload         see below
//   end      u32 0           (a block with raw_len 0)
//            u64 total       bytes of the whole original
//
// Payload: varint K (1-16), K frequency tables over the 257 zero-run
// symbols, then (if K > 1) one table over the K selectors, then the rANS
// stream. The symbols are coded in groups of 64; with K > 1 each group
// starts with its selector, the number of the table its symbols use.
//
// Frequency table: varint b (0-15), varint used-symbol count, then per used
// symbol varint (symbol - previous used symbol - 1; the first: the symbol)
// and varint (frequency - 1). The frequencies sum to 2^b; the coder shifts
// them up to 2^15.

#include <cstdint>
#include <span>
#include <vector>

#include "shrinkr/inflate.hpp"

namespace shrinkr {

inline constexpr std::uint8_t kShrVersion = 1;
inline constexpr unsigned kShrDefaultBlockLog2 = 20;  // 1 MiB blocks

// Streaming writer: update() in any number of parts, then finish() once.
// Each full block is compressed as soon as it is buffered.
class ShrWriter {
public:
    explicit ShrWriter(unsigned block_log2 = kShrDefaultBlockLog2);
    void update(std::span<const std::uint8_t> input, std::vector<std::uint8_t>& out);
    void finish(std::vector<std::uint8_t>& out);

private:
    void write_block(std::span<const std::uint8_t> block, std::vector<std::uint8_t>& out);

    unsigned block_log2_;
    std::vector<std::uint8_t> pending_;
    std::uint64_t total_ = 0;
    bool header_written_ = false;
    bool finished_ = false;
};

// One-shot helpers.
[[nodiscard]] std::vector<std::uint8_t> shr_compress(std::span<const std::uint8_t> input,
                                                     unsigned block_log2 = kShrDefaultBlockLog2);

// Decode a .shr file. Output larger than `max_output` is an error. Every
// input is untrusted: errors are reported, never undefined behaviour.
[[nodiscard]] InflateResult shr_decompress(std::span<const std::uint8_t> input, std::size_t max_output);

// True if the bytes start with the .shr magic.
[[nodiscard]] bool is_shr(std::span<const std::uint8_t> input) noexcept;

}  // namespace shrinkr
