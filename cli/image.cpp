// Image commands of shrinkr-cli (input is a PNG file):
//   shrinkr-cli png <in.png> <out.png>                  lossless, smallest PNG
//   shrinkr-cli png-lossy <in.png> <out.png> [colors]   palette of 2-256 colours, dithered
//   shrinkr-cli jpeg <in.png> <out.jpg> [quality | size=BYTES | ssim=VALUE]
//   shrinkr-cli png-same <a.png> <b.png>                exit 0 if the pixels are equal
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "shrinkr/jpeg.hpp"
#include "shrinkr/png.hpp"
#include "shrinkr/quality.hpp"
#include "shrinkr/quantize.hpp"

namespace {

bool load(const char* path, std::vector<std::uint8_t>& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

bool save(const char* path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(out);
}

bool decode(const char* path, shrinkr::Image& img) {
    std::vector<std::uint8_t> file;
    if (!load(path, file)) {
        std::cerr << "cannot open " << path << "\n";
        return false;
    }
    auto r = shrinkr::png_decode(file);
    if (!r.ok) {
        std::cerr << path << ": " << r.error << "\n";
        return false;
    }
    img = std::move(r.image);
    return true;
}

}  // namespace

// Returns -1 when argv is not an image command.
int image_command(int argc, char** argv) {
    if (argc < 4) return -1;
    const std::string_view cmd = argv[1];
    if (cmd != "png" && cmd != "png-lossy" && cmd != "jpeg" && cmd != "png-same") return -1;
    shrinkr::Image img;
    if (!decode(argv[2], img)) return 1;

    if (cmd == "png-same") {
        shrinkr::Image other;
        if (!decode(argv[3], other)) return 1;
        const bool same = shrinkr::same_pixels(img, other);
        std::printf("%s\n", same ? "same pixels" : "pixels differ");
        return same ? 0 : 1;
    }
    if (cmd == "png") {
        shrinkr::PngEncodeStats s;
        const auto out = shrinkr::png_encode(img, {}, &s);
        std::printf("%zu bytes, colour type %u, %u bits, palette %u, filters: %s\n", out.size(), s.color_type,
                    s.bit_depth, s.palette_size, shrinkr::filter_strategy_name(s.strategy));
        return save(argv[3], out) ? 0 : 1;
    }
    if (cmd == "png-lossy") {
        shrinkr::QuantizeOptions o;
        if (argc >= 5) o.colors = static_cast<unsigned>(std::stoul(argv[4]));
        const shrinkr::Image q = shrinkr::quantize(img, o);
        const auto out = shrinkr::png_encode(q);
        std::printf("%zu bytes, SSIM %.4f, PSNR %.2f dB\n", out.size(), shrinkr::ssim(img, q), shrinkr::psnr(img, q));
        return save(argv[3], out) ? 0 : 1;
    }
    shrinkr::JpegTarget target;  // jpeg
    if (argc >= 5) {
        const std::string arg = argv[4];
        if (arg.starts_with("size=")) {
            target = {shrinkr::JpegTarget::Kind::MaxBytes, std::stod(arg.substr(5))};
        } else if (arg.starts_with("ssim=")) {
            target = {shrinkr::JpegTarget::Kind::MinSsim, std::stod(arg.substr(5))};
        } else {
            target = {shrinkr::JpegTarget::Kind::Quality, std::stod(arg)};
        }
    }
    const auto r = shrinkr::jpeg_target(img, target);
    std::printf("%zu bytes, quality %.1f, SSIM %.4f, PSNR %.2f dB, %u encodes%s\n", r.bytes.size(), r.quality, r.ssim,
                r.psnr, r.encodes, r.reached ? "" : ", target not reached");
    return save(argv[3], r.bytes) ? 0 : 1;
}
