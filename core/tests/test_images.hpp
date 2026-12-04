#pragma once
// Synthetic test images, made by code (no image files in git).
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "shrinkr/image.hpp"
#include "test_data.hpp"

namespace testimg {

using shrinkr::Image;

inline Image blank(std::uint32_t w, std::uint32_t h, unsigned depth = 8) {
    return Image{w, h, depth, std::vector<std::uint8_t>(std::size_t{w} * h * (depth == 16 ? 8 : 4), 0)};
}

inline void set(Image& img, std::uint32_t x, std::uint32_t y, std::uint8_t r, std::uint8_t g, std::uint8_t b,
                std::uint8_t a = 255) {
    std::uint8_t* p = &img.rgba[(std::size_t{y} * img.width + x) * 4];
    p[0] = r;
    p[1] = g;
    p[2] = b;
    p[3] = a;
}

inline std::uint8_t u8(double v) { return static_cast<std::uint8_t>(std::lround(std::fmin(255.0, std::fmax(0.0, v)))); }

// A photo-like image: smooth gradients, a few soft discs, hard edges and a
// little noise. Compresses like a real photo, not like random bytes.
inline Image photo(std::uint32_t w, std::uint32_t h, unsigned seed = 1) {
    Image img = blank(w, h);
    testdata::Rng rng(seed);
    for (std::uint32_t y = 0; y < h; ++y) {
        for (std::uint32_t x = 0; x < w; ++x) {
            const double fx = double(x) / w, fy = double(y) / h;
            double r = 40 + 170 * fx + 30 * std::sin(fy * 9);
            double g = 60 + 120 * fy + 40 * std::cos(fx * 7 + fy * 3);
            double b = 150 - 90 * fx * fy + 50 * std::sin((fx + fy) * 5);
            const double dx = fx - 0.6, dy = fy - 0.4;
            if (dx * dx + dy * dy < 0.04) {  // a bright disc with a hard edge
                r = 230 - 200 * (dx * dx + dy * dy);
                g = 200;
                b = 60;
            }
            if ((x / 7 + y / 11) % 9 == 0 && fx < 0.3) {  // stripes: fine detail
                r *= 0.5;
                g *= 0.5;
            }
            const double n = (double(rng() % 17) - 8) * 0.8;
            set(img, x, y, u8(r + n), u8(g + n), u8(b + n));
        }
    }
    return img;
}

// Random RGBA with every alpha value: the worst case for the reductions.
inline Image noise_rgba(std::uint32_t w, std::uint32_t h, unsigned seed) {
    Image img = blank(w, h);
    testdata::Rng rng(seed);
    for (auto& v : img.rgba) v = static_cast<std::uint8_t>(rng());
    return img;
}

// At most `colors` distinct colours (a flat-colour "graphic").
inline Image graphic(std::uint32_t w, std::uint32_t h, unsigned colors, unsigned seed, bool alpha = false) {
    Image img = blank(w, h);
    testdata::Rng rng(seed);
    std::vector<std::array<std::uint8_t, 4>> pal(colors);
    for (auto& c : pal) {
        c = {static_cast<std::uint8_t>(rng()), static_cast<std::uint8_t>(rng()), static_cast<std::uint8_t>(rng()),
             static_cast<std::uint8_t>(alpha ? rng() : 255)};
    }
    for (std::uint32_t y = 0; y < h; ++y)
        for (std::uint32_t x = 0; x < w; ++x) {
            const auto& c = pal[((x / 5) * 3 + (y / 4) * 7 + (x * y) / 31) % colors];
            set(img, x, y, c[0], c[1], c[2], c[3]);
        }
    return img;
}

// Gray levels that are all multiples of `step` (255 / step + 1 levels).
inline Image gray_levels(std::uint32_t w, std::uint32_t h, unsigned step) {
    Image img = blank(w, h);
    for (std::uint32_t y = 0; y < h; ++y)
        for (std::uint32_t x = 0; x < w; ++x) {
            const auto v = static_cast<std::uint8_t>(((x + 3 * y) % (255 / step + 1)) * step);
            set(img, x, y, v, v, v);
        }
    return img;
}

// 16-bit RGBA; with `exact8` every value is b * 257, so 8 bits hold it.
inline Image deep(std::uint32_t w, std::uint32_t h, bool exact8, unsigned seed) {
    Image img = blank(w, h, 16);
    testdata::Rng rng(seed);
    for (std::size_t i = 0; i < img.rgba.size(); i += 2) {
        const auto hi = static_cast<std::uint8_t>(rng());
        img.rgba[i] = hi;
        img.rgba[i + 1] = exact8 ? hi : static_cast<std::uint8_t>(rng());
    }
    return img;
}

}  // namespace testimg
