// libFuzzer target: feed any bytes to our decoders. A crash, a sanitizer
// report or a hang is a bug; an error result is the expected outcome for
// most inputs.
#include <cstddef>
#include <cstdint>
#include <span>

#include "shrinkr/gzip.hpp"
#include "shrinkr/inflate.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::span<const std::uint8_t> in(data, size);
    constexpr std::size_t kLimit = 1 << 22;  // 4 MB: keeps each run fast
    (void)shrinkr::inflate_raw(in, kLimit);
    const auto r = shrinkr::gunzip(in, kLimit);
    // Property: whatever our decoder accepts, our encoder must round-trip.
    if (r.ok) {
        const auto again = shrinkr::gunzip(shrinkr::gzip_compress(r.data), kLimit);
        if (!again.ok || again.data != r.data) __builtin_trap();
    }
    return 0;
}
