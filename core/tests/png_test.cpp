// PNG writer and reader: lossless round trips, reductions, filters, errors.
#include <gtest/gtest.h>
#include <zlib.h>

#include <algorithm>
#include <cstring>

#include "shrinkr/crc32.hpp"
#include "shrinkr/png.hpp"
#include "shrinkr/zlib.hpp"
#include "test_images.hpp"

using namespace shrinkr;

namespace {

PngEncodeOptions fast() {
    PngEncodeOptions o;
    o.max_mode = false;  // the tests check pixels; max mode is tested once
    return o;
}

Image round_trip(const Image& img, const PngEncodeOptions& o, PngEncodeStats* stats = nullptr) {
    const auto png = png_encode(img, o, stats);
    const auto back = png_decode(png);
    EXPECT_TRUE(back.ok) << back.error;
    return back.image;
}

}  // namespace

TEST(Zlib, Adler32KnownValue) {
    const std::string s = "Wikipedia";
    EXPECT_EQ(adler32(std::span(reinterpret_cast<const std::uint8_t*>(s.data()), s.size())), 0x11E60398u);
}

TEST(Zlib, ReadsZlibLibraryOutput) {
    const auto data = testdata::small_alphabet(100000, 3);
    std::vector<std::uint8_t> z(compressBound(data.size()));
    uLongf zlen = z.size();
    ASSERT_EQ(compress2(z.data(), &zlen, data.data(), data.size(), 9), Z_OK);
    z.resize(zlen);
    const auto r = zlib_decompress(z, data.size());
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(r.data, data);
    z[z.size() - 1] ^= 1;  // damage the Adler-32
    EXPECT_EQ(zlib_decompress(z, data.size()).error, "zlib Adler-32 does not match");
}

TEST(PngFilters, UnfilterUndoesEveryFilter) {
    const auto prev = testdata::random_bytes(37, 1);
    const auto row = testdata::random_bytes(37, 2);
    for (unsigned bpp : {1u, 2u, 3u, 4u, 6u, 8u}) {
        for (unsigned type = 0; type <= 4; ++type) {
            for (const std::uint8_t* above : {static_cast<const std::uint8_t*>(nullptr), prev.data()}) {
                std::vector<std::uint8_t> f(row.size());
                png_detail::filter_row(type, row.data(), above, row.size(), bpp, f.data());
                ASSERT_TRUE(png_detail::unfilter_row(type, f.data(), above, f.size(), bpp));
                EXPECT_EQ(f, row) << "type " << type << " bpp " << bpp;
            }
        }
    }
    std::vector<std::uint8_t> f(4);
    EXPECT_FALSE(png_detail::unfilter_row(5, f.data(), nullptr, f.size(), 1));
}

TEST(PngLossless, PixelsMatchExactly) {
    const std::vector<Image> images = {
        testimg::photo(97, 61),                  // truecolour
        testimg::noise_rgba(33, 20, 4),          // RGBA, every alpha
        testimg::graphic(64, 48, 200, 5),        // palette, 8 bits
        testimg::graphic(40, 30, 13, 6, true),   // palette with alpha, 4 bits
        testimg::graphic(17, 9, 2, 7),           // 2 colours, 1 bit
        testimg::gray_levels(50, 40, 85),        // gray, 2 bits
        testimg::gray_levels(50, 40, 1),         // gray, 8 bits
        testimg::blank(1, 1),                    // one transparent pixel
        testimg::deep(23, 19, false, 8),         // 16-bit
        testimg::deep(23, 19, true, 9),          // 16-bit that fits 8
    };
    auto o = fast();
    o.zero_transparent = false;
    for (std::size_t i = 0; i < images.size(); ++i) {
        const Image back = round_trip(images[i], o);
        EXPECT_TRUE(same_pixels(images[i], back)) << "image " << i;
    }
}

TEST(Image, SamePixelsAcrossDepths) {
    Image a = testimg::graphic(9, 7, 5, 3, true);
    testimg::set(a, 2, 3, 10, 20, 30, 0);  // a transparent pixel with a hidden colour
    Image b = testimg::blank(9, 7, 16);    // the same pixels at 16 bits (v * 257)
    for (std::size_t k = 0; k < a.rgba.size(); ++k) b.rgba[2 * k] = b.rgba[2 * k + 1] = a.rgba[k];
    EXPECT_TRUE(same_pixels(a, b));
    b.rgba[(3 * 9 + 2) * 8] = 99;  // change only the hidden red of the transparent pixel
    EXPECT_FALSE(same_pixels(a, b));
    EXPECT_TRUE(same_pixels(a, b, /*ignore_transparent_color=*/true));
    b.rgba[(3 * 9 + 2) * 8 + 6] = 1;  // now its alpha differs too
    EXPECT_FALSE(same_pixels(a, b, true));
}

TEST(PngLossless, MaxModeIsSmallerAndExact) {
    const Image img = testimg::photo(160, 120);
    PngEncodeStats fs, ms;
    const auto small = png_encode(img, fast(), &fs);
    PngEncodeOptions max;
    const auto smaller = png_encode(img, max, &ms);
    EXPECT_LT(smaller.size(), small.size());
    const auto back = png_decode(smaller);
    ASSERT_TRUE(back.ok);
    EXPECT_TRUE(same_pixels(img, back.image));
}

TEST(PngLossless, PicksTheReductions) {
    PngEncodeStats s;
    (void)png_encode(testimg::photo(40, 30), fast(), &s);
    EXPECT_EQ(s.color_type, 2u);  // opaque: alpha dropped
    (void)png_encode(testimg::graphic(40, 30, 3, 1), fast(), &s);
    EXPECT_EQ(s.color_type, 3u);
    EXPECT_EQ(s.bit_depth, 2u);
    EXPECT_EQ(s.palette_size, 3u);
    (void)png_encode(testimg::gray_levels(40, 30, 17), fast(), &s);
    EXPECT_TRUE(s.color_type == 0u || s.color_type == 3u);  // 16 gray levels: gray or palette,
    EXPECT_EQ(s.bit_depth, 4u);                              // both at 4 bits
    (void)png_encode(testimg::gray_levels(400, 300, 1), fast(), &s);
    EXPECT_TRUE(s.color_type == 0u || s.color_type == 3u);
    EXPECT_EQ(s.bit_depth, 8u);
    (void)png_encode(testimg::deep(10, 10, true, 2), fast(), &s);
    EXPECT_EQ(s.bit_depth, 8u);  // 16 bits that fit 8 are stored at 8
    (void)png_encode(testimg::deep(10, 10, false, 2), fast(), &s);
    EXPECT_EQ(s.bit_depth, 16u);
}

TEST(PngLossless, TransparentKeyInsteadOfAlpha) {
    // Opaque photo with a fully transparent hole: RGB + a tRNS key, no alpha.
    Image img = testimg::photo(300, 200);
    for (std::uint32_t y = 50; y < 80; ++y)
        for (std::uint32_t x = 20; x < 90; ++x) testimg::set(img, x, y, 9, 9, 9, 0);
    for (std::size_t i = 0; i < img.pixels(); ++i)  // keep black out of the opaque pixels
        if (img.rgba[i * 4 + 3] == 255 && img.rgba[i * 4] == 0 && img.rgba[i * 4 + 1] == 0 && img.rgba[i * 4 + 2] == 0)
            img.rgba[i * 4] = 1;
    PngEncodeStats s;
    const Image back = round_trip(img, fast(), &s);
    EXPECT_EQ(s.color_type, 2u);
    EXPECT_TRUE(s.transparent_key);
    EXPECT_TRUE(same_pixels(img, back, /*ignore_transparent_color=*/true));
    EXPECT_FALSE(same_pixels(img, back));  // the hidden colour (9, 9, 9) became 0
}

TEST(PngLossless, PaletteOrderOfFirstAppearance) {
    // A pattern whose colours appear in a fixed order: the palette in that
    // order compresses far better than most-used-first (25 kB against 38 kB
    // with max mode; the bound below is for fast mode).
    PngEncodeStats s;
    const auto png = png_encode(testimg::graphic(512, 384, 40, 2), fast(), &s);
    EXPECT_EQ(s.color_type, 3u);
    EXPECT_LT(png.size(), 30000u);
}

TEST(PngLossless, KeepsTheSmallestStrategy) {
    PngEncodeStats s;
    (void)png_encode(testimg::photo(120, 90), fast(), &s);
    const std::size_t chosen = s.fast_sizes[static_cast<std::size_t>(s.strategy)];
    for (const std::size_t size : s.fast_sizes) EXPECT_LE(chosen, size);
    EXPECT_GT(*std::max_element(s.fast_sizes.begin(), s.fast_sizes.end()), chosen);  // the choice matters
}

TEST(PngLossless, OptimizeShrinksAStoredPng) {
    const Image img = testimg::photo(64, 64);
    // A PNG with filter 0 and stored zlib blocks (no compression), via zlib level 0.
    std::vector<std::uint8_t> raw;
    for (std::uint32_t y = 0; y < img.height; ++y) {
        raw.push_back(0);
        raw.insert(raw.end(), img.rgba.begin() + y * img.width * 4, img.rgba.begin() + (y + 1) * img.width * 4);
    }
    std::vector<std::uint8_t> z(compressBound(raw.size()));
    uLongf zlen = z.size();
    ASSERT_EQ(compress2(z.data(), &zlen, raw.data(), raw.size(), 0), Z_OK);
    z.resize(zlen);
    std::vector<std::uint8_t> png = {137, 80, 78, 71, 13, 10, 26, 10};
    const auto chunk = [&](const char* type, std::vector<std::uint8_t> body) {
        for (int s = 24; s >= 0; s -= 8) png.push_back(static_cast<std::uint8_t>(body.size() >> s));
        const std::size_t start = png.size();
        png.insert(png.end(), type, type + 4);
        png.insert(png.end(), body.begin(), body.end());
        const std::uint32_t c = crc32(std::span(png).subspan(start));
        for (int s = 24; s >= 0; s -= 8) png.push_back(static_cast<std::uint8_t>(c >> s));
    };
    chunk("IHDR", {0, 0, 0, 64, 0, 0, 0, 64, 8, 6, 0, 0, 0});
    chunk("tEXt", {'a', 0, 'b'});  // metadata: dropped
    chunk("IDAT", z);
    chunk("IEND", {});
    const auto r = png_optimize(png, fast());
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_LT(r.data.size(), png.size() / 2);
    EXPECT_TRUE(same_pixels(png_decode(png).image, png_decode(r.data).image));
}

TEST(PngReader, RejectsBadFiles) {
    const auto good = png_encode(testimg::photo(20, 20), fast());
    EXPECT_TRUE(png_decode(good).ok);
    auto bad = good;
    bad[0] = 0;
    EXPECT_EQ(png_decode(bad).error, "not a PNG file");
    bad = good;
    bad[20] ^= 1;  // inside IHDR
    EXPECT_EQ(png_decode(bad).error, "chunk CRC-32 does not match");
    bad.assign(good.begin(), good.begin() + 40);
    EXPECT_EQ(png_decode(bad).error, "chunk runs past the end");
    EXPECT_EQ(png_decode(good, 399).error, "image has too many pixels");
}
