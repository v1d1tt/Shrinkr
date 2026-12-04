// RIFF/WAVE header reader and the CRCs used by FLAC frames.
#include <algorithm>
#include <array>

#include "bits.hpp"
#include "shrinkr/flac.hpp"

namespace shrinkr::flac {
namespace {

std::uint32_t le32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) | static_cast<std::uint32_t>(p[1]) << 8 |
           static_cast<std::uint32_t>(p[2]) << 16 | static_cast<std::uint32_t>(p[3]) << 24;
}
std::uint16_t le16(const std::uint8_t* p) { return static_cast<std::uint16_t>(p[0] | p[1] << 8); }
bool tag(const std::uint8_t* p, const char* t) { return std::equal(p, p + 4, t); }

WavInfo fail(std::string e) {
    WavInfo w;
    w.error = std::move(e);
    return w;
}

}  // namespace

WavInfo parse_wav(std::span<const std::uint8_t> head, std::uint64_t file_size) {
    if (head.size() < 12 || !tag(head.data(), "RIFF") || !tag(head.data() + 8, "WAVE")) return fail("not a WAV file");
    WavInfo w;
    bool have_fmt = false;
    std::size_t at = 12;
    while (at + 8 <= head.size()) {
        const std::uint8_t* c = head.data() + at;
        const std::uint32_t size = le32(c + 4);
        const std::size_t body = at + 8;
        if (tag(c, "fmt ")) {
            if (size < 16 || body + 16 > head.size()) return fail("WAV fmt chunk is too short");
            const std::uint8_t* f = head.data() + body;
            std::uint16_t format = le16(f);
            w.channels = le16(f + 2);
            w.sample_rate = le32(f + 4);
            const std::uint16_t block_align = le16(f + 12);
            w.bits_per_sample = le16(f + 14);
            if (format == 0xFFFE) {  // WAVE_FORMAT_EXTENSIBLE: the sub-format GUID starts with the format code
                if (size < 40 || body + 26 > head.size()) return fail("WAV extensible fmt chunk is too short");
                format = le16(f + 24);
            }
            if (format != 1) return fail("only integer PCM WAV is supported (this one is compressed or float)");
            if (w.bits_per_sample != 8 && w.bits_per_sample != 16 && w.bits_per_sample != 24) {
                return fail("WAV must have 8, 16 or 24 bits per sample");
            }
            if (w.channels < 1 || w.channels > 8) return fail("FLAC takes 1 to 8 channels");
            if (w.sample_rate < 1 || w.sample_rate > 1'048'575) return fail("sample rate out of FLAC's range");
            if (block_align != w.channels * (w.bits_per_sample / 8)) return fail("WAV block align does not match");
            have_fmt = true;
        } else if (tag(c, "data")) {
            if (!have_fmt) return fail("WAV data chunk comes before fmt");
            w.data_offset = body;
            const std::uint64_t left = file_size > body ? file_size - body : 0;
            // Streamed WAV files often leave the size as 0 or 0xFFFFFFFF.
            std::uint64_t n = (size == 0 || size == 0xFFFFFFFFu) ? left : std::min<std::uint64_t>(size, left);
            const std::uint64_t frame = w.channels * (w.bits_per_sample / 8u);
            w.data_size = n - n % frame;
            w.ok = true;
            return w;
        }
        // Chunks are padded to even sizes. Add in 64 bits: in WebAssembly
        // size_t is 32 bits, and a size near 4 GiB would wrap `at` back to
        // an earlier chunk and loop forever.
        const std::uint64_t next = std::uint64_t{body} + size + (size & 1u);
        if (next > head.size()) break;
        at = static_cast<std::size_t>(next);
    }
    return fail(have_fmt ? "no WAV data chunk in the first part of the file" : "no WAV fmt chunk");
}

std::vector<std::uint8_t> wav_pcm_to_md5_bytes(std::span<const std::uint8_t> pcm, unsigned bits) {
    std::vector<std::uint8_t> out(pcm.begin(), pcm.end());
    if (bits == 8) {
        for (auto& b : out) b = static_cast<std::uint8_t>(b ^ 0x80u);  // unsigned -> two's complement
    }
    return out;
}

namespace detail {

std::uint8_t crc8(std::span<const std::uint8_t> data) noexcept {
    std::uint8_t c = 0;
    for (const auto b : data) {
        c = static_cast<std::uint8_t>(c ^ b);
        for (int i = 0; i < 8; ++i) c = static_cast<std::uint8_t>((c & 0x80u) ? (unsigned{c} << 1) ^ 0x07u : unsigned{c} << 1);
    }
    return c;
}

std::uint16_t crc16(std::span<const std::uint8_t> data) noexcept {
    static const auto table = [] {
        std::array<std::uint16_t, 256> t{};
        for (unsigned n = 0; n < 256; ++n) {
            auto c = static_cast<std::uint16_t>(n << 8);
            for (int i = 0; i < 8; ++i) c = static_cast<std::uint16_t>((c & 0x8000u) ? (unsigned{c} << 1) ^ 0x8005u : unsigned{c} << 1);
            t[n] = c;
        }
        return t;
    }();
    std::uint16_t c = 0;
    for (const auto b : data) c = static_cast<std::uint16_t>((c << 8) ^ table[(c >> 8) ^ b]);
    return c;
}

}  // namespace detail
}  // namespace shrinkr::flac
