// libFuzzer target: feed any bytes to our ZIP reader. A crash, a sanitizer
// report or a hang is a bug; an error result is the expected outcome for
// most inputs.
#include <cstddef>
#include <cstdint>
#include <span>

#include "shrinkr/zip.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    constexpr std::size_t kLimit = 1 << 22;  // 4 MB: keeps each run fast
    const auto r = shrinkr::zip_read(std::span(data, size), kLimit);
    if (!r.ok) return 0;
    // Property: every entry data stays within the limit, and whatever our
    // reader accepts, our writer must round-trip.
    std::size_t total = 0;
    shrinkr::ZipWriter w;
    for (const auto& e : r.entries) {
        total += e.data.size();
        if (!e.name.empty()) w.add(e.name, e.data);
    }
    if (total > kLimit) __builtin_trap();
    const auto again = shrinkr::zip_read(w.finish(), kLimit);
    if (!again.ok) __builtin_trap();
    std::size_t j = 0;
    for (const auto& e : r.entries) {
        if (e.name.empty()) continue;
        if (j >= again.entries.size() || again.entries[j].data != e.data || again.entries[j].name != e.name) {
            __builtin_trap();
        }
        ++j;
    }
    return 0;
}
