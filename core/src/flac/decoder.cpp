// FLAC decoder (RFC 9639): every subframe type, both Rice methods with
// escapes, wasted bits, stereo decorrelation, fixed and variable block size.
// Checks CRC-8 per header, CRC-16 per frame and the MD5 of the whole stream.
#include <algorithm>
#include <limits>

#include "bits.hpp"
#include "shrinkr/flac.hpp"

namespace shrinkr::flac {
namespace {

using detail::FormatError;
using detail::MsbReader;

StreamInfo read_streaminfo(MsbReader& r) {
    StreamInfo s;
    s.min_block = r.get(16);
    s.max_block = r.get(16);
    s.min_frame = r.get(24);
    s.max_frame = r.get(24);
    s.sample_rate = r.get(20);
    s.channels = r.get(3) + 1;
    s.bits_per_sample = r.get(5) + 1;
    s.total_samples = r.get64(36);
    for (auto& b : s.md5) b = static_cast<std::uint8_t>(r.get(8));
    if (s.bits_per_sample < 4) throw FormatError("bits per sample below 4");
    if (s.max_block < 16 && s.max_block != 0) throw FormatError("maximum block size below 16");
    return s;
}

std::uint64_t read_coded_number(MsbReader& r) {
    const std::uint32_t first = r.get(8);
    if ((first & 0x80u) == 0) return first;
    unsigned ones = 0;
    while (ones < 8 && (first & (0x80u >> ones))) ++ones;
    if (ones == 1 || ones > 7) throw FormatError("bad coded frame number");
    std::uint64_t v = first & (0xFFu >> (ones + 1));
    for (unsigned i = 1; i < ones; ++i) {
        const std::uint32_t b = r.get(8);
        if ((b & 0xC0u) != 0x80u) throw FormatError("bad coded frame number");
        v = (v << 6) | (b & 0x3Fu);
    }
    return v;
}

void read_residual(MsbReader& r, std::size_t n, unsigned order, std::int64_t* out) {
    const unsigned method = r.get(2);
    if (method > 1) throw FormatError("reserved residual coding method");
    const unsigned po = r.get(4);
    const std::size_t parts = std::size_t{1} << po;
    if ((n & (parts - 1)) != 0 || (n >> po) < order) throw FormatError("bad residual partition order");
    const unsigned pbits = method == 0 ? 4 : 5;
    const unsigned escape = method == 0 ? 15 : 31;
    const std::size_t ps = n >> po;
    std::size_t at = order;
    for (std::size_t j = 0; j < parts; ++j) {
        const std::size_t count = j == 0 ? ps - order : ps;
        const unsigned k = r.get(pbits);
        if (k == escape) {
            const unsigned raw = r.get(5);
            for (std::size_t i = 0; i < count; ++i) out[at++] = r.get_signed(raw);
            continue;
        }
        for (std::size_t i = 0; i < count; ++i) {
            const std::uint64_t q = r.get_unary();
            const std::uint64_t u = (q << k) | r.get64(k);
            // Residuals fit in 32 bits (RFC 9639); this also bounds the sums below.
            if (q >= (std::uint64_t{1} << 32) || u > 0xFFFFFFFFu) throw FormatError("residual does not fit 32 bits");
            out[at++] = static_cast<std::int64_t>(u >> 1) ^ -static_cast<std::int64_t>(u & 1);
        }
    }
}

void read_subframe(MsbReader& r, std::size_t n, unsigned bps, std::int64_t* x) {
    if (r.get(1) != 0) throw FormatError("subframe padding bit is set");
    const unsigned type = r.get(6);
    unsigned wasted = 0;
    if (r.get(1)) wasted = static_cast<unsigned>(r.get_unary()) + 1;
    if (wasted >= bps) throw FormatError("wasted bits exceed sample size");
    const unsigned b = bps - wasted;
    // Every sample must fit the subframe's sample size. Checking each one as
    // it is made keeps all the arithmetic far inside 64 bits, even for a
    // damaged file (residuals are at most 32 bits, coefficients 15 bits).
    const std::int64_t lim = std::int64_t{1} << (b - 1);
    const auto check = [lim](std::int64_t v) {
        if (v < -lim || v >= lim) throw FormatError("sample out of range for its size");
    };

    if (type == 0) {
        const std::int64_t v = r.get_signed(b);
        std::fill(x, x + n, v);
    } else if (type == 1) {
        for (std::size_t i = 0; i < n; ++i) x[i] = r.get_signed(b);
    } else if (type >= 8 && type <= 12) {
        const unsigned order = type - 8;
        if (order > n) throw FormatError("predictor order above block size");
        for (unsigned i = 0; i < order; ++i) x[i] = r.get_signed(b);
        read_residual(r, n, order, x);
        for (std::size_t i = order; i < n; ++i) {
            switch (order) {
                case 0: break;
                case 1: x[i] += x[i - 1]; break;
                case 2: x[i] += 2 * x[i - 1] - x[i - 2]; break;
                case 3: x[i] += 3 * x[i - 1] - 3 * x[i - 2] + x[i - 3]; break;
                default: x[i] += 4 * x[i - 1] - 6 * x[i - 2] + 4 * x[i - 3] - x[i - 4]; break;
            }
            check(x[i]);
        }
    } else if (type >= 32) {
        const unsigned order = type - 31;
        if (order > n) throw FormatError("predictor order above block size");
        for (unsigned i = 0; i < order; ++i) x[i] = r.get_signed(b);
        const unsigned precision = r.get(4) + 1;
        if (precision == 16) throw FormatError("invalid coefficient precision");
        const auto shift = r.get_signed(5);
        if (shift < 0) throw FormatError("negative LPC shift");
        std::int64_t coef[32];
        for (unsigned i = 0; i < order; ++i) coef[i] = r.get_signed(precision);
        read_residual(r, n, order, x);
        for (std::size_t i = order; i < n; ++i) {
            std::int64_t sum = 0;
            for (unsigned j = 0; j < order; ++j) sum += coef[j] * x[i - 1 - j];
            x[i] += sum >> shift;
            check(x[i]);
        }
    } else {
        throw FormatError("reserved subframe type");
    }
    if (wasted > 0) {
        for (std::size_t i = 0; i < n; ++i) x[i] = static_cast<std::int64_t>(static_cast<std::uint64_t>(x[i]) << wasted);
    }
}

}  // namespace

DecodeResult decode(std::span<const std::uint8_t> file, std::size_t max_pcm_bytes) {
    DecodeResult result;
    try {
        if (file.size() < 4 || !std::equal(file.begin(), file.begin() + 4, "fLaC")) throw FormatError("not a FLAC file");
        MsbReader r(file.subspan(4));
        bool have_info = false;
        for (bool last = false; !last;) {
            last = r.get(1) != 0;
            const unsigned type = r.get(7);
            const std::uint32_t len = r.get(24);
            const std::size_t start = r.byte_pos();
            if (type == 0) {
                if (have_info || len != 34) throw FormatError("bad STREAMINFO block");
                result.info = read_streaminfo(r);
                have_info = true;
            } else if (type == 127) {
                throw FormatError("invalid metadata block type");
            }
            const std::size_t used = r.byte_pos() - start;
            if (used > len) throw FormatError("bad metadata block length");
            r.skip_bytes(len - used);
        }
        if (!have_info) throw FormatError("no STREAMINFO block");
        const StreamInfo& info = result.info;
        const unsigned out_bytes = (info.bits_per_sample + 7) / 8;

        std::size_t pos = 4 + r.byte_pos();
        std::vector<std::int64_t> chan[8];
        std::uint64_t samples = 0;
        while (pos < file.size()) {
            const auto frame = file.subspan(pos);
            MsbReader f(frame);
            if (f.get(15) != 0x7FFC) throw FormatError("lost frame sync");
            (void)f.get(1);  // blocking strategy: the coded number is a frame or sample number
            const unsigned bs_code = f.get(4);
            const unsigned sr_code = f.get(4);
            const unsigned assignment = f.get(4);
            const unsigned ss_code = f.get(3);
            if (f.get(1) != 0) throw FormatError("reserved frame header bit is set");
            (void)read_coded_number(f);
            std::size_t n = 0;
            if (bs_code == 0) throw FormatError("reserved block size code");
            if (bs_code == 1) n = 192;
            else if (bs_code <= 5) n = std::size_t{576} << (bs_code - 2);
            else if (bs_code == 6) n = f.get(8) + 1u;
            else if (bs_code == 7) n = f.get(16) + 1u;
            else n = std::size_t{256} << (bs_code - 8);
            if (sr_code == 12) (void)f.get(8);
            else if (sr_code == 13 || sr_code == 14) (void)f.get(16);
            else if (sr_code == 15) throw FormatError("invalid sample rate code");
            if (f.get(8) != detail::crc8(frame.first(f.byte_pos() - 1))) throw FormatError("frame header CRC-8 mismatch");

            static constexpr unsigned kSizes[8] = {0, 8, 12, 0, 16, 20, 24, 32};
            const unsigned bps = ss_code == 0 ? info.bits_per_sample : kSizes[ss_code];
            if (bps == 0) throw FormatError("reserved sample size code");
            if (bps != info.bits_per_sample) throw FormatError("frame sample size differs from STREAMINFO");
            unsigned channels = 0;
            if (assignment < 8) channels = assignment + 1;
            else if (assignment <= 10) channels = 2;
            else throw FormatError("reserved channel assignment");
            if (channels != info.channels) throw FormatError("frame channel count differs from STREAMINFO");

            const std::uint64_t pcm_after = (samples + n) * channels * out_bytes;
            if (pcm_after > max_pcm_bytes) throw FormatError("decoded audio exceeds the size limit");

            for (unsigned c = 0; c < channels; ++c) {
                // The side channel carries one extra bit.
                const bool side = (assignment == 8 && c == 1) || (assignment == 9 && c == 0) || (assignment == 10 && c == 1);
                chan[c].resize(n);
                read_subframe(f, n, bps + (side ? 1 : 0), chan[c].data());
            }
            f.align();
            const std::size_t body = f.byte_pos();
            if (f.get(16) != detail::crc16(frame.first(body))) throw FormatError("frame CRC-16 mismatch");
            pos += f.byte_pos();

            for (std::size_t i = 0; i < n; ++i) {
                if (assignment == 8) {
                    chan[1][i] = chan[0][i] - chan[1][i];
                } else if (assignment == 9) {
                    chan[0][i] += chan[1][i];
                } else if (assignment == 10) {
                    const std::int64_t side = chan[1][i];
                    const std::int64_t mid = static_cast<std::int64_t>(static_cast<std::uint64_t>(chan[0][i]) << 1) | (side & 1);
                    chan[0][i] = (mid + side) >> 1;
                    chan[1][i] = (mid - side) >> 1;
                }
            }
            const std::size_t at = result.pcm.size();
            result.pcm.resize(at + n * channels * out_bytes);
            std::uint8_t* p = result.pcm.data() + at;
            for (std::size_t i = 0; i < n; ++i) {
                for (unsigned c = 0; c < channels; ++c) {
                    const auto u = static_cast<std::uint64_t>(chan[c][i]);
                    for (unsigned b = 0; b < out_bytes; ++b) *p++ = static_cast<std::uint8_t>(u >> (8 * b));
                }
            }
            samples += n;
        }
        if (info.total_samples != 0 && samples != info.total_samples) throw FormatError("sample count differs from STREAMINFO");
        const bool zero = std::all_of(info.md5.begin(), info.md5.end(), [](std::uint8_t b) { return b == 0; });
        result.md5_checked = !zero;
        result.md5_match = !zero && md5(result.pcm) == info.md5;
        if (result.md5_checked && !result.md5_match) throw FormatError("MD5 of the decoded audio does not match STREAMINFO");
        result.ok = true;
    } catch (const FormatError& e) {
        result.ok = false;
        result.error = e.what();
        result.pcm.clear();
    }
    return result;
}

}  // namespace shrinkr::flac
