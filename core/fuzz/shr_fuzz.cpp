// libFuzzer target for the .shr reader. A crash, a sanitizer report or a
// hang is a bug; an error result is the expected outcome for most inputs.
#include <cstddef>
#include <cstdint>
#include <span>

#include "shrinkr/shr.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    constexpr std::size_t kLimit = 1 << 22;  // 4 MB: keeps each run fast
    const auto r = shrinkr::shr_decompress(std::span(data, size), kLimit);
    // Property: whatever our reader accepts, our writer must round-trip.
    if (r.ok) {
        const auto again = shrinkr::shr_decompress(shrinkr::shr_compress(r.data), kLimit);
        if (!again.ok || again.data != r.data) __builtin_trap();
    }
    return 0;
}
