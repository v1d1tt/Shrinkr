// MP4 box parser: moov -> tracks -> full sample tables.
#include <algorithm>
#include <cstdio>
#include <functional>

#include "bytes.hpp"
#include "shrinkr/mp4.hpp"

namespace shrinkr::mp4 {
namespace {

using detail::Cursor;
using detail::ParseError;

// Calls fn(type, body) for each child box in `data`.
void for_each_box(std::span<const std::uint8_t> data, const std::function<void(const std::string&, std::span<const std::uint8_t>)>& fn) {
    Cursor c(data);
    while (c.left() >= 8) {
        const std::size_t start = c.pos();
        std::uint64_t size = c.u32();
        const std::string type = c.fourcc();
        if (size == 1) size = c.u64();
        else if (size == 0) size = data.size() - start;  // runs to the end of the parent
        const std::size_t header = c.pos() - start;
        if (size < header || size > data.size() - start) throw ParseError("box " + type + " has a bad size");
        fn(type, data.subspan(start + header, static_cast<std::size_t>(size) - header));
        c = Cursor(data);
        c.skip(start + static_cast<std::size_t>(size));
    }
}

struct Tables {
    std::vector<std::pair<std::uint32_t, std::uint32_t>> stts;  // (count, delta)
    std::vector<std::pair<std::uint32_t, std::int32_t>> ctts;
    std::vector<std::uint32_t> stsc_first, stsc_per;
    std::vector<std::uint32_t> stss;
    std::vector<std::uint32_t> sizes;
    std::uint32_t uniform_size = 0;
    std::uint32_t sample_count = 0;
    bool have_sizes = false, have_stss = false;
    std::vector<std::uint64_t> chunk_offsets;
};

std::uint32_t count_fits(Cursor& c, std::size_t entry_bytes) {
    const std::uint32_t n = c.u32();
    if (static_cast<std::uint64_t>(n) * entry_bytes > c.left()) throw ParseError("table entry count runs past its box");
    return n;
}

void parse_esds(std::span<const std::uint8_t> body, Track& t) {
    Cursor c(body);
    c.skip(4);  // version, flags
    // Descriptors: tag, then a size in 1-4 bytes of 7 bits each.
    auto descriptor = [&](Cursor& d, std::uint8_t& tag) -> std::size_t {
        tag = d.u8();
        std::size_t len = 0;
        for (int i = 0; i < 4; ++i) {
            const std::uint8_t b = d.u8();
            len = (len << 7) | (b & 0x7Fu);
            if (!(b & 0x80u)) break;
        }
        if (len > d.left()) throw ParseError("esds descriptor runs past its box");
        return len;
    };
    std::uint8_t tag = 0;
    std::size_t len = descriptor(c, tag);
    if (tag != 3) return;  // ES_Descriptor
    Cursor es(c.bytes(len));
    es.skip(2);
    const std::uint8_t flags = es.u8();
    if (flags & 0x80u) es.skip(2);              // dependsOn_ES_ID
    if (flags & 0x40u) es.skip(es.u8());        // URL
    if (flags & 0x20u) es.skip(2);              // OCR_ES_ID
    len = descriptor(es, tag);
    if (tag != 4) return;  // DecoderConfigDescriptor
    Cursor dc(es.bytes(len));
    const std::uint8_t oti = dc.u8();
    dc.skip(12);  // stream type, buffer size, max and average bitrate
    if (dc.left() >= 2) {
        len = descriptor(dc, tag);
        if (tag == 5) {  // DecoderSpecificInfo: the AudioSpecificConfig for AAC
            const auto asc = dc.bytes(len);
            t.config.assign(asc.begin(), asc.end());
        }
    }
    char buf[32];
    if (oti == 0x40 && !t.config.empty()) {
        unsigned aot = t.config[0] >> 3u;
        if (aot == 31 && t.config.size() >= 2) aot = 32 + ((t.config[0] & 7u) << 3 | t.config[1] >> 5u);
        std::snprintf(buf, sizeof buf, "mp4a.40.%u", aot);
        t.codec = buf;
    } else if (oti == 0x40 || oti == 0x67) {
        t.codec = oti == 0x40 ? "mp4a.40.2" : "mp4a.67";
    } else if (oti == 0x69 || oti == 0x6B) {
        t.codec = "mp3";
    }
}

void parse_sample_entry(std::span<const std::uint8_t> stsd_body, Track& t) {
    Cursor c(stsd_body);
    c.skip(4);  // version, flags
    if (c.u32() < 1) throw ParseError("stsd has no entries");
    const std::size_t start = c.pos();
    std::uint32_t size = c.u32();
    t.format = c.fourcc();
    if (size < 8 || size > stsd_body.size() - start) throw ParseError("bad sample entry size");
    const auto whole = stsd_body.subspan(start, size);
    t.sample_entry.assign(whole.begin(), whole.end());
    Cursor e(whole.subspan(8));
    e.skip(8);  // reserved, data reference index
    std::span<const std::uint8_t> children;
    if (t.handler == "vide") {
        e.skip(16);
        t.width = e.u16();
        t.height = e.u16();
        e.skip(50);
        children = e.rest();
    } else if (t.handler == "soun") {
        const std::uint16_t version = e.u16();  // QuickTime sound description version
        e.skip(6);
        t.channels = e.u16();
        e.skip(6);
        t.sample_rate = e.u32() >> 16;
        if (version == 1) e.skip(16);
        if (version == 2) e.skip(36);
        children = e.rest();
    } else {
        return;
    }
    std::function<void(const std::string&, std::span<const std::uint8_t>)> visit = [&](const std::string& type, std::span<const std::uint8_t> body) {
        if (type == "avcC") {
            t.config.assign(body.begin(), body.end());
            if (body.size() >= 4) {
                char buf[32];
                std::snprintf(buf, sizeof buf, "%s.%02x%02x%02x", t.format == "avc3" ? "avc3" : "avc1", body[1], body[2], body[3]);
                t.codec = buf;
            }
        } else if (type == "esds") {
            parse_esds(body, t);
        } else if (type == "dOps") {
            t.config.assign(body.begin(), body.end());
            t.codec = "opus";
        } else if (type == "wave") {  // QuickTime wraps esds in a wave box
            for_each_box(body, visit);
        }
    };
    for_each_box(children, visit);
    if (t.format == "Opus") t.sample_rate = 48000;
}

void parse_stbl(std::span<const std::uint8_t> stbl, Track& t, Tables& tb) {
    for_each_box(stbl, [&](const std::string& type, std::span<const std::uint8_t> body) {
        Cursor c(body);
        if (type == "stsd") {
            parse_sample_entry(body, t);
        } else if (type == "stts") {
            c.skip(4);
            const std::uint32_t n = count_fits(c, 8);
            for (std::uint32_t i = 0; i < n; ++i) {
                const std::uint32_t count = c.u32();
                tb.stts.emplace_back(count, c.u32());
            }
        } else if (type == "ctts") {
            c.skip(4);
            const std::uint32_t n = count_fits(c, 8);
            for (std::uint32_t i = 0; i < n; ++i) {
                const std::uint32_t count = c.u32();
                // Signed in version 1; many version 0 writers also store negative values.
                tb.ctts.emplace_back(count, static_cast<std::int32_t>(c.u32()));
            }
        } else if (type == "stss") {
            c.skip(4);
            const std::uint32_t n = count_fits(c, 4);
            tb.have_stss = true;
            for (std::uint32_t i = 0; i < n; ++i) tb.stss.push_back(c.u32());
        } else if (type == "stsz") {
            c.skip(4);
            tb.uniform_size = c.u32();
            tb.sample_count = c.u32();
            tb.have_sizes = true;
            if (tb.uniform_size == 0) {
                if (static_cast<std::uint64_t>(tb.sample_count) * 4 > c.left()) throw ParseError("stsz runs past its box");
                tb.sizes.resize(tb.sample_count);
                for (auto& s : tb.sizes) s = c.u32();
            }
        } else if (type == "stz2") {
            c.skip(7);
            const unsigned field = c.u8();
            tb.sample_count = c.u32();
            tb.have_sizes = true;
            if (field != 4 && field != 8 && field != 16) throw ParseError("stz2 field size must be 4, 8 or 16");
            if ((static_cast<std::uint64_t>(tb.sample_count) * field + 7) / 8 > c.left()) throw ParseError("stz2 runs past its box");
            tb.sizes.resize(tb.sample_count);
            for (std::uint32_t i = 0; i < tb.sample_count; ++i) {
                if (field == 16) tb.sizes[i] = c.u16();
                else if (field == 8) tb.sizes[i] = c.u8();
                else {
                    // Two 4-bit sizes per byte, high nibble first.
                    const std::uint8_t b = c.u8();
                    tb.sizes[i] = b >> 4u;
                    if (++i < tb.sample_count) tb.sizes[i] = b & 15u;
                }
            }
        } else if (type == "stsc") {
            c.skip(4);
            const std::uint32_t n = count_fits(c, 12);
            for (std::uint32_t i = 0; i < n; ++i) {
                tb.stsc_first.push_back(c.u32());
                tb.stsc_per.push_back(c.u32());
                c.skip(4);  // sample description index
            }
        } else if (type == "stco" || type == "co64") {
            c.skip(4);
            const bool wide = type == "co64";
            const std::uint32_t n = count_fits(c, wide ? 8 : 4);
            tb.chunk_offsets.reserve(n);
            for (std::uint32_t i = 0; i < n; ++i) tb.chunk_offsets.push_back(wide ? c.u64() : c.u32());
        }
    });
}

void build_samples(Track& t, const Tables& tb, std::uint64_t file_size, std::size_t max_samples) {
    if (!tb.have_sizes) throw ParseError("track " + std::to_string(t.id) + " has no sample sizes");
    const std::uint32_t n = tb.sample_count;
    if (n > max_samples) throw ParseError("too many samples");
    // With one size for all samples, the count is not backed by a table, so
    // bound it by the file size before the sample table is allocated.
    if (tb.uniform_size != 0 && static_cast<std::uint64_t>(n) * tb.uniform_size > file_size) throw ParseError("samples larger than the file");
    t.samples.resize(n);

    // Times: stts runs give each sample's duration; ctts adds the offset.
    std::size_t i = 0;
    std::int64_t dts = 0;
    for (const auto& [count, delta] : tb.stts) {
        for (std::uint32_t k = 0; k < count && i < n; ++k, ++i) {
            t.samples[i].dts = dts;
            t.samples[i].duration = delta;
            dts += delta;
        }
    }
    if (i < n) throw ParseError("stts covers fewer samples than stsz");
    i = 0;
    for (const auto& [count, offset] : tb.ctts) {
        for (std::uint32_t k = 0; k < count && i < n; ++k, ++i) t.samples[i].cts = t.samples[i].dts + offset;
    }
    for (; i < n; ++i) t.samples[i].cts = t.samples[i].dts;

    if (tb.have_stss) {
        for (const auto s : tb.stss) {
            if (s >= 1 && s <= n) t.samples[s - 1].sync = true;
        }
    } else {
        for (auto& s : t.samples) s.sync = true;
    }

    // Offsets: stsc runs say how many samples each chunk holds; samples in a
    // chunk are stored back to back from the chunk's offset.
    if (tb.stsc_first.empty() && n > 0) throw ParseError("no stsc");
    std::size_t s = 0;
    for (std::size_t e = 0; e < tb.stsc_first.size() && s < n; ++e) {
        const std::uint64_t first = tb.stsc_first[e];
        const std::uint64_t last = e + 1 < tb.stsc_first.size() ? tb.stsc_first[e + 1] : tb.chunk_offsets.size() + 1;
        if (first < 1 || last < first) throw ParseError("stsc chunk numbers are not increasing");
        for (std::uint64_t chunk = first; chunk < last && s < n; ++chunk) {
            if (chunk > tb.chunk_offsets.size()) throw ParseError("stsc refers to a missing chunk");
            std::uint64_t at = tb.chunk_offsets[static_cast<std::size_t>(chunk - 1)];
            for (std::uint32_t k = 0; k < tb.stsc_per[e] && s < n; ++k, ++s) {
                const std::uint32_t size = tb.uniform_size ? tb.uniform_size : tb.sizes[s];
                if (at > file_size || size > file_size - at) throw ParseError("a sample lies outside the file");
                t.samples[s].offset = at;
                t.samples[s].size = size;
                t.mdat_bytes += size;
                at += size;
            }
        }
    }
    if (s < n) throw ParseError("chunks hold fewer samples than stsz");
    if (t.duration == 0) t.duration = static_cast<std::uint64_t>(dts);
}

Track parse_trak(std::span<const std::uint8_t> trak, std::uint64_t file_size, std::size_t max_samples) {
    Track t;
    Tables tb;
    std::span<const std::uint8_t> stbl;
    for_each_box(trak, [&](const std::string& type, std::span<const std::uint8_t> body) {
        Cursor c(body);
        if (type == "tkhd") {
            const std::uint8_t version = c.u8();
            c.skip(3);
            c.skip(version == 1 ? 16 : 8);
            t.id = c.u32();
            c.skip(4 + (version == 1 ? 8 : 4) + 8 + 8);
            for (auto& m : t.matrix) m = static_cast<std::int32_t>(c.u32());
        } else if (type == "edts") {
            for_each_box(body, [&](const std::string& et, std::span<const std::uint8_t> eb) {
                if (et != "elst") return;
                Cursor e(eb);
                const std::uint8_t version = e.u8();
                e.skip(3);
                const std::uint32_t n = e.u32();
                for (std::uint32_t k = 0; k < n; ++k) {
                    e.skip(version == 1 ? 8 : 4);  // segment duration
                    const std::int64_t mt = version == 1 ? static_cast<std::int64_t>(e.u64()) : static_cast<std::int32_t>(e.u32());
                    e.skip(4);  // rate
                    if (mt >= 0) {  // -1 = an empty edit (a delay)
                        t.edit_media_time = mt;
                        break;
                    }
                }
            });
        } else if (type == "mdia") {
            for_each_box(body, [&](const std::string& mt, std::span<const std::uint8_t> mb) {
                Cursor m(mb);
                if (mt == "mdhd") {
                    const std::uint8_t version = m.u8();
                    m.skip(3 + (version == 1 ? 16 : 8));
                    t.timescale = m.u32();
                    t.duration = version == 1 ? m.u64() : m.u32();
                } else if (mt == "hdlr") {
                    m.skip(8);
                    t.handler = m.fourcc();
                } else if (mt == "minf") {
                    for_each_box(mb, [&](const std::string& it, std::span<const std::uint8_t> ib) {
                        if (it == "stbl") stbl = ib;
                    });
                }
            });
        }
    });
    if (t.timescale == 0) throw ParseError("track has no timescale");
    parse_stbl(stbl, t, tb);  // after hdlr: the sample entry layout depends on the handler
    build_samples(t, tb, file_size, max_samples);
    return t;
}

}  // namespace

std::vector<std::uint8_t> aac_config_from_description(std::span<const std::uint8_t> d) {
    // A real AudioSpecificConfig starts with the object type (AAC-LC: 0x10-0x17).
    // 0x03 is the ES_Descriptor tag: the whole esds body without its 4 bytes
    // of version and flags. Safari 27's AAC encoder gives that (2026-12-02).
    const bool descriptor = !d.empty() && d[0] == 0x03;
    const bool full_box = d.size() > 4 && d[0] == 0 && d[1] == 0 && d[2] == 0 && d[3] == 0 && d[4] == 0x03;
    if (!descriptor && !full_box) return {d.begin(), d.end()};
    std::vector<std::uint8_t> body;
    if (descriptor) body.assign(4, 0);
    body.insert(body.end(), d.begin(), d.end());
    Track t;
    try {
        parse_esds(body, t);
    } catch (const ParseError&) {
        return {};
    }
    return t.config;
}

BoxHeader read_box_header(std::span<const std::uint8_t> head, std::uint64_t offset, std::uint64_t file_size) {
    BoxHeader h;
    try {
        Cursor c(head);
        std::uint64_t size = c.u32();
        h.type = c.fourcc();
        if (size == 1) size = c.u64();
        else if (size == 0) size = file_size - offset;
        h.header_size = static_cast<std::uint32_t>(c.pos());
        if (size < h.header_size || offset > file_size || size > file_size - offset) throw ParseError("box " + h.type + " runs past the end of the file");
        h.size = size;
        h.ok = true;
    } catch (const ParseError& e) {
        h.ok = false;
        h.error = e.what();
    }
    return h;
}

OutTrack to_out_track(const Track& t) {
    OutTrack o;
    o.handler = t.handler;
    o.timescale = t.timescale;
    o.sample_entry = t.sample_entry;
    o.width = t.width;
    o.height = t.height;
    o.matrix = t.matrix;
    o.edit_media_time = t.edit_media_time;
    o.samples.reserve(t.samples.size());
    for (const auto& s : t.samples) o.samples.push_back({s.size, s.dts, s.cts, s.duration, s.sync});
    return o;
}

Movie parse_moov(std::span<const std::uint8_t> moov, std::uint64_t file_size, std::size_t max_samples) {
    Movie m;
    try {
        Cursor c(moov);
        std::uint64_t size = c.u32();
        if (c.fourcc() != "moov") throw ParseError("not a moov box");
        if (size == 1) size = c.u64();
        if (size != moov.size() && size != 0) throw ParseError("moov size does not match");
        for_each_box(c.rest(), [&](const std::string& type, std::span<const std::uint8_t> body) {
            Cursor b(body);
            if (type == "mvhd") {
                const std::uint8_t version = b.u8();
                b.skip(3 + (version == 1 ? 16 : 8));
                m.timescale = b.u32();
                m.duration = version == 1 ? b.u64() : b.u32();
            } else if (type == "mvex") {
                throw ParseError("fragmented MP4 is not supported");
            } else if (type == "trak") {
                m.tracks.push_back(parse_trak(body, file_size, max_samples));
            }
        });
        if (m.timescale == 0) throw ParseError("no mvhd");
        m.ok = true;
    } catch (const ParseError& e) {
        m.ok = false;
        m.error = e.what();
        m.tracks.clear();
    }
    return m;
}

}  // namespace shrinkr::mp4
