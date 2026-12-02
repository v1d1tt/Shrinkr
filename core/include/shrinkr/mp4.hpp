#pragma once
// MP4 (ISO/IEC 14496-12, the ISO base media file format): a box parser that
// works from parts of the file, and a fast-start muxer.
//
// Reading: the page reads box headers one by one with File.slice, then reads
// only the `moov` box and gives it to parse_moov(). That builds the full
// sample table (offset, size, times, key frames) from stts, ctts, stss,
// stsz/stz2, stsc and stco/co64. Sample bytes are read later, in windows.
//
// Writing: mux() gets only the sizes and times of the samples, not their
// bytes. It returns ftyp + moov + the mdat header, and the order in which the
// caller appends the sample bytes. moov comes before mdat ("fast start"), so
// its size, and the chunk offsets inside it, are worked out before writing.

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace shrinkr::mp4 {

// ---- Reading -------------------------------------------------------------------

struct BoxHeader {
    bool ok = false;
    std::string error;
    std::string type;          // four characters
    std::uint64_t size = 0;    // whole box, header included
    std::uint32_t header_size = 0;
};

// `head`: up to 16 bytes read at `offset` in a file of `file_size` bytes.
[[nodiscard]] BoxHeader read_box_header(std::span<const std::uint8_t> head, std::uint64_t offset, std::uint64_t file_size);

struct Sample {
    std::uint64_t offset = 0;
    std::uint32_t size = 0;
    std::int64_t dts = 0;  // decode time, in the track's timescale
    std::int64_t cts = 0;  // presentation time = dts + composition offset
    std::uint32_t duration = 0;
    bool sync = false;     // a key frame (every sample if there is no stss)
};

struct Track {
    std::uint32_t id = 0;
    std::string handler;      // "vide", "soun", ...
    std::uint32_t timescale = 0;
    std::uint64_t duration = 0;  // in the track's timescale
    std::string format;       // sample entry type: "avc1", "mp4a", "Opus", ...
    std::string codec;        // WebCodecs codec string: "avc1.64001f", "mp4a.40.2", "opus"; "" if unknown
    std::uint16_t width = 0, height = 0;          // video
    std::uint16_t channels = 0;                   // audio
    std::uint32_t sample_rate = 0;                // audio
    std::vector<std::uint8_t> config;             // avcC record, AudioSpecificConfig or dOps body
    std::vector<std::uint8_t> sample_entry;       // the whole stsd entry box, to copy a track as it is
    std::array<std::int32_t, 9> matrix{0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000};
    std::int64_t edit_media_time = -1;            // first edit list entry; -1 = no edit list
    std::uint64_t mdat_bytes = 0;                 // sum of sample sizes
    std::vector<Sample> samples;                  // in decode order
};

struct Movie {
    bool ok = false;
    std::string error;
    std::uint32_t timescale = 0;
    std::uint64_t duration = 0;  // in the movie timescale
    std::vector<Track> tracks;
};

// `moov`: the whole moov box, header included. `file_size` bounds the sample
// offsets. `max_samples` guards memory against damaged sample counts.
[[nodiscard]] Movie parse_moov(std::span<const std::uint8_t> moov, std::uint64_t file_size, std::size_t max_samples = 5'000'000);

// ---- Writing -------------------------------------------------------------------

struct OutSample {
    std::uint32_t size = 0;
    std::int64_t dts = 0;
    std::int64_t cts = 0;
    std::uint32_t duration = 0;
    bool sync = true;
};

struct OutTrack {
    std::string handler;                    // "vide" or "soun"
    std::uint32_t timescale = 0;
    std::vector<std::uint8_t> sample_entry; // a whole stsd entry box (see the *_entry helpers)
    std::uint16_t width = 0, height = 0;    // video: tkhd display size
    std::array<std::int32_t, 9> matrix{0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000};
    std::int64_t edit_media_time = -1;      // write an edit list starting here; -1 = none
    std::vector<OutSample> samples;         // in decode order
};

struct MuxResult {
    std::vector<std::uint8_t> head;  // ftyp + moov + mdat header
    // Sample bytes go after `head` in this order: (track index, sample index).
    std::vector<std::pair<std::uint32_t, std::uint32_t>> order;
    std::uint64_t total_size = 0;
};

// A parsed track as a muxer track, to copy it unchanged (remux).
[[nodiscard]] OutTrack to_out_track(const Track& t);

// `audio_only`: brand the file as M4A.
[[nodiscard]] MuxResult mux(const std::vector<OutTrack>& tracks, bool audio_only);

// Sample entry boxes.
[[nodiscard]] std::vector<std::uint8_t> avc1_entry(std::uint16_t width, std::uint16_t height, std::span<const std::uint8_t> avcc);
[[nodiscard]] std::vector<std::uint8_t> mp4a_entry(std::uint16_t channels, std::uint32_t sample_rate, std::span<const std::uint8_t> asc,
                                                   std::uint32_t avg_bitrate);
// `opus_head`: the Ogg "OpusHead" packet (what WebCodecs gives as the Opus
// description), turned into a dOps box. Empty: a default for `channels`.
[[nodiscard]] std::vector<std::uint8_t> opus_entry(std::uint16_t channels, std::span<const std::uint8_t> opus_head);
// The AudioSpecificConfig from an AAC encoder's description. WebCodecs asks
// for the config itself; some encoders give a whole ES_Descriptor (an esds
// body) instead, and then the config is taken out of it. Empty if none.
[[nodiscard]] std::vector<std::uint8_t> aac_config_from_description(std::span<const std::uint8_t> description);
// AudioSpecificConfig for AAC-LC, for an encoder that gives none.
[[nodiscard]] std::vector<std::uint8_t> aac_lc_config(std::uint32_t sample_rate, std::uint16_t channels);

}  // namespace shrinkr::mp4
