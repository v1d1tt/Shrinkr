// MP4: box headers, the muxer (fast start, tables, co64) and the parser,
// checked against each other and against hand-built boxes.
#include "shrinkr/mp4.hpp"

#include <gtest/gtest.h>

#include <cstring>

#include "mp4/bytes.hpp"

namespace {

namespace mp4 = shrinkr::mp4;
using Bytes = std::vector<std::uint8_t>;

TEST(Mp4Box, ReadsNormalLargeAndToEndSizes) {
    const Bytes normal = {0, 0, 0, 16, 'f', 't', 'y', 'p'};
    auto h = mp4::read_box_header(normal, 0, 100);
    ASSERT_TRUE(h.ok);
    EXPECT_EQ(h.type, "ftyp");
    EXPECT_EQ(h.size, 16u);
    EXPECT_EQ(h.header_size, 8u);

    const Bytes large = {0, 0, 0, 1, 'm', 'd', 'a', 't', 0, 0, 0, 1, 0, 0, 0, 0};  // 2^32 bytes
    h = mp4::read_box_header(large, 8, (std::uint64_t{1} << 32) + 8);
    ASSERT_TRUE(h.ok);
    EXPECT_EQ(h.size, std::uint64_t{1} << 32);
    EXPECT_EQ(h.header_size, 16u);

    const Bytes to_end = {0, 0, 0, 0, 'm', 'd', 'a', 't'};
    h = mp4::read_box_header(to_end, 40, 1000);
    ASSERT_TRUE(h.ok);
    EXPECT_EQ(h.size, 960u);

    EXPECT_FALSE(mp4::read_box_header(normal, 90, 100).ok);              // runs past the end
    EXPECT_FALSE(mp4::read_box_header(Bytes{0, 0, 0, 4, 'a', 'b', 'c', 'd'}, 0, 100).ok);  // smaller than its header
    EXPECT_FALSE(mp4::read_box_header(Bytes{0, 0}, 0, 100).ok);
}

// A video track with B-frame style reordering (cts != dts) and an audio
// track, with sample bytes that name their track and index.
std::vector<mp4::OutTrack> sample_tracks() {
    mp4::OutTrack v;
    v.handler = "vide";
    v.timescale = 15360;
    v.width = 320;
    v.height = 240;
    const Bytes avcc = {1, 0x64, 0, 0x1f, 0xff, 0xe1, 0, 4, 0x67, 0x64, 0, 0x1f, 1, 0, 4, 0x68, 0xee, 0x3c, 0x80};
    v.sample_entry = mp4::avc1_entry(320, 240, avcc);
    // Decode order I P B B ... presentation order I B B P.
    static constexpr int kPresent[] = {0, 3, 1, 2};
    for (std::uint32_t i = 0; i < 90; ++i) {
        const std::int64_t dts = static_cast<std::int64_t>(i) * 512;
        const std::int64_t cts = (static_cast<std::int64_t>(i / 4) * 4 + kPresent[i % 4]) * 512 + 1024;
        v.samples.push_back({100 + i * 7 % 50, dts, cts, 512, i % 30 == 0});
    }
    v.edit_media_time = 1024;

    mp4::OutTrack a;
    a.handler = "soun";
    a.timescale = 48000;
    a.sample_entry = mp4::mp4a_entry(2, 48000, mp4::aac_lc_config(48000, 2), 128000);
    for (std::uint32_t i = 0; i < 140; ++i) a.samples.push_back({200 + i % 3, static_cast<std::int64_t>(i) * 1024, static_cast<std::int64_t>(i) * 1024, 1024, true});
    return {v, a};
}

Bytes sample_bytes(std::uint32_t track, std::uint32_t index, std::uint32_t size) {
    Bytes b(size);
    for (std::uint32_t k = 0; k < size; ++k) b[k] = static_cast<std::uint8_t>(track * 101 + index * 7 + k);
    return b;
}

Bytes build_file(const std::vector<mp4::OutTrack>& tracks, const mp4::MuxResult& r) {
    Bytes f = r.head;
    for (const auto& [t, i] : r.order) {
        const auto b = sample_bytes(t, i, tracks[t].samples[i].size);
        f.insert(f.end(), b.begin(), b.end());
    }
    return f;
}

std::vector<std::pair<std::string, std::uint64_t>> top_level(const Bytes& f) {
    std::vector<std::pair<std::string, std::uint64_t>> boxes;
    for (std::uint64_t at = 0; at < f.size();) {
        const auto h = mp4::read_box_header(std::span(f).subspan(static_cast<std::size_t>(at), std::min<std::size_t>(16, f.size() - static_cast<std::size_t>(at))), at, f.size());
        EXPECT_TRUE(h.ok) << h.error;
        if (!h.ok) break;
        boxes.emplace_back(h.type, at);
        at += h.size;
    }
    return boxes;
}

TEST(Mp4Mux, FastStartFileParsesBackToTheSameSamples) {
    const auto tracks = sample_tracks();
    const auto r = mp4::mux(tracks, false);
    const Bytes f = build_file(tracks, r);
    ASSERT_EQ(f.size(), r.total_size);

    const auto boxes = top_level(f);
    ASSERT_EQ(boxes.size(), 3u);
    EXPECT_EQ(boxes[0].first, "ftyp");
    EXPECT_EQ(boxes[1].first, "moov");  // before mdat: fast start
    EXPECT_EQ(boxes[2].first, "mdat");

    const auto moov_h = mp4::read_box_header(std::span(f).subspan(static_cast<std::size_t>(boxes[1].second), 16), boxes[1].second, f.size());
    const auto m = mp4::parse_moov(std::span(f).subspan(static_cast<std::size_t>(boxes[1].second), static_cast<std::size_t>(moov_h.size)), f.size());
    ASSERT_TRUE(m.ok) << m.error;
    ASSERT_EQ(m.tracks.size(), 2u);
    for (std::uint32_t t = 0; t < 2; ++t) {
        const auto& got = m.tracks[t];
        const auto& want = tracks[t];
        ASSERT_EQ(got.samples.size(), want.samples.size());
        EXPECT_EQ(got.timescale, want.timescale);
        EXPECT_EQ(got.sample_entry, want.sample_entry);
        for (std::uint32_t i = 0; i < want.samples.size(); ++i) {
            const auto& s = got.samples[i];
            EXPECT_EQ(s.size, want.samples[i].size);
            EXPECT_EQ(s.dts, want.samples[i].dts);
            EXPECT_EQ(s.cts, want.samples[i].cts);
            EXPECT_EQ(s.sync, want.samples[i].sync);
            // The offset points at this sample's own bytes.
            EXPECT_EQ(Bytes(f.begin() + static_cast<std::ptrdiff_t>(s.offset), f.begin() + static_cast<std::ptrdiff_t>(s.offset + s.size)), sample_bytes(t, i, s.size));
        }
    }
    EXPECT_EQ(m.tracks[0].codec, "avc1.64001f");
    EXPECT_EQ(m.tracks[0].width, 320);
    EXPECT_EQ(m.tracks[0].edit_media_time, 1024);
    EXPECT_EQ(m.tracks[1].codec, "mp4a.40.2");
    EXPECT_EQ(m.tracks[1].channels, 2);
    EXPECT_EQ(m.tracks[1].sample_rate, 48000u);
    EXPECT_EQ(m.tracks[1].config, mp4::aac_lc_config(48000, 2));
}

TEST(Mp4Mux, InterleavesTracksInHalfSecondChunks) {
    const auto tracks = sample_tracks();
    const auto r = mp4::mux(tracks, false);
    // Both tracks start at time 0, and neither runs for more than a chunk
    // before the other one gets a turn.
    std::uint32_t run = 0, longest = 0, last = 9;
    for (const auto& [t, i] : r.order) {
        run = t == last ? run + 1 : 1;
        last = t;
        longest = std::max(longest, run);
    }
    EXPECT_LE(longest, 24u);  // 0.5 s of audio is 24 frames of 1024
    EXPECT_EQ(r.order.size(), 230u);
}

TEST(Mp4Mux, UsesCo64AndLargeMdatPast4GB) {
    mp4::OutTrack a;
    a.handler = "soun";
    a.timescale = 1000;
    a.sample_entry = mp4::mp4a_entry(1, 8000, mp4::aac_lc_config(8000, 1), 8000);
    for (int i = 0; i < 6; ++i) a.samples.push_back({1u << 30, i * 1000, i * 1000, 1000, true});  // 6 GB
    const auto r = mp4::mux({a}, true);
    EXPECT_GT(r.total_size, std::uint64_t{6} << 30);
    const Bytes& h = r.head;
    const auto co64 = std::search(h.begin(), h.end(), std::begin("co64"), std::end("co64") - 1);
    EXPECT_NE(co64, h.end());
    // mdat uses the 64-bit size form.
    const std::size_t mdat_at = h.size() - 16;
    EXPECT_EQ(std::memcmp(h.data() + mdat_at, "\0\0\0\1mdat", 8), 0);

    // Parse the moov alone: offsets must point past 4 GB correctly.
    const std::size_t ftyp = h[3];
    const auto m = mp4::parse_moov(std::span(h).subspan(ftyp, mdat_at - ftyp), r.total_size);
    ASSERT_TRUE(m.ok) << m.error;
    for (std::size_t i = 0; i < 6; ++i) EXPECT_EQ(m.tracks[0].samples[i].offset, h.size() + i * (std::uint64_t{1} << 30));
}

TEST(Mp4Mux, AudioOnlyIsBrandedM4a) {
    auto tracks = sample_tracks();
    tracks.erase(tracks.begin());
    const auto r = mp4::mux(tracks, true);
    EXPECT_EQ(std::string(r.head.begin() + 8, r.head.begin() + 12), "M4A ");
}

TEST(Mp4Entry, AacConfigBits) {
    EXPECT_EQ(mp4::aac_lc_config(44100, 2), (Bytes{0x12, 0x10}));
    EXPECT_EQ(mp4::aac_lc_config(48000, 2), (Bytes{0x11, 0x90}));
    EXPECT_EQ(mp4::aac_lc_config(48000, 1), (Bytes{0x11, 0x88}));
    // A rate with no index: escape 15, then 24 bits of rate.
    EXPECT_EQ(mp4::aac_lc_config(37800, 1).size(), 5u);
}

TEST(Mp4Entry, AacConfigFromSafarisEsDescriptor) {
    // The description Safari 27's AudioEncoder gave for AAC-LC 44.1 kHz
    // stereo (copied from a real M4A made in Safari, 2026-12-02): a whole
    // ES_Descriptor, with the config 12 10 inside it.
    const Bytes safari = {0x03, 0x80, 0x80, 0x80, 0x22, 0x00, 0x00, 0x00, 0x04, 0x80, 0x80, 0x80, 0x14, 0x40, 0x14, 0x00, 0x18, 0x00, 0x00,
                          0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x80, 0x80, 0x80, 0x02, 0x12, 0x10, 0x06, 0x80, 0x80, 0x80, 0x01, 0x02};
    EXPECT_EQ(mp4::aac_config_from_description(safari), (Bytes{0x12, 0x10}));
    // The same with the esds version and flags in front.
    Bytes full = {0, 0, 0, 0};
    full.insert(full.end(), safari.begin(), safari.end());
    EXPECT_EQ(mp4::aac_config_from_description(full), (Bytes{0x12, 0x10}));
    // A real config (Chrome gives this) stays as it is; a cut descriptor gives nothing.
    EXPECT_EQ(mp4::aac_config_from_description(Bytes{0x12, 0x10}), (Bytes{0x12, 0x10}));
    EXPECT_TRUE(mp4::aac_config_from_description(std::span(safari).first(12)).empty());
    EXPECT_TRUE(mp4::aac_config_from_description(Bytes{}).empty());
}

TEST(Mp4Entry, OpusHeadBecomesDOps) {
    const Bytes head = {'O', 'p', 'u', 's', 'H', 'e', 'a', 'd', 1, 2, 0x38, 0x01, 0x80, 0xBB, 0, 0, 0, 0, 0};
    const Bytes e = mp4::opus_entry(2, head);
    EXPECT_EQ(std::string(e.begin() + 4, e.begin() + 8), "Opus");
    const auto d = std::search(e.begin(), e.end(), std::begin("dOps"), std::end("dOps") - 1);
    ASSERT_NE(d, e.end());
    // version 0, 2 channels, pre-skip 312 and rate 48000 now big-endian, gain 0, family 0
    EXPECT_EQ(Bytes(d + 4, e.end()), (Bytes{0, 2, 0x01, 0x38, 0, 0, 0xBB, 0x80, 0, 0, 0}));
}

// ---- Hand-built moov: tables the muxer never writes ----------------------------------

TEST(Mp4Parse, ReadsStz2StscRunsAndCo64) {
    using shrinkr::mp4::detail::Writer;
    Writer w;
    const auto moov = w.begin("moov");
    auto at = w.begin_full("mvhd", 0, 0);
    w.zeros(8);
    w.u32(1000);
    w.u32(0);
    w.zeros(80);
    w.end(at);
    const auto trak = w.begin("trak");
    const auto mdia = w.begin("mdia");
    at = w.begin_full("mdhd", 0, 0);
    w.zeros(8);
    w.u32(8000);
    w.u32(0);
    w.zeros(4);
    w.end(at);
    at = w.begin_full("hdlr", 0, 0);
    w.u32(0);
    w.fourcc("soun");
    w.zeros(13);
    w.end(at);
    const auto minf = w.begin("minf");
    const auto stbl = w.begin("stbl");
    at = w.begin_full("stsd", 0, 0);
    w.u32(1);
    w.bytes(mp4::mp4a_entry(1, 8000, mp4::aac_lc_config(8000, 1), 8000));
    w.end(at);
    at = w.begin_full("stts", 0, 0);
    w.u32(1);
    w.u32(5);
    w.u32(1024);
    w.end(at);
    at = w.begin_full("stz2", 0, 0);  // 4-bit sizes: 1 2 3 4 5
    w.u24(0);
    w.u8(4);
    w.u32(5);
    w.u8(0x12);
    w.u8(0x34);
    w.u8(0x50);
    w.end(at);
    at = w.begin_full("stsc", 0, 0);  // chunk 1: 2 samples; chunks 2-3: 1 and then 2... as runs
    w.u32(2);
    w.u32(1);
    w.u32(2);
    w.u32(1);
    w.u32(2);
    w.u32(3);
    w.u32(1);
    w.end(at);
    at = w.begin_full("co64", 0, 0);
    w.u32(2);
    w.u64(1000);
    w.u64(5000);
    w.end(at);
    w.end(stbl);
    w.end(minf);
    w.end(mdia);
    w.end(trak);
    w.end(moov);

    const auto m = mp4::parse_moov(w.data(), 10'000);
    ASSERT_TRUE(m.ok) << m.error;
    const auto& s = m.tracks.at(0).samples;
    ASSERT_EQ(s.size(), 5u);
    EXPECT_EQ(s[0].offset, 1000u);
    EXPECT_EQ(s[1].offset, 1001u);  // after sample 0 (1 byte)
    EXPECT_EQ(s[2].offset, 5000u);  // chunk 2 holds the other 3
    EXPECT_EQ(s[3].offset, 5003u);
    EXPECT_EQ(s[4].offset, 5007u);
    EXPECT_EQ(s[4].size, 5u);
    EXPECT_EQ(s[4].dts, 4096);
    EXPECT_EQ(m.tracks[0].codec, "mp4a.40.2");
}

TEST(Mp4Parse, RejectsFragmentedAndDamagedFiles) {
    using shrinkr::mp4::detail::Writer;
    Writer w;
    const auto moov = w.begin("moov");
    w.end(w.begin("mvex"));
    w.end(moov);
    auto m = mp4::parse_moov(w.data(), 100);
    EXPECT_FALSE(m.ok);
    EXPECT_NE(m.error.find("fragmented"), std::string::npos);

    // A muxed file whose moov is cut short or claims samples outside the file.
    const auto tracks = sample_tracks();
    const auto r = mp4::mux(tracks, false);
    const std::size_t ftyp = r.head[3];
    const auto moov_span = std::span(r.head).subspan(ftyp, r.head.size() - 8 - ftyp);
    EXPECT_TRUE(mp4::parse_moov(moov_span, r.total_size).ok);
    EXPECT_FALSE(mp4::parse_moov(moov_span.first(moov_span.size() - 30), r.total_size).ok);
    EXPECT_FALSE(mp4::parse_moov(moov_span, r.total_size - 1000).ok);  // the file is "shorter" than its samples
}

}  // namespace
