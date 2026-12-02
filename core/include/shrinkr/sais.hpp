#pragma once
// Suffix array by SA-IS (Nong, Zhang and Chan, 2009): linear time.

#include <cstdint>
#include <span>
#include <vector>

namespace shrinkr {

// Suffix array of `s`: the start positions of all suffixes of s in sorted
// order. A suffix that is a prefix of another sorts first (as if s ended
// with a sentinel smaller than every symbol). Every value of s must be in
// [0, upper]. O(n) time.
[[nodiscard]] std::vector<std::int32_t> sa_is(std::span<const std::int32_t> s, std::int32_t upper);

// Suffix array of a byte string. Input length must be below 2^31.
[[nodiscard]] std::vector<std::int32_t> suffix_array(std::span<const std::uint8_t> bytes);

}  // namespace shrinkr
