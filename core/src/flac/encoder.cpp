// FLAC encoder (RFC 9639). See shrinkr/flac.hpp for the method.
#include <algorithm>
#include <bit>
#include <limits>
#include <stdexcept>

#include "bits.hpp"
#include "shrinkr/flac.hpp"

namespace shrinkr::flac {
namespace {

using detail::MsbWriter;

constexpr std::int64_t kI32Min = std::numeric_limits<std::int32_t>::min();
constexpr std::int64_t kI32Max = std::numeric_limits<std::int32_t>::max();

// Zigzag fold: 0, -1, 1, -2, 2 ... -> 0, 1, 2, 3, 4 ...
inline std::uint32_t fold(std::int32_t r) noexcept {
    return (static_cast<std::uint32_t>(r) << 1) ^ static_cast<std::uint32_t>(r >> 31);
}

// ---- Rice coding with a partition search ------------------------------------

struct RicePlan {
    unsigned method = 0;           // 0: 4-bit parameters, 1: 5-bit parameters
    unsigned partition_order = 0;
    std::vector<unsigned> params;  // one per partition
    std::uint64_t bits = 0;        // exact size of the residual section
};

// Estimated bits of `cnt` folded values with sum `s` at parameter k: each
// value costs k + 1 bits plus its quotient u >> k. The sum of quotients is
// about (s >> k) minus half a bit per value lost to the floor when k > 0.
std::uint64_t rice_estimate(std::uint64_t cnt, std::uint64_t s, unsigned k) {
    const std::uint64_t q = s >> k;
    const std::uint64_t loss = k > 0 ? cnt / 2 : 0;
    return cnt * (k + 1) + (q > loss ? q - loss : 0);
}

unsigned rice_choose(std::uint64_t cnt, std::uint64_t s, unsigned kmax) {
    if (cnt == 0 || s == 0) return 0;
    const std::uint64_t mean = s / cnt;
    const unsigned k0 = mean > 0 ? static_cast<unsigned>(std::bit_width(mean)) - 1 : 0;
    unsigned best = 0;
    std::uint64_t best_bits = std::numeric_limits<std::uint64_t>::max();
    for (unsigned k = k0 > 0 ? k0 - 1 : 0; k <= k0 + 1 && k <= kmax; ++k) {
        const std::uint64_t b = rice_estimate(cnt, s, k);
        if (b < best_bits) {
            best_bits = b;
            best = k;
        }
    }
    return best;
}

// `res` holds the residuals of samples order..n-1 of a block of n samples.
RicePlan plan_rice(std::span<const std::int32_t> res, std::size_t n, unsigned order, unsigned max_po) {
    // Partitions must split the block evenly, and the first partition, which
    // loses `order` warm-up samples, must keep at least one residual.
    while (max_po > 0 && ((n & ((std::size_t{1} << max_po) - 1)) != 0 || (n >> max_po) <= order)) --max_po;

    // Sums of folded residuals of the finest partitions; coarser partition
    // sums are the sums of their two children (bottom-up merge).
    const std::size_t fine = std::size_t{1} << max_po;
    const std::size_t psize = n >> max_po;
    std::vector<std::uint64_t> sums(fine, 0), counts(fine, 0);
    for (std::size_t j = 0; j < fine; ++j) {
        const std::size_t start = j == 0 ? order : j * psize;
        const std::size_t end = (j + 1) * psize;
        std::uint64_t s = 0;
        for (std::size_t i = start; i < end; ++i) s += fold(res[i - order]);
        sums[j] = s;
        counts[j] = end - start;
    }

    RicePlan best;
    std::uint64_t best_est = std::numeric_limits<std::uint64_t>::max();
    for (unsigned po = max_po + 1; po-- > 0;) {
        const std::size_t parts = std::size_t{1} << po;
        for (unsigned method = 0; method < 2; ++method) {
            const unsigned kmax = method == 0 ? 14 : 30;  // 15 and 31 mean "escape"
            const unsigned pbits = method == 0 ? 4 : 5;
            std::uint64_t est = 6;
            std::vector<unsigned> params(parts);
            for (std::size_t j = 0; j < parts; ++j) {
                params[j] = rice_choose(counts[j], sums[j], kmax);
                est += pbits + rice_estimate(counts[j], sums[j], params[j]);
            }
            if (est < best_est) {
                best_est = est;
                best.method = method;
                best.partition_order = po;
                best.params = std::move(params);
            }
        }
        if (po > 0) {  // merge children into the next coarser level
            for (std::size_t j = 0; j < parts / 2; ++j) {
                sums[j] = sums[2 * j] + sums[2 * j + 1];
                counts[j] = counts[2 * j] + counts[2 * j + 1];
            }
        }
    }

    // Exact size of the chosen plan.
    const std::size_t parts = std::size_t{1} << best.partition_order;
    const std::size_t ps = n >> best.partition_order;
    std::uint64_t bits = 6;
    for (std::size_t j = 0; j < parts; ++j) {
        const unsigned k = best.params[j];
        const std::size_t start = j == 0 ? order : j * ps;
        const std::size_t end = (j + 1) * ps;
        bits += best.method == 0 ? 4 : 5;
        for (std::size_t i = start; i < end; ++i) bits += (fold(res[i - order]) >> k) + 1 + k;
    }
    best.bits = bits;
    return best;
}

void write_rice(MsbWriter& w, std::span<const std::int32_t> res, std::size_t n, unsigned order, const RicePlan& plan) {
    w.put(plan.method, 2);
    w.put(plan.partition_order, 4);
    const std::size_t parts = std::size_t{1} << plan.partition_order;
    const std::size_t ps = n >> plan.partition_order;
    for (std::size_t j = 0; j < parts; ++j) {
        const unsigned k = plan.params[j];
        w.put(k, plan.method == 0 ? 4 : 5);
        const std::size_t start = j == 0 ? order : j * ps;
        const std::size_t end = (j + 1) * ps;
        for (std::size_t i = start; i < end; ++i) {
            const std::uint32_t u = fold(res[i - order]);
            w.put_unary(u >> k);
            w.put(u, k);
        }
    }
}

// ---- Subframe candidates ------------------------------------------------------

enum class Kind { Constant, Verbatim, Fixed, Lpc };

struct Subframe {
    Kind kind = Kind::Verbatim;
    unsigned order = 0;
    unsigned precision = 0;
    int shift = 0;
    std::vector<std::int32_t> coef;
    std::vector<std::int32_t> residual;
    RicePlan rice;
    std::uint64_t bits = std::numeric_limits<std::uint64_t>::max();
};

// Fixed predictors of order 0-4 (binomial differences).
bool fixed_residual(std::span<const std::int64_t> x, unsigned order, std::vector<std::int32_t>& res) {
    res.resize(x.size() - order);
    for (std::size_t i = order; i < x.size(); ++i) {
        std::int64_t e = 0;
        switch (order) {
            case 0: e = x[i]; break;
            case 1: e = x[i] - x[i - 1]; break;
            case 2: e = x[i] - 2 * x[i - 1] + x[i - 2]; break;
            case 3: e = x[i] - 3 * x[i - 1] + 3 * x[i - 2] - x[i - 3]; break;
            default: e = x[i] - 4 * x[i - 1] + 6 * x[i - 2] - 4 * x[i - 3] + x[i - 4]; break;
        }
        if (e < kI32Min || e > kI32Max) return false;  // residuals must fit 32 bits
        res[i - order] = static_cast<std::int32_t>(e);
    }
    return true;
}

bool lpc_residual(std::span<const std::int64_t> x, std::span<const std::int32_t> q, int shift, std::vector<std::int32_t>& res) {
    const std::size_t p = q.size();
    res.resize(x.size() - p);
    for (std::size_t i = p; i < x.size(); ++i) {
        std::int64_t sum = 0;
        for (std::size_t j = 0; j < p; ++j) sum += q[j] * x[i - 1 - j];
        const std::int64_t e = x[i] - (sum >> shift);
        if (e < kI32Min || e > kI32Max) return false;
        res[i - p] = static_cast<std::int32_t>(e);
    }
    return true;
}

unsigned lpc_precision(std::size_t block, unsigned bps, unsigned order) {
    // libFLAC's defaults by block size; fewer bits for short blocks, where
    // the coefficients are a larger share of the frame.
    unsigned p = block <= 192 ? 7 : block <= 384 ? 8 : block <= 576 ? 9 : block <= 1152 ? 10 : block <= 2304 ? 11 : block <= 4608 ? 12 : 13;
    if (bps < 16) p = std::max(5u, 2 + bps / 2);
    // For samples up to 17 bits (16-bit audio and its side channel), keep
    // sample x coefficient x order inside 32 bits, so decoders with a 32-bit
    // fast path stay exact (libFLAC does the same). Wider samples need a
    // 64-bit path anyway, and cutting precision there costs ratio.
    const unsigned guard = static_cast<unsigned>(std::bit_width(order - 1u));
    if (bps <= 17) p = std::min(p, 32 - bps - guard);
    return std::clamp(p, 5u, 15u);
}

Subframe best_subframe(std::span<const std::int64_t> x, unsigned bps, const EncoderOptions& opt, const std::vector<double>& window) {
    const std::size_t n = x.size();
    Subframe best;
    best.kind = Kind::Verbatim;
    best.bits = 8 + static_cast<std::uint64_t>(n) * bps;

    if (std::all_of(x.begin(), x.end(), [&](std::int64_t v) { return v == x[0]; })) {
        Subframe c;
        c.kind = Kind::Constant;
        c.bits = 8 + bps;
        return c;
    }

    std::vector<std::int32_t> res;
    for (unsigned order = 0; order <= 4 && order < n; ++order) {
        if (!fixed_residual(x, order, res)) continue;
        const RicePlan plan = plan_rice(res, n, order, opt.max_partition_order);
        const std::uint64_t bits = 8 + static_cast<std::uint64_t>(order) * bps + plan.bits;
        if (bits < best.bits) {
            best.kind = Kind::Fixed;
            best.order = order;
            best.residual = res;
            best.rice = plan;
            best.bits = bits;
        }
    }

    const unsigned max_order = static_cast<unsigned>(std::min<std::size_t>(opt.max_lpc_order, n - 1));
    if (max_order == 0) return best;
    std::vector<double> xw(n);
    for (std::size_t i = 0; i < n; ++i) xw[i] = static_cast<double>(x[i]) * window[i];
    const auto r = lpc::autocorrelation(xw, max_order);
    const auto coefs = lpc::levinson_durbin(r, max_order);
    std::vector<std::int32_t> q;
    for (std::size_t m = 0; m < coefs.size(); ++m) {
        const auto order = static_cast<unsigned>(m + 1);
        const unsigned precision = lpc_precision(n, bps, order);
        int shift = 0;
        if (!lpc::quantize(coefs[m], precision, q, shift)) continue;
        if (!lpc_residual(x, q, shift, res)) continue;
        const RicePlan plan = plan_rice(res, n, order, opt.max_partition_order);
        const std::uint64_t bits = 8 + static_cast<std::uint64_t>(order) * bps + 4 + 5 + static_cast<std::uint64_t>(order) * precision + plan.bits;
        if (bits < best.bits) {
            best.kind = Kind::Lpc;
            best.order = order;
            best.precision = precision;
            best.shift = shift;
            best.coef = q;
            best.residual = res;
            best.rice = plan;
            best.bits = bits;
        }
    }
    return best;
}

void write_subframe(MsbWriter& w, const Subframe& s, std::span<const std::int64_t> x, unsigned bps) {
    w.put(0, 1);  // zero padding bit
    switch (s.kind) {
        case Kind::Constant:
            w.put(0, 6);
            w.put(0, 1);  // no wasted bits
            w.put_signed(x[0], bps);
            return;
        case Kind::Verbatim:
            w.put(1, 6);
            w.put(0, 1);
            for (const auto v : x) w.put_signed(v, bps);
            return;
        case Kind::Fixed:
            w.put(8 + s.order, 6);
            w.put(0, 1);
            for (unsigned i = 0; i < s.order; ++i) w.put_signed(x[i], bps);
            write_rice(w, s.residual, x.size(), s.order, s.rice);
            return;
        case Kind::Lpc:
            w.put(32 + s.order - 1, 6);
            w.put(0, 1);
            for (unsigned i = 0; i < s.order; ++i) w.put_signed(x[i], bps);
            w.put(s.precision - 1, 4);
            w.put_signed(s.shift, 5);
            for (const auto c : s.coef) w.put_signed(c, s.precision);
            write_rice(w, s.residual, x.size(), s.order, s.rice);
            return;
    }
}

// ---- Frame header fields ------------------------------------------------------

unsigned block_size_code(std::size_t n) {
    if (n == 192) return 1;
    for (unsigned c = 2; c <= 5; ++c) {
        if (n == (std::size_t{576} << (c - 2))) return c;
    }
    for (unsigned c = 8; c <= 15; ++c) {
        if (n == (std::size_t{256} << (c - 8))) return c;
    }
    return n <= 256 ? 6 : 7;  // n - 1 follows in 8 or 16 bits
}

unsigned sample_rate_code(std::uint32_t rate) {
    switch (rate) {
        case 88200: return 1;
        case 176400: return 2;
        case 192000: return 3;
        case 8000: return 4;
        case 16000: return 5;
        case 22050: return 6;
        case 24000: return 7;
        case 32000: return 8;
        case 44100: return 9;
        case 48000: return 10;
        case 96000: return 11;
        default: break;
    }
    if (rate % 1000 == 0 && rate / 1000 <= 255) return 12;
    if (rate <= 65535) return 13;
    if (rate % 10 == 0 && rate / 10 <= 65535) return 14;
    return 0;  // from STREAMINFO
}

unsigned sample_size_code(unsigned bps) {
    switch (bps) {
        case 8: return 1;
        case 12: return 2;
        case 16: return 4;
        case 20: return 5;
        case 24: return 6;
        case 32: return 7;
        default: return 0;
    }
}

// The frame number in the UTF-8 style variable-length code.
void put_coded_number(MsbWriter& w, std::uint64_t v) {
    if (v < 0x80) {
        w.put(v, 8);
        return;
    }
    unsigned extra = 1;  // continuation bytes
    while (extra < 6 && v >= (std::uint64_t{1} << (6 * extra + 6 - extra))) ++extra;
    // extra + 1 leading one bits, then 6 - extra payload bits.
    const std::uint64_t lead_mark = (0xFF00u >> (extra + 1)) & 0xFFu;
    w.put(lead_mark | (v >> (6 * extra)), 8);
    for (unsigned i = extra; i-- > 0;) w.put(0x80u | ((v >> (6 * i)) & 0x3Fu), 8);
}

}  // namespace

Encoder::Encoder(std::uint32_t sample_rate, unsigned channels, unsigned bits_per_sample, EncoderOptions options)
    : opt_(options), block_(channels) {
    if (channels < 1 || channels > 8) throw std::invalid_argument("FLAC takes 1 to 8 channels");
    if (bits_per_sample < 4 || bits_per_sample > 24) throw std::invalid_argument("bits per sample must be 4 to 24");
    if (sample_rate < 1 || sample_rate > 1'048'575) throw std::invalid_argument("sample rate out of range");
    if (opt_.block_size < 16 || opt_.block_size > 65535) throw std::invalid_argument("block size must be 16 to 65535");
    opt_.max_lpc_order = std::min(opt_.max_lpc_order, 32u);
    opt_.max_partition_order = std::min(opt_.max_partition_order, 15u);
    info_.sample_rate = sample_rate;
    info_.channels = channels;
    info_.bits_per_sample = bits_per_sample;
    info_.min_block = info_.max_block = opt_.block_size;
    for (auto& c : block_) c.reserve(opt_.block_size);
}

std::array<std::uint8_t, kHeaderSize> Encoder::header() const {
    std::vector<std::uint8_t> v{'f', 'L', 'a', 'C'};
    MsbWriter w(v);
    w.put(1, 1);   // last metadata block
    w.put(0, 7);   // type 0 = STREAMINFO
    w.put(34, 24); // length
    w.put(info_.min_block, 16);
    w.put(info_.max_block, 16);
    w.put(info_.min_frame, 24);
    w.put(info_.max_frame, 24);
    w.put(info_.sample_rate, 20);
    w.put(info_.channels - 1, 3);
    w.put(info_.bits_per_sample - 1, 5);
    w.put(info_.total_samples >> 32, 4);
    w.put(info_.total_samples & 0xFFFFFFFFu, 32);
    for (const auto b : info_.md5) w.put(b, 8);
    std::array<std::uint8_t, kHeaderSize> out{};
    std::copy(v.begin(), v.end(), out.begin());
    return out;
}

void Encoder::update_pcm(std::span<const std::uint8_t> pcm, std::vector<std::uint8_t>& out) {
    const std::size_t bytes = info_.bits_per_sample / 8;
    if (bytes * 8 != info_.bits_per_sample) throw std::logic_error("update_pcm needs 8, 16 or 24 bits");
    const std::size_t frame_bytes = bytes * info_.channels;
    std::vector<std::uint8_t> joined;
    if (!carry_.empty()) {
        joined = carry_;
        joined.insert(joined.end(), pcm.begin(), pcm.end());
        pcm = joined;
    }
    const std::size_t whole = pcm.size() - pcm.size() % frame_bytes;
    std::vector<std::int32_t> samples(whole / bytes);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const std::uint8_t* p = pcm.data() + i * bytes;
        std::int32_t v = 0;
        if (bytes == 1) {
            v = static_cast<std::int32_t>(p[0]) - 128;  // WAV 8-bit is unsigned
        } else if (bytes == 2) {
            v = static_cast<std::int16_t>(static_cast<std::uint16_t>(p[0] | p[1] << 8));
        } else {
            const std::uint32_t u = static_cast<std::uint32_t>(p[0]) | static_cast<std::uint32_t>(p[1]) << 8 | static_cast<std::uint32_t>(p[2]) << 16;
            v = static_cast<std::int32_t>(u << 8) >> 8;  // sign-extend 24 bits
        }
        samples[i] = v;
    }
    carry_.assign(pcm.begin() + static_cast<std::ptrdiff_t>(whole), pcm.end());
    update(samples, out);
}

void Encoder::update(std::span<const std::int32_t> interleaved, std::vector<std::uint8_t>& out) {
    if (finished_) throw std::logic_error("Encoder::update after finish");
    if (!header_written_) {
        const auto h = header();
        out.insert(out.end(), h.begin(), h.end());
        header_written_ = true;
    }
    const unsigned ch = info_.channels;
    if (interleaved.size() % ch != 0) throw std::invalid_argument("sample count is not a multiple of the channel count");

    // MD5 over the samples as little-endian signed integers of ceil(bps/8) bytes.
    const std::size_t bytes = (info_.bits_per_sample + 7) / 8;
    std::vector<std::uint8_t> md(interleaved.size() * bytes);
    for (std::size_t i = 0; i < interleaved.size(); ++i) {
        const auto u = static_cast<std::uint32_t>(interleaved[i]);
        for (std::size_t b = 0; b < bytes; ++b) md[i * bytes + b] = static_cast<std::uint8_t>(u >> (8 * b));
    }
    md5_.update(md);

    for (std::size_t i = 0; i < interleaved.size(); i += ch) {
        for (unsigned c = 0; c < ch; ++c) block_[c].push_back(interleaved[i + c]);
        if (block_[0].size() == opt_.block_size) {
            encode_frame(opt_.block_size, out);
            for (auto& b : block_) b.clear();
        }
    }
    info_.total_samples += interleaved.size() / ch;
}

void Encoder::finish(std::vector<std::uint8_t>& out) {
    if (finished_) throw std::logic_error("Encoder::finish called twice");
    if (!carry_.empty()) throw std::invalid_argument("PCM ends inside a sample frame");
    if (!header_written_) {
        const auto h = header();
        out.insert(out.end(), h.begin(), h.end());
        header_written_ = true;
    }
    if (!block_[0].empty()) {
        encode_frame(block_[0].size(), out);
        for (auto& b : block_) b.clear();
    }
    info_.md5 = md5_.finish();
    finished_ = true;
}

void Encoder::encode_frame(std::size_t n, std::vector<std::uint8_t>& out) {
    const unsigned ch = info_.channels;
    const unsigned bps = info_.bits_per_sample;
    static thread_local std::vector<double> window;
    if (window.size() != n) window = lpc::tukey(n, 0.5);

    std::vector<std::vector<std::int64_t>> x(ch, std::vector<std::int64_t>(n));
    for (unsigned c = 0; c < ch; ++c) {
        for (std::size_t i = 0; i < n; ++i) x[c][i] = block_[c][i];
    }

    // Channel assignment and the signals to code.
    unsigned assignment = ch - 1;
    std::vector<std::vector<std::int64_t>> sig;
    std::vector<unsigned> sig_bps;
    std::vector<Subframe> subs;
    if (ch == 2 && opt_.stereo_search) {
        std::vector<std::int64_t> side(n), mid(n);
        for (std::size_t i = 0; i < n; ++i) {
            side[i] = x[0][i] - x[1][i];
            mid[i] = (x[0][i] + x[1][i]) >> 1;  // the dropped bit is side's low bit
        }
        Subframe l = best_subframe(x[0], bps, opt_, window);
        Subframe r = best_subframe(x[1], bps, opt_, window);
        Subframe s = best_subframe(side, bps + 1, opt_, window);
        Subframe m = best_subframe(mid, bps, opt_, window);
        const std::array<std::uint64_t, 4> cost = {l.bits + r.bits, l.bits + s.bits, s.bits + r.bits, m.bits + s.bits};
        const auto mode = static_cast<std::size_t>(std::min_element(cost.begin(), cost.end()) - cost.begin());
        stats_.stereo[mode]++;
        switch (mode) {
            case 0:
                sig = {x[0], x[1]};
                sig_bps = {bps, bps};
                subs = {std::move(l), std::move(r)};
                break;
            case 1:
                assignment = 8;
                sig = {x[0], side};
                sig_bps = {bps, bps + 1};
                subs = {std::move(l), std::move(s)};
                break;
            case 2:
                assignment = 9;
                sig = {side, x[1]};
                sig_bps = {bps + 1, bps};
                subs = {std::move(s), std::move(r)};
                break;
            default:
                assignment = 10;
                sig = {mid, side};
                sig_bps = {bps, bps + 1};
                subs = {std::move(m), std::move(s)};
                break;
        }
    } else {
        for (unsigned c = 0; c < ch; ++c) {
            subs.push_back(best_subframe(x[c], bps, opt_, window));
            sig.push_back(x[c]);
            sig_bps.push_back(bps);
        }
        if (ch == 2) stats_.stereo[0]++;
    }

    std::vector<std::uint8_t> frame;
    frame.reserve(n * ch * bps / 8 / 2 + 64);
    MsbWriter w(frame);
    w.put(0xFFF8, 16);  // sync code, reserved bit, fixed block size
    const unsigned bs_code = block_size_code(n);
    const unsigned sr_code = sample_rate_code(info_.sample_rate);
    w.put(bs_code, 4);
    w.put(sr_code, 4);
    w.put(assignment, 4);
    w.put(sample_size_code(bps), 3);
    w.put(0, 1);
    put_coded_number(w, frame_number_);
    if (bs_code == 6) w.put(n - 1, 8);
    if (bs_code == 7) w.put(n - 1, 16);
    if (sr_code == 12) w.put(info_.sample_rate / 1000, 8);
    if (sr_code == 13) w.put(info_.sample_rate, 16);
    if (sr_code == 14) w.put(info_.sample_rate / 10, 16);
    w.put(detail::crc8(frame), 8);

    for (std::size_t c = 0; c < subs.size(); ++c) {
        write_subframe(w, subs[c], sig[c], sig_bps[c]);
        stats_.subframes[static_cast<std::size_t>(subs[c].kind)]++;
        if (subs[c].kind == Kind::Lpc) stats_.lpc_order[subs[c].order]++;
    }
    w.align();
    const std::uint16_t crc = detail::crc16(frame);
    w.put(crc, 16);

    const auto size = static_cast<std::uint32_t>(frame.size());
    info_.min_frame = info_.min_frame == 0 ? size : std::min(info_.min_frame, size);
    info_.max_frame = std::max(info_.max_frame, size);
    out.insert(out.end(), frame.begin(), frame.end());
    ++frame_number_;
    ++stats_.frames;
}

std::vector<std::uint8_t> encode_wav(std::span<const std::uint8_t> wav, EncoderOptions options) {
    const WavInfo info = parse_wav(wav, wav.size());
    if (!info.ok) throw std::invalid_argument(info.error);
    Encoder enc(info.sample_rate, info.channels, info.bits_per_sample, options);
    std::vector<std::uint8_t> out;
    enc.update_pcm(wav.subspan(info.data_offset, static_cast<std::size_t>(info.data_size)), out);
    enc.finish(out);
    const auto h = enc.header();
    std::copy(h.begin(), h.end(), out.begin());
    return out;
}

}  // namespace shrinkr::flac
