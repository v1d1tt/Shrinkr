// Baseline JPEG encoder with optimized Huffman tables and trellis
// quantization. See jpeg.hpp for the pipeline.
#include "shrinkr/jpeg.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>

#include "shrinkr/huffman.hpp"
#include "shrinkr/quality.hpp"

namespace shrinkr {
namespace jpeg_detail {

const std::array<std::uint8_t, 64> kZigzag = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
    41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
    30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

namespace {
// ITU-T T.81 Annex K, tables K.1 and K.2 (natural order).
constexpr std::array<std::uint8_t, 64> kLumaBase = {
    16, 11, 10, 16, 24,  40,  51,  61,  12, 12, 14, 19, 26,  58,  60,  55,  14, 13, 16, 24,  40,  57,
    69, 56, 14, 17, 22,  29,  51,  87,  80, 62, 18, 22, 37,  56,  68,  109, 103, 77, 24, 35,  55,  64,
    81, 104, 113, 92, 49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99};
constexpr std::array<std::uint8_t, 64> kChromaBase = {
    17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99, 24, 26, 56, 99, 99, 99,
    99, 99, 47, 66, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99};

// s(k) = sqrt(2) cos(k pi / 16), s(0) = 1: the AAN output scale per axis.
constexpr std::array<double, 8> kAanScale = {1.0,         1.387039845, 1.306562965, 1.175875602,
                                             1.0,         0.785694958, 0.541196100, 0.275899379};

void aan_1d(float* d, std::size_t stride) {
    float* p[8];
    for (std::size_t i = 0; i < 8; ++i) p[i] = d + i * stride;
    const float tmp0 = *p[0] + *p[7], tmp7 = *p[0] - *p[7];
    const float tmp1 = *p[1] + *p[6], tmp6 = *p[1] - *p[6];
    const float tmp2 = *p[2] + *p[5], tmp5 = *p[2] - *p[5];
    const float tmp3 = *p[3] + *p[4], tmp4 = *p[3] - *p[4];
    // Even part.
    float tmp10 = tmp0 + tmp3, tmp13 = tmp0 - tmp3;
    float tmp11 = tmp1 + tmp2, tmp12 = tmp1 - tmp2;
    *p[0] = tmp10 + tmp11;
    *p[4] = tmp10 - tmp11;
    const float z1 = (tmp12 + tmp13) * 0.707106781f;
    *p[2] = tmp13 + z1;
    *p[6] = tmp13 - z1;
    // Odd part.
    tmp10 = tmp4 + tmp5;
    tmp11 = tmp5 + tmp6;
    tmp12 = tmp6 + tmp7;
    const float z5 = (tmp10 - tmp12) * 0.382683433f;
    const float z2 = 0.541196100f * tmp10 + z5;
    const float z4 = 1.306562965f * tmp12 + z5;
    const float z3 = tmp11 * 0.707106781f;
    const float z11 = tmp7 + z3, z13 = tmp7 - z3;
    *p[5] = z13 + z2;
    *p[3] = z13 - z2;
    *p[1] = z11 + z4;
    *p[7] = z11 - z4;
}

// cos table of the orthonormal DCT: T[x][u] = C(u)/2 cos((2x + 1) u pi / 16).
std::array<std::array<double, 8>, 8> make_basis() {
    std::array<std::array<double, 8>, 8> t{};
    for (int x = 0; x < 8; ++x)
        for (int u = 0; u < 8; ++u)
            t[static_cast<std::size_t>(x)][static_cast<std::size_t>(u)] =
                (u == 0 ? std::numbers::sqrt2 / 2 : 1.0) / 2 * std::cos((2 * x + 1) * u * std::numbers::pi / 16);
    return t;
}
const auto kBasis = make_basis();
}  // namespace

std::array<std::uint16_t, 64> quant_table(int component, double quality) {
    const double q = std::clamp(quality, 1.0, 100.0);
    const double scale = q < 50 ? 5000 / q : 200 - 2 * q;  // percent, IJG
    const auto& base = component == 0 ? kLumaBase : kChromaBase;
    std::array<std::uint16_t, 64> t{};
    for (std::size_t i = 0; i < 64; ++i) {
        const double v = std::floor((base[i] * scale + 50) / 100);
        t[i] = static_cast<std::uint16_t>(std::clamp(v, 1.0, 255.0));
    }
    return t;
}

void fdct_aan(std::array<float, 64>& block) {
    for (std::size_t r = 0; r < 8; ++r) aan_1d(&block[r * 8], 1);
    for (std::size_t c = 0; c < 8; ++c) aan_1d(&block[c], 8);
}

std::array<double, 64> fdct_reference(const std::array<float, 64>& block) {
    std::array<double, 64> out{};
    for (std::size_t v = 0; v < 8; ++v)
        for (std::size_t u = 0; u < 8; ++u) {
            double s = 0;
            for (std::size_t y = 0; y < 8; ++y)
                for (std::size_t x = 0; x < 8; ++x) s += block[y * 8 + x] * kBasis[x][u] * kBasis[y][v];
            out[v * 8 + u] = s;
        }
    return out;
}

std::array<float, 64> idct(const std::array<float, 64>& coef) {
    std::array<double, 64> tmp{};
    for (std::size_t v = 0; v < 8; ++v)  // rows: horizontal frequencies -> x
        for (std::size_t x = 0; x < 8; ++x) {
            double s = 0;
            for (std::size_t u = 0; u < 8; ++u) s += kBasis[x][u] * coef[v * 8 + u];
            tmp[v * 8 + x] = s;
        }
    std::array<float, 64> out{};
    for (std::size_t x = 0; x < 8; ++x)  // columns: vertical frequencies -> y
        for (std::size_t y = 0; y < 8; ++y) {
            double s = 0;
            for (std::size_t v = 0; v < 8; ++v) s += kBasis[y][v] * tmp[v * 8 + x];
            out[y * 8 + x] = static_cast<float>(s);
        }
    return out;
}

std::vector<std::uint8_t> huffman_lengths(const std::array<std::uint32_t, 256>& counts) {
    std::vector<std::uint32_t> f(counts.begin(), counts.end());
    f.push_back(1);  // the reserved symbol 256
    std::vector<std::uint8_t> len = package_merge_lengths(f, 16);
    const std::uint8_t longest = *std::max_element(len.begin(), len.end());
    if (len[256] < longest) {
        // Give the reserved symbol a longest code and that symbol its
        // shorter one: its count is at least 1, so the cost does not rise.
        const auto it = std::find(len.begin(), len.begin() + 256, longest);
        std::swap(*it, len[256]);
    }
    return len;
}

}  // namespace jpeg_detail

using namespace jpeg_detail;

namespace {

// ---- Huffman tables ----------------------------------------------------------

struct HuffTable {
    std::array<std::uint8_t, 17> bits{};  // bits[l] = codes of length l (1-16)
    std::vector<std::uint8_t> vals;       // symbols in code order
    std::array<std::uint16_t, 256> code{};
    std::array<std::uint8_t, 256> len{};  // 0 = symbol has no code

    void assign_codes() {
        code = {};
        len = {};
        unsigned c = 0;
        std::size_t k = 0;
        for (unsigned l = 1; l <= 16; ++l) {
            for (unsigned i = 0; i < bits[l]; ++i) {
                code[vals[k]] = static_cast<std::uint16_t>(c++);
                len[vals[k++]] = static_cast<std::uint8_t>(l);
            }
            c <<= 1;
        }
    }
};

HuffTable standard_table(const std::array<std::uint8_t, 16>& bits, std::initializer_list<std::uint8_t> vals) {
    HuffTable t;
    for (std::size_t l = 0; l < 16; ++l) t.bits[l + 1] = bits[l];
    t.vals.assign(vals);
    t.assign_codes();
    return t;
}

// Annex K tables K.3-K.6 (taken from libjpeg-turbo's cjpeg output).
const HuffTable& std_dc(std::size_t c) {
    static const HuffTable luma = standard_table({0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0},
                                                 {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11});
    static const HuffTable chroma = standard_table({0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0},
                                                   {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11});
    return c == 0 ? luma : chroma;
}
const HuffTable& std_ac(std::size_t c) {
    static const HuffTable luma = standard_table(
        {0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 125},
        {0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71,
         0x14, 0x32, 0x81, 0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0, 0x24, 0x33, 0x62, 0x72,
         0x82, 0x09, 0x0a, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x34, 0x35, 0x36, 0x37,
         0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59,
         0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x83,
         0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3,
         0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3,
         0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2,
         0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa});
    static const HuffTable chroma = standard_table(
        {0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 119},
        {0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13, 0x22,
         0x32, 0x81, 0x08, 0x14, 0x42, 0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0, 0x15, 0x62, 0x72, 0xd1,
         0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x35, 0x36,
         0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58,
         0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a,
         0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a,
         0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba,
         0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda,
         0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa});
    return c == 0 ? luma : chroma;
}

// The optimal table for these symbol counts, no code longer than 16 bits
// and no code of all 1 bits (T.81 C.2). A reserved symbol 256 with count 1
// takes the last code of the longest length, which is the all-ones code
// (the same trick as libjpeg's jpeg_gen_optimal_table).
HuffTable optimal_table(const std::array<std::uint32_t, 256>& counts) {
    const std::vector<std::uint8_t> len = huffman_lengths(counts);
    HuffTable t;
    for (unsigned l = 1; l <= 16; ++l)
        for (unsigned s = 0; s < 256; ++s)
            if (len[s] == l) {
                ++t.bits[l];
                t.vals.push_back(static_cast<std::uint8_t>(s));
            }
    t.assign_codes();
    return t;
}

// ---- Bits ----------------------------------------------------------------------

// JPEG writes the most significant bit first, and a 0x00 after every 0xFF
// byte of entropy-coded data (byte stuffing).
class JpegBits {
public:
    explicit JpegBits(std::vector<std::uint8_t>& out) : out_(out) {}
    void put(std::uint32_t value, unsigned n) {
        acc_ = (acc_ << n) | (value & ((1u << n) - 1u));
        count_ += n;
        while (count_ >= 8) {
            const auto byte = static_cast<std::uint8_t>(acc_ >> (count_ - 8));
            out_.push_back(byte);
            if (byte == 0xFF) out_.push_back(0);
            count_ -= 8;
        }
    }
    void flush() {  // pad with 1 bits
        if (count_ > 0) put(0x7F, 8 - count_);
    }

private:
    std::vector<std::uint8_t>& out_;
    std::uint64_t acc_ = 0;
    unsigned count_ = 0;
};

unsigned category(int v) { return v == 0 ? 0 : static_cast<unsigned>(std::bit_width(static_cast<unsigned>(v < 0 ? -v : v))); }
// The extra bits after a category: v itself, or v - 1 in two's complement
// for negative values (T.81 F.1.2.1).
std::uint32_t extra_bits(int v, unsigned cat) {
    return static_cast<std::uint32_t>(v < 0 ? v + (1 << cat) - 1 : v);
}

using Block = std::array<std::int16_t, 64>;  // quantized, zigzag order

// ---- Quantization -----------------------------------------------------------

int round_level(double x, int limit) {
    const long r = std::lround(x);
    return static_cast<int>(std::clamp<long>(r, -limit, limit));
}

Block quantize_plain(const std::array<float, 64>& c, const std::array<std::uint16_t, 64>& q) {
    Block b{};
    for (std::size_t k = 0; k < 64; ++k) {
        const std::size_t n = kZigzag[k];
        b[k] = static_cast<std::int16_t>(round_level(c[n] / q[n], k == 0 ? 2047 : 1023));
    }
    return b;
}

// Trellis quantization of the 63 AC coefficients of one block. State i
// means "position i is the last nonzero coefficient so far" (0 = none).
// cost[i] = distortion of positions 1..i + lambda * bits to code them.
Block quantize_trellis(const std::array<float, 64>& c, const std::array<std::uint16_t, 64>& q, const HuffTable& ac,
                       double lambda, std::size_t& zeroed) {
    Block plain = quantize_plain(c, q);
    Block b{};
    b[0] = plain[0];
    // Bits of a symbol; one that has no code yet gets a high price.
    const auto bits = [&](unsigned sym) { return ac.len[sym] ? double(ac.len[sym]) : 24.0; };
    std::array<double, 64> coef{}, zd{};  // |coefficient|, prefix sums of coef^2
    for (std::size_t k = 1; k < 64; ++k) {
        const std::size_t n = kZigzag[k];
        coef[k] = std::abs(double(c[n]));
        zd[k] = zd[k - 1] + coef[k] * coef[k];
    }
    constexpr double kInf = std::numeric_limits<double>::infinity();
    std::array<double, 64> cost;
    cost.fill(kInf);
    cost[0] = 0;
    std::array<std::uint8_t, 64> from{};
    std::array<std::int16_t, 64> level{};
    std::array<std::uint8_t, 64> states{};  // positions that can be nonzero
    std::size_t nstates = 1;                // states[0] = 0
    const double zrl = bits(0xF0);
    for (std::size_t i = 1; i < 64; ++i) {
        const double a = coef[i] / q[kZigzag[i]];
        if (a < 0.5) continue;  // rounds to 0: never worth a nonzero level
        const int lo = static_cast<int>(std::floor(a));
        for (const int v : {lo, lo + 1}) {
            if (v < 1 || v > 1023) continue;
            const double err = coef[i] - double(v) * q[kZigzag[i]];
            const unsigned cat = category(v);
            for (std::size_t s = 0; s < nstates; ++s) {
                const std::size_t j = states[s];
                if (cost[j] == kInf) continue;
                const std::size_t run = i - j - 1;
                const double rate = double(run / 16) * zrl + bits(static_cast<unsigned>(((run % 16) << 4) | cat)) + cat;
                const double total = cost[j] + (zd[i - 1] - zd[j]) + err * err + lambda * rate;
                if (total < cost[i]) {
                    cost[i] = total;
                    from[i] = static_cast<std::uint8_t>(j);
                    level[i] = static_cast<std::int16_t>(v);
                }
            }
        }
        if (cost[i] < kInf) states[nstates++] = static_cast<std::uint8_t>(i);
    }
    // End: the rest is zero, plus an EOB unless position 63 is the last.
    double best = kInf;
    std::size_t last = 0;
    for (std::size_t s = 0; s < nstates; ++s) {
        const std::size_t j = states[s];
        const double total = cost[j] + (zd[63] - zd[j]) + (j < 63 ? lambda * bits(0x00) : 0);
        if (total < best) {
            best = total;
            last = j;
        }
    }
    for (std::size_t i = last; i > 0; i = from[i]) {
        const std::size_t n = kZigzag[i];
        b[i] = static_cast<std::int16_t>(c[n] < 0 ? -level[i] : level[i]);
    }
    for (std::size_t k = 1; k < 64; ++k) {
        if (plain[k] != 0 && b[k] == 0) ++zeroed;
    }
    return b;
}

// ---- Symbols -----------------------------------------------------------------

struct Counts {
    std::array<std::uint32_t, 256> dc{}, ac{};
};

// Call `emit(table_is_ac, symbol, extra, extra_len)` for each symbol of a block.
template <typename Emit>
void block_symbols(const Block& b, int& pred, Emit&& emit) {
    const int diff = b[0] - pred;
    pred = b[0];
    const unsigned dcat = category(diff);
    emit(false, dcat, extra_bits(diff, dcat), dcat);
    unsigned run = 0;
    for (std::size_t k = 1; k < 64; ++k) {
        if (b[k] == 0) {
            ++run;
            continue;
        }
        while (run >= 16) {
            emit(true, 0xF0u, 0u, 0u);
            run -= 16;
        }
        const unsigned cat = category(b[k]);
        emit(true, (run << 4) | cat, extra_bits(b[k], cat), cat);
        run = 0;
    }
    if (run > 0) emit(true, 0x00u, 0u, 0u);
}

// ---- File ----------------------------------------------------------------------

void put16(std::vector<std::uint8_t>& o, unsigned v) {
    o.push_back(static_cast<std::uint8_t>(v >> 8));
    o.push_back(static_cast<std::uint8_t>(v));
}

void marker(std::vector<std::uint8_t>& o, std::uint8_t m) {
    o.push_back(0xFF);
    o.push_back(m);
}

void write_dht(std::vector<std::uint8_t>& o, unsigned cls_id, const HuffTable& t) {
    marker(o, 0xC4);
    put16(o, static_cast<unsigned>(2 + 1 + 16 + t.vals.size()));
    o.push_back(static_cast<std::uint8_t>(cls_id));
    for (unsigned l = 1; l <= 16; ++l) o.push_back(t.bits[l]);
    o.insert(o.end(), t.vals.begin(), t.vals.end());
}

std::uint8_t clamp8(double v) { return static_cast<std::uint8_t>(std::clamp(std::lround(v), 0L, 255L)); }

}  // namespace

// ---- Source --------------------------------------------------------------------

Image flatten_on_white(const Image& img) {
    const Image src = to_rgba8(img);
    Image out{img.width, img.height, 8, std::vector<std::uint8_t>(src.pixels() * 4)};
    for (std::size_t i = 0; i < src.pixels(); ++i) {
        const std::uint8_t* p = &src.rgba[i * 4];
        std::uint8_t* d = &out.rgba[i * 4];
        for (unsigned c = 0; c < 3; ++c) d[c] = clamp8((p[c] * p[3] + 255.0 * (255 - p[3])) / 255.0);
        d[3] = 255;
    }
    return out;
}

JpegSource::JpegSource(const Image& img) : width_(img.width), height_(img.height) {
    reference_ = flatten_on_white(img);
    mcus_x_ = (width_ + 15) / 16;
    mcus_y_ = (height_ + 15) / 16;
    const std::size_t pw = std::size_t{mcus_x_} * 16, ph = std::size_t{mcus_y_} * 16;
    // Full-size planes over the padded area (edges repeated), then 2 x 2
    // averages for chroma.
    std::vector<float> Y(pw * ph), Cb(pw * ph), Cr(pw * ph);
    for (std::size_t y = 0; y < ph; ++y) {
        const std::size_t sy = std::min<std::size_t>(y, height_ - 1);
        for (std::size_t x = 0; x < pw; ++x) {
            const std::uint8_t* p = &reference_.rgba[(sy * width_ + std::min<std::size_t>(x, width_ - 1)) * 4];
            const double r = p[0], g = p[1], b = p[2];
            Y[y * pw + x] = static_cast<float>(0.299 * r + 0.587 * g + 0.114 * b);
            Cb[y * pw + x] = static_cast<float>(-0.168735892 * r - 0.331264108 * g + 0.5 * b + 128);
            Cr[y * pw + x] = static_cast<float>(0.5 * r - 0.418687589 * g - 0.081312411 * b + 128);
        }
    }
    const std::size_t cw = pw / 2, chh = ph / 2;
    std::vector<float> cb(cw * chh), cr(cw * chh);
    for (std::size_t y = 0; y < chh; ++y)
        for (std::size_t x = 0; x < cw; ++x) {
            const std::size_t a = (2 * y) * pw + 2 * x, b = a + pw;
            cb[y * cw + x] = (Cb[a] + Cb[a + 1] + Cb[b] + Cb[b + 1]) / 4;
            cr[y * cw + x] = (Cr[a] + Cr[a + 1] + Cr[b] + Cr[b + 1]) / 4;
        }
    const auto blocks = [](const std::vector<float>& plane, std::size_t w, std::size_t h) {
        std::vector<std::array<float, 64>> out;
        out.reserve((w / 8) * (h / 8));
        for (std::size_t by = 0; by < h / 8; ++by)
            for (std::size_t bx = 0; bx < w / 8; ++bx) {
                std::array<float, 64> blk;
                for (std::size_t y = 0; y < 8; ++y)
                    for (std::size_t x = 0; x < 8; ++x) blk[y * 8 + x] = plane[(by * 8 + y) * w + bx * 8 + x] - 128.0f;
                fdct_aan(blk);
                for (std::size_t v = 0; v < 8; ++v)
                    for (std::size_t u = 0; u < 8; ++u)
                        blk[v * 8 + u] = static_cast<float>(blk[v * 8 + u] / (8 * kAanScale[v] * kAanScale[u]));
                out.push_back(blk);
            }
        return out;
    };
    y_ = blocks(Y, pw, ph);
    cb_ = blocks(cb, cw, chh);
    cr_ = blocks(cr, cw, chh);
}

// ---- Encode --------------------------------------------------------------------

std::vector<std::uint8_t> jpeg_encode(const JpegSource& src, const JpegOptions& options, Image* decoded,
                                      JpegStats* stats) {
    const std::array<std::array<std::uint16_t, 64>, 2> qt = {quant_table(0, options.quality),
                                                              quant_table(1, options.quality)};
    // Components in MCU order: 4 luma blocks, then Cb, then Cr.
    const std::size_t ybw = std::size_t{src.mcus_x_} * 2;  // luma blocks per row
    struct Ref {
        std::size_t comp;  // 0 Y, 1 Cb, 2 Cr
        std::size_t index;
    };
    std::vector<Ref> order;
    order.reserve(src.y_.size() + src.cb_.size() * 2);
    for (std::size_t my = 0; my < src.mcus_y_; ++my)
        for (std::size_t mx = 0; mx < src.mcus_x_; ++mx) {
            for (std::size_t k = 0; k < 4; ++k) order.push_back({0, (2 * my + k / 2) * ybw + 2 * mx + k % 2});
            order.push_back({1, my * src.mcus_x_ + mx});
            order.push_back({2, my * src.mcus_x_ + mx});
        }
    const auto coeffs = [&](const Ref& r) -> const std::array<float, 64>& {
        return r.comp == 0 ? src.y_[r.index] : r.comp == 1 ? src.cb_[r.index] : src.cr_[r.index];
    };
    const auto table_of = [](std::size_t comp) -> std::size_t { return comp == 0 ? 0 : 1; };

    // Pass 1: plain rounding.
    std::vector<Block> q(order.size());
    for (std::size_t i = 0; i < order.size(); ++i) q[i] = quantize_plain(coeffs(order[i]), qt[table_of(order[i].comp)]);

    const auto count = [&](std::array<Counts, 2>& counts) {
        counts = {};
        std::array<int, 3> pred{};
        for (std::size_t i = 0; i < order.size(); ++i) {
            Counts& c = counts[table_of(order[i].comp)];
            block_symbols(q[i], pred[order[i].comp], [&](bool is_ac, unsigned sym, std::uint32_t, unsigned) {
                ++(is_ac ? c.ac : c.dc)[sym];
            });
        }
    };
    std::array<Counts, 2> counts;
    std::array<HuffTable, 2> dc, ac;
    const auto make_tables = [&]() {
        for (std::size_t t = 0; t < 2; ++t) {
            dc[t] = options.optimize_huffman ? optimal_table(counts[t].dc) : std_dc(t);
            ac[t] = options.optimize_huffman ? optimal_table(counts[t].ac) : std_ac(t);
        }
    };

    // lambda = kLambdaScale * mean(Q^2) of the table: the price of one bit
    // in squared error grows with the step size. 0.0075 was picked on test
    // photos by comparing with plain rounding at equal file size: +0.1 to
    // +0.6 dB PSNR, SSIM not lower (docs/learning/04.md). Larger values
    // save more bytes but start to lose SSIM.
    constexpr double kLambdaScale = 0.0075;
    JpegStats st;
    if (options.trellis) {
        // Pass 2: trellis, with bit costs from the tables of pass 1.
        count(counts);
        make_tables();
        for (std::size_t i = 0; i < order.size(); ++i) {
            const std::size_t t = table_of(order[i].comp);
            double mean_q2 = 0;  // lambda follows the step size of the table
            for (std::size_t k = 1; k < 64; ++k) mean_q2 += double(qt[t][k]) * qt[t][k];
            mean_q2 /= 63;
            q[i] = quantize_trellis(coeffs(order[i]), qt[t], ac[t], options.lambda * kLambdaScale * mean_q2, st.trellis_zeroed);
        }
    }
    count(counts);
    make_tables();

    // ---- Write the file.
    std::vector<std::uint8_t> out;
    marker(out, 0xD8);  // SOI
    marker(out, 0xE0);  // APP0 JFIF 1.01, no density unit, 1:1
    put16(out, 16);
    for (const char ch : {'J', 'F', 'I', 'F', '\0'}) out.push_back(static_cast<std::uint8_t>(ch));
    out.insert(out.end(), {1, 1, 0, 0, 1, 0, 1, 0, 0});
    for (std::size_t t = 0; t < 2; ++t) {  // DQT, 8-bit entries, zigzag order
        marker(out, 0xDB);
        put16(out, 67);
        out.push_back(static_cast<std::uint8_t>(t));
        for (std::size_t k = 0; k < 64; ++k) out.push_back(static_cast<std::uint8_t>(qt[t][kZigzag[k]]));
    }
    marker(out, 0xC0);  // SOF0 baseline: Y 2x2 sampling, Cb and Cr 1x1
    put16(out, 17);
    out.push_back(8);
    put16(out, src.height_);
    put16(out, src.width_);
    out.insert(out.end(), {3, 1, 0x22, 0, 2, 0x11, 1, 3, 0x11, 1});
    write_dht(out, 0x00, dc[0]);
    write_dht(out, 0x10, ac[0]);
    write_dht(out, 0x01, dc[1]);
    write_dht(out, 0x11, ac[1]);
    marker(out, 0xDA);  // SOS: all three components, spectral 0-63
    put16(out, 12);
    out.insert(out.end(), {3, 1, 0x00, 2, 0x11, 3, 0x11, 0, 63, 0});
    const std::size_t scan_start = out.size();
    {
        JpegBits bits(out);
        std::array<int, 3> pred{};
        for (std::size_t i = 0; i < order.size(); ++i) {
            const std::size_t t = table_of(order[i].comp);
            block_symbols(q[i], pred[order[i].comp], [&](bool is_ac, unsigned sym, std::uint32_t extra, unsigned n) {
                const HuffTable& h = is_ac ? ac[t] : dc[t];
                bits.put(h.code[sym], h.len[sym]);
                if (n) bits.put(extra, n);
                if (is_ac && sym != 0x00 && sym != 0xF0) ++st.nonzero_ac;
            });
        }
        bits.flush();
    }
    st.scan_bytes = out.size() - scan_start;
    marker(out, 0xD9);  // EOI
    if (stats) *stats = st;

    if (decoded) {
        // Dequantize and inverse DCT into planes, as a decoder does.
        const std::size_t pw = std::size_t{src.mcus_x_} * 16, ph = std::size_t{src.mcus_y_} * 16;
        const std::size_t cw = pw / 2;
        std::vector<float> Y(pw * ph), Cb(cw * (ph / 2)), Cr(cw * (ph / 2));
        for (std::size_t i = 0; i < order.size(); ++i) {
            const std::size_t comp = order[i].comp;
            const auto& qtab = qt[table_of(comp)];
            std::array<float, 64> coef{};
            for (std::size_t k = 0; k < 64; ++k) coef[kZigzag[k]] = float(q[i][k]) * qtab[kZigzag[k]];
            const auto px = idct(coef);
            const std::size_t w = comp == 0 ? pw : cw;
            const std::size_t bpr = w / 8;
            const std::size_t bx = order[i].index % bpr, by = order[i].index / bpr;
            std::vector<float>& plane = comp == 0 ? Y : comp == 1 ? Cb : Cr;
            for (std::size_t y = 0; y < 8; ++y)
                for (std::size_t x = 0; x < 8; ++x)
                    plane[(by * 8 + y) * w + bx * 8 + x] = float(clamp8(px[y * 8 + x] + 128.0));
        }
        // Fancy upsampling (libjpeg h2v2_fancy_upsample): each output sample
        // is 9/16, 3/16, 3/16, 1/16 of its four nearest chroma samples,
        // over the chroma area that covers the image, edges repeated.
        const std::size_t cwi = (src.width_ + 1) / 2, chi = (src.height_ + 1) / 2;
        const auto up = [&](const std::vector<float>& c, std::size_t ox, std::size_t oy) {
            const auto at = [&](std::ptrdiff_t x, std::ptrdiff_t y) {
                x = std::clamp<std::ptrdiff_t>(x, 0, static_cast<std::ptrdiff_t>(cwi) - 1);
                y = std::clamp<std::ptrdiff_t>(y, 0, static_cast<std::ptrdiff_t>(chi) - 1);
                return double(c[static_cast<std::size_t>(y) * cw + static_cast<std::size_t>(x)]);
            };
            const auto cx = static_cast<std::ptrdiff_t>(ox / 2), cy = static_cast<std::ptrdiff_t>(oy / 2);
            const std::ptrdiff_t nx = ox % 2 ? cx + 1 : cx - 1, ny = oy % 2 ? cy + 1 : cy - 1;
            return (9 * at(cx, cy) + 3 * at(nx, cy) + 3 * at(cx, ny) + at(nx, ny)) / 16;
        };
        Image& d = *decoded;
        d = {src.width_, src.height_, 8, std::vector<std::uint8_t>(src.reference_.pixels() * 4)};
        for (std::size_t y = 0; y < src.height_; ++y)
            for (std::size_t x = 0; x < src.width_; ++x) {
                const double yy = Y[y * pw + x], cbv = up(Cb, x, y) - 128, crv = up(Cr, x, y) - 128;
                std::uint8_t* p = &d.rgba[(y * src.width_ + x) * 4];
                p[0] = clamp8(yy + 1.402 * crv);
                p[1] = clamp8(yy - 0.344136286 * cbv - 0.714136286 * crv);
                p[2] = clamp8(yy + 1.772 * cbv);
                p[3] = 255;
            }
    }
    return out;
}

std::vector<std::uint8_t> jpeg_encode(const Image& img, const JpegOptions& options) {
    return jpeg_encode(JpegSource(img), options);
}

// ---- Target --------------------------------------------------------------------

JpegTargetResult jpeg_target(const Image& img, const JpegTarget& target, JpegOptions options) {
    const JpegSource src(img);
    JpegTargetResult r;
    struct Try {
        std::vector<std::uint8_t> bytes;
        Image decoded;
        double ssim = 0;
    };
    const bool want_ssim = target.kind == JpegTarget::Kind::MinSsim;
    const auto encode = [&](double quality) {
        Try t;
        options.quality = quality;
        t.bytes = jpeg_encode(src, options, want_ssim ? &t.decoded : nullptr);
        if (want_ssim) t.ssim = ssim(src.reference(), t.decoded);
        ++r.encodes;
        return t;
    };
    // ok(t): the try meets the target. Both size and SSIM grow with the
    // quality, so the qualities that meet it form one interval.
    Try chosen;
    double chosen_q = 0;
    if (target.kind == JpegTarget::Kind::Quality) {
        chosen_q = std::clamp(target.value, 1.0, 100.0);
        chosen = encode(chosen_q);
    } else {
        const bool size_mode = target.kind == JpegTarget::Kind::MaxBytes;
        const auto ok = [&](const Try& t) {
            return size_mode ? double(t.bytes.size()) <= target.value : t.ssim >= target.value;
        };
        // Size: the highest quality that is ok. SSIM: the lowest one.
        Try at_end = encode(size_mode ? 100 : 1);
        if (ok(at_end)) {
            chosen = std::move(at_end);
            chosen_q = size_mode ? 100 : 1;
        } else {
            Try other = encode(size_mode ? 1 : 100);
            if (!ok(other)) {  // the target is out of reach
                r.reached = false;
                chosen = std::move(other);
                chosen_q = size_mode ? 1 : 100;
            } else {
                double good = size_mode ? 1 : 100, bad = size_mode ? 100 : 1;
                chosen = std::move(other);
                chosen_q = good;
                for (int i = 0; i < 14 && std::abs(good - bad) > 0.05; ++i) {
                    const double mid = (good + bad) / 2;
                    Try t = encode(mid);
                    if (ok(t)) {
                        good = mid;
                        chosen = std::move(t);
                        chosen_q = mid;
                        // Close enough under a size limit: stop early.
                        if (size_mode && double(chosen.bytes.size()) >= 0.99 * target.value) break;
                    } else {
                        bad = mid;
                    }
                }
            }
        }
    }
    if (chosen.decoded.pixels() == 0) {
        options.quality = chosen_q;
        chosen.bytes = jpeg_encode(src, options, &chosen.decoded);
    }
    r.quality = chosen_q;
    r.ssim = ssim(src.reference(), chosen.decoded);
    r.psnr = psnr(src.reference(), chosen.decoded);
    r.bytes = std::move(chosen.bytes);
    return r;
}

}  // namespace shrinkr
