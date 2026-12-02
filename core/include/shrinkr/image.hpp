#pragma once
// A decoded image: width x height pixels, 4 channels (R, G, B, A).
//
// depth 8:  1 byte per channel, 4 bytes per pixel.
// depth 16: 2 bytes per channel, big-endian (as in PNG), 8 bytes per pixel.

#include <cstdint>
#include <vector>

namespace shrinkr {

struct Image {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    unsigned depth = 8;
    std::vector<std::uint8_t> rgba;

    [[nodiscard]] std::size_t pixels() const noexcept { return std::size_t{width} * height; }
    [[nodiscard]] std::size_t bytes_per_pixel() const noexcept { return depth == 16 ? 8 : 4; }
};

// A copy with 8 bits per channel. 16-bit values are scaled with rounding,
// (v * 255 + 32895) >> 16, the same as libpng's png_set_scale_16.
[[nodiscard]] Image to_rgba8(const Image& img);

// True when both images have the same size and the same RGBA values.
// With `ignore_transparent_color`, two pixels that both have alpha 0 count
// as equal whatever their R, G and B (a fully transparent pixel shows no
// colour). Images of different depth are compared at 16 bits.
[[nodiscard]] bool same_pixels(const Image& a, const Image& b, bool ignore_transparent_color = false);

}  // namespace shrinkr
