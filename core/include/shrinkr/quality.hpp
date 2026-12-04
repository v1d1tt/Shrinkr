#pragma once
// Image quality measures for the lossy modes.
//
// PSNR: 10 log10(255^2 / MSE) over the R, G and B channels. Infinite for
// identical images.
// SSIM (Wang, Bovik, Sheikh and Simoncelli, 2004): on luma (BT.601), with
// an 11 x 11 Gaussian window (sigma 1.5), K1 = 0.01, K2 = 0.03, L = 255;
// the mean of the SSIM map over every window that fits in the image.

#include <cstdint>
#include <vector>

#include "shrinkr/image.hpp"

namespace shrinkr {

// Both images must have the same size; 16-bit images are scaled to 8 bits.
[[nodiscard]] double psnr(const Image& a, const Image& b);
[[nodiscard]] double ssim(const Image& a, const Image& b);

namespace quality_detail {
// Luma Y = 0.299 R + 0.587 G + 0.114 B of an 8-bit RGBA image.
std::vector<float> luma(const Image& img8);
// SSIM by the definition: every window computed on its own, O(n * w^2).
// Slow; the tests compare the fast separable version with it.
double ssim_reference(const std::vector<float>& x, const std::vector<float>& y, std::uint32_t w, std::uint32_t h);
double ssim_fast(const std::vector<float>& x, const std::vector<float>& y, std::uint32_t w, std::uint32_t h);
}  // namespace quality_detail

}  // namespace shrinkr
