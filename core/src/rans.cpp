#include "shrinkr/rans.hpp"

#include <algorithm>
#include <stdexcept>

namespace shrinkr {
namespace {

// The state stays in [kLow, kLow * 256) between symbols.
constexpr std::uint32_t kLow = 1u << 23;

}  // namespace

std::vector<std::uint32_t> normalize_frequencies(std::span<const std::uint32_t> counts, unsigned bits) {
    std::uint64_t total = 0;
    std::uint64_t used = 0;
    for (auto c : counts) {
        total += c;
        used += (c > 0);
    }
    const std::uint32_t scale = 1u << bits;
    if (total == 0 || bits > kRansProbBits || used > scale) throw std::invalid_argument("normalize_frequencies");
    std::vector<std::uint32_t> f(counts.size());
    std::int64_t sum = 0;
    for (std::size_t s = 0; s < counts.size(); ++s) {
        if (counts[s] == 0) continue;
        // Round to nearest, but never to 0.
        const std::uint64_t scaled = (std::uint64_t{counts[s]} * scale + total / 2) / total;
        f[s] = static_cast<std::uint32_t>(std::max<std::uint64_t>(scaled, 1));
        sum += f[s];
    }
    std::int64_t diff = std::int64_t{scale} - sum;
    // Too little: give the rest to the most frequent symbol (smallest
    // relative change). Too much: take it from the largest frequencies.
    while (diff != 0) {
        const auto big = static_cast<std::size_t>(std::max_element(f.begin(), f.end()) - f.begin());
        if (diff > 0) {
            f[big] += static_cast<std::uint32_t>(diff);
            diff = 0;
        } else {
            const std::int64_t take = std::min<std::int64_t>(-diff, std::int64_t{f[big]} / 2);  // f[big] >= 2 here
            f[big] -= static_cast<std::uint32_t>(take);
            diff += take;
        }
    }
    return f;
}

bool RansTable::assign(std::span<const std::uint32_t> freqs) {
    freq_.assign(freqs.begin(), freqs.end());
    start_.assign(freqs.size(), 0);
    sym_of_.assign(kRansProbScale, 0);
    std::uint32_t cum = 0;
    for (std::size_t s = 0; s < freqs.size(); ++s) {
        if (freqs[s] > kRansProbScale - cum) return false;
        start_[s] = cum;
        std::fill_n(sym_of_.begin() + static_cast<std::ptrdiff_t>(cum), freqs[s], static_cast<std::uint16_t>(s));
        cum += freqs[s];
    }
    return cum == kRansProbScale;
}

void RansEncoder::put(const RansTable& t, std::uint16_t s) {
    const std::uint32_t f = t.freq(s);
    // Emit low bytes until coding s keeps x below 2^31 (and in range).
    const std::uint32_t x_max = ((kLow >> kRansProbBits) << 8) * f;
    while (x_ >= x_max) {
        rev_.push_back(static_cast<std::uint8_t>(x_ & 0xFFu));
        x_ >>= 8;
    }
    x_ = ((x_ / f) << kRansProbBits) + (x_ % f) + t.start(s);
}

std::vector<std::uint8_t> RansEncoder::finish() {
    for (int k = 3; k >= 0; --k) rev_.push_back(static_cast<std::uint8_t>((x_ >> (8 * k)) & 0xFFu));
    std::vector<std::uint8_t> out(rev_.rbegin(), rev_.rend());
    rev_.clear();
    x_ = kLow;
    return out;
}

bool RansDecoder::init(std::span<const std::uint8_t> bytes) {
    in_ = bytes;
    if (bytes.size() < 4) return false;
    x_ = std::uint32_t{bytes[0]} | (std::uint32_t{bytes[1]} << 8) | (std::uint32_t{bytes[2]} << 16) |
         (std::uint32_t{bytes[3]} << 24);
    at_ = 4;
    return true;
}

bool RansDecoder::get(const RansTable& t, std::uint16_t& s) {
    if (x_ < kLow) return false;
    const std::uint32_t slot = x_ & (kRansProbScale - 1);
    s = t.symbol_at(slot);
    // freq <= 2^15 and x >> 15 < 2^17: no overflow.
    x_ = t.freq(s) * (x_ >> kRansProbBits) + slot - t.start(s);
    while (x_ < kLow) {
        if (at_ == in_.size()) return false;
        x_ = (x_ << 8) | in_[at_++];
    }
    return true;
}

bool RansDecoder::finished_cleanly() const { return x_ == kLow && at_ == in_.size(); }

std::vector<std::uint8_t> rans_encode(std::span<const std::uint16_t> symbols, std::span<const std::uint32_t> freqs) {
    RansTable t;
    if (!t.assign(freqs)) throw std::invalid_argument("rans_encode: frequencies must sum to 2^15");
    RansEncoder enc;
    for (std::size_t i = symbols.size(); i-- > 0;) enc.put(t, symbols[i]);
    return enc.finish();
}

bool rans_decode(std::span<const std::uint8_t> bytes, std::span<const std::uint32_t> freqs, std::size_t count,
                 std::vector<std::uint16_t>& symbols) {
    symbols.clear();
    RansTable t;
    RansDecoder dec;
    if (!t.assign(freqs) || !dec.init(bytes)) return false;
    symbols.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        std::uint16_t s = 0;
        if (!dec.get(t, s)) return false;
        symbols.push_back(s);
    }
    return dec.finished_cleanly();
}

}  // namespace shrinkr
