#include "shrinkr/zlib.hpp"

namespace shrinkr {

std::uint32_t adler32(std::span<const std::uint8_t> bytes, std::uint32_t start) noexcept {
    constexpr std::uint32_t kMod = 65521;
    // 5552 is the most bytes before b can overflow 32 bits (zlib's NMAX).
    constexpr std::size_t kBlock = 5552;
    std::uint32_t a = start & 0xFFFFu;
    std::uint32_t b = start >> 16;
    while (!bytes.empty()) {
        const std::size_t n = bytes.size() < kBlock ? bytes.size() : kBlock;
        for (std::size_t i = 0; i < n; ++i) {
            a += bytes[i];
            b += a;
        }
        a %= kMod;
        b %= kMod;
        bytes = bytes.subspan(n);
    }
    return (b << 16) | a;
}

std::vector<std::uint8_t> zlib_wrap(std::span<const std::uint8_t> deflated, std::span<const std::uint8_t> data,
                                    unsigned level_bits) {
    std::vector<std::uint8_t> out;
    out.reserve(deflated.size() + 6);
    const unsigned cmf = 0x78;  // method 8 (DEFLATE), 32 KB window
    unsigned flg = (level_bits & 3u) << 6;
    flg += (31 - (cmf * 256 + flg) % 31) % 31;  // FCHECK: header is a multiple of 31
    out.push_back(static_cast<std::uint8_t>(cmf));
    out.push_back(static_cast<std::uint8_t>(flg));
    out.insert(out.end(), deflated.begin(), deflated.end());
    const std::uint32_t sum = adler32(data);
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<std::uint8_t>(sum >> shift));
    return out;
}

InflateResult zlib_decompress(std::span<const std::uint8_t> input, std::size_t max_output) {
    InflateResult r;
    if (input.size() < 6) {
        r.error = "zlib stream too short";
        return r;
    }
    const unsigned cmf = input[0];
    const unsigned flg = input[1];
    if ((cmf & 0x0Fu) != 8 || (cmf >> 4) > 7) {
        r.error = "zlib method is not DEFLATE";
        return r;
    }
    if ((cmf * 256 + flg) % 31 != 0) {
        r.error = "zlib header check failed";
        return r;
    }
    if (flg & 0x20u) {
        r.error = "zlib preset dictionary not supported";
        return r;
    }
    r = inflate_raw(input.subspan(2), max_output);
    if (!r.ok) return r;
    const std::size_t at = 2 + r.consumed;
    if (input.size() - at < 4) {
        r = {};
        r.error = "zlib Adler-32 missing";
        return r;
    }
    const std::uint32_t want = std::uint32_t{input[at]} << 24 | std::uint32_t{input[at + 1]} << 16 |
                               std::uint32_t{input[at + 2]} << 8 | std::uint32_t{input[at + 3]};
    if (adler32(r.data) != want) {
        r = {};
        r.error = "zlib Adler-32 does not match";
        return r;
    }
    r.consumed = at + 4;
    return r;
}

}  // namespace shrinkr
