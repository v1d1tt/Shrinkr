#pragma once
// PNG reader and lossless PNG writer (PNG specification, third edition).
//
// Reader: every chunk CRC is checked, the zlib stream is decoded with our
// own inflate, the five row filters are undone and Adam7 interlacing is
// handled. All colour types and bit depths are read. Every input is
// untrusted: errors are reported, never undefined behaviour (fuzzed).
//
// Writer: lossless reductions first (drop an alpha channel that is always
// 255, grayscale when R = G = B, a palette for 256 colours or fewer, the
// smallest bit depth, zero the colour of fully transparent pixels, no
// metadata chunks), then several row-filter strategies, each compressed;
// the smallest result is kept. The final DEFLATE stream is max mode.

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "shrinkr/image.hpp"
#include "shrinkr/inflate.hpp"

namespace shrinkr {

struct PngHeader {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    unsigned bit_depth = 0;   // 1, 2, 4, 8 or 16
    unsigned color_type = 0;  // 0 gray, 2 RGB, 3 palette, 4 gray + alpha, 6 RGBA
    bool interlaced = false;  // Adam7
};

struct PngDecodeResult {
    bool ok = false;
    std::string error;  // set when !ok
    PngHeader header;
    Image image;        // RGBA; depth 16 only for 16-bit files
};

// Reading stops with an error above this many pixels (64 Mi pixels, 256 MiB
// as 8-bit RGBA).
inline constexpr std::size_t kPngMaxPixels = std::size_t{1} << 26;

[[nodiscard]] PngDecodeResult png_decode(std::span<const std::uint8_t> file,
                                         std::size_t max_pixels = kPngMaxPixels);

// How a row-filter type is chosen for each row (PNG filter method 0 has
// five types: None, Sub, Up, Average, Paeth).
enum class FilterStrategy : std::uint8_t {
    None,        // type 0 for every row
    Sub,         // 1
    Up,          // 2
    Average,     // 3
    Paeth,       // 4
    MinSum,      // per row, the type with the smallest sum of |signed byte|
    Entropy,     // per row, the type whose bytes have the lowest entropy
    BruteForce,  // per row, the type that compresses smallest after the rows before it
};
inline constexpr std::size_t kFilterStrategies = 8;
[[nodiscard]] const char* filter_strategy_name(FilterStrategy s) noexcept;

struct PngEncodeOptions {
    bool zero_transparent = true;  // set R, G, B to 0 where alpha is 0
    bool max_mode = true;          // final stream in max mode (else fast mode)
    unsigned max_trials = 2;       // max-mode runs on the best strategies
};

struct PngEncodeStats {
    unsigned color_type = 0;
    unsigned bit_depth = 0;
    unsigned palette_size = 0;   // 0 when not a palette image
    bool transparent_key = false; // a tRNS key colour instead of an alpha channel
    FilterStrategy strategy = FilterStrategy::None;
    // Fast-mode size (zlib stream + PLTE and tRNS chunks) of the chosen
    // colour encoding, per strategy.
    std::array<std::size_t, kFilterStrategies> fast_sizes{};
    std::size_t idat_bytes = 0;  // the zlib stream in the file
};

[[nodiscard]] std::vector<std::uint8_t> png_encode(const Image& img, const PngEncodeOptions& options = {},
                                                   PngEncodeStats* stats = nullptr);

// Decode a PNG and write it again with png_encode (same pixels).
[[nodiscard]] InflateResult png_optimize(std::span<const std::uint8_t> file, const PngEncodeOptions& options = {},
                                         PngEncodeStats* stats = nullptr);

namespace png_detail {
// Filter one row. `prev` is the unfiltered row above (nullptr for the
// first row); `bpp` = bytes per complete pixel, at least 1.
void filter_row(unsigned type, const std::uint8_t* row, const std::uint8_t* prev, std::size_t n, unsigned bpp,
                std::uint8_t* out);
// Undo a filter in place. Returns false for a filter type above 4.
bool unfilter_row(unsigned type, std::uint8_t* row, const std::uint8_t* prev, std::size_t n, unsigned bpp);
}  // namespace png_detail

}  // namespace shrinkr
