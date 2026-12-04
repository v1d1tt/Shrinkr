// libFuzzer target: any bytes into our FLAC decoder and our WAV header reader. An error result is the
// normal outcome; a crash, a sanitizer report or a hang is a bug.
#include <cstddef>
#include <cstdint>
#include <span>

#include "shrinkr/flac.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    constexpr std::size_t kLimit = 1 << 22;  // 4 MB of PCM: keeps each run fast
    // The WAV reader: whatever it accepts must lie inside the input.
    const auto wav = shrinkr::flac::parse_wav({data, size}, size);
    if (wav.ok && wav.data_offset + wav.data_size > size) __builtin_trap();
    const auto r = shrinkr::flac::decode({data, size}, kLimit);
    // Property: whatever our decoder accepts, our encoder must round-trip.
    if (r.ok && r.info.bits_per_sample <= 24 && r.info.sample_rate > 0 && !r.pcm.empty()) {
        const unsigned bytes = (r.info.bits_per_sample + 7) / 8;
        const std::size_t count = r.pcm.size() / bytes;
        std::vector<std::int32_t> s(count);
        for (std::size_t i = 0; i < count; ++i) {
            std::uint32_t u = 0;
            for (unsigned b = 0; b < bytes; ++b) u |= static_cast<std::uint32_t>(r.pcm[i * bytes + b]) << (8 * b);
            const unsigned shift = 32 - 8 * bytes;
            s[i] = static_cast<std::int32_t>(u << shift) >> shift;
        }
        shrinkr::flac::Encoder enc(r.info.sample_rate, r.info.channels, r.info.bits_per_sample);
        std::vector<std::uint8_t> out;
        enc.update(s, out);
        enc.finish(out);
        const auto h = enc.header();
        std::copy(h.begin(), h.end(), out.begin());
        const auto again = shrinkr::flac::decode(out, kLimit);
        if (!again.ok || again.pcm != r.pcm) __builtin_trap();
    }
    return 0;
}
