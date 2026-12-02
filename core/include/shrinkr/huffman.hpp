#pragma once
// Huffman code lengths and canonical codes.

#include <cstdint>
#include <span>
#include <vector>

namespace shrinkr {

// Optimal code lengths with no code longer than `max_bits`, by the
// package-merge algorithm (Larmore and Hirschberg, 1990). Symbols with
// frequency 0 get length 0. If only one symbol is used it gets length 1.
// Requires 2^max_bits >= number of used symbols. O(n * max_bits) items.
std::vector<std::uint8_t> package_merge_lengths(std::span<const std::uint32_t> freqs, unsigned max_bits);

// Canonical codes from code lengths (RFC 1951 section 3.2.2), most
// significant bit first. Symbols with length 0 get code 0.
std::vector<std::uint16_t> canonical_codes(std::span<const std::uint8_t> lengths);

}  // namespace shrinkr
