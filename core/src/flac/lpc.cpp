// Linear prediction: window, autocorrelation, Levinson-Durbin, quantization.
#include <algorithm>
#include <cmath>
#include <numbers>

#include "shrinkr/flac.hpp"

namespace shrinkr::flac::lpc {

std::vector<double> tukey(std::size_t n, double p) {
    std::vector<double> w(n, 1.0);
    if (p <= 0.0 || n < 2) return w;
    // The taper on each side covers p/2 of the window; a raised cosine.
    const double taper = p / 2.0 * static_cast<double>(n - 1);
    if (taper < 1.0) return w;
    for (std::size_t i = 0; i < n; ++i) {
        const double fi = static_cast<double>(i);
        const double from_end = static_cast<double>(n - 1 - i);
        const double d = std::min(fi, from_end);
        if (d < taper) w[i] = 0.5 - 0.5 * std::cos(std::numbers::pi * d / taper);
    }
    return w;
}

std::vector<double> autocorrelation(std::span<const double> x, unsigned max_lag) {
    std::vector<double> r(max_lag + 1, 0.0);
    for (unsigned lag = 0; lag <= max_lag; ++lag) {
        double s = 0.0;
        for (std::size_t i = lag; i < x.size(); ++i) s += x[i] * x[i - lag];
        r[lag] = s;
    }
    return r;
}

std::vector<std::vector<double>> levinson_durbin(std::span<const double> r, unsigned max_order) {
    std::vector<std::vector<double>> out;
    if (r.empty() || r[0] <= 0.0) return out;
    std::vector<double> c;  // c[j-1] = coefficient for x[n-j]
    double err = r[0];
    for (unsigned m = 1; m <= max_order && m < r.size(); ++m) {
        // Reflection coefficient: the part of r[m] the order m-1 predictor misses.
        double acc = r[m];
        for (unsigned j = 1; j < m; ++j) acc -= c[j - 1] * r[m - j];
        const double k = acc / err;
        std::vector<double> next(m);
        for (unsigned j = 1; j < m; ++j) next[j - 1] = c[j - 1] - k * c[m - j - 1];
        next[m - 1] = k;
        c = std::move(next);
        out.push_back(c);
        err *= (1.0 - k * k);
        if (err <= 0.0) break;  // perfect prediction; higher orders add nothing
    }
    return out;
}

bool quantize(std::span<const double> c, unsigned precision, std::vector<std::int32_t>& q, int& shift) {
    // One bit of the precision is the sign.
    const int bits = static_cast<int>(precision) - 1;
    const std::int32_t qmax = (1 << bits) - 1;
    const std::int32_t qmin = -(1 << bits);
    double cmax = 0.0;
    for (const double v : c) cmax = std::max(cmax, std::fabs(v));
    if (!(cmax > 0.0) || !std::isfinite(cmax)) return false;
    int exp = 0;
    (void)std::frexp(cmax, &exp);  // cmax in [2^(exp-1), 2^exp)
    shift = bits - exp;
    if (shift > 15) shift = 15;  // the field is 5-bit signed; RFC 9639 forbids negative shifts
    if (shift < 0) return false;
    q.resize(c.size());
    // Round with error feedback: the rounding error of each coefficient is
    // carried into the next, so the sum of the quantized predictor stays close.
    double carry = 0.0;
    const double scale = static_cast<double>(1 << shift);
    for (std::size_t i = 0; i < c.size(); ++i) {
        carry += c[i] * scale;
        const auto v = static_cast<std::int32_t>(std::clamp(std::lround(carry), static_cast<long>(qmin), static_cast<long>(qmax)));
        q[i] = v;
        carry -= v;
    }
    return true;
}

}  // namespace shrinkr::flac::lpc
