// JPEG encoder, SSIM and PSNR, and target mode.
#include <gtest/gtest.h>

#include <cmath>

#include "shrinkr/jpeg.hpp"
#include "shrinkr/quality.hpp"
#include "test_images.hpp"

using namespace shrinkr;

TEST(JpegDct, AanMatchesTheFormula) {
    testdata::Rng rng(3);
    const double s[8] = {1.0, 1.387039845, 1.306562965, 1.175875602, 1.0, 0.785694958, 0.541196100, 0.275899379};
    for (int t = 0; t < 200; ++t) {
        std::array<float, 64> b;
        for (auto& v : b) v = float(int(rng() % 256) - 128);
        const auto ref = jpeg_detail::fdct_reference(b);
        auto fast = b;
        jpeg_detail::fdct_aan(fast);
        for (std::size_t v = 0; v < 8; ++v)
            for (std::size_t u = 0; u < 8; ++u)
                EXPECT_NEAR(fast[v * 8 + u] / (8 * s[v] * s[u]), ref[v * 8 + u], 2e-3);
    }
}

TEST(JpegDct, InverseUndoesForward) {
    testdata::Rng rng(4);
    std::array<float, 64> b;
    for (auto& v : b) v = float(int(rng() % 256) - 128);
    const auto f = jpeg_detail::fdct_reference(b);
    std::array<float, 64> ff;
    for (std::size_t i = 0; i < 64; ++i) ff[i] = static_cast<float>(f[i]);
    const auto back = jpeg_detail::idct(ff);
    for (std::size_t i = 0; i < 64; ++i) EXPECT_NEAR(back[i], b[i], 1e-3);
}

TEST(JpegQuant, IjgScaling) {
    const auto q50 = jpeg_detail::quant_table(0, 50);
    EXPECT_EQ(q50[0], 16);
    EXPECT_EQ(q50[63], 99);
    for (const auto v : jpeg_detail::quant_table(1, 100)) EXPECT_EQ(v, 1);
    EXPECT_EQ(jpeg_detail::quant_table(0, 75)[0], 8);   // 16 * 50 % = 8
    for (const auto v : jpeg_detail::quant_table(0, 1)) EXPECT_LE(v, 255);
}

TEST(JpegHuffman, NoRealSymbolGetsTheAllOnesCode) {
    testdata::Rng rng(9);
    for (int t = 0; t < 300; ++t) {
        std::array<std::uint32_t, 256> counts{};
        const unsigned used = 1 + rng() % 256;
        for (unsigned i = 0; i < used; ++i) counts[rng() % 256] = (t % 3 == 0) ? 1 : 1 + rng() % (1u << (rng() % 20));
        const auto len = jpeg_detail::huffman_lengths(counts);
        ASSERT_EQ(len.size(), 257u);
        // Canonical codes in the order JPEG assigns them (T.81 C.2): by
        // length, then by symbol.
        std::array<std::uint32_t, 257> codes{};
        std::uint32_t code = 0;
        for (unsigned l = 1; l <= 16; ++l, code <<= 1)
            for (std::size_t s = 0; s < 257; ++s)
                if (len[s] == l) codes[s] = code++;
        double kraft = 0;
        for (std::size_t s = 0; s < 256; ++s) {
            EXPECT_EQ(len[s] > 0, counts[s] > 0);
            EXPECT_LE(len[s], 16);
            if (len[s]) {
                kraft += std::ldexp(1.0, -len[s]);
                EXPECT_NE(codes[s], (1u << len[s]) - 1) << "symbol " << s << " try " << t;
            }
        }
        EXPECT_LT(kraft, 1.0);  // the all-ones code stays free
    }
}

namespace {
// Walk the markers of a JPEG; returns the segment types in order.
std::vector<std::uint8_t> markers(const std::vector<std::uint8_t>& j) {
    std::vector<std::uint8_t> m;
    std::size_t i = 2;
    m.push_back(j[1]);
    while (i + 4 <= j.size() && j[i] == 0xFF) {
        m.push_back(j[i + 1]);
        if (j[i + 1] == 0xDA) break;
        i += 2 + (std::size_t{j[i + 2]} << 8 | j[i + 3]);
    }
    return m;
}
}  // namespace

TEST(Jpeg, BaselineStructure) {
    const auto j = jpeg_encode(testimg::photo(37, 23));
    const std::vector<std::uint8_t> want = {0xD8, 0xE0, 0xDB, 0xDB, 0xC0, 0xC4, 0xC4, 0xC4, 0xC4, 0xDA};
    EXPECT_EQ(markers(j), want);
    EXPECT_EQ(j[j.size() - 2], 0xFF);
    EXPECT_EQ(j[j.size() - 1], 0xD9);
}

TEST(Jpeg, OptimizedHuffmanIsSmaller) {
    const JpegSource src(testimg::photo(256, 192));
    JpegOptions std_tables;
    std_tables.optimize_huffman = false;
    std_tables.trellis = false;
    JpegOptions opt = std_tables;
    opt.optimize_huffman = true;
    for (const double q : {50.0, 75.0, 90.0}) {
        std_tables.quality = opt.quality = q;
        Image a, b;
        const auto s = jpeg_encode(src, std_tables, &a);
        const auto o = jpeg_encode(src, opt, &b);
        EXPECT_LT(o.size(), s.size()) << "quality " << q;
        EXPECT_TRUE(same_pixels(a, b));  // same coefficients, other codes
    }
}

TEST(Jpeg, TrellisGivesABetterRateDistortionCurve) {
    // At the same quality setting trellis makes the file smaller; it must
    // not lose more quality than a plain encode of the same size.
    const JpegSource src(testimg::photo(256, 192, 7));
    JpegOptions plain;
    plain.trellis = false;
    JpegOptions trellis;
    for (const double q : {60.0, 80.0, 92.0}) {
        plain.quality = trellis.quality = q;
        Image dt;
        JpegStats st;
        const auto t = jpeg_encode(src, trellis, &dt, &st);
        EXPECT_GT(st.trellis_zeroed, 0u);
        EXPECT_LT(t.size(), jpeg_encode(src, plain).size()) << "quality " << q;
        // Plain encode at the quality that gives the same size (search).
        double lo = 1, hi = q;
        for (int i = 0; i < 20; ++i) {
            plain.quality = (lo + hi) / 2;
            (jpeg_encode(src, plain).size() > t.size() ? hi : lo) = plain.quality;
        }
        plain.quality = lo;
        Image dp;
        (void)jpeg_encode(src, plain, &dp);
        EXPECT_GE(psnr(src.reference(), dt), psnr(src.reference(), dp) - 0.05) << "quality " << q;
    }
}

TEST(Quality, SsimAndPsnrBasics) {
    const Image a = testimg::photo(64, 48);
    EXPECT_DOUBLE_EQ(ssim(a, a), 1.0);
    EXPECT_TRUE(std::isinf(psnr(a, a)));
    Image b = a;
    testdata::Rng rng(2);
    for (std::size_t i = 0; i < b.rgba.size(); i += 4)
        for (unsigned c = 0; c < 3; ++c) b.rgba[i + c] = testimg::u8(b.rgba[i + c] + double(rng() % 21) - 10);
    Image c = a;
    for (std::size_t i = 0; i < c.rgba.size(); i += 4)
        for (unsigned k = 0; k < 3; ++k) c.rgba[i + k] = testimg::u8(c.rgba[i + k] + double(rng() % 61) - 30);
    EXPECT_NEAR(ssim(a, b), ssim(b, a), 1e-12);
    EXPECT_LT(ssim(a, c), ssim(a, b));
    EXPECT_LT(psnr(a, c), psnr(a, b));
    EXPECT_NEAR(psnr(a, b), 10 * std::log10(255.0 * 255 / 36.67), 0.5);  // uniform noise of +-10: MSE about 36.7
}

TEST(Quality, FastSsimMatchesTheDefinition) {
    const Image a = testimg::photo(40, 31);
    Image c;
    (void)jpeg_encode(JpegSource(a), {}, &c);
    const auto x = quality_detail::luma(JpegSource(a).reference());
    const auto y = quality_detail::luma(c);
    EXPECT_NEAR(quality_detail::ssim_fast(x, y, 40, 31), quality_detail::ssim_reference(x, y, 40, 31), 1e-9);
    const auto tiny = quality_detail::luma(testimg::photo(5, 7));
    const auto tiny2 = quality_detail::luma(testimg::photo(5, 7, 9));
    EXPECT_NEAR(quality_detail::ssim_fast(tiny, tiny2, 5, 7), quality_detail::ssim_reference(tiny, tiny2, 5, 7), 1e-9);
}

TEST(JpegTarget, SizeLandsWithinFivePercent) {
    const Image img = testimg::photo(320, 240, 3);
    const std::size_t q90 = jpeg_encode(img, JpegOptions{90}).size();
    for (const double frac : {0.3, 0.5, 0.8}) {
        const double target = frac * double(q90);
        const auto r = jpeg_target(img, {JpegTarget::Kind::MaxBytes, target});
        EXPECT_TRUE(r.reached);
        EXPECT_LE(double(r.bytes.size()), target);
        EXPECT_GE(double(r.bytes.size()), 0.95 * target) << "fraction " << frac;
        EXPECT_LE(r.encodes, 17u);
    }
}

TEST(JpegTarget, SsimLandsWithinFivePercent) {
    const Image img = testimg::photo(320, 240, 4);
    for (const double target : {0.90, 0.95, 0.98}) {
        const auto r = jpeg_target(img, {JpegTarget::Kind::MinSsim, target});
        EXPECT_TRUE(r.reached);
        EXPECT_GE(r.ssim, target);
        EXPECT_LE(r.ssim, target * 1.05);
        // The lowest quality that reaches it: a bit lower misses.
        JpegOptions o;
        o.quality = std::max(1.0, r.quality - 2);
        Image d;
        const JpegSource src(img);
        (void)jpeg_encode(src, o, &d);
        if (r.quality > 3) {
            EXPECT_LT(ssim(src.reference(), d), target);
        }
    }
}

TEST(JpegTarget, ReportsATargetOutOfReach) {
    const Image img = testimg::photo(64, 64);
    const auto r = jpeg_target(img, {JpegTarget::Kind::MaxBytes, 100});
    EXPECT_FALSE(r.reached);
    EXPECT_EQ(r.quality, 1);
}

TEST(Jpeg, AlphaIsFlattenedOnWhite) {
    Image img = testimg::blank(16, 16);  // all transparent
    const JpegSource src(img);
    for (std::size_t i = 0; i < 256; ++i) EXPECT_EQ(src.reference().rgba[i * 4], 255);
    Image d;
    (void)jpeg_encode(src, JpegOptions{90}, &d);
    EXPECT_GT(psnr(src.reference(), d), 40);
}
