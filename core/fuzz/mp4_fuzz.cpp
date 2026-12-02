// libFuzzer target: any bytes into our MP4 box parser, as a whole file
// (box headers, then the moov box) and as a moov box on its own.
#include <cstddef>
#include <cstdint>
#include <span>

#include "shrinkr/mp4.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::span<const std::uint8_t> in(data, size);
    constexpr std::size_t kMaxSamples = 100'000;  // keeps each run small
    // As a file: walk the top-level boxes the way the page does.
    for (std::uint64_t at = 0; at < size;) {
        const auto h = shrinkr::mp4::read_box_header(in.subspan(static_cast<std::size_t>(at), std::min<std::size_t>(16, size - static_cast<std::size_t>(at))), at, size);
        if (!h.ok) break;
        if (h.type == "moov") {
            const auto m = shrinkr::mp4::parse_moov(in.subspan(static_cast<std::size_t>(at), static_cast<std::size_t>(h.size)), size, kMaxSamples);
            // Property: every sample the parser accepts lies inside the file,
            // and a parsed movie can always be muxed again.
            if (m.ok) {
                std::vector<shrinkr::mp4::OutTrack> tracks;
                for (const auto& t : m.tracks) {
                    for (const auto& s : t.samples) {
                        if (s.offset > size || s.size > size - s.offset) __builtin_trap();
                    }
                    if (!t.sample_entry.empty()) tracks.push_back(shrinkr::mp4::to_out_track(t));
                }
                if (!tracks.empty()) (void)shrinkr::mp4::mux(tracks, false);
            }
        }
        at += h.size;
    }
    // As a bare moov.
    (void)shrinkr::mp4::parse_moov(in, size, kMaxSamples);
    return 0;
}
