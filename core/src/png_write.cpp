// Lossless PNG writer: reductions, filter strategies, max mode DEFLATE.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

#include "shrinkr/crc32.hpp"
#include "shrinkr/deflate.hpp"
#include "shrinkr/deflate_max.hpp"
#include "shrinkr/png.hpp"
#include "shrinkr/zlib.hpp"

namespace shrinkr {

const char* filter_strategy_name(FilterStrategy s) noexcept {
    switch (s) {
        case FilterStrategy::None: return "none";
        case FilterStrategy::Sub: return "sub";
        case FilterStrategy::Up: return "up";
        case FilterStrategy::Average: return "average";
        case FilterStrategy::Paeth: return "paeth";
        case FilterStrategy::MinSum: return "minimum sum";
        case FilterStrategy::Entropy: return "minimum entropy";
        case FilterStrategy::BruteForce: return "brute force";
    }
    return "?";
}

namespace {

// One way to store the pixels: colour type, bit depth, palette, and the
// unfiltered rows.
struct Encoding {
    unsigned color_type = 6;
    unsigned bit_depth = 8;
    std::vector<std::uint8_t> plte;
    std::vector<std::uint8_t> trns;
    std::size_t row_bytes = 0;
    unsigned bpp = 4;  // bytes per complete pixel for the filters (>= 1)
    std::vector<std::uint8_t> raw;  // height * row_bytes
};

// Packs samples of `depth` bits (1, 2, 4 or 8) into rows.
class RowPacker {
public:
    RowPacker(Encoding& e, std::uint32_t width, std::uint32_t height, unsigned bits_per_pixel) : e_(e) {
        e.row_bytes = (std::size_t{width} * bits_per_pixel + 7) / 8;
        e.bpp = bits_per_pixel >= 8 ? bits_per_pixel / 8 : 1;
        e.raw.assign(e.row_bytes * height, 0);
    }
    void put(std::size_t y, std::size_t x, std::uint32_t v, unsigned depth) {
        std::uint8_t* row = e_.raw.data() + y * e_.row_bytes;
        if (depth == 8) {
            row[x] = static_cast<std::uint8_t>(v);
            return;
        }
        const std::size_t bit = x * depth;
        row[bit / 8] = static_cast<std::uint8_t>(row[bit / 8] | v << (8 - depth - bit % 8));
    }

private:
    Encoding& e_;
};

unsigned depth_for_count(std::size_t n) { return n <= 2 ? 1 : n <= 4 ? 2 : n <= 16 ? 4 : 8; }

// 8-bit image facts used to pick the encodings.
struct Facts {
    bool opaque = true;
    bool binary_alpha = true;  // every alpha is 0 or 255
    bool gray = true;
    bool black_used = false;   // an opaque pixel is (0, 0, 0)
    std::vector<std::uint32_t> colors;  // distinct RGBA by use, empty when more than 256
    std::vector<std::uint32_t> seen;    // the same colours in order of first appearance
};

std::uint32_t pack(const std::uint8_t* p) {
    return std::uint32_t{p[0]} << 24 | std::uint32_t{p[1]} << 16 | std::uint32_t{p[2]} << 8 | p[3];
}

Facts facts8(const Image& img) {
    Facts f;
    std::unordered_map<std::uint32_t, std::uint32_t> seen;
    bool many = false;
    for (std::size_t i = 0; i < img.pixels(); ++i) {
        const std::uint8_t* p = &img.rgba[i * 4];
        if (p[3] != 255) f.opaque = false;
        if (p[3] != 0 && p[3] != 255) f.binary_alpha = false;
        if (p[0] != p[1] || p[1] != p[2]) f.gray = false;
        if (p[3] == 255 && p[0] == 0 && p[1] == 0 && p[2] == 0) f.black_used = true;
        if (!many) {
            const std::uint32_t c = pack(p);
            if (seen[c]++ == 0) f.seen.push_back(c);
            if (seen.size() > 256) many = true;
        }
    }
    if (!many) {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> v(seen.begin(), seen.end());
        // Transparent entries first (so tRNS is short), then the most used.
        std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) {
            const bool ta = (a.first & 0xFFu) != 255, tb = (b.first & 0xFFu) != 255;
            if (ta != tb) return ta;
            if (a.second != b.second) return a.second > b.second;
            return a.first < b.first;
        });
        for (const auto& [c, n] : v) f.colors.push_back(c);
        // Transparent entries first here too; otherwise the image's order.
        std::stable_partition(f.seen.begin(), f.seen.end(), [](std::uint32_t c) { return (c & 0xFFu) != 255; });
    } else {
        f.seen.clear();
    }
    return f;
}

// A palette in the given order. The order changes how well the indices
// compress, so two orders are tried: most used first, and the order in
// which the colours first appear (neighbouring colours of a gradient or a
// pattern then get neighbouring indices).
Encoding palette_encoding(const Image& img, const std::vector<std::uint32_t>& colors) {
    Encoding e;
    e.color_type = 3;
    e.bit_depth = depth_for_count(colors.size());
    std::unordered_map<std::uint32_t, std::uint32_t> index;
    std::size_t trns_len = 0;
    for (std::size_t i = 0; i < colors.size(); ++i) {
        const std::uint32_t c = colors[i];
        index[c] = static_cast<std::uint32_t>(i);
        for (int s : {24, 16, 8}) e.plte.push_back(static_cast<std::uint8_t>(c >> s));
        e.trns.push_back(static_cast<std::uint8_t>(c));
        if ((c & 0xFFu) != 255) trns_len = i + 1;
    }
    e.trns.resize(trns_len);
    RowPacker rows(e, img.width, img.height, e.bit_depth);
    for (std::size_t y = 0; y < img.height; ++y) {
        for (std::size_t x = 0; x < img.width; ++x) {
            rows.put(y, x, index[pack(&img.rgba[(y * img.width + x) * 4])], e.bit_depth);
        }
    }
    return e;
}

// Gray (type 0 or 4) or truecolour (type 2 or 6), 8 bits. With `key`, the
// fully transparent pixels (all (0, 0, 0, 0) after zeroing) become a tRNS
// key colour and the alpha channel is dropped.
Encoding direct_encoding8(const Image& img, const Facts& f, bool key) {
    Encoding e;
    const bool alpha = !f.opaque && !key;
    e.color_type = f.gray ? (alpha ? 4u : 0u) : (alpha ? 6u : 2u);
    unsigned depth = 8;
    if (f.gray && !alpha && !key) {
        // Smallest depth whose levels hold every gray value exactly.
        for (const unsigned d : {1u, 2u, 4u}) {
            const unsigned step = 255 / ((1u << d) - 1u);
            bool fits = true;
            for (std::size_t i = 0; i < img.pixels() && fits; ++i) fits = img.rgba[i * 4] % step == 0;
            if (fits) {
                depth = d;
                break;
            }
        }
    }
    e.bit_depth = depth;
    if (key) e.trns = f.gray ? std::vector<std::uint8_t>{0, 0} : std::vector<std::uint8_t>{0, 0, 0, 0, 0, 0};
    const unsigned ch = f.gray ? (alpha ? 2u : 1u) : (alpha ? 4u : 3u);
    RowPacker rows(e, img.width, img.height, ch * depth);
    const unsigned step = 255 / ((1u << depth) - 1u);
    for (std::size_t y = 0; y < img.height; ++y) {
        for (std::size_t x = 0; x < img.width; ++x) {
            const std::uint8_t* p = &img.rgba[(y * img.width + x) * 4];
            if (depth < 8) {
                rows.put(y, x, p[0] / step, depth);
                continue;
            }
            std::uint8_t* out = &e.raw[y * e.row_bytes + x * ch];
            if (f.gray) {
                out[0] = p[0];
                if (alpha) out[1] = p[3];
            } else {
                std::memcpy(out, p, ch);
            }
        }
    }
    return e;
}

// 16-bit gray or truecolour (no palette, no smaller depth).
Encoding direct_encoding16(const Image& img) {
    bool opaque = true, gray = true;
    for (std::size_t i = 0; i < img.pixels(); ++i) {
        const std::uint8_t* p = &img.rgba[i * 8];
        if (p[6] != 0xFF || p[7] != 0xFF) opaque = false;
        if (std::memcmp(p, p + 2, 2) != 0 || std::memcmp(p + 2, p + 4, 2) != 0) gray = false;
    }
    Encoding e;
    e.color_type = gray ? (opaque ? 0u : 4u) : (opaque ? 2u : 6u);
    e.bit_depth = 16;
    const unsigned ch = gray ? (opaque ? 1u : 2u) : (opaque ? 3u : 4u);
    RowPacker rows(e, img.width, img.height, ch * 16);
    for (std::size_t i = 0; i < img.pixels(); ++i) {
        const std::uint8_t* p = &img.rgba[i * 8];
        std::uint8_t* out = &e.raw[i * ch * 2];
        if (gray) {
            std::memcpy(out, p, 2);
            if (!opaque) std::memcpy(out + 2, p + 6, 2);
        } else {
            std::memcpy(out, p, ch * 2);
        }
    }
    return e;
}

// ---- Filtering -------------------------------------------------------------

std::size_t fast_deflate_size(std::span<const std::uint8_t> data) {
    Deflater d;
    std::vector<std::uint8_t> out;
    d.update(data, out);
    d.finish(out);
    return out.size();
}

std::uint64_t abs_sum(const std::uint8_t* p, std::size_t n) {
    std::uint64_t s = 0;
    for (std::size_t i = 0; i < n; ++i) s += p[i] < 128 ? p[i] : 256u - p[i];
    return s;
}

double entropy_bits(const std::uint8_t* p, std::size_t n) {
    std::array<std::uint32_t, 256> hist{};
    for (std::size_t i = 0; i < n; ++i) ++hist[p[i]];
    double bits = 0;
    for (const std::uint32_t c : hist) {
        if (c) bits += c * std::log2(static_cast<double>(n) / c);
    }
    return bits;
}

// The filtered stream (a type byte before each row) for one strategy.
std::vector<std::uint8_t> filter_image(const Encoding& e, std::size_t rows, FilterStrategy s) {
    const std::size_t n = e.row_bytes;
    std::vector<std::uint8_t> out(rows * (n + 1));
    std::array<std::vector<std::uint8_t>, 5> cand;
    for (auto& c : cand) c.resize(n);
    // Brute force: compress the last rows already chosen (up to 16 KB) plus
    // each candidate. With 4 KB the trials were faster, but on a 1920 x 1280
    // photo the file grew 21 % (docs/learning/04.md).
    constexpr std::size_t kContext = 16 * 1024;
    std::vector<std::uint8_t> trial;
    for (std::size_t y = 0; y < rows; ++y) {
        const std::uint8_t* row = &e.raw[y * n];
        const std::uint8_t* prev = y ? &e.raw[(y - 1) * n] : nullptr;
        std::uint8_t* dst = &out[y * (n + 1)];
        unsigned type = 0;
        const auto si = static_cast<unsigned>(s);
        if (si <= 4) {
            type = si;
            png_detail::filter_row(type, row, prev, n, e.bpp, dst + 1);
        } else {
            for (unsigned t = 0; t < 5; ++t) png_detail::filter_row(t, row, prev, n, e.bpp, cand[t].data());
            double best = 0;
            for (unsigned t = 0; t < 5; ++t) {
                double cost = 0;
                if (s == FilterStrategy::MinSum) {
                    cost = static_cast<double>(abs_sum(cand[t].data(), n));
                } else if (s == FilterStrategy::Entropy) {
                    cost = entropy_bits(cand[t].data(), n);
                } else {
                    const std::size_t done = y * (n + 1);
                    const std::size_t from = done > kContext ? done - kContext : 0;
                    trial.assign(out.begin() + static_cast<std::ptrdiff_t>(from),
                                 out.begin() + static_cast<std::ptrdiff_t>(done));
                    trial.push_back(static_cast<std::uint8_t>(t));
                    trial.insert(trial.end(), cand[t].begin(), cand[t].end());
                    cost = static_cast<double>(fast_deflate_size(trial));
                }
                if (t == 0 || cost < best) {
                    best = cost;
                    type = t;
                }
            }
            std::memcpy(dst + 1, cand[type].data(), n);
        }
        dst[0] = static_cast<std::uint8_t>(type);
    }
    return out;
}

// ---- File ------------------------------------------------------------------

void put32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int s = 24; s >= 0; s -= 8) out.push_back(static_cast<std::uint8_t>(v >> s));
}

void chunk(std::vector<std::uint8_t>& out, const char* type, std::span<const std::uint8_t> body) {
    put32(out, static_cast<std::uint32_t>(body.size()));
    const std::size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), body.begin(), body.end());
    put32(out, crc32(std::span(out).subspan(start)));
}

std::vector<std::uint8_t> write_file(const Image& img, const Encoding& e, std::span<const std::uint8_t> zdata) {
    std::vector<std::uint8_t> out = {137, 80, 78, 71, 13, 10, 26, 10};
    std::vector<std::uint8_t> ihdr;
    put32(ihdr, img.width);
    put32(ihdr, img.height);
    ihdr.insert(ihdr.end(), {static_cast<std::uint8_t>(e.bit_depth), static_cast<std::uint8_t>(e.color_type), 0, 0, 0});
    chunk(out, "IHDR", ihdr);
    if (!e.plte.empty()) chunk(out, "PLTE", e.plte);
    if (!e.trns.empty()) chunk(out, "tRNS", e.trns);
    constexpr std::size_t kIdat = 1 << 20;  // IDAT chunks of at most 1 MiB
    for (std::size_t at = 0; at < zdata.size(); at += kIdat) {
        chunk(out, "IDAT", zdata.subspan(at, std::min(kIdat, zdata.size() - at)));
    }
    chunk(out, "IEND", {});
    return out;
}

struct Trial {
    const Encoding* enc;
    FilterStrategy strategy;
    std::size_t fast_size;
    std::vector<std::uint8_t> filtered;
};

}  // namespace

std::vector<std::uint8_t> png_encode(const Image& input, const PngEncodeOptions& options, PngEncodeStats* stats) {
    Image img = input;
    const std::size_t bpp = img.bytes_per_pixel();
    if (options.zero_transparent) {
        for (std::size_t i = 0; i < img.pixels(); ++i) {
            std::uint8_t* p = &img.rgba[i * bpp];
            const bool clear = bpp == 8 ? (p[6] == 0 && p[7] == 0) : p[3] == 0;
            if (clear) std::memset(p, 0, bpp);
        }
    }
    // 16 bits whose two bytes are always equal (v = b * 257) lose nothing at 8 bits.
    if (img.depth == 16) {
        bool exact = true;
        for (std::size_t k = 0; k < img.rgba.size() && exact; k += 2) exact = img.rgba[k] == img.rgba[k + 1];
        if (exact) img = to_rgba8(img);
    }

    std::vector<Encoding> encodings;
    if (img.depth == 16) {
        encodings.push_back(direct_encoding16(img));
    } else {
        const Facts f = facts8(img);
        if (!f.colors.empty()) {
            encodings.push_back(palette_encoding(img, f.colors));
            if (f.seen != f.colors) encodings.push_back(palette_encoding(img, f.seen));
        }
        // A key colour replaces the alpha channel when alpha is only 0 or
        // 255, the transparent pixels are all (0, 0, 0, 0) and no opaque
        // pixel is black.
        bool all_clear_zero = true;
        for (std::size_t i = 0; i < img.pixels() && all_clear_zero; ++i) {
            const std::uint8_t* p = &img.rgba[i * 4];
            all_clear_zero = p[3] != 0 || pack(p) == 0;
        }
        const bool key = !f.opaque && f.binary_alpha && all_clear_zero && !f.black_used;
        // With a palette, a colour image takes 1 byte per pixel instead of
        // 3 or 4: the direct encoding cannot win, so it is not tried. A
        // gray image is 1 byte per pixel either way, so both are tried.
        if (f.colors.empty() || f.gray) encodings.push_back(direct_encoding8(img, f, key));
    }

    // Every strategy on every encoding, measured with fast mode. Only the
    // filtered bytes of the current best `runs` trials are kept (memory).
    // The fast-mode ranking is only an estimate: on a 1920 x 1280 photo it
    // put "sub" first, but "brute force" was 18 % smaller in max mode. So
    // the best `max_trials` (2) all get a max-mode run.
    const std::size_t runs = options.max_mode ? std::max<std::size_t>(1, options.max_trials) : 1;
    std::vector<Trial> trials;
    for (const Encoding& e : encodings) {
        for (std::size_t s = 0; s < kFilterStrategies; ++s) {
            Trial t{&e, static_cast<FilterStrategy>(s), 0, filter_image(e, img.height, static_cast<FilterStrategy>(s))};
            // Rank by the whole file: PLTE and tRNS chunks count too.
            const std::size_t chunks = (e.plte.empty() ? 0 : 12 + e.plte.size()) + (e.trns.empty() ? 0 : 12 + e.trns.size());
            t.fast_size = fast_deflate_size(t.filtered) + chunks;
            trials.push_back(std::move(t));
            std::stable_sort(trials.begin(), trials.end(),
                             [](const Trial& a, const Trial& b) { return a.fast_size < b.fast_size; });
            for (std::size_t i = runs; i < trials.size(); ++i) {
                trials[i].filtered.clear();
                trials[i].filtered.shrink_to_fit();
            }
        }
    }

    // The best few again in max mode; keep the smallest stream.
    std::vector<std::uint8_t> best_z;
    const Trial* best = nullptr;
    for (std::size_t i = 0; i < std::min(runs, trials.size()); ++i) {
        const Trial& t = trials[i];
        std::vector<std::uint8_t> deflated;
        if (options.max_mode) {
            deflated = deflate_max(t.filtered);
        } else {
            Deflater d;
            d.update(t.filtered, deflated);
            d.finish(deflated);
        }
        auto z = zlib_wrap(deflated, t.filtered, options.max_mode ? 3 : 2);
        if (!best || z.size() < best_z.size()) {
            best_z = std::move(z);
            best = &t;
        }
    }

    if (stats) {
        const Encoding& e = *best->enc;
        stats->color_type = e.color_type;
        stats->bit_depth = e.bit_depth;
        stats->palette_size = static_cast<unsigned>(e.plte.size() / 3);
        stats->transparent_key = e.color_type != 3 && !e.trns.empty();
        stats->strategy = best->strategy;
        for (const Trial& t : trials) {
            if (t.enc == best->enc) stats->fast_sizes[static_cast<std::size_t>(t.strategy)] = t.fast_size;
        }
        stats->idat_bytes = best_z.size();
    }
    return write_file(img, *best->enc, best_z);
}

InflateResult png_optimize(std::span<const std::uint8_t> file, const PngEncodeOptions& options, PngEncodeStats* stats) {
    InflateResult r;
    auto decoded = png_decode(file);
    if (!decoded.ok) {
        r.error = decoded.error;
        return r;
    }
    r.data = png_encode(decoded.image, options, stats);
    r.ok = true;
    return r;
}

}  // namespace shrinkr
