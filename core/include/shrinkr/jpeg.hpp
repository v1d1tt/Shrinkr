#pragma once
// Baseline JPEG encoder (ITU-T T.81, JFIF).
//
// Pipeline: flatten alpha on white, RGB -> YCbCr, 4:2:0 chroma subsampling,
// AAN fast 8x8 DCT (Arai, Agui and Nakajima; the float version of IJG),
// quantization, zigzag order, run-length of zeros, Huffman coding.
//
// Huffman tables are optimized per image: count the symbols, then
// package-merge with the 16-bit limit of JPEG (the code of slice 2).
//
// Trellis quantization (the main idea of mozjpeg): for each 8x8 block a
// dynamic program over the 63 AC coefficients in zigzag order picks, for
// each one, zero or one of the two nearest levels, to minimise
// distortion + lambda * bits. The bits come from the Huffman code lengths.

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "shrinkr/image.hpp"

namespace shrinkr {

struct JpegOptions {
    double quality = 75;           // 1-100, IJG scale; fractions allowed
    bool optimize_huffman = true;  // per-image tables (else the Annex K tables)
    bool trellis = true;
    double lambda = 1.0;           // trellis: weight of bits against distortion
};

struct JpegStats {
    std::size_t scan_bytes = 0;       // entropy-coded data
    std::size_t nonzero_ac = 0;       // nonzero AC coefficients written
    std::size_t trellis_zeroed = 0;   // coefficients that rounding kept and trellis set to 0
};

// An 8-bit copy with alpha composited on white (JPEG has no alpha).
[[nodiscard]] Image flatten_on_white(const Image& img);

// The pixels of an image, prepared once: flattened on white, YCbCr,
// subsampled and transformed. The DCT does not depend on the quality, so a
// quality search encodes from the same source many times.
class JpegSource {
public:
    explicit JpegSource(const Image& img);

    [[nodiscard]] std::uint32_t width() const noexcept { return width_; }
    [[nodiscard]] std::uint32_t height() const noexcept { return height_; }
    // The 8-bit RGBA image that the JPEG approximates (alpha flattened).
    [[nodiscard]] const Image& reference() const noexcept { return reference_; }

private:
    friend std::vector<std::uint8_t> jpeg_encode(const JpegSource&, const JpegOptions&, Image*, JpegStats*);
    std::uint32_t width_ = 0, height_ = 0;
    std::uint32_t mcus_x_ = 0, mcus_y_ = 0;  // 16 x 16 pixel units
    Image reference_;
    // DCT coefficients (orthonormal scale), natural order, per component,
    // blocks row by row over the padded image.
    std::vector<std::array<float, 64>> y_, cb_, cr_;
};

// Encode. With `decoded`, also return the image a decoder shows (inverse
// DCT, fancy upsampling as in libjpeg, YCbCr -> RGB).
[[nodiscard]] std::vector<std::uint8_t> jpeg_encode(const JpegSource& src, const JpegOptions& options = {},
                                                    Image* decoded = nullptr, JpegStats* stats = nullptr);
[[nodiscard]] std::vector<std::uint8_t> jpeg_encode(const Image& img, const JpegOptions& options = {});

// Target mode: binary search on the quality.
struct JpegTarget {
    enum class Kind { Quality, MaxBytes, MinSsim } kind = Kind::Quality;
    double value = 75;  // quality, a size in bytes, or an SSIM
};

struct JpegTargetResult {
    std::vector<std::uint8_t> bytes;
    double quality = 0;  // the quality used
    double ssim = 0;     // against the reference (alpha flattened)
    double psnr = 0;
    bool reached = true; // false: even quality 1 (or 100) misses the target
    unsigned encodes = 0;
};

// MaxBytes: the highest quality whose file is at most `value` bytes.
// MinSsim: the lowest quality whose SSIM is at least `value`.
[[nodiscard]] JpegTargetResult jpeg_target(const Image& img, const JpegTarget& target, JpegOptions options = {});

namespace jpeg_detail {
// Natural index of the k-th coefficient in zigzag order.
extern const std::array<std::uint8_t, 64> kZigzag;
// The quantization table of a component (0 = luma, 1 = chroma) at `quality`.
std::array<std::uint16_t, 64> quant_table(int component, double quality);
// AAN float forward DCT in place (rows then columns). The outputs are the
// orthonormal DCT coefficients times 8 * s(u) * s(v), with s(0) = 1 and
// s(k) = sqrt(2) cos(k pi / 16).
void fdct_aan(std::array<float, 64>& block);
// The orthonormal DCT by the formula, O(n^4); for the tests.
std::array<double, 64> fdct_reference(const std::array<float, 64>& block);
// Inverse orthonormal DCT (separable, by the formula).
std::array<float, 64> idct(const std::array<float, 64>& coef);
// Code lengths (index 0-255, plus 256 for the reserved symbol) of the
// optimal JPEG Huffman table for these counts: at most 16 bits, and the
// reserved symbol has a longest code, so in canonical order it takes the
// all-ones code that T.81 forbids for real symbols.
std::vector<std::uint8_t> huffman_lengths(const std::array<std::uint32_t, 256>& counts);
}  // namespace jpeg_detail

}  // namespace shrinkr
