#include "shrinkr/image.hpp"

namespace shrinkr {
namespace {

// Channel c of pixel i as a 16-bit value.
std::uint32_t channel16(const Image& img, std::size_t i, unsigned c) {
    if (img.depth == 16) {
        const std::size_t at = i * 8 + c * 2;
        return std::uint32_t{img.rgba[at]} << 8 | img.rgba[at + 1];
    }
    return std::uint32_t{img.rgba[i * 4 + c]} * 257u;  // 0xAB -> 0xABAB
}

}  // namespace

Image to_rgba8(const Image& img) {
    if (img.depth != 16) return img;
    Image out{img.width, img.height, 8, std::vector<std::uint8_t>(img.pixels() * 4)};
    for (std::size_t k = 0; k < out.rgba.size(); ++k) {
        const std::uint32_t v = std::uint32_t{img.rgba[2 * k]} << 8 | img.rgba[2 * k + 1];
        out.rgba[k] = static_cast<std::uint8_t>((v * 255u + 32895u) >> 16);
    }
    return out;
}

bool same_pixels(const Image& a, const Image& b, bool ignore_transparent_color) {
    if (a.width != b.width || a.height != b.height) return false;
    if (a.rgba.size() != a.pixels() * a.bytes_per_pixel() || b.rgba.size() != b.pixels() * b.bytes_per_pixel()) {
        return false;
    }
    if (a.depth == b.depth && !ignore_transparent_color) return a.rgba == b.rgba;
    for (std::size_t i = 0; i < a.pixels(); ++i) {
        const std::uint32_t alpha = channel16(a, i, 3);
        if (alpha != channel16(b, i, 3)) return false;
        if (ignore_transparent_color && alpha == 0) continue;
        for (unsigned c = 0; c < 3; ++c) {
            if (channel16(a, i, c) != channel16(b, i, c)) return false;
        }
    }
    return true;
}

}  // namespace shrinkr
