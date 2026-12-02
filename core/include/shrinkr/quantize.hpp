#pragma once
// Palette quantization for lossy PNG.
//
// 1. Median cut: start with one box around every colour of the image, and
//    split the box with the largest error at the weighted median of its
//    widest channel until there are k boxes. Each box mean is a palette entry.
// 2. k-means refinement (Lloyd / Voronoi iteration, as in pngquant): move
//    every colour to its nearest entry, move every entry to the mean of its
//    colours, repeat.
// 3. Nearest colour by a k-d tree over the palette: O(log k) on average
//    instead of O(k) per pixel.
// 4. Floyd-Steinberg dithering: the rounding error of each pixel is spread
//    to its unvisited neighbours (7/16, 3/16, 5/16, 1/16).
// Distances are squared Euclidean in RGBA, 0-255 per channel.

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "shrinkr/image.hpp"

namespace shrinkr {

using Color = std::array<std::uint8_t, 4>;  // R, G, B, A

// A k-d tree over up to 65 536 points in 4 dimensions.
class KdTree {
public:
    explicit KdTree(std::span<const Color> points);

    struct Hit {
        std::uint32_t index;  // into the points given to the constructor
        float dist2;          // squared distance
    };
    // The nearest point to `q` (any one of them on a tie).
    [[nodiscard]] Hit nearest(const std::array<float, 4>& q) const;

    // Nodes visited by the last nearest() call (for the tests).
    [[nodiscard]] std::size_t last_visits() const noexcept { return visits_; }

private:
    struct Node {
        std::array<float, 4> p;
        std::uint32_t index;
        std::int32_t left = -1, right = -1;
        std::uint8_t axis = 0;
    };
    std::int32_t build(std::vector<std::uint32_t>& ids, std::size_t lo, std::size_t hi);
    void search(std::int32_t n, const std::array<float, 4>& q, Hit& best) const;

    std::span<const Color> points_;
    std::vector<Node> nodes_;
    std::int32_t root_ = -1;
    mutable std::size_t visits_ = 0;
};

struct QuantizeOptions {
    unsigned colors = 256;       // palette size, 2-256
    bool dither = true;          // Floyd-Steinberg
    unsigned kmeans_passes = 8;  // k-means iterations after median cut
};

struct QuantizeStats {
    unsigned colors_in = 0;  // distinct colours of the input
    unsigned palette = 0;    // entries in the final palette
    unsigned kmeans_passes = 0;
    double mse_median_cut = 0;  // per pixel, before k-means
    double mse_kmeans = 0;      // per pixel, after k-means (no dithering)
};

// The palette for an 8-bit RGBA image (median cut + k-means).
[[nodiscard]] std::vector<Color> make_palette(const Image& img, const QuantizeOptions& options,
                                              QuantizeStats* stats = nullptr);

// Map every pixel to a palette entry (nearest, or dithered). The result
// is an 8-bit RGBA image that has at most palette.size() colours, so
// png_encode stores it as a palette PNG.
[[nodiscard]] Image remap(const Image& img, std::span<const Color> palette, bool dither);

// make_palette + remap.
[[nodiscard]] Image quantize(const Image& img, const QuantizeOptions& options, QuantizeStats* stats = nullptr);

}  // namespace shrinkr
