#pragma once
// DEFLATE block coding, shared by fast mode (deflate.cpp) and max mode
// (deflate_max.cpp): symbol counts, the exact size of a block in each of
// the three block types, and the block writer.

#include <array>
#include <cstdint>
#include <span>

#include "shrinkr/bit_writer.hpp"
#include "shrinkr/deflate.hpp"
#include "shrinkr/deflate_tables.hpp"

namespace shrinkr::detail {

// length 3-258 -> length code 0-28 (symbol 257 + code).
unsigned length_code(unsigned len);
// distance 1-32768 -> distance code 0-29.
unsigned dist_code(unsigned dist);

// How often each symbol is used in a list of tokens, plus the extra bits
// of all lengths and distances. The end-of-block symbol is counted once.
struct SymbolCounts {
    std::array<std::uint32_t, deflate::kNumLitLen> lit{};
    std::array<std::uint32_t, deflate::kNumDist> dist{};
    std::uint64_t extra_bits = 0;
};
SymbolCounts count_symbols(std::span<const LzToken> tokens);

// Exact size in bits of a block with these tokens, for each block type.
// `raw_len` is the number of input bytes the tokens cover.
std::uint64_t dynamic_block_bits(const SymbolCounts& counts);
std::uint64_t fixed_block_bits(const SymbolCounts& counts);
std::uint64_t stored_block_bits(std::uint64_t raw_len);
// The smallest of the three.
std::uint64_t best_block_bits(std::span<const LzToken> tokens, std::uint64_t raw_len);

// Write one block of whichever type is smallest. `raw` holds the `raw_len`
// input bytes the tokens cover (used for a stored block), or is null if
// they are no longer available; then the block is never stored.
void write_block(BitWriter& bits, std::vector<std::uint8_t>& out, std::span<const LzToken> tokens,
                 const std::uint8_t* raw, std::uint64_t raw_len, bool final, DeflateStats& stats);

// Write `raw_len` bytes as stored blocks of at most 65 535 bytes each.
void write_stored(BitWriter& bits, std::vector<std::uint8_t>& out, const std::uint8_t* raw, std::uint64_t raw_len,
                  bool final, DeflateStats& stats);

// Order-0 byte entropy of up to 8 samples of 4 KB spread over the data is
// above 7.97 bits per byte: already compressed, not worth a match search.
bool looks_incompressible(const std::uint8_t* data, std::uint64_t len);

}  // namespace shrinkr::detail
