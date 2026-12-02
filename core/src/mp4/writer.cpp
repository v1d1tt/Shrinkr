// Fast-start MP4 muxer and sample entry builders.
#include <algorithm>
#include <stdexcept>

#include "bytes.hpp"
#include "shrinkr/mp4.hpp"

namespace shrinkr::mp4 {
namespace {

using detail::Writer;

constexpr std::uint32_t kMovieTimescale = 1000;

struct Chunk {
    std::uint32_t track = 0;
    std::uint32_t first = 0, count = 0;  // samples [first, first + count)
    double start = 0.0;                  // seconds, for interleaving
    std::uint64_t offset = 0;            // in the payload, then in the file
};

std::uint64_t track_duration(const OutTrack& t) {
    std::uint64_t d = 0;
    for (const auto& s : t.samples) d += s.duration;
    return d;
}

std::uint64_t to_movie(std::uint64_t v, std::uint32_t timescale) {
    return timescale ? v * kMovieTimescale / timescale : 0;
}

// Chunks of about half a second per track, interleaved by start time, so a
// player reading from the front gets audio and video together.
std::vector<Chunk> plan_chunks(const std::vector<OutTrack>& tracks) {
    std::vector<Chunk> chunks;
    for (std::uint32_t ti = 0; ti < tracks.size(); ++ti) {
        const auto& t = tracks[ti];
        const std::uint64_t span = std::max<std::uint64_t>(1, t.timescale / 2);
        std::uint32_t i = 0;
        const auto n = static_cast<std::uint32_t>(t.samples.size());
        while (i < n) {
            Chunk c;
            c.track = ti;
            c.first = i;
            c.start = static_cast<double>(t.samples[i].dts) / t.timescale;
            const std::int64_t end = t.samples[i].dts + static_cast<std::int64_t>(span);
            while (i < n && (i == c.first || t.samples[i].dts < end)) ++i;
            c.count = i - c.first;
            chunks.push_back(c);
        }
    }
    std::stable_sort(chunks.begin(), chunks.end(), [](const Chunk& a, const Chunk& b) { return a.start < b.start; });
    return chunks;
}

void write_ftyp(Writer& w, bool audio_only) {
    const auto at = w.begin("ftyp");
    if (audio_only) {
        w.fourcc("M4A ");
        w.u32(0);
        for (const char* b : {"M4A ", "isom", "iso2", "mp41"}) w.fourcc(b);
    } else {
        w.fourcc("isom");
        w.u32(0x200);
        for (const char* b : {"isom", "iso2", "avc1", "mp41"}) w.fourcc(b);
    }
    w.end(at);
}

void write_matrix(Writer& w, const std::array<std::int32_t, 9>& m) {
    for (const auto v : m) w.u32(static_cast<std::uint32_t>(v));
}

void write_stbl(Writer& w, const OutTrack& t, std::uint32_t ti, const std::vector<Chunk>& chunks, bool co64) {
    const auto stbl = w.begin("stbl");

    auto at = w.begin_full("stsd", 0, 0);
    w.u32(1);
    w.bytes(t.sample_entry);
    w.end(at);

    // stts: runs of equal durations.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> runs;
    for (const auto& s : t.samples) {
        if (!runs.empty() && runs.back().second == s.duration) ++runs.back().first;
        else runs.emplace_back(1, s.duration);
    }
    at = w.begin_full("stts", 0, 0);
    w.u32(static_cast<std::uint32_t>(runs.size()));
    for (const auto& [n, d] : runs) {
        w.u32(n);
        w.u32(d);
    }
    w.end(at);

    // ctts: only when presentation order differs from decode order.
    bool reorder = false, negative = false;
    for (const auto& s : t.samples) {
        reorder |= s.cts != s.dts;
        negative |= s.cts < s.dts;
    }
    if (reorder) {
        std::vector<std::pair<std::uint32_t, std::int64_t>> cr;
        for (const auto& s : t.samples) {
            const std::int64_t off = s.cts - s.dts;
            if (!cr.empty() && cr.back().second == off) ++cr.back().first;
            else cr.emplace_back(1, off);
        }
        at = w.begin_full("ctts", negative ? 1 : 0, 0);
        w.u32(static_cast<std::uint32_t>(cr.size()));
        for (const auto& [n, off] : cr) {
            w.u32(n);
            w.u32(static_cast<std::uint32_t>(static_cast<std::int32_t>(off)));
        }
        w.end(at);
    }

    // stss: only when some samples are not key frames.
    const bool all_sync = std::all_of(t.samples.begin(), t.samples.end(), [](const OutSample& s) { return s.sync; });
    if (!all_sync) {
        at = w.begin_full("stss", 0, 0);
        const auto count_at = w.data().size();
        w.u32(0);
        std::uint32_t n = 0;
        for (std::uint32_t i = 0; i < t.samples.size(); ++i) {
            if (t.samples[i].sync) {
                w.u32(i + 1);
                ++n;
            }
        }
        auto& d = w.data();
        for (int b = 0; b < 4; ++b) d[count_at + static_cast<std::size_t>(b)] = static_cast<std::uint8_t>(n >> (24 - 8 * b));
        w.end(at);
    }

    // stsc: runs of chunks with the same sample count; and the chunk offsets.
    std::vector<const Chunk*> mine;
    for (const auto& c : chunks) {
        if (c.track == ti) mine.push_back(&c);
    }
    std::vector<std::pair<std::uint32_t, std::uint32_t>> sc;  // (first chunk, samples per chunk)
    for (std::uint32_t i = 0; i < mine.size(); ++i) {
        if (sc.empty() || sc.back().second != mine[i]->count) sc.emplace_back(i + 1, mine[i]->count);
    }
    at = w.begin_full("stsc", 0, 0);
    w.u32(static_cast<std::uint32_t>(sc.size()));
    for (const auto& [first, per] : sc) {
        w.u32(first);
        w.u32(per);
        w.u32(1);
    }
    w.end(at);

    // stsz: one size for all, or a table.
    const bool uniform = !t.samples.empty() &&
                         std::all_of(t.samples.begin(), t.samples.end(), [&](const OutSample& s) { return s.size == t.samples[0].size; });
    at = w.begin_full("stsz", 0, 0);
    w.u32(uniform ? t.samples[0].size : 0);
    w.u32(static_cast<std::uint32_t>(t.samples.size()));
    if (!uniform) {
        for (const auto& s : t.samples) w.u32(s.size);
    }
    w.end(at);

    at = w.begin_full(co64 ? "co64" : "stco", 0, 0);
    w.u32(static_cast<std::uint32_t>(mine.size()));
    for (const auto* c : mine) {
        if (co64) w.u64(c->offset);
        else w.u32(static_cast<std::uint32_t>(c->offset));
    }
    w.end(at);

    w.end(stbl);
}

std::vector<std::uint8_t> build_moov(const std::vector<OutTrack>& tracks, const std::vector<Chunk>& chunks, bool co64) {
    Writer w;
    const auto moov = w.begin("moov");

    std::uint64_t movie_duration = 0;
    for (const auto& t : tracks) movie_duration = std::max(movie_duration, to_movie(track_duration(t), t.timescale));

    auto at = w.begin_full("mvhd", 0, 0);
    w.u32(0);  // creation time
    w.u32(0);  // modification time
    w.u32(kMovieTimescale);
    w.u32(static_cast<std::uint32_t>(movie_duration));
    w.u32(0x00010000);  // rate 1.0
    w.u16(0x0100);      // volume 1.0
    w.zeros(10);
    write_matrix(w, {0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000});
    w.zeros(24);
    w.u32(static_cast<std::uint32_t>(tracks.size() + 1));  // next track id
    w.end(at);

    for (std::uint32_t ti = 0; ti < tracks.size(); ++ti) {
        const auto& t = tracks[ti];
        const bool video = t.handler == "vide";
        const std::uint64_t dur = track_duration(t);
        const auto trak = w.begin("trak");

        at = w.begin_full("tkhd", 0, 3);  // enabled, in movie
        w.u32(0);
        w.u32(0);
        w.u32(ti + 1);
        w.u32(0);
        w.u32(static_cast<std::uint32_t>(to_movie(dur, t.timescale)));
        w.zeros(8);
        w.u16(0);                  // layer
        w.u16(0);                  // alternate group
        w.u16(video ? 0 : 0x0100); // volume
        w.u16(0);
        write_matrix(w, t.matrix);
        w.u32(static_cast<std::uint32_t>(t.width) << 16);
        w.u32(static_cast<std::uint32_t>(t.height) << 16);
        w.end(at);

        if (t.edit_media_time >= 0) {
            const auto edts = w.begin("edts");
            at = w.begin_full("elst", 0, 0);
            w.u32(1);
            // The edit shows media time [media_time, end of the last frame
            // shown). With B-frames, presentation times are shifted by the
            // reorder delay, so the end is the largest cts + duration, not the
            // decode duration.
            std::int64_t end = 0;
            for (const auto& s : t.samples) end = std::max(end, s.cts + static_cast<std::int64_t>(s.duration));
            const std::uint64_t shown = end > t.edit_media_time ? static_cast<std::uint64_t>(end - t.edit_media_time) : 0;
            w.u32(static_cast<std::uint32_t>(to_movie(shown, t.timescale)));
            w.u32(static_cast<std::uint32_t>(t.edit_media_time));
            w.u32(0x00010000);
            w.end(at);
            w.end(edts);
        }

        const auto mdia = w.begin("mdia");
        at = w.begin_full("mdhd", 0, 0);
        w.u32(0);
        w.u32(0);
        w.u32(t.timescale);
        w.u32(static_cast<std::uint32_t>(dur));
        w.u16(0x55C4);  // language "und"
        w.u16(0);
        w.end(at);

        at = w.begin_full("hdlr", 0, 0);
        w.u32(0);
        w.fourcc(video ? "vide" : "soun");
        w.zeros(12);
        const char* name = video ? "VideoHandler" : "SoundHandler";
        w.bytes({reinterpret_cast<const std::uint8_t*>(name), 13});  // with the final zero
        w.end(at);

        const auto minf = w.begin("minf");
        if (video) {
            at = w.begin_full("vmhd", 0, 1);
            w.zeros(8);
        } else {
            at = w.begin_full("smhd", 0, 0);
            w.zeros(4);
        }
        w.end(at);
        const auto dinf = w.begin("dinf");
        const auto dref = w.begin_full("dref", 0, 0);
        w.u32(1);
        w.end(w.begin_full("url ", 0, 1));  // flag 1: the data is in this file
        w.end(dref);
        w.end(dinf);
        write_stbl(w, t, ti, chunks, co64);
        w.end(minf);
        w.end(mdia);
        w.end(trak);
    }
    w.end(moov);
    return std::move(w.data());
}

void write_descriptor(Writer& w, std::uint8_t tag, std::size_t len) {
    if (len >= (1u << 21)) throw std::invalid_argument("descriptor too large");
    w.u8(tag);
    if (len < 128) {
        w.u8(static_cast<std::uint32_t>(len));
    } else {
        w.u8(0x80u | static_cast<std::uint32_t>(len >> 14));
        w.u8(0x80u | static_cast<std::uint32_t>((len >> 7) & 0x7F));
        w.u8(static_cast<std::uint32_t>(len & 0x7F));
    }
}

void audio_entry_head(Writer& w, std::uint16_t channels, std::uint32_t sample_rate) {
    w.zeros(6);
    w.u16(1);  // data reference index
    w.zeros(8);
    w.u16(channels);
    w.u16(16);  // sample size
    w.zeros(4);
    // 16.16 fixed point; rates above 65535 do not fit, and players read the
    // real rate from the codec configuration.
    w.u32(sample_rate <= 0xFFFF ? sample_rate << 16 : 0);
}

}  // namespace

MuxResult mux(const std::vector<OutTrack>& tracks, bool audio_only) {
    for (const auto& t : tracks) {
        if (t.timescale == 0) throw std::invalid_argument("track timescale is 0");
        if (t.sample_entry.size() < 8) throw std::invalid_argument("track has no sample entry");
        if (t.samples.size() > 0xFFFFFFFFu) throw std::invalid_argument("too many samples");
    }
    MuxResult r;
    std::vector<Chunk> chunks = plan_chunks(tracks);
    std::uint64_t payload = 0;
    for (auto& c : chunks) {
        c.offset = payload;
        for (std::uint32_t i = c.first; i < c.first + c.count; ++i) {
            payload += tracks[c.track].samples[i].size;
            r.order.emplace_back(c.track, i);
        }
    }

    Writer ftyp;
    write_ftyp(ftyp, audio_only);
    const bool large_mdat = payload + 8 > 0xFFFFFFFFu;
    const std::uint64_t mdat_header = large_mdat ? 16 : 8;
    // The moov size does not depend on the offset values, only on stco vs
    // co64, so: measure, choose, then write it with the real offsets.
    const std::uint64_t moov_size = build_moov(tracks, chunks, false).size();
    const std::uint64_t base32 = ftyp.data().size() + moov_size + mdat_header;
    const bool co64 = base32 + payload > 0xFFFFFFFFu;
    const std::uint64_t base = co64 ? ftyp.data().size() + build_moov(tracks, chunks, true).size() + mdat_header : base32;
    for (auto& c : chunks) c.offset += base;
    const auto moov = build_moov(tracks, chunks, co64);

    r.head = std::move(ftyp.data());
    r.head.insert(r.head.end(), moov.begin(), moov.end());
    Writer mdat;
    if (large_mdat) {
        mdat.u32(1);
        mdat.fourcc("mdat");
        mdat.u64(payload + 16);
    } else {
        mdat.u32(static_cast<std::uint32_t>(payload + 8));
        mdat.fourcc("mdat");
    }
    r.head.insert(r.head.end(), mdat.data().begin(), mdat.data().end());
    r.total_size = r.head.size() + payload;
    return r;
}

std::vector<std::uint8_t> avc1_entry(std::uint16_t width, std::uint16_t height, std::span<const std::uint8_t> avcc) {
    Writer w;
    const auto at = w.begin("avc1");
    w.zeros(6);
    w.u16(1);  // data reference index
    w.zeros(16);
    w.u16(width);
    w.u16(height);
    w.u32(0x00480000);  // 72 dpi
    w.u32(0x00480000);
    w.u32(0);
    w.u16(1);  // frame count
    w.zeros(32);  // compressor name
    w.u16(0x0018);  // depth
    w.u16(0xFFFF);  // pre_defined = -1
    const auto c = w.begin("avcC");
    w.bytes(avcc);
    w.end(c);
    w.end(at);
    return std::move(w.data());
}

std::vector<std::uint8_t> mp4a_entry(std::uint16_t channels, std::uint32_t sample_rate, std::span<const std::uint8_t> asc,
                                     std::uint32_t avg_bitrate) {
    Writer w;
    const auto at = w.begin("mp4a");
    audio_entry_head(w, channels, sample_rate);
    const auto esds = w.begin_full("esds", 0, 0);
    const std::size_t dsi = 2 + asc.size();
    const std::size_t dcd = 13 + dsi;
    const std::size_t es = 3 + (dcd + (dcd < 128 ? 2 : 4)) + 3;
    write_descriptor(w, 3, es);  // ES_Descriptor
    w.u16(0);                    // ES_ID
    w.u8(0);                     // flags
    write_descriptor(w, 4, dcd); // DecoderConfigDescriptor
    w.u8(0x40);                  // MPEG-4 audio
    w.u8(0x15);                  // audio stream
    w.u24(0);                    // buffer size
    w.u32(avg_bitrate);          // max bitrate
    w.u32(avg_bitrate);
    write_descriptor(w, 5, asc.size());  // DecoderSpecificInfo
    w.bytes(asc);
    write_descriptor(w, 6, 1);   // SLConfigDescriptor
    w.u8(2);
    w.end(esds);
    w.end(at);
    return std::move(w.data());
}

std::vector<std::uint8_t> opus_entry(std::uint16_t channels, std::span<const std::uint8_t> head) {
    // OpusHead (little-endian): "OpusHead", version, channels, pre-skip,
    // input rate, gain, mapping family [, streams, coupled, mapping...].
    std::uint8_t ch = static_cast<std::uint8_t>(channels);
    std::uint16_t pre_skip = 312;
    std::uint32_t rate = 48000;
    std::uint16_t gain = 0;
    std::uint8_t family = 0;
    std::span<const std::uint8_t> mapping;
    if (head.size() >= 19 && std::equal(head.begin(), head.begin() + 8, "OpusHead")) {
        ch = head[9];
        pre_skip = static_cast<std::uint16_t>(head[10] | head[11] << 8);
        rate = static_cast<std::uint32_t>(head[12]) | static_cast<std::uint32_t>(head[13]) << 8 |
               static_cast<std::uint32_t>(head[14]) << 16 | static_cast<std::uint32_t>(head[15]) << 24;
        gain = static_cast<std::uint16_t>(head[16] | head[17] << 8);
        family = head[18];
        if (family != 0) {
            if (head.size() < static_cast<std::size_t>(21) + ch) throw std::invalid_argument("OpusHead mapping table is short");
            mapping = head.subspan(19, static_cast<std::size_t>(2) + ch);
        }
    } else if (channels > 2) {
        throw std::invalid_argument("Opus with more than 2 channels needs an OpusHead");
    }
    Writer w;
    const auto at = w.begin("Opus");
    audio_entry_head(w, ch, 48000);
    const auto d = w.begin("dOps");
    w.u8(0);  // version
    w.u8(ch);
    w.u16(pre_skip);
    w.u32(rate);
    w.u16(gain);
    w.u8(family);
    w.bytes(mapping);
    w.end(d);
    w.end(at);
    return std::move(w.data());
}

std::vector<std::uint8_t> aac_lc_config(std::uint32_t sample_rate, std::uint16_t channels) {
    static constexpr std::uint32_t kRates[] = {96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350};
    std::uint32_t index = 15;
    for (std::uint32_t i = 0; i < 13; ++i) {
        if (kRates[i] == sample_rate) index = i;
    }
    // 5 bits object type (2 = AAC-LC), 4 bits rate index [, 24 bits rate],
    // 4 bits channel configuration, 3 zero bits.
    std::uint64_t bits = 2;
    unsigned n = 5;
    bits = bits << 4 | index;
    n += 4;
    if (index == 15) {
        bits = bits << 24 | sample_rate;
        n += 24;
    }
    bits = bits << 4 | (channels & 15u);
    n += 4;
    bits <<= 3;
    n += 3;
    const unsigned pad = (8 - n % 8) % 8;
    bits <<= pad;
    n += pad;
    std::vector<std::uint8_t> out(n / 8);
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = static_cast<std::uint8_t>(bits >> (n - 8 * (i + 1)));
    return out;
}

}  // namespace shrinkr::mp4
