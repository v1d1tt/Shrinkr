// C interface between the image worker (web/src/image-worker.ts) and the
// image code of the core. Each call returns a result handle: an ok flag,
// bytes (a file or RGBA pixels), an error text and up to 8 numbers.
// The functions are exported with EMSCRIPTEN_KEEPALIVE, so the
// EXPORTED_FUNCTIONS list in CMakeLists.txt does not need them.
#include <emscripten/emscripten.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <new>
#include <string>
#include <vector>

#include "shrinkr/jpeg.hpp"
#include "shrinkr/png.hpp"
#include "shrinkr/quality.hpp"
#include "shrinkr/quantize.hpp"

namespace {

struct ImgResult {
    bool ok = false;
    std::string error;
    std::vector<std::uint8_t> data;
    std::array<double, 8> num{};
};

template <typename Fn>
void* run(Fn fn) {
    auto* r = new (std::nothrow) ImgResult();
    if (!r) return nullptr;
    try {
        fn(*r);
    } catch (const std::bad_alloc&) {  // wasm memory ran out
        r->ok = false;
        r->error = "out of memory";
        r->data.clear();
    } catch (const std::exception& e) {
        r->ok = false;
        r->error = e.what();
        r->data.clear();
    } catch (...) {
        r->ok = false;
        r->error = "internal error";
        r->data.clear();
    }
    return r;
}

shrinkr::Image rgba_image(const std::uint8_t* rgba, std::size_t len, std::uint32_t w, std::uint32_t h) {
    if (std::size_t{w} * h * 4 != len || w == 0 || h == 0) throw std::invalid_argument("bad pixel buffer size");
    return {w, h, 8, std::vector<std::uint8_t>(rgba, rgba + len)};
}

}  // namespace

extern "C" {

// Decode a PNG with our reader. data = RGBA, 8 bits per channel.
// num = width, height, bit depth, colour type, interlaced.
EMSCRIPTEN_KEEPALIVE void* sh_png_decode(const std::uint8_t* png, std::size_t len) {
    return run([&](ImgResult& r) {
        auto d = shrinkr::png_decode({png, len});
        if (!d.ok) {
            r.error = d.error;
            return;
        }
        r.num = {double(d.header.width), double(d.header.height), double(d.header.bit_depth),
                 double(d.header.color_type), d.header.interlaced ? 1.0 : 0.0};
        r.data = shrinkr::to_rgba8(d.image).rgba;
        r.ok = true;
    });
}

namespace {
void png_stats(ImgResult& r, const shrinkr::PngEncodeStats& s) {
    r.num = {double(s.color_type), double(s.bit_depth), double(s.palette_size), double(s.strategy),
             s.transparent_key ? 1.0 : 0.0};
}
}  // namespace

// Lossless PNG from a PNG file (keeps 16-bit samples).
// num = colour type, bit depth, palette size, filter strategy, tRNS key.
EMSCRIPTEN_KEEPALIVE void* sh_png_optimize(const std::uint8_t* png, std::size_t len) {
    return run([&](ImgResult& r) {
        shrinkr::PngEncodeStats s;
        auto o = shrinkr::png_optimize({png, len}, {}, &s);
        if (!o.ok) {
            r.error = o.error;
            return;
        }
        r.data = std::move(o.data);
        png_stats(r, s);
        r.ok = true;
    });
}

// Lossless PNG from RGBA pixels (input that the browser decoded).
EMSCRIPTEN_KEEPALIVE void* sh_png_encode(const std::uint8_t* rgba, std::size_t len, std::uint32_t w,
                                         std::uint32_t h) {
    return run([&](ImgResult& r) {
        shrinkr::PngEncodeStats s;
        r.data = shrinkr::png_encode(rgba_image(rgba, len, w, h), {}, &s);
        png_stats(r, s);
        r.ok = true;
    });
}

// Lossy PNG: palette of `colors` (median cut + k-means), optional dithering.
// num = colour type, bit depth, palette size, filter strategy, tRNS key,
// distinct colours in the input.
EMSCRIPTEN_KEEPALIVE void* sh_png_lossy(const std::uint8_t* rgba, std::size_t len, std::uint32_t w, std::uint32_t h,
                                        unsigned colors, int dither) {
    return run([&](ImgResult& r) {
        shrinkr::QuantizeOptions o;
        o.colors = colors;
        o.dither = dither != 0;
        shrinkr::QuantizeStats qs;
        const auto q = shrinkr::quantize(rgba_image(rgba, len, w, h), o, &qs);
        shrinkr::PngEncodeStats s;
        r.data = shrinkr::png_encode(q, {}, &s);
        png_stats(r, s);
        r.num[5] = qs.colors_in;
        r.ok = true;
    });
}

// JPEG. kind 0 = quality, 1 = at most `value` bytes, 2 = SSIM at least `value`.
// num = quality used, SSIM, PSNR, target reached, encodes.
EMSCRIPTEN_KEEPALIVE void* sh_jpeg(const std::uint8_t* rgba, std::size_t len, std::uint32_t w, std::uint32_t h,
                                   int kind, double value) {
    return run([&](ImgResult& r) {
        shrinkr::JpegTarget t;
        t.kind = kind == 1 ? shrinkr::JpegTarget::Kind::MaxBytes
                 : kind == 2 ? shrinkr::JpegTarget::Kind::MinSsim
                             : shrinkr::JpegTarget::Kind::Quality;
        t.value = value;
        auto j = shrinkr::jpeg_target(rgba_image(rgba, len, w, h), t);
        r.num = {j.quality, j.ssim, j.psnr, j.reached ? 1.0 : 0.0, double(j.encodes)};
        r.data = std::move(j.bytes);
        r.ok = true;
    });
}

// Pixels of two PNG files: 2 = identical, 1 = identical except the hidden
// colour of fully transparent pixels, 0 = different. Errors: decode errors.
EMSCRIPTEN_KEEPALIVE void* sh_png_same(const std::uint8_t* a, std::size_t alen, const std::uint8_t* b,
                                       std::size_t blen) {
    return run([&](ImgResult& r) {
        const auto x = shrinkr::png_decode({a, alen});
        const auto y = shrinkr::png_decode({b, blen});
        if (!x.ok || !y.ok) {
            r.error = !x.ok ? "original: " + x.error : "result: " + y.error;
            return;
        }
        r.num[0] = shrinkr::same_pixels(x.image, y.image) ? 2 : shrinkr::same_pixels(x.image, y.image, true) ? 1 : 0;
        r.ok = true;
    });
}

// SSIM and PSNR of two RGBA buffers of the same size. Alpha is flattened
// on white first (as the JPEG encoder does). num = SSIM, PSNR.
EMSCRIPTEN_KEEPALIVE void* sh_quality(const std::uint8_t* a, const std::uint8_t* b, std::size_t len, std::uint32_t w,
                                      std::uint32_t h) {
    return run([&](ImgResult& r) {
        const auto x = shrinkr::flatten_on_white(rgba_image(a, len, w, h));
        const auto y = shrinkr::flatten_on_white(rgba_image(b, len, w, h));
        r.num = {shrinkr::ssim(x, y), shrinkr::psnr(x, y)};
        r.ok = true;
    });
}

EMSCRIPTEN_KEEPALIVE int sh_img_ok(void* r) { return static_cast<ImgResult*>(r)->ok ? 1 : 0; }
EMSCRIPTEN_KEEPALIVE const std::uint8_t* sh_img_ptr(void* r) { return static_cast<ImgResult*>(r)->data.data(); }
EMSCRIPTEN_KEEPALIVE std::size_t sh_img_len(void* r) { return static_cast<ImgResult*>(r)->data.size(); }
EMSCRIPTEN_KEEPALIVE const char* sh_img_error(void* r) { return static_cast<ImgResult*>(r)->error.c_str(); }
EMSCRIPTEN_KEEPALIVE double sh_img_num(void* r, unsigned i) { return i < 8 ? static_cast<ImgResult*>(r)->num[i] : 0; }
EMSCRIPTEN_KEEPALIVE void sh_img_free(void* r) { delete static_cast<ImgResult*>(r); }

}  // extern "C"
