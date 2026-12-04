#pragma once
// zlib stream (RFC 1950): a 2-byte header, a raw DEFLATE stream and an
// Adler-32 checksum of the data. PNG stores its pixels in this format.

#include <cstdint>
#include <span>
#include <vector>

#include "shrinkr/inflate.hpp"

namespace shrinkr {

// Adler-32 (RFC 1950 section 8.2): two sums modulo 65521.
[[nodiscard]] std::uint32_t adler32(std::span<const std::uint8_t> bytes, std::uint32_t start = 1) noexcept;

// Wrap a raw DEFLATE stream of `data` in a zlib header and trailer.
// `level_bits` is FLEVEL (0-3), only a hint for readers; 3 = slowest.
[[nodiscard]] std::vector<std::uint8_t> zlib_wrap(std::span<const std::uint8_t> deflated,
                                                  std::span<const std::uint8_t> data, unsigned level_bits = 3);

// Decode a zlib stream; checks the header and the Adler-32.
[[nodiscard]] InflateResult zlib_decompress(std::span<const std::uint8_t> input, std::size_t max_output);

}  // namespace shrinkr
