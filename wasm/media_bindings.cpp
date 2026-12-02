// C interface for audio and video: FLAC encode and verify, the MP4 box
// parser and the fast-start muxer. EMSCRIPTEN_KEEPALIVE exports each
// function, so the export list in CMakeLists.txt stays as it is.
//
// 64-bit values (file offsets, sizes) cross as doubles: exact up to 2^53,
// and JavaScript numbers need no BigInt then.
#include <emscripten/emscripten.h>

#include <cstdint>
#include <cstdio>
#include <new>
#include <string>
#include <vector>

#include "shrinkr/flac.hpp"
#include "shrinkr/md5.hpp"
#include "shrinkr/mp4.hpp"

namespace {

namespace flac = shrinkr::flac;
namespace mp4 = shrinkr::mp4;

// A result with bytes or an error text.
struct Result {
    bool ok = false;
    std::string error;
    std::vector<std::uint8_t> data;
    std::string text;  // JSON or a note
};

Result* fail(Result* r, const char* what) {
    r->ok = false;
    r->error = what;
    r->data.clear();
    return r;
}

std::string json_string(const std::string& s) {
    std::string out = "\"";
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        if (c == '"' || c == '\\') {
            out += '\\';
            out += ch;
        } else if (c < 0x20 || c >= 0x7F) {
            char buf[8];
            std::snprintf(buf, sizeof buf, "\\u%04x", c);
            out += buf;
        } else {
            out += ch;
        }
    }
    return out + "\"";
}

std::string json_bytes(const std::vector<std::uint8_t>& b) {
    std::string out = "[";
    for (std::size_t i = 0; i < b.size(); ++i) {
        if (i) out += ',';
        out += std::to_string(b[i]);
    }
    return out + "]";
}

struct FlacJob {
    flac::WavInfo wav;
    flac::Encoder* enc = nullptr;
    std::vector<std::uint8_t> out;
    std::array<std::uint8_t, flac::kHeaderSize> header{};
    ~FlacJob() { delete enc; }
};

struct MuxJob {
    std::vector<mp4::OutTrack> tracks;
    mp4::MuxResult result;
    std::string error;
};

}  // namespace

extern "C" {

// ---- Results ----------------------------------------------------------------

EMSCRIPTEN_KEEPALIVE int sh_mres_ok(Result* r) { return r->ok ? 1 : 0; }
EMSCRIPTEN_KEEPALIVE const std::uint8_t* sh_mres_ptr(Result* r) { return r->data.data(); }
EMSCRIPTEN_KEEPALIVE std::size_t sh_mres_len(Result* r) { return r->data.size(); }
EMSCRIPTEN_KEEPALIVE const char* sh_mres_error(Result* r) { return r->error.c_str(); }
EMSCRIPTEN_KEEPALIVE const char* sh_mres_text(Result* r) { return r->text.c_str(); }
EMSCRIPTEN_KEEPALIVE void sh_mres_free(Result* r) { delete r; }

// ---- FLAC -------------------------------------------------------------------------

// `head`: the start of the WAV file (enough to reach the data chunk).
// Returns a job; check sh_flac_error() for "" before use.
EMSCRIPTEN_KEEPALIVE FlacJob* sh_flac_create(const std::uint8_t* head, std::size_t len, double file_size) {
    auto* j = new (std::nothrow) FlacJob();
    if (!j) return nullptr;
    j->wav = flac::parse_wav({head, len}, static_cast<std::uint64_t>(file_size));
    if (j->wav.ok) {
        try {
            j->enc = new flac::Encoder(j->wav.sample_rate, j->wav.channels, j->wav.bits_per_sample);
        } catch (const std::exception& e) {
            j->wav.ok = false;
            j->wav.error = e.what();
        }
    }
    return j;
}
EMSCRIPTEN_KEEPALIVE const char* sh_flac_error(FlacJob* j) { return j->wav.ok ? "" : j->wav.error.c_str(); }
EMSCRIPTEN_KEEPALIVE double sh_flac_data_offset(FlacJob* j) { return static_cast<double>(j->wav.data_offset); }
EMSCRIPTEN_KEEPALIVE double sh_flac_data_size(FlacJob* j) { return static_cast<double>(j->wav.data_size); }
EMSCRIPTEN_KEEPALIVE unsigned sh_flac_rate(FlacJob* j) { return j->wav.sample_rate; }
EMSCRIPTEN_KEEPALIVE unsigned sh_flac_channels(FlacJob* j) { return j->wav.channels; }
EMSCRIPTEN_KEEPALIVE unsigned sh_flac_bits(FlacJob* j) { return j->wav.bits_per_sample; }

EMSCRIPTEN_KEEPALIVE int sh_flac_update(FlacJob* j, const std::uint8_t* pcm, std::size_t len) {
    try {
        j->enc->update_pcm({pcm, len}, j->out);
        return 0;
    } catch (...) {
        return 1;
    }
}
EMSCRIPTEN_KEEPALIVE int sh_flac_finish(FlacJob* j) {
    try {
        j->enc->finish(j->out);
        j->header = j->enc->header();
        return 0;
    } catch (...) {
        return 1;
    }
}
EMSCRIPTEN_KEEPALIVE const std::uint8_t* sh_flac_out_ptr(FlacJob* j) { return j->out.data(); }
EMSCRIPTEN_KEEPALIVE std::size_t sh_flac_out_len(FlacJob* j) { return j->out.size(); }
EMSCRIPTEN_KEEPALIVE void sh_flac_out_clear(FlacJob* j) { j->out.clear(); }
// The final 42-byte header, to write over the placeholder at the start.
EMSCRIPTEN_KEEPALIVE const std::uint8_t* sh_flac_header(FlacJob* j) { return j->header.data(); }
// 0 frames, 1-4 stereo modes (independent, L/S, R/S, M/S), 5-8 subframe
// kinds (constant, verbatim, fixed, LPC).
EMSCRIPTEN_KEEPALIVE double sh_flac_stat(FlacJob* j, int i) {
    const auto& s = j->enc->stats();
    if (i == 0) return static_cast<double>(s.frames);
    if (i >= 1 && i <= 4) return static_cast<double>(s.stereo[static_cast<std::size_t>(i - 1)]);
    if (i >= 5 && i <= 8) return static_cast<double>(s.subframes[static_cast<std::size_t>(i - 5)]);
    return 0;
}
EMSCRIPTEN_KEEPALIVE void sh_flac_destroy(FlacJob* j) { delete j; }

// Decode a FLAC with our decoder. data = the samples as FLAC's MD5 sees
// them; text = JSON {md5, md5Checked, rate, channels, bits, samples}.
EMSCRIPTEN_KEEPALIVE Result* sh_flac_decode(const std::uint8_t* file, std::size_t len, double max_pcm) {
    auto* r = new (std::nothrow) Result();
    if (!r) return nullptr;
    try {
        auto d = flac::decode({file, len}, static_cast<std::size_t>(max_pcm));
        if (!d.ok) return fail(r, d.error.c_str());
        r->ok = true;
        r->text = "{\"md5\":" + json_string(shrinkr::to_hex(d.info.md5)) + ",\"md5Checked\":" + (d.md5_checked ? "true" : "false") +
                  ",\"rate\":" + std::to_string(d.info.sample_rate) + ",\"channels\":" + std::to_string(d.info.channels) +
                  ",\"bits\":" + std::to_string(d.info.bits_per_sample) + ",\"samples\":" + std::to_string(d.info.total_samples) + "}";
        r->data = std::move(d.pcm);
    } catch (const std::bad_alloc&) {
        return fail(r, "out of memory");
    }
    return r;
}

// The samples of a whole WAV file in FLAC's MD5 byte form, to compare with
// a decoded FLAC.
EMSCRIPTEN_KEEPALIVE Result* sh_wav_samples(const std::uint8_t* file, std::size_t len) {
    auto* r = new (std::nothrow) Result();
    if (!r) return nullptr;
    const auto w = flac::parse_wav({file, len}, len);
    if (!w.ok) return fail(r, w.error.c_str());
    try {
        r->data = flac::wav_pcm_to_md5_bytes({file + w.data_offset, static_cast<std::size_t>(w.data_size)}, w.bits_per_sample);
        r->ok = true;
    } catch (const std::bad_alloc&) {
        return fail(r, "out of memory");
    }
    return r;
}

// ---- MP4 reading --------------------------------------------------------------------

// JSON {ok, error, type, size, headerSize} for 16 bytes read at `offset`.
EMSCRIPTEN_KEEPALIVE Result* sh_mp4_box(const std::uint8_t* head, std::size_t len, double offset, double file_size) {
    auto* r = new (std::nothrow) Result();
    if (!r) return nullptr;
    const auto h = mp4::read_box_header({head, len}, static_cast<std::uint64_t>(offset), static_cast<std::uint64_t>(file_size));
    r->ok = h.ok;
    r->error = h.error;
    r->text = "{\"type\":" + json_string(h.type) + ",\"size\":" + std::to_string(h.size) + ",\"headerSize\":" + std::to_string(h.header_size) + "}";
    return r;
}

EMSCRIPTEN_KEEPALIVE mp4::Movie* sh_mp4_parse(const std::uint8_t* moov, std::size_t len, double file_size) {
    auto* m = new (std::nothrow) mp4::Movie();
    if (!m) return nullptr;
    try {
        *m = mp4::parse_moov({moov, len}, static_cast<std::uint64_t>(file_size));
    } catch (const std::bad_alloc&) {
        m->ok = false;
        m->error = "out of memory";
        m->tracks.clear();
    }
    return m;
}
EMSCRIPTEN_KEEPALIVE int sh_mp4_ok(mp4::Movie* m) { return m->ok ? 1 : 0; }
EMSCRIPTEN_KEEPALIVE const char* sh_mp4_error(mp4::Movie* m) { return m->error.c_str(); }

// JSON with each track's fields, without the samples.
EMSCRIPTEN_KEEPALIVE Result* sh_mp4_tracks(mp4::Movie* m) {
    auto* r = new (std::nothrow) Result();
    if (!r) return nullptr;
    std::string s = "[";
    for (std::size_t i = 0; i < m->tracks.size(); ++i) {
        const auto& t = m->tracks[i];
        if (i) s += ',';
        s += "{\"id\":" + std::to_string(t.id) + ",\"handler\":" + json_string(t.handler) + ",\"format\":" + json_string(t.format) +
             ",\"codec\":" + json_string(t.codec) + ",\"timescale\":" + std::to_string(t.timescale) + ",\"duration\":" + std::to_string(t.duration) +
             ",\"width\":" + std::to_string(t.width) + ",\"height\":" + std::to_string(t.height) + ",\"channels\":" + std::to_string(t.channels) +
             ",\"sampleRate\":" + std::to_string(t.sample_rate) + ",\"editMediaTime\":" + std::to_string(t.edit_media_time) +
             ",\"samples\":" + std::to_string(t.samples.size()) + ",\"bytes\":" + std::to_string(t.mdat_bytes) + ",\"config\":" + json_bytes(t.config) +
             ",\"matrix\":[";
        for (std::size_t k = 0; k < 9; ++k) s += (k ? "," : "") + std::to_string(t.matrix[k]);
        s += "]}";
    }
    r->text = s + "]";
    r->ok = true;
    return r;
}

// Track `ti`'s samples as 6 doubles each: offset, size, dts, cts, duration, sync.
EMSCRIPTEN_KEEPALIVE Result* sh_mp4_samples(mp4::Movie* m, unsigned ti) {
    auto* r = new (std::nothrow) Result();
    if (!r) return nullptr;
    if (ti >= m->tracks.size()) return fail(r, "no such track");
    try {
        const auto& ss = m->tracks[ti].samples;
        r->data.resize(ss.size() * 6 * sizeof(double));
        auto* d = reinterpret_cast<double*>(r->data.data());
        for (const auto& s : ss) {
            *d++ = static_cast<double>(s.offset);
            *d++ = s.size;
            *d++ = static_cast<double>(s.dts);
            *d++ = static_cast<double>(s.cts);
            *d++ = s.duration;
            *d++ = s.sync ? 1 : 0;
        }
        r->ok = true;
    } catch (const std::bad_alloc&) {
        return fail(r, "out of memory");
    }
    return r;
}
EMSCRIPTEN_KEEPALIVE void sh_mp4_free(mp4::Movie* m) { delete m; }

// ---- MP4 writing --------------------------------------------------------------------

EMSCRIPTEN_KEEPALIVE MuxJob* sh_mux_create() { return new (std::nothrow) MuxJob(); }

// A track copied unchanged from a parsed movie (remux).
EMSCRIPTEN_KEEPALIVE int sh_mux_copy_track(MuxJob* j, mp4::Movie* m, unsigned ti) {
    if (ti >= m->tracks.size()) return -1;
    try {
        j->tracks.push_back(mp4::to_out_track(m->tracks[ti]));
    } catch (...) {
        return -1;
    }
    return static_cast<int>(j->tracks.size() - 1);
}

// A new track. handler: "vide" or "soun". entry: a whole sample entry box.
EMSCRIPTEN_KEEPALIVE int sh_mux_add_track(MuxJob* j, const char* handler, unsigned timescale, unsigned width, unsigned height,
                                          double edit_media_time, const std::uint8_t* entry, std::size_t entry_len, const std::int32_t* matrix) {
    try {
        mp4::OutTrack t;
        t.handler = std::string(handler, 4);
        t.timescale = timescale;
        t.width = static_cast<std::uint16_t>(width);
        t.height = static_cast<std::uint16_t>(height);
        t.edit_media_time = static_cast<std::int64_t>(edit_media_time);
        t.sample_entry.assign(entry, entry + entry_len);
        if (matrix) std::copy(matrix, matrix + 9, t.matrix.begin());
        j->tracks.push_back(std::move(t));
    } catch (...) {
        return -1;
    }
    return static_cast<int>(j->tracks.size() - 1);
}

// Samples as 5 doubles each: size, dts, cts, duration, sync.
EMSCRIPTEN_KEEPALIVE int sh_mux_add_samples(MuxJob* j, unsigned ti, const double* d, std::size_t count) {
    if (ti >= j->tracks.size()) return 1;
    try {
        auto& ss = j->tracks[ti].samples;
        for (std::size_t i = 0; i < count; ++i, d += 5) {
            ss.push_back({static_cast<std::uint32_t>(d[0]), static_cast<std::int64_t>(d[1]), static_cast<std::int64_t>(d[2]),
                          static_cast<std::uint32_t>(d[3]), d[4] != 0});
        }
    } catch (...) {
        return 1;
    }
    return 0;
}

EMSCRIPTEN_KEEPALIVE int sh_mux_run(MuxJob* j, int audio_only) {
    try {
        j->result = mp4::mux(j->tracks, audio_only != 0);
        return 0;
    } catch (const std::exception& e) {
        j->error = e.what();
        return 1;
    }
}
EMSCRIPTEN_KEEPALIVE const char* sh_mux_error(MuxJob* j) { return j->error.c_str(); }
EMSCRIPTEN_KEEPALIVE const std::uint8_t* sh_mux_head_ptr(MuxJob* j) { return j->result.head.data(); }
EMSCRIPTEN_KEEPALIVE std::size_t sh_mux_head_len(MuxJob* j) { return j->result.head.size(); }
// The mdat order as pairs of uint32: track, sample.
EMSCRIPTEN_KEEPALIVE const std::uint32_t* sh_mux_order_ptr(MuxJob* j) {
    static_assert(sizeof(std::pair<std::uint32_t, std::uint32_t>) == 8);
    return reinterpret_cast<const std::uint32_t*>(j->result.order.data());
}
EMSCRIPTEN_KEEPALIVE std::size_t sh_mux_order_len(MuxJob* j) { return j->result.order.size(); }
EMSCRIPTEN_KEEPALIVE double sh_mux_total(MuxJob* j) { return static_cast<double>(j->result.total_size); }
EMSCRIPTEN_KEEPALIVE void sh_mux_destroy(MuxJob* j) { delete j; }

// Sample entry boxes.
EMSCRIPTEN_KEEPALIVE Result* sh_mp4_avc1_entry(unsigned width, unsigned height, const std::uint8_t* avcc, std::size_t len) {
    auto* r = new (std::nothrow) Result();
    if (!r) return nullptr;
    r->data = mp4::avc1_entry(static_cast<std::uint16_t>(width), static_cast<std::uint16_t>(height), {avcc, len});
    r->ok = true;
    return r;
}
// `asc` empty: an AAC-LC config is made from the rate and channels.
EMSCRIPTEN_KEEPALIVE Result* sh_mp4_mp4a_entry(unsigned channels, unsigned rate, const std::uint8_t* asc, std::size_t len, unsigned bitrate) {
    auto* r = new (std::nothrow) Result();
    if (!r) return nullptr;
    const auto ch = static_cast<std::uint16_t>(channels);
    std::vector<std::uint8_t> config = mp4::aac_config_from_description({asc, len});
    if (config.empty()) config = mp4::aac_lc_config(rate, ch);
    r->data = mp4::mp4a_entry(ch, rate, config, bitrate);
    r->ok = true;
    return r;
}
EMSCRIPTEN_KEEPALIVE Result* sh_mp4_opus_entry(unsigned channels, const std::uint8_t* head, std::size_t len) {
    auto* r = new (std::nothrow) Result();
    if (!r) return nullptr;
    try {
        r->data = mp4::opus_entry(static_cast<std::uint16_t>(channels), {head, len});
        r->ok = true;
    } catch (const std::exception& e) {
        return fail(r, e.what());
    }
    return r;
}

}  // extern "C"
