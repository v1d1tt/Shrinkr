// Media commands of shrinkr-cli:
//   shrinkr-cli flac <input.wav> <output.flac>    encode, prints the choices made
//   shrinkr-cli unflac <input.flac> <output.raw>  decode to raw PCM (signed, little-endian)
//   shrinkr-cli wav-pcm <input.wav> <output.raw>  the WAV's samples as FLAC's MD5 sees them
//   shrinkr-cli test-wav <kind> <output.wav>      deterministic test audio (see kinds below)
//   shrinkr-cli mp4-info <input.mp4> -            tracks and sample counts
//   shrinkr-cli remux <input.mp4> <output.mp4>    copy all tracks into a fast-start MP4
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <numbers>
#include <string_view>
#include <vector>

#include "shrinkr/flac.hpp"
#include "shrinkr/mp4.hpp"

namespace {

std::vector<std::uint8_t> read_file(const char* path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error(std::string("cannot open ") + path);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

bool write_file(const char* path, std::span<const std::uint8_t> data) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    return static_cast<bool>(out);
}

int flac_file(const char* in_path, const char* out_path) {
    const auto wav = read_file(in_path);
    const auto info = shrinkr::flac::parse_wav(wav, wav.size());
    if (!info.ok) {
        std::cerr << "flac: " << info.error << "\n";
        return 1;
    }
    shrinkr::flac::Encoder enc(info.sample_rate, info.channels, info.bits_per_sample);
    std::vector<std::uint8_t> out;
    enc.update_pcm(std::span(wav).subspan(info.data_offset, static_cast<std::size_t>(info.data_size)), out);
    enc.finish(out);
    const auto h = enc.header();
    std::copy(h.begin(), h.end(), out.begin());
    const auto& s = enc.stats();
    std::printf("%zu -> %zu bytes (%.2f %% of the PCM), %llu frames\n", static_cast<std::size_t>(info.data_size), out.size(),
                info.data_size ? 100.0 * static_cast<double>(out.size()) / static_cast<double>(info.data_size) : 0.0,
                static_cast<unsigned long long>(s.frames));
    std::printf("stereo: independent %llu, left/side %llu, right/side %llu, mid/side %llu\n",
                static_cast<unsigned long long>(s.stereo[0]), static_cast<unsigned long long>(s.stereo[1]),
                static_cast<unsigned long long>(s.stereo[2]), static_cast<unsigned long long>(s.stereo[3]));
    std::printf("subframes: constant %llu, verbatim %llu, fixed %llu, lpc %llu\n",
                static_cast<unsigned long long>(s.subframes[0]), static_cast<unsigned long long>(s.subframes[1]),
                static_cast<unsigned long long>(s.subframes[2]), static_cast<unsigned long long>(s.subframes[3]));
    std::printf("md5: %s\n", shrinkr::to_hex(enc.info().md5).c_str());
    return write_file(out_path, out) ? 0 : 1;
}

int unflac_file(const char* in_path, const char* out_path) {
    const auto flac = read_file(in_path);
    const auto r = shrinkr::flac::decode(flac, std::size_t{1} << 34);
    if (!r.ok) {
        std::cerr << "unflac: " << r.error << "\n";
        return 1;
    }
    std::printf("md5 %s\n", r.md5_checked ? (r.md5_match ? "matches" : "differs") : "not stored");
    return write_file(out_path, r.pcm) ? 0 : 1;
}

int wav_pcm(const char* in_path, const char* out_path) {
    const auto wav = read_file(in_path);
    const auto info = shrinkr::flac::parse_wav(wav, wav.size());
    if (!info.ok) {
        std::cerr << "wav-pcm: " << info.error << "\n";
        return 1;
    }
    const auto pcm = shrinkr::flac::wav_pcm_to_md5_bytes(
        std::span(wav).subspan(info.data_offset, static_cast<std::size_t>(info.data_size)), info.bits_per_sample);
    return write_file(out_path, pcm) ? 0 : 1;
}

// ---- Test audio -------------------------------------------------------------------

struct Spec {
    std::uint32_t rate;
    unsigned channels;
    unsigned bits;
    std::size_t frames;
};

void put_le(std::vector<std::uint8_t>& v, std::uint32_t x, unsigned bytes) {
    for (unsigned i = 0; i < bytes; ++i) v.push_back(static_cast<std::uint8_t>(x >> (8 * i)));
}

// kind: music (stereo 16-bit 44.1 kHz, notes with harmonics), noise,
// silence, mono8 (8-bit 22.05 kHz sweep), hires24 (24-bit 96 kHz),
// surround (6 channels), short (1 000 frames), odd (37.8 kHz, 4 097 frames).
int test_wav(std::string_view kind, const char* out_path) {
    Spec s{44100, 2, 16, 44100 * 3};
    if (kind == "mono8") s = {22050, 1, 8, 22050 * 2};
    else if (kind == "hires24") s = {96000, 2, 24, 96000 * 2};
    else if (kind == "surround") s = {48000, 6, 16, 48000 * 2};
    else if (kind == "short") s = {44100, 2, 16, 1000};
    else if (kind == "odd") s = {37800, 1, 16, 4097};
    else if (kind != "music" && kind != "noise" && kind != "silence") {
        std::cerr << "unknown kind " << kind << "\n";
        return 2;
    }
    const double full = std::ldexp(1.0, static_cast<int>(s.bits) - 1) - 1.0;
    std::uint32_t lcg = 12345;
    auto noise = [&] {
        lcg = lcg * 1664525u + 1013904223u;
        return static_cast<double>(lcg >> 8) / 8388608.0 - 1.0;  // [-1, 1)
    };
    const unsigned bytes = s.bits / 8;
    std::vector<std::uint8_t> data;
    data.reserve(s.frames * s.channels * bytes);
    const double pi2 = 2.0 * std::numbers::pi;
    for (std::size_t i = 0; i < s.frames; ++i) {
        const double t = static_cast<double>(i) / s.rate;
        for (unsigned c = 0; c < s.channels; ++c) {
            double v = 0.0;
            if (kind == "noise") {
                v = 0.5 * noise();
            } else if (kind == "silence") {
                v = 0.0;
            } else if (kind == "music" || kind == "short") {
                // A new note every 0.5 s; three harmonics, a decay, a slow vibrato.
                static constexpr double kNotes[] = {220.0, 277.18, 329.63, 440.0, 392.0, 329.63};
                const double f = kNotes[static_cast<std::size_t>(t / 0.5) % 6];
                const double nt = std::fmod(t, 0.5);
                const double env = std::exp(-4.0 * nt);
                const double ph = pi2 * f * t + 0.002 * std::sin(pi2 * 5.0 * t);
                v = env * (0.4 * std::sin(ph) + 0.2 * std::sin(2 * ph) + 0.1 * std::sin(3 * ph)) + 0.002 * noise();
                if (c == 1) v = 0.85 * v + 0.05 * env * std::sin(pi2 * 2.0 * f * t);  // a close right channel
            } else if (kind == "mono8") {
                v = 0.6 * std::sin(pi2 * (100.0 + 400.0 * t) * t);
            } else if (kind == "hires24") {
                v = 0.5 * std::sin(pi2 * (50.0 + 2000.0 * t) * t + c) + 0.0005 * noise();
            } else if (kind == "surround") {
                v = 0.3 * std::sin(pi2 * (110.0 * (c + 1)) * t) * (c == 3 ? 0.0 : 1.0);  // channel 3 (LFE) silent
            } else {  // odd
                v = 0.5 * std::sin(pi2 * 1000.0 * t) + 0.01 * noise();
            }
            auto q = static_cast<std::int32_t>(std::lround(v * full));
            if (s.bits == 8) q += 128;  // WAV 8-bit is unsigned
            put_le(data, static_cast<std::uint32_t>(q), bytes);
        }
    }
    const bool ext = s.channels > 2 || s.bits > 16;
    std::vector<std::uint8_t> wav;
    wav.insert(wav.end(), {'R', 'I', 'F', 'F'});
    put_le(wav, static_cast<std::uint32_t>((ext ? 60 : 36) + data.size()), 4);
    // More than 2 channels or more than 16 bits: WAVE_FORMAT_EXTENSIBLE, as
    // the WAV rules ask (it carries the speaker layout).
    wav.insert(wav.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
    put_le(wav, ext ? 40 : 16, 4);
    put_le(wav, ext ? 0xFFFE : 1, 2);
    put_le(wav, s.channels, 2);
    put_le(wav, s.rate, 4);
    put_le(wav, s.rate * s.channels * bytes, 4);
    put_le(wav, s.channels * bytes, 2);
    put_le(wav, s.bits, 2);
    if (ext) {
        put_le(wav, 22, 2);                         // extension size
        put_le(wav, s.bits, 2);                     // valid bits
        put_le(wav, (1u << s.channels) - 1u, 4);    // speaker mask: the first n positions
        put_le(wav, 1, 2);                          // sub-format GUID: PCM
        static constexpr std::uint8_t kGuidTail[14] = {0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};
        wav.insert(wav.end(), std::begin(kGuidTail), std::end(kGuidTail));
    }
    wav.insert(wav.end(), {'d', 'a', 't', 'a'});
    put_le(wav, static_cast<std::uint32_t>(data.size()), 4);
    wav.insert(wav.end(), data.begin(), data.end());
    return write_file(out_path, wav) ? 0 : 1;
}

// ---- MP4 -------------------------------------------------------------------------

// Reads the file the way the page does with File.slice: box headers one by
// one, then only the moov box.
shrinkr::mp4::Movie read_movie(std::ifstream& in, std::uint64_t file_size, std::uint64_t& moov_at) {
    std::uint64_t at = 0;
    while (at < file_size) {
        std::uint8_t head[16] = {};
        in.seekg(static_cast<std::streamoff>(at));
        in.read(reinterpret_cast<char*>(head), 16);
        const auto got = static_cast<std::size_t>(in.gcount());
        in.clear();
        const auto h = shrinkr::mp4::read_box_header({head, got}, at, file_size);
        if (!h.ok) throw std::runtime_error(h.error);
        if (h.type == "moov") {
            std::vector<std::uint8_t> moov(static_cast<std::size_t>(h.size));
            in.seekg(static_cast<std::streamoff>(at));
            in.read(reinterpret_cast<char*>(moov.data()), static_cast<std::streamsize>(moov.size()));
            moov_at = at;
            auto m = shrinkr::mp4::parse_moov(moov, file_size);
            if (!m.ok) throw std::runtime_error(m.error);
            return m;
        }
        at += h.size;
    }
    throw std::runtime_error("no moov box");
}

int mp4_info(const char* in_path) {
    std::ifstream in(in_path, std::ios::binary | std::ios::ate);
    if (!in) throw std::runtime_error(std::string("cannot open ") + in_path);
    const auto size = static_cast<std::uint64_t>(in.tellg());
    std::uint64_t moov_at = 0;
    const auto m = read_movie(in, size, moov_at);
    std::printf("moov at %llu, timescale %u, duration %llu\n", static_cast<unsigned long long>(moov_at), m.timescale,
                static_cast<unsigned long long>(m.duration));
    for (const auto& t : m.tracks) {
        std::size_t sync = 0;
        for (const auto& s : t.samples) sync += s.sync;
        std::printf("track %u %s %s codec=%s samples=%zu sync=%zu timescale=%u bytes=%llu", t.id, t.handler.c_str(), t.format.c_str(),
                    t.codec.c_str(), t.samples.size(), sync, t.timescale, static_cast<unsigned long long>(t.mdat_bytes));
        if (t.handler == "vide") std::printf(" %ux%u", t.width, t.height);
        if (t.handler == "soun") std::printf(" %u ch %u Hz", t.channels, t.sample_rate);
        std::printf("\n");
    }
    return 0;
}

int remux(const char* in_path, const char* out_path) {
    std::ifstream in(in_path, std::ios::binary | std::ios::ate);
    if (!in) throw std::runtime_error(std::string("cannot open ") + in_path);
    const auto size = static_cast<std::uint64_t>(in.tellg());
    std::uint64_t moov_at = 0;
    const auto m = read_movie(in, size, moov_at);
    std::vector<shrinkr::mp4::OutTrack> tracks;
    bool audio_only = true;
    for (const auto& t : m.tracks) {
        if (t.handler != "vide" && t.handler != "soun") continue;
        audio_only &= t.handler == "soun";
        tracks.push_back(shrinkr::mp4::to_out_track(t));
    }
    std::vector<const shrinkr::mp4::Track*> src;
    for (const auto& t : m.tracks) {
        if (t.handler == "vide" || t.handler == "soun") src.push_back(&t);
    }
    const auto r = shrinkr::mp4::mux(tracks, audio_only);
    std::ofstream out(out_path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(r.head.data()), static_cast<std::streamsize>(r.head.size()));
    std::vector<char> buf;
    for (const auto& [ti, si] : r.order) {
        const auto& s = src[ti]->samples[si];
        buf.resize(s.size);
        in.seekg(static_cast<std::streamoff>(s.offset));
        in.read(buf.data(), static_cast<std::streamsize>(s.size));
        out.write(buf.data(), static_cast<std::streamsize>(s.size));
    }
    std::printf("%llu -> %llu bytes, moov first\n", static_cast<unsigned long long>(size), static_cast<unsigned long long>(r.total_size));
    return out ? 0 : 1;
}

}  // namespace

// Returns -1 if argv is not a media command.
int media_command(int argc, char** argv) {
    if (argc != 4) return -1;
    const std::string_view cmd = argv[1];
    try {
        if (cmd == "flac") return flac_file(argv[2], argv[3]);
        if (cmd == "unflac") return unflac_file(argv[2], argv[3]);
        if (cmd == "wav-pcm") return wav_pcm(argv[2], argv[3]);
        if (cmd == "test-wav") return test_wav(argv[2], argv[3]);
        if (cmd == "mp4-info") return mp4_info(argv[2]);
        if (cmd == "remux") return remux(argv[2], argv[3]);
    } catch (const std::exception& e) {
        std::cerr << cmd << ": " << e.what() << "\n";
        return 1;
    }
    return -1;
}
