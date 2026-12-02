// PNG reader. Untrusted input: every length, index and size is checked
// before it is used (fuzzed by core/fuzz/png_fuzz.cpp).
#include <cstring>

#include "shrinkr/crc32.hpp"
#include "shrinkr/png.hpp"
#include "shrinkr/zlib.hpp"

namespace shrinkr {
namespace png_detail {

namespace {
std::uint8_t paeth(int a, int b, int c) {
    const int p = a + b - c;
    const int pa = p > a ? p - a : a - p;
    const int pb = p > b ? p - b : b - p;
    const int pc = p > c ? p - c : c - p;
    if (pa <= pb && pa <= pc) return static_cast<std::uint8_t>(a);
    if (pb <= pc) return static_cast<std::uint8_t>(b);
    return static_cast<std::uint8_t>(c);
}

// The predictor of byte i of a row (a = left, b = above, c = above-left).
std::uint8_t predict(unsigned type, const std::uint8_t* row, const std::uint8_t* prev, std::size_t i, unsigned bpp) {
    const int a = i >= bpp ? row[i - bpp] : 0;
    const int b = prev ? prev[i] : 0;
    const int c = (prev && i >= bpp) ? prev[i - bpp] : 0;
    switch (type) {
        case 1: return static_cast<std::uint8_t>(a);
        case 2: return static_cast<std::uint8_t>(b);
        case 3: return static_cast<std::uint8_t>((a + b) / 2);
        case 4: return paeth(a, b, c);
        default: return 0;
    }
}
}  // namespace

void filter_row(unsigned type, const std::uint8_t* row, const std::uint8_t* prev, std::size_t n, unsigned bpp,
                std::uint8_t* out) {
    for (std::size_t i = 0; i < n; ++i) out[i] = static_cast<std::uint8_t>(row[i] - predict(type, row, prev, i, bpp));
}

bool unfilter_row(unsigned type, std::uint8_t* row, const std::uint8_t* prev, std::size_t n, unsigned bpp) {
    if (type > 4) return false;
    if (type == 0) return true;
    // Left to right: predict() reads row[i - bpp], which is already decoded.
    for (std::size_t i = 0; i < n; ++i) row[i] = static_cast<std::uint8_t>(row[i] + predict(type, row, prev, i, bpp));
    return true;
}

}  // namespace png_detail

namespace {

struct PngError {
    const char* what;
};

constexpr std::uint8_t kSignature[8] = {137, 80, 78, 71, 13, 10, 26, 10};

struct Pass {
    std::uint32_t x0, y0, dx, dy;
};
constexpr Pass kAdam7[7] = {{0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4},
                            {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2}};
constexpr Pass kWhole = {0, 0, 1, 1};

std::uint32_t be32(const std::uint8_t* p) {
    return std::uint32_t{p[0]} << 24 | std::uint32_t{p[1]} << 16 | std::uint32_t{p[2]} << 8 | std::uint32_t{p[3]};
}

unsigned channels_of(unsigned color_type) {
    switch (color_type) {
        case 0: return 1;
        case 2: return 3;
        case 3: return 1;
        case 4: return 2;
        case 6: return 4;
        default: return 0;
    }
}

bool valid_depth(unsigned ct, unsigned d) {
    switch (ct) {
        case 0: return d == 1 || d == 2 || d == 4 || d == 8 || d == 16;
        case 3: return d == 1 || d == 2 || d == 4 || d == 8;
        case 2:
        case 4:
        case 6: return d == 8 || d == 16;
        default: return false;
    }
}

// Pixels in a pass along one axis.
std::uint32_t pass_count(std::uint32_t size, std::uint32_t start, std::uint32_t step) {
    return size > start ? (size - start + step - 1) / step : 0;
}

class Expander {
public:
    Expander(const PngHeader& h, const std::vector<std::uint8_t>& plte, const std::vector<std::uint8_t>& trns,
             Image& img)
        : h_(h), plte_(plte), trns_(trns), img_(img), channels_(channels_of(h.color_type)) {}

    // Sample c of pixel x in an unfiltered row, at the file's bit depth.
    std::uint32_t sample(const std::uint8_t* row, std::uint32_t x, unsigned c) const {
        const unsigned d = h_.bit_depth;
        if (d == 16) {
            const std::size_t at = (std::size_t{x} * channels_ + c) * 2;
            return std::uint32_t{row[at]} << 8 | row[at + 1];
        }
        if (d == 8) return row[std::size_t{x} * channels_ + c];
        // 1, 2 or 4 bits: one channel, packed from the most significant bit.
        const std::size_t bit = std::size_t{x} * d;
        const unsigned shift = 8 - d - static_cast<unsigned>(bit % 8);
        return (row[bit / 8] >> shift) & ((1u << d) - 1u);
    }

    // Decode pixel x of the row into image pixel `at`.
    void pixel(const std::uint8_t* row, std::uint32_t x, std::size_t at) {
        const unsigned d = h_.bit_depth;
        const std::uint32_t max = (1u << d) - 1u;  // largest sample value
        std::uint32_t r = 0, g = 0, b = 0, a = max;
        switch (h_.color_type) {
            case 0: {
                const std::uint32_t v = sample(row, x, 0);
                r = g = b = v;
                if (trns_.size() == 2 && v == (std::uint32_t{trns_[0]} << 8 | trns_[1])) a = 0;
                break;
            }
            case 2:
                r = sample(row, x, 0);
                g = sample(row, x, 1);
                b = sample(row, x, 2);
                if (trns_.size() == 6 && r == (std::uint32_t{trns_[0]} << 8 | trns_[1]) &&
                    g == (std::uint32_t{trns_[2]} << 8 | trns_[3]) && b == (std::uint32_t{trns_[4]} << 8 | trns_[5])) {
                    a = 0;
                }
                break;
            case 3: {
                const std::uint32_t i = sample(row, x, 0);
                if (std::size_t{i} * 3 + 2 >= plte_.size()) throw PngError{"palette index out of range"};
                r = plte_[i * 3];
                g = plte_[i * 3 + 1];
                b = plte_[i * 3 + 2];
                a = i < trns_.size() ? trns_[i] : 255;
                put8(at, r, g, b, a);
                return;
            }
            case 4:
                r = g = b = sample(row, x, 0);
                a = sample(row, x, 1);
                break;
            default:  // 6
                r = sample(row, x, 0);
                g = sample(row, x, 1);
                b = sample(row, x, 2);
                a = sample(row, x, 3);
                break;
        }
        if (d == 16) {
            put16(at, r, g, b, a);
        } else if (d == 8) {
            put8(at, r, g, b, a);
        } else {  // scale 1/2/4-bit gray to 0-255; alpha is 0 or 255 here
            const auto s = [&](std::uint32_t v) { return v * 255u / max; };
            put8(at, s(r), s(g), s(b), a == 0 ? 0 : 255);
        }
    }

private:
    void put8(std::size_t at, std::uint32_t r, std::uint32_t g, std::uint32_t b, std::uint32_t a) {
        std::uint8_t* p = img_.rgba.data() + at * 4;
        p[0] = static_cast<std::uint8_t>(r);
        p[1] = static_cast<std::uint8_t>(g);
        p[2] = static_cast<std::uint8_t>(b);
        p[3] = static_cast<std::uint8_t>(a);
    }
    void put16(std::size_t at, std::uint32_t r, std::uint32_t g, std::uint32_t b, std::uint32_t a) {
        std::uint8_t* p = img_.rgba.data() + at * 8;
        for (const std::uint32_t v : {r, g, b, a}) {
            *p++ = static_cast<std::uint8_t>(v >> 8);
            *p++ = static_cast<std::uint8_t>(v);
        }
    }

    const PngHeader& h_;
    const std::vector<std::uint8_t>& plte_;
    const std::vector<std::uint8_t>& trns_;
    Image& img_;
    unsigned channels_;
};

}  // namespace

PngDecodeResult png_decode(std::span<const std::uint8_t> file, std::size_t max_pixels) {
    PngDecodeResult r;
    try {
        if (file.size() < 8 || std::memcmp(file.data(), kSignature, 8) != 0) throw PngError{"not a PNG file"};
        std::size_t pos = 8;
        bool have_header = false;
        std::vector<std::uint8_t> plte, trns, idat;
        PngHeader& h = r.header;
        while (true) {
            if (file.size() - pos < 12) throw PngError{"chunk runs past the end"};
            const std::uint32_t len = be32(&file[pos]);
            if (len > 0x7FFFFFFFu) throw PngError{"chunk length too large"};
            if (file.size() - pos - 12 < len) throw PngError{"chunk runs past the end"};
            const std::uint8_t* type = &file[pos + 4];
            const auto body = file.subspan(pos + 8, len);
            if (crc32(file.subspan(pos + 4, std::size_t{len} + 4)) != be32(&file[pos + 8 + len])) {
                throw PngError{"chunk CRC-32 does not match"};
            }
            const auto is = [&](const char* name) { return std::memcmp(type, name, 4) == 0; };
            if (!have_header && !is("IHDR")) throw PngError{"IHDR is not the first chunk"};
            if (is("IHDR")) {
                if (have_header) throw PngError{"more than one IHDR"};
                if (len != 13) throw PngError{"IHDR has the wrong length"};
                h.width = be32(&body[0]);
                h.height = be32(&body[4]);
                h.bit_depth = body[8];
                h.color_type = body[9];
                if (h.width == 0 || h.height == 0 || h.width > 0x7FFFFFFFu || h.height > 0x7FFFFFFFu) {
                    throw PngError{"invalid image size"};
                }
                if (!valid_depth(h.color_type, h.bit_depth)) throw PngError{"invalid colour type or bit depth"};
                if (body[10] != 0 || body[11] != 0) throw PngError{"unknown compression or filter method"};
                if (body[12] > 1) throw PngError{"unknown interlace method"};
                h.interlaced = body[12] == 1;
                if (std::uint64_t{h.width} * h.height > max_pixels) throw PngError{"image has too many pixels"};
                have_header = true;
            } else if (is("PLTE")) {
                if (len % 3 != 0 || len == 0 || len > 768) throw PngError{"invalid PLTE length"};
                if (h.color_type == 0 || h.color_type == 4) throw PngError{"PLTE in a grayscale image"};
                plte.assign(body.begin(), body.end());
            } else if (is("tRNS")) {
                // As libpng: a tRNS that does not fit the colour type is ignored.
                const bool fits = (h.color_type == 0 && len == 2) || (h.color_type == 2 && len == 6) ||
                                  (h.color_type == 3 && len <= 256);
                if (fits) trns.assign(body.begin(), body.end());
            } else if (is("IDAT")) {
                idat.insert(idat.end(), body.begin(), body.end());
            } else if (is("IEND")) {
                break;
            } else if ((type[0] & 0x20u) == 0) {  // upper-case first letter: critical
                throw PngError{"unknown critical chunk"};
            }
            pos += std::size_t{len} + 12;
        }
        if (h.color_type == 3 && plte.empty()) throw PngError{"palette image without PLTE"};
        if (idat.empty()) throw PngError{"no image data"};

        // Size of the filtered data, pass by pass.
        const unsigned bits_pp = h.bit_depth * channels_of(h.color_type);
        const unsigned bpp = bits_pp >= 8 ? bits_pp / 8 : 1;
        const std::span<const Pass> passes = h.interlaced ? std::span<const Pass>(kAdam7) : std::span(&kWhole, 1);
        std::uint64_t raw_size = 0;
        for (const Pass& p : passes) {
            const std::uint64_t pw = pass_count(h.width, p.x0, p.dx);
            const std::uint64_t ph = pass_count(h.height, p.y0, p.dy);
            if (pw == 0 || ph == 0) continue;
            raw_size += ph * (1 + (pw * bits_pp + 7) / 8);
        }
        const auto inflated = zlib_decompress(idat, static_cast<std::size_t>(raw_size));
        if (!inflated.ok) throw PngError{inflated.error == "output is larger than the limit" ? "too much image data"
                                                                                             : "bad zlib data"};
        if (inflated.data.size() != raw_size) throw PngError{"not enough image data"};
        idat.clear();
        idat.shrink_to_fit();

        Image& img = r.image;
        img.width = h.width;
        img.height = h.height;
        img.depth = h.bit_depth == 16 ? 16 : 8;
        img.rgba.assign(img.pixels() * img.bytes_per_pixel(), 0);
        Expander expand(h, plte, trns, img);

        std::vector<std::uint8_t> data = inflated.data;
        std::size_t at = 0;
        for (const Pass& p : passes) {
            const std::uint32_t pw = pass_count(h.width, p.x0, p.dx);
            const std::uint32_t ph = pass_count(h.height, p.y0, p.dy);
            if (pw == 0 || ph == 0) continue;
            const std::size_t row_bytes = (std::size_t{pw} * bits_pp + 7) / 8;
            std::uint8_t* prev = nullptr;
            for (std::uint32_t y = 0; y < ph; ++y) {
                const unsigned type = data[at];
                std::uint8_t* row = &data[at + 1];
                if (!png_detail::unfilter_row(type, row, prev, row_bytes, bpp)) throw PngError{"invalid filter type"};
                const std::size_t out_y = std::size_t{p.y0} + std::size_t{y} * p.dy;
                for (std::uint32_t x = 0; x < pw; ++x) {
                    expand.pixel(row, x, out_y * h.width + p.x0 + std::size_t{x} * p.dx);
                }
                prev = row;
                at += row_bytes + 1;
            }
        }
        r.ok = true;
    } catch (const PngError& e) {
        r = {};
        r.error = e.what;
    }
    return r;
}

}  // namespace shrinkr
