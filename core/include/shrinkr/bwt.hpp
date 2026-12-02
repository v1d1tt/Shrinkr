#pragma once
// The model stages of the .shr format: Burrows-Wheeler transform,
// move-to-front, and zero-run coding.

#include <cstdint>
#include <span>
#include <vector>

namespace shrinkr {

// Burrows-Wheeler transform of T, with a virtual end marker $ that sorts
// before every byte. Sort all n + 1 rotations of T$; the transform is the
// last column. `last` holds that column without the $; `primary` is the row
// where the $ was (1 <= primary <= n for n >= 1, 0 for empty input).
struct Bwt {
    std::vector<std::uint8_t> last;
    std::uint32_t primary = 0;
};
[[nodiscard]] Bwt bwt_forward(std::span<const std::uint8_t> data);

// Inverse transform by LF-mapping, O(n). Returns false if (last, primary)
// is not the transform of any string.
[[nodiscard]] bool bwt_inverse(std::span<const std::uint8_t> last, std::uint32_t primary,
                               std::vector<std::uint8_t>& out);

// Move-to-front: each byte becomes its index in a list of all 256 byte
// values, and then moves to the front of the list. Runs become zeros.
[[nodiscard]] std::vector<std::uint8_t> mtf_encode(std::span<const std::uint8_t> data);
[[nodiscard]] std::vector<std::uint8_t> mtf_decode(std::span<const std::uint8_t> ranks);

// Zero-run coding of move-to-front output (the bzip2 method). A run of r
// zeros is written as r in bijective base 2, least significant digit
// first, with digit 1 = RUNA (symbol 0) and digit 2 = RUNB (symbol 1). A
// non-zero rank v becomes symbol v + 1. Alphabet: 257 symbols.
inline constexpr unsigned kZrlAlphabet = 257;
[[nodiscard]] std::vector<std::uint16_t> zero_run_encode(std::span<const std::uint8_t> ranks);
// Decode exactly `n` ranks; false if the symbols do not make exactly n.
[[nodiscard]] bool zero_run_decode(std::span<const std::uint16_t> symbols, std::size_t n,
                                   std::vector<std::uint8_t>& ranks);

}  // namespace shrinkr
