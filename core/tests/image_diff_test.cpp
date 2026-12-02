// Differential tests against the reference libraries (tests only):
//   - our PNG reader on files that libpng writes, every colour type, bit
//     depth and interlace mode;
//   - libpng on the PNG files that we write;
//   - libjpeg(-turbo) on the JPEG files that we write.
#include <gtest/gtest.h>
#include <jpeglib.h>
#include <png.h>

#include <csetjmp>
#include <cstdio>

#include "shrinkr/jpeg.hpp"
#include "shrinkr/png.hpp"
#include "shrinkr/quality.hpp"
#include "test_images.hpp"

using namespace shrinkr;

namespace {

// ---- libpng writer ---------------------------------------------------------

struct PngSpec {
    std::uint32_t w = 0, h = 0;
    int depth = 8, color_type = 0;
    bool interlace = false;
    std::vector<png_color> plte;
    std::vector<png_byte> trns_alpha;  // palette images
    bool key = false;                  // gray / RGB images: a tRNS key colour
    png_color_16 key_color{};
    std::vector<std::vector<png_byte>> rows;
};

void write_cb(png_structp p, png_bytep d, png_size_t n) {
    auto* v = static_cast<std::vector<std::uint8_t>*>(png_get_io_ptr(p));
    v->insert(v->end(), d, d + n);
}

// All C++ objects live in the caller; this function only uses pointers
// that do not change after setjmp (libpng reports errors with longjmp).
bool libpng_write_c(const PngSpec* s, png_bytep* rows, std::vector<std::uint8_t>* out) {
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    png_infop info = png_create_info_struct(png);
    if (setjmp(png_jmpbuf(png))) {
        png_destroy_write_struct(&png, &info);
        return false;
    }
    png_set_write_fn(png, out, write_cb, nullptr);
    png_set_IHDR(png, info, s->w, s->h, s->depth, s->color_type,
                 s->interlace ? PNG_INTERLACE_ADAM7 : PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT,
                 PNG_FILTER_TYPE_DEFAULT);
    if (!s->plte.empty()) png_set_PLTE(png, info, s->plte.data(), static_cast<int>(s->plte.size()));
    if (!s->trns_alpha.empty()) {
        png_set_tRNS(png, info, s->trns_alpha.data(), static_cast<int>(s->trns_alpha.size()), nullptr);
    }
    if (s->key) png_set_tRNS(png, info, nullptr, 0, &s->key_color);
    png_write_info(png, info);
    png_write_image(png, rows);  // handles Adam7 by itself
    png_write_end(png, nullptr);
    png_destroy_write_struct(&png, &info);
    return true;
}

std::vector<std::uint8_t> libpng_write(PngSpec& s) {
    std::vector<png_bytep> rows;
    for (auto& r : s.rows) rows.push_back(r.data());
    std::vector<std::uint8_t> out;
    EXPECT_TRUE(libpng_write_c(&s, rows.data(), &out));
    return out;
}

// A random image of one colour type and depth, written by libpng, and the
// RGBA pixels a correct reader must return.
struct Case {
    std::vector<std::uint8_t> file;
    Image expect;
};

Case make_case(int ct, int depth, bool interlace, bool trns, unsigned seed) {
    testdata::Rng rng(seed);
    PngSpec s;
    s.w = 13 + rng() % 20;  // odd sizes exercise the Adam7 passes
    s.h = 9 + rng() % 20;
    s.depth = depth;
    s.color_type = ct;
    s.interlace = interlace;
    const unsigned channels = ct == 0 ? 1 : ct == 2 ? 3 : ct == 3 ? 1 : ct == 4 ? 2 : 4;
    const std::uint32_t max = (1u << depth) - 1;
    std::size_t entries = 0;
    if (ct == 3) {
        entries = 1 + rng() % (max + 1);
        for (std::size_t i = 0; i < entries; ++i) {
            s.plte.push_back({static_cast<png_byte>(rng()), static_cast<png_byte>(rng()), static_cast<png_byte>(rng())});
        }
        if (trns) {
            for (std::size_t i = 0; i < 1 + rng() % entries; ++i) s.trns_alpha.push_back(static_cast<png_byte>(rng()));
        }
    }
    // Samples: a small set of values so that a tRNS key really occurs.
    const auto sample = [&]() -> std::uint32_t { return ct == 3 ? static_cast<std::uint32_t>(rng() % entries) : (rng() % 4) * (max / 3); };
    if (trns && (ct == 0 || ct == 2)) {
        s.key = true;
        s.key_color.gray = s.key_color.red = static_cast<png_uint_16>(max / 3);
        s.key_color.green = s.key_color.blue = static_cast<png_uint_16>(max / 3);
    }
    Case c;
    c.expect = testimg::blank(s.w, s.h, depth == 16 ? 16 : 8);
    const std::size_t row_bytes = (std::size_t{s.w} * channels * unsigned(depth) + 7) / 8;
    for (std::uint32_t y = 0; y < s.h; ++y) {
        std::vector<png_byte> row(row_bytes, 0);
        for (std::uint32_t x = 0; x < s.w; ++x) {
            std::array<std::uint32_t, 4> v{};
            for (unsigned ch = 0; ch < channels; ++ch) {
                v[ch] = sample();
                if (depth == 16) {
                    row[(x * channels + ch) * 2] = static_cast<png_byte>(v[ch] >> 8);
                    row[(x * channels + ch) * 2 + 1] = static_cast<png_byte>(v[ch]);
                } else if (depth == 8) {
                    row[x * channels + ch] = static_cast<png_byte>(v[ch]);
                } else {
                    const std::size_t bit = std::size_t{x} * unsigned(depth);
                    row[bit / 8] = static_cast<png_byte>(row[bit / 8] | v[ch] << (8 - unsigned(depth) - bit % 8));
                }
            }
            // Expected RGBA (8 bits, or 16 for 16-bit files).
            std::array<std::uint32_t, 4> e{};
            const auto scale = [&](std::uint32_t a) { return depth < 8 ? a * 255 / max : a; };
            switch (ct) {
                case 0: e = {scale(v[0]), scale(v[0]), scale(v[0]), max}; break;
                case 2: e = {v[0], v[1], v[2], max}; break;
                case 3: {
                    const auto& p = s.plte[v[0]];
                    e = {p.red, p.green, p.blue, v[0] < s.trns_alpha.size() ? s.trns_alpha[v[0]] : 255u};
                    break;
                }
                case 4: e = {v[0], v[0], v[0], v[1]}; break;
                default: e = v;
            }
            if (s.key && ((ct == 0 && v[0] == s.key_color.gray) ||
                          (ct == 2 && v[0] == s.key_color.red && v[1] == s.key_color.green && v[2] == s.key_color.blue))) {
                e[3] = 0;
            }
            if (ct != 3 && depth < 8) e[3] = e[3] ? 255 : 0;
            if (ct == 3 || depth <= 8) {
                testimg::set(c.expect, x, y, static_cast<std::uint8_t>(e[0]), static_cast<std::uint8_t>(e[1]),
                             static_cast<std::uint8_t>(e[2]), static_cast<std::uint8_t>(e[3]));
            } else {
                std::uint8_t* p = &c.expect.rgba[(std::size_t{y} * s.w + x) * 8];
                for (unsigned k = 0; k < 4; ++k) {
                    p[2 * k] = static_cast<std::uint8_t>(e[k] >> 8);
                    p[2 * k + 1] = static_cast<std::uint8_t>(e[k]);
                }
            }
        }
        s.rows.push_back(std::move(row));
    }
    c.file = libpng_write(s);
    return c;
}

// ---- libpng reader (simplified API, 8-bit RGBA) ---------------------------------

bool libpng_read_rgba8(const std::vector<std::uint8_t>& file, Image& out) {
    png_image img{};
    img.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_memory(&img, file.data(), file.size())) return false;
    img.format = PNG_FORMAT_RGBA;
    out = testimg::blank(img.width, img.height);
    const bool ok = png_image_finish_read(&img, nullptr, out.rgba.data(), 0, nullptr) != 0;
    png_image_free(&img);
    return ok;
}

// ---- libjpeg reader ----------------------------------------------------------------

struct JpegErr {
    jpeg_error_mgr pub;
    std::jmp_buf jump;
};

void jpeg_error_exit(j_common_ptr cinfo) { std::longjmp(reinterpret_cast<JpegErr*>(cinfo->err)->jump, 1); }

// Returns the number of libjpeg warnings, or -1 on a fatal error.
long libjpeg_decode_c(const std::vector<std::uint8_t>* file, Image* out) {
    jpeg_decompress_struct cinfo;
    JpegErr err;
    cinfo.err = jpeg_std_error(&err.pub);
    err.pub.error_exit = jpeg_error_exit;
    err.pub.output_message = [](j_common_ptr) {};
    if (setjmp(err.jump)) {
        jpeg_destroy_decompress(&cinfo);
        return -1;
    }
    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, file->data(), static_cast<unsigned long>(file->size()));
    jpeg_read_header(&cinfo, TRUE);
    cinfo.out_color_space = JCS_RGB;
    jpeg_start_decompress(&cinfo);
    out->width = cinfo.output_width;
    out->height = cinfo.output_height;
    out->depth = 8;
    out->rgba.assign(std::size_t{out->width} * out->height * 4, 255);
    std::vector<JSAMPLE> line(std::size_t{out->width} * 3);
    while (cinfo.output_scanline < cinfo.output_height) {
        JSAMPROW row = line.data();
        const std::size_t y = cinfo.output_scanline;
        jpeg_read_scanlines(&cinfo, &row, 1);
        for (std::size_t x = 0; x < out->width; ++x)
            for (unsigned c = 0; c < 3; ++c) out->rgba[(y * out->width + x) * 4 + c] = line[x * 3 + c];
    }
    jpeg_finish_decompress(&cinfo);
    const long warnings = err.pub.num_warnings;
    jpeg_destroy_decompress(&cinfo);
    return warnings;
}

}  // namespace

TEST(PngDiff, OurReaderMatchesLibpngFiles) {
    struct Kind {
        int ct;
        std::vector<int> depths;
    };
    const std::vector<Kind> kinds = {{0, {1, 2, 4, 8, 16}}, {2, {8, 16}}, {3, {1, 2, 4, 8}}, {4, {8, 16}}, {6, {8, 16}}};
    unsigned seed = 1;
    int files = 0;
    for (const Kind& k : kinds)
        for (const int d : k.depths)
            for (const bool interlace : {false, true})
                for (const bool trns : {false, true}) {
                    if (trns && (k.ct == 4 || k.ct == 6)) continue;  // they have alpha already
                    const Case c = make_case(k.ct, d, interlace, trns, seed++);
                    const auto r = png_decode(c.file);
                    ASSERT_TRUE(r.ok) << r.error << " ct " << k.ct << " depth " << d;
                    EXPECT_EQ(r.header.interlaced, interlace);
                    EXPECT_TRUE(same_pixels(r.image, c.expect))
                        << "ct " << k.ct << " depth " << d << " interlace " << interlace << " trns " << trns;
                    // And our writer keeps those pixels exactly.
                    PngEncodeOptions o;
                    o.max_mode = false;
                    o.zero_transparent = false;
                    const auto again = png_decode(png_encode(r.image, o));
                    ASSERT_TRUE(again.ok);
                    EXPECT_TRUE(same_pixels(again.image, c.expect));
                    ++files;
                }
    EXPECT_EQ(files, 52);
}

TEST(PngDiff, LibpngReadsOurFiles) {
    const std::vector<Image> images = {testimg::photo(61, 47), testimg::noise_rgba(20, 17, 3),
                                       testimg::graphic(40, 30, 5, 2, true), testimg::gray_levels(33, 21, 85),
                                       testimg::graphic(64, 64, 256, 4)};
    for (std::size_t i = 0; i < images.size(); ++i) {
        PngEncodeOptions o;
        o.zero_transparent = false;
        Image back;
        ASSERT_TRUE(libpng_read_rgba8(png_encode(images[i], o), back)) << "image " << i;
        EXPECT_TRUE(same_pixels(images[i], back)) << "image " << i;
    }
}

TEST(JpegDiff, LibjpegDecodesOurFilesLikeOurDecoder) {
    for (const auto& [w, h] : std::vector<std::pair<std::uint32_t, std::uint32_t>>{{160, 120}, {37, 23}, {1, 1}, {17, 33}}) {
        const JpegSource src(testimg::photo(w, h, w));
        for (const double q : {20.0, 75.0, 95.0}) {
            for (const bool trellis : {false, true}) {
                JpegOptions o;
                o.quality = q;
                o.trellis = trellis;
                Image ours;
                const auto file = jpeg_encode(src, o, &ours);
                Image ref;
                ASSERT_EQ(libjpeg_decode_c(&file, &ref), 0) << w << "x" << h << " q " << q;
                ASSERT_EQ(ref.width, w);
                ASSERT_EQ(ref.height, h);
                // libjpeg uses an integer IDCT and integer colour tables; our
                // reconstruction is in floating point. Nearly the same image.
                if (w * h > 1) {
                    EXPECT_GT(psnr(ours, ref), 40.0) << w << "x" << h << " q " << q;
                }
                EXPECT_NEAR(ssim(src.reference(), ours), ssim(src.reference(), ref), 0.005);
            }
        }
    }
}
