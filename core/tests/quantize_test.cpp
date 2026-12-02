// Lossy PNG: k-d tree, median cut, k-means and dithering.
#include <gtest/gtest.h>

#include <limits>
#include <set>

#include "shrinkr/png.hpp"
#include "shrinkr/quality.hpp"
#include "shrinkr/quantize.hpp"
#include "test_images.hpp"

using namespace shrinkr;

namespace {
float brute_nearest(const std::vector<Color>& pts, const std::array<float, 4>& q) {
    float best = std::numeric_limits<float>::infinity();
    for (const Color& p : pts) {
        float d2 = 0;
        for (unsigned a = 0; a < 4; ++a) d2 += (q[a] - float(p[a])) * (q[a] - float(p[a]));
        best = std::min(best, d2);
    }
    return best;
}
}  // namespace

TEST(KdTree, MatchesBruteForce) {
    testdata::Rng rng(11);
    for (const std::size_t n : {1u, 2u, 7u, 64u, 256u, 1000u}) {
        std::vector<Color> pts(n);
        for (auto& p : pts) {
            // Clustered values and duplicates: the hard cases for pruning.
            for (auto& c : p) c = static_cast<std::uint8_t>((rng() % 8) * 30 + rng() % 3);
        }
        const KdTree tree(pts);
        for (int i = 0; i < 2000; ++i) {
            const std::array<float, 4> q = {float(rng() % 256), float(rng() % 256), float(rng() % 256),
                                             float(rng() % 256)};
            const auto hit = tree.nearest(q);
            ASSERT_LT(hit.index, n);
            EXPECT_FLOAT_EQ(hit.dist2, brute_nearest(pts, q)) << "n " << n;
            // The reported distance is the distance to the reported point.
            float d2 = 0;
            for (unsigned a = 0; a < 4; ++a) d2 += (q[a] - float(pts[hit.index][a])) * (q[a] - float(pts[hit.index][a]));
            EXPECT_FLOAT_EQ(hit.dist2, d2);
        }
    }
}

TEST(KdTree, VisitsFewNodes) {
    testdata::Rng rng(5);
    std::vector<Color> pts(256);
    for (auto& p : pts)
        for (auto& c : p) c = static_cast<std::uint8_t>(rng());
    const KdTree tree(pts);
    std::size_t visits = 0;
    for (int i = 0; i < 1000; ++i) {
        (void)tree.nearest({float(rng() % 256), float(rng() % 256), float(rng() % 256), float(rng() % 256)});
        visits += tree.last_visits();
    }
    EXPECT_LT(visits / 1000, 256u / 2);  // well under a linear scan
}

TEST(Quantize, FewColoursStayExact) {
    const Image img = testimg::graphic(50, 40, 30, 3, true);
    QuantizeStats s;
    const Image q = quantize(img, {}, &s);
    EXPECT_EQ(s.colors_in, 30u);
    // Exact, except that fully transparent pixels all become (0, 0, 0, 0).
    EXPECT_TRUE(same_pixels(img, q, /*ignore_transparent_color=*/true));
}

TEST(Quantize, KmeansImprovesMedianCut) {
    const Image img = testimg::photo(160, 120);
    for (const unsigned k : {8u, 32u, 128u}) {
        QuantizeOptions o;
        o.colors = k;
        QuantizeStats s;
        const auto pal = make_palette(img, o, &s);
        EXPECT_LE(pal.size(), k);
        EXPECT_GT(s.kmeans_passes, 0u);
        EXPECT_LT(s.mse_kmeans, s.mse_median_cut) << "k " << k;
    }
}

TEST(Quantize, OutputUsesOnlyThePalette) {
    const Image img = testimg::photo(120, 80);
    QuantizeOptions o;
    o.colors = 16;
    const auto pal = make_palette(img, o);
    for (const bool dither : {false, true}) {
        const Image q = remap(img, pal, dither);
        std::set<Color> used;
        for (std::size_t i = 0; i < q.pixels(); ++i) used.insert({q.rgba[i * 4], q.rgba[i * 4 + 1], q.rgba[i * 4 + 2], q.rgba[i * 4 + 3]});
        for (const Color& c : used) EXPECT_NE(std::find(pal.begin(), pal.end(), c), pal.end());
    }
}

TEST(Quantize, DitheringKeepsTheAverageColour) {
    // A smooth gradient with 4 colours: without dithering, wide bands; with
    // dithering, the local average follows the gradient.
    Image img = testimg::blank(256, 32);
    for (std::uint32_t y = 0; y < 32; ++y)
        for (std::uint32_t x = 0; x < 256; ++x) testimg::set(img, x, y, static_cast<std::uint8_t>(x), 80, 80);
    QuantizeOptions o;
    o.colors = 4;
    const auto pal = make_palette(img, o);
    const auto band_error = [&](const Image& q) {  // error of 16 x 32 block means
        double err = 0;
        for (std::uint32_t bx = 0; bx < 256; bx += 16) {
            double a = 0, b = 0;
            for (std::uint32_t y = 0; y < 32; ++y)
                for (std::uint32_t x = bx; x < bx + 16; ++x) {
                    a += img.rgba[(y * 256 + x) * 4];
                    b += q.rgba[(y * 256 + x) * 4];
                }
            err += std::abs(a - b) / (16 * 32);
        }
        return err / 16;
    };
    EXPECT_LT(band_error(remap(img, pal, true)), band_error(remap(img, pal, false)) / 3);
}

TEST(Quantize, LossyPngIsSmallAndDecodesToTheQuantizedImage) {
    const Image img = testimg::photo(200, 150);
    QuantizeOptions o;
    o.colors = 64;
    const Image q = quantize(img, o);
    PngEncodeOptions po;
    po.max_mode = false;
    PngEncodeStats s;
    const auto lossy = png_encode(q, po, &s);
    EXPECT_EQ(s.color_type, 3u);
    EXPECT_LE(s.palette_size, 64u);
    EXPECT_LT(lossy.size(), png_encode(img, po).size() / 2);
    const auto back = png_decode(lossy);
    ASSERT_TRUE(back.ok);
    EXPECT_TRUE(same_pixels(q, back.image));
    // Dithering trades SSIM for smooth gradients: the added fine noise
    // counts as a change of structure. Without it the score is higher.
    EXPECT_GT(ssim(img, back.image), 0.7);
    o.dither = false;
    EXPECT_GT(ssim(img, quantize(img, o)), 0.85);
}
