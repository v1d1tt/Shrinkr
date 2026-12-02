// libFuzzer target for the PNG reader. A crash, a sanitizer report or a
// hang is a bug; an error result is the expected outcome for most inputs.
#include <cstddef>
#include <cstdint>
#include <span>

#include "shrinkr/png.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    constexpr std::size_t kMaxPixels = 1 << 20;  // keeps each run fast
    const auto r = shrinkr::png_decode(std::span(data, size), kMaxPixels);
    // Property: whatever our reader accepts, our writer must keep exactly.
    if (r.ok && r.image.pixels() <= 4096) {
        shrinkr::PngEncodeOptions o;
        o.max_mode = false;
        o.zero_transparent = false;
        const auto again = shrinkr::png_decode(shrinkr::png_encode(r.image, o), kMaxPixels);
        if (!again.ok || !shrinkr::same_pixels(again.image, r.image)) __builtin_trap();
    }
    return 0;
}
