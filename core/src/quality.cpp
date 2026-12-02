#include "shrinkr/quality.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace shrinkr {
namespace quality_detail {

namespace {
constexpr double kC1 = (0.01 * 255) * (0.01 * 255);
constexpr double kC2 = (0.03 * 255) * (0.03 * 255);

// Normalised 1-D Gaussian of `size` taps, sigma 1.5.
std::vector<double> gaussian(unsigned size) {
    std::vector<double> g(size);
    const double c = (size - 1) / 2.0;
    double sum = 0;
    for (unsigned i = 0; i < size; ++i) {
        g[i] = std::exp(-((i - c) * (i - c)) / (2 * 1.5 * 1.5));
        sum += g[i];
    }
    for (double& v : g) v /= sum;
    return g;
}

unsigned window_for(std::uint32_t w, std::uint32_t h) { return std::min<std::uint32_t>({11, w, h}); }

double ssim_of(double mx, double my, double vx, double vy, double cxy) {
    return ((2 * mx * my + kC1) * (2 * cxy + kC2)) / ((mx * mx + my * my + kC1) * (vx + vy + kC2));
}
}  // namespace

std::vector<float> luma(const Image& img8) {
    std::vector<float> y(img8.pixels());
    for (std::size_t i = 0; i < y.size(); ++i) {
        const std::uint8_t* p = &img8.rgba[i * 4];
        y[i] = static_cast<float>(0.299 * p[0] + 0.587 * p[1] + 0.114 * p[2]);
    }
    return y;
}

double ssim_reference(const std::vector<float>& x, const std::vector<float>& y, std::uint32_t w, std::uint32_t h) {
    const unsigned win = window_for(w, h);
    const auto g = gaussian(win);
    double total = 0;
    std::size_t count = 0;
    for (std::uint32_t oy = 0; oy + win <= h; ++oy) {
        for (std::uint32_t ox = 0; ox + win <= w; ++ox) {
            double mx = 0, my = 0;
            for (unsigned j = 0; j < win; ++j)
                for (unsigned i = 0; i < win; ++i) {
                    const std::size_t at = std::size_t{oy + j} * w + ox + i;
                    mx += g[i] * g[j] * x[at];
                    my += g[i] * g[j] * y[at];
                }
            double vx = 0, vy = 0, cxy = 0;
            for (unsigned j = 0; j < win; ++j)
                for (unsigned i = 0; i < win; ++i) {
                    const std::size_t at = std::size_t{oy + j} * w + ox + i;
                    const double dx = x[at] - mx, dy = y[at] - my;
                    vx += g[i] * g[j] * dx * dx;
                    vy += g[i] * g[j] * dy * dy;
                    cxy += g[i] * g[j] * dx * dy;
                }
            total += ssim_of(mx, my, vx, vy, cxy);
            ++count;
        }
    }
    return total / static_cast<double>(count);
}

double ssim_fast(const std::vector<float>& x, const std::vector<float>& y, std::uint32_t w, std::uint32_t h) {
    // The window is separable: filter rows, then columns, for the five
    // moments x, y, x^2, y^2 and xy. var = E[x^2] - E[x]^2, and so on.
    const unsigned win = window_for(w, h);
    const auto g = gaussian(win);
    // Only the last `win` filtered rows are kept (a ring), so memory is
    // O(win * w), not O(w * h).
    const std::size_t ow = w - win + 1, oh = h - win + 1;
    std::vector<std::array<double, 5>> ring(std::size_t{win} * ow);
    double total = 0;
    for (std::size_t r = 0; r < h; ++r) {
        auto* dst = &ring[(r % win) * ow];
        for (std::size_t c = 0; c < ow; ++c) {
            std::array<double, 5> m{};
            for (unsigned i = 0; i < win; ++i) {
                const double a = x[r * w + c + i], b = y[r * w + c + i];
                m[0] += g[i] * a;
                m[1] += g[i] * b;
                m[2] += g[i] * a * a;
                m[3] += g[i] * b * b;
                m[4] += g[i] * a * b;
            }
            dst[c] = m;
        }
        if (r + 1 < win) continue;
        const std::size_t top = r + 1 - win;  // first input row of this output row
        for (std::size_t c = 0; c < ow; ++c) {
            std::array<double, 5> m{};
            for (unsigned j = 0; j < win; ++j) {
                const auto& v = ring[((top + j) % win) * ow + c];
                for (unsigned k = 0; k < 5; ++k) m[k] += g[j] * v[k];
            }
            total += ssim_of(m[0], m[1], m[2] - m[0] * m[0], m[3] - m[1] * m[1], m[4] - m[0] * m[1]);
        }
    }
    return total / static_cast<double>(ow * oh);
}

}  // namespace quality_detail

namespace {
void check_same_size(const Image& a, const Image& b) {
    if (a.width != b.width || a.height != b.height || a.pixels() == 0) {
        throw std::invalid_argument("images differ in size");
    }
}
}  // namespace

double psnr(const Image& a0, const Image& b0) {
    check_same_size(a0, b0);
    const Image a = to_rgba8(a0), b = to_rgba8(b0);
    double se = 0;
    for (std::size_t i = 0; i < a.pixels(); ++i) {
        for (unsigned c = 0; c < 3; ++c) {
            const double d = double(a.rgba[i * 4 + c]) - b.rgba[i * 4 + c];
            se += d * d;
        }
    }
    if (se == 0) return std::numeric_limits<double>::infinity();
    const double mse = se / (3.0 * static_cast<double>(a.pixels()));
    return 10 * std::log10(255.0 * 255.0 / mse);
}

double ssim(const Image& a0, const Image& b0) {
    check_same_size(a0, b0);
    const Image a = to_rgba8(a0), b = to_rgba8(b0);
    return quality_detail::ssim_fast(quality_detail::luma(a), quality_detail::luma(b), a.width, a.height);
}

}  // namespace shrinkr
