// FLAC: MD5, CRCs, LPC tools, encoder choices and encode/decode round trips.
#include "shrinkr/flac.hpp"
#include "shrinkr/md5.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <string_view>

#include "flac/bits.hpp"
#include "test_data.hpp"

namespace {

namespace flac = shrinkr::flac;
using testdata::Bytes;

std::string md5_hex(std::string_view s) {
    return shrinkr::to_hex(shrinkr::md5({reinterpret_cast<const std::uint8_t*>(s.data()), s.size()}));
}

// ---- MD5 (RFC 1321 appendix A.5) --------------------------------------------

TEST(Md5, Rfc1321TestSuite) {
    EXPECT_EQ(md5_hex(""), "d41d8cd98f00b204e9800998ecf8427e");
    EXPECT_EQ(md5_hex("a"), "0cc175b9c0f1b6a831c399e269772661");
    EXPECT_EQ(md5_hex("abc"), "900150983cd24fb0d6963f7d28e17f72");
    EXPECT_EQ(md5_hex("message digest"), "f96b697d7cb7938d525a2f31aaf161d0");
    EXPECT_EQ(md5_hex("abcdefghijklmnopqrstuvwxyz"), "c3fcd3d76192e4007dfb496cca67e13b");
    EXPECT_EQ(md5_hex("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789"), "d174ab98d277d9f5a5611c2c9f419d9f");
    EXPECT_EQ(md5_hex("12345678901234567890123456789012345678901234567890123456789012345678901234567890"),
              "57edf4a22be3c955ac49da2e2107b67a");
}

TEST(Md5, PartsOfAnySizeEqualOneShot) {
    const Bytes data = testdata::random_bytes(10'000, 7);
    const auto whole = shrinkr::md5(data);
    for (const std::size_t part : {1u, 3u, 55u, 56u, 63u, 64u, 65u, 1000u}) {
        shrinkr::Md5 h;
        for (std::size_t at = 0; at < data.size(); at += part) {
            h.update(std::span(data).subspan(at, std::min(part, data.size() - at)));
        }
        EXPECT_EQ(h.finish(), whole) << "part " << part;
    }
}

// ---- CRCs and bits ----------------------------------------------------------------

TEST(FlacCrc, CheckValues) {
    const std::string_view s = "123456789";
    const std::span<const std::uint8_t> b(reinterpret_cast<const std::uint8_t*>(s.data()), s.size());
    EXPECT_EQ(flac::detail::crc8(b), 0xF4);     // CRC-8 (poly 0x07, init 0)
    EXPECT_EQ(flac::detail::crc16(b), 0xFEE8);  // CRC-16/UMTS (poly 0x8005, init 0)
}

TEST(FlacBits, WriterAndReaderAgree) {
    Bytes buf;
    flac::detail::MsbWriter w(buf);
    w.put(0b101, 3);
    w.put_signed(-5, 7);
    w.put_unary(40);
    w.put(0xDEADBEEF, 32);
    w.align();
    flac::detail::MsbReader r(buf);
    EXPECT_EQ(r.get(3), 0b101u);
    EXPECT_EQ(r.get_signed(7), -5);
    EXPECT_EQ(r.get_unary(), 40u);
    EXPECT_EQ(r.get(32), 0xDEADBEEFu);
}

// ---- LPC tools ----------------------------------------------------------------------

TEST(Lpc, TukeyWindowShape) {
    const auto w = flac::lpc::tukey(101, 0.5);
    EXPECT_NEAR(w[0], 0.0, 1e-12);
    EXPECT_NEAR(w[100], 0.0, 1e-12);
    EXPECT_NEAR(w[50], 1.0, 1e-12);  // flat middle half
    EXPECT_NEAR(w[25], 1.0, 1e-12);
    EXPECT_NEAR(w[10], w[90], 1e-12);  // symmetric
    EXPECT_GT(w[12], 0.4);
    EXPECT_LT(w[12], 0.6);  // half way up the taper
    for (const double v : flac::lpc::tukey(16, 0.0)) EXPECT_EQ(v, 1.0);
}

TEST(Lpc, LevinsonDurbinRecoversAnAr2Process) {
    // x[n] = 1.6 x[n-1] - 0.8 x[n-2] + e[n]
    testdata::Rng rng(3);
    std::vector<double> x(20'000, 0.0);
    for (std::size_t n = 2; n < x.size(); ++n) {
        const double e = static_cast<double>(rng() % 2001) - 1000.0;
        x[n] = 1.6 * x[n - 1] - 0.8 * x[n - 2] + e;
    }
    const auto r = flac::lpc::autocorrelation(x, 4);
    const auto c = flac::lpc::levinson_durbin(r, 4);
    ASSERT_EQ(c.size(), 4u);
    EXPECT_NEAR(c[1][0], 1.6, 0.02);
    EXPECT_NEAR(c[1][1], -0.8, 0.02);
    EXPECT_NEAR(c[3][2], 0.0, 0.03);  // orders above 2 add nothing
    EXPECT_NEAR(c[3][3], 0.0, 0.03);
}

TEST(Lpc, LevinsonDurbinSolvesTheNormalEquations) {
    // For the order-m predictor, sum_j c_j r[|i-j|] = r[i] for i = 1..m.
    const std::vector<double> r = {10.0, 7.0, 3.0, 1.0, -0.5};
    const auto c = flac::lpc::levinson_durbin(r, 4);
    for (std::size_t m = 0; m < c.size(); ++m) {
        for (std::size_t i = 1; i <= m + 1; ++i) {
            double lhs = 0.0;
            for (std::size_t j = 1; j <= m + 1; ++j) lhs += c[m][j - 1] * r[i > j ? i - j : j - i];
            EXPECT_NEAR(lhs, r[i], 1e-9) << "order " << m + 1 << " row " << i;
        }
    }
}

TEST(Lpc, QuantizeKeepsCoefficientsInPrecision) {
    std::vector<std::int32_t> q;
    int shift = 0;
    const std::vector<double> c = {1.6, -0.8, 0.05};
    ASSERT_TRUE(flac::lpc::quantize(c, 12, q, shift));
    EXPECT_EQ(shift, 10);  // 1.6 needs 1 integer bit; 12 - 1 sign - 1 = 10
    for (std::size_t i = 0; i < c.size(); ++i) {
        EXPECT_GE(q[i], -2048);
        EXPECT_LE(q[i], 2047);
        EXPECT_NEAR(q[i] / 1024.0, c[i], 1.0 / 1024.0);
    }
    EXPECT_FALSE(flac::lpc::quantize(std::vector<double>{0.0, 0.0}, 12, q, shift));
}

// ---- Encode / decode ------------------------------------------------------------------

struct Audio {
    std::uint32_t rate;
    unsigned channels;
    unsigned bits;
    std::vector<std::int32_t> samples;  // interleaved
};

Audio tone(unsigned channels, unsigned bits, std::size_t frames, double noise = 0.001, double right_gain = 0.8) {
    Audio a{44100, channels, bits, {}};
    testdata::Rng rng(11);
    const double full = std::ldexp(1.0, static_cast<int>(bits) - 1) - 1.0;
    for (std::size_t i = 0; i < frames; ++i) {
        const double t = static_cast<double>(i) / 44100.0;
        const double v = 0.5 * std::sin(2 * std::numbers::pi * 440.0 * t) + 0.2 * std::sin(2 * std::numbers::pi * 1320.0 * t);
        for (unsigned c = 0; c < channels; ++c) {
            const double n = noise * (static_cast<double>(rng() % 20001) / 10000.0 - 1.0);
            const double g = c == 0 ? 1.0 : right_gain;
            a.samples.push_back(static_cast<std::int32_t>(std::lround((g * v + n) * full)));
        }
    }
    return a;
}

Bytes encode(const Audio& a, flac::EncoderOptions opt = {}, flac::EncodeStats* stats = nullptr) {
    flac::Encoder enc(a.rate, a.channels, a.bits, opt);
    Bytes out;
    // Feed in uneven parts to cover block boundaries inside a part.
    const std::size_t part = 3001 * a.channels;
    for (std::size_t at = 0; at < a.samples.size(); at += part) {
        enc.update(std::span(a.samples).subspan(at, std::min(part, a.samples.size() - at)), out);
    }
    enc.finish(out);
    const auto h = enc.header();
    std::copy(h.begin(), h.end(), out.begin());
    if (stats) *stats = enc.stats();
    return out;
}

Bytes pcm_bytes(const Audio& a) {
    const unsigned bytes = (a.bits + 7) / 8;
    Bytes b;
    for (const auto s : a.samples) {
        for (unsigned i = 0; i < bytes; ++i) b.push_back(static_cast<std::uint8_t>(static_cast<std::uint32_t>(s) >> (8 * i)));
    }
    return b;
}

void expect_roundtrip(const Audio& a, flac::EncoderOptions opt = {}) {
    const Bytes f = encode(a, opt);
    const auto d = flac::decode(f, std::size_t{1} << 30);
    ASSERT_TRUE(d.ok) << d.error;
    EXPECT_TRUE(d.md5_checked);
    EXPECT_TRUE(d.md5_match);
    EXPECT_EQ(d.info.sample_rate, a.rate);
    EXPECT_EQ(d.info.channels, a.channels);
    EXPECT_EQ(d.info.total_samples, a.samples.size() / a.channels);
    EXPECT_EQ(d.pcm, pcm_bytes(a));
}

TEST(Flac, RoundTripStereoTone) { expect_roundtrip(tone(2, 16, 44100)); }
TEST(Flac, RoundTripMono8And24Bit) {
    expect_roundtrip(tone(1, 8, 10'000));
    expect_roundtrip(tone(2, 24, 20'000));
}
TEST(Flac, RoundTripEightChannels) { expect_roundtrip(tone(8, 16, 9000)); }
TEST(Flac, RoundTripAwkwardLengths) {
    for (const std::size_t n : {1u, 2u, 15u, 16u, 17u, 4095u, 4096u, 4097u, 8193u}) {
        SCOPED_TRACE(n);
        expect_roundtrip(tone(2, 16, n));
    }
}
TEST(Flac, RoundTripFullScaleNoiseAndExtremes) {
    Audio a{48000, 2, 16, {}};
    testdata::Rng rng(5);
    for (int i = 0; i < 20'000; ++i) a.samples.push_back(static_cast<std::int16_t>(rng()));
    for (int i = 0; i < 2000; ++i) a.samples.push_back(i % 2 ? 32767 : -32768);  // largest side values
    expect_roundtrip(a);
}
TEST(Flac, RoundTripOtherBlockSizesAndRates) {
    for (const unsigned bs : {192u, 576u, 1000u, 4608u, 16384u}) {
        flac::EncoderOptions opt;
        opt.block_size = bs;
        SCOPED_TRACE(bs);
        expect_roundtrip(tone(2, 16, 20'000), opt);
    }
    for (const std::uint32_t rate : {8000u, 11025u, 37800u, 96000u, 192000u, 384000u, 700001u}) {
        Audio a = tone(1, 16, 5000);
        a.rate = rate;
        SCOPED_TRACE(rate);
        expect_roundtrip(a);
    }
}

TEST(Flac, FrameNumbersPast127UseLongerCodes) {
    // 192-sample blocks: 70 000 samples make 365 frames, so frame numbers
    // need the 2-byte UTF-8 style code from frame 128 on.
    flac::EncoderOptions opt;
    opt.block_size = 192;
    flac::EncodeStats st;
    const Audio a = tone(1, 16, 70'000);
    (void)encode(a, opt, &st);
    EXPECT_GT(st.frames, 128u);
    expect_roundtrip(a, opt);
}

TEST(Flac, SilenceUsesConstantSubframes) {
    Audio a{44100, 2, 16, std::vector<std::int32_t>(2 * 10'000, 0)};
    flac::EncodeStats st;
    const Bytes f = encode(a, {}, &st);
    EXPECT_EQ(st.subframes[0], 2 * st.frames);
    EXPECT_LT(f.size(), 42u + st.frames * 20);
}

TEST(Flac, IdenticalChannelsPickASideMode) {
    // Left = right: the side channel is all zeros, so a side mode must win.
    flac::EncodeStats st;
    (void)encode(tone(2, 16, 40'000, 0.001, 1.0), {}, &st);
    EXPECT_EQ(st.stereo[0], 0u);
    EXPECT_EQ(st.stereo[1] + st.stereo[2] + st.stereo[3], st.frames);
}

TEST(Flac, StereoSearchMakesCorrelatedAudioSmaller) {
    const Audio a = tone(2, 16, 88'200, 0.002, 0.95);
    flac::EncoderOptions off;
    off.stereo_search = false;
    EXPECT_LT(encode(a).size(), encode(a, off).size());
}

TEST(Flac, LpcBeatsFixedOnlyAndCompressesATone) {
    // Noise of +-3 steps: about 3 bits per sample are left after prediction.
    const Audio a = tone(2, 16, 88'200, 0.0001);
    flac::EncodeStats st;
    const Bytes f = encode(a, {}, &st);
    flac::EncoderOptions fixed_only;
    fixed_only.max_lpc_order = 0;
    EXPECT_GT(st.subframes[3], 0u);
    EXPECT_LT(f.size(), encode(a, fixed_only).size());
    EXPECT_LT(f.size(), pcm_bytes(a).size() / 3);
}

TEST(Flac, PartitionSearchHelpsWhenLoudnessChanges) {
    // Quiet first half, loud second half in every block: Rice parameters
    // that fit each part beat one parameter for the whole block.
    Audio a{44100, 1, 16, {}};
    testdata::Rng rng(9);
    for (int i = 0; i < 40'960; ++i) {
        const int amp = (i % 4096) < 2048 ? 20 : 8000;
        a.samples.push_back(static_cast<std::int32_t>(rng() % static_cast<std::uint32_t>(2 * amp + 1)) - amp);
    }
    flac::EncoderOptions one;
    one.max_partition_order = 0;
    EXPECT_LT(encode(a).size(), encode(a, one).size() * 9 / 10);
    expect_roundtrip(a);
}

TEST(Flac, HeaderHoldsStreamInfo) {
    const Audio a = tone(2, 16, 5000);
    const Bytes f = encode(a);
    EXPECT_EQ(std::string(f.begin(), f.begin() + 4), "fLaC");
    EXPECT_EQ(f[4], 0x80);  // last metadata block, STREAMINFO
    EXPECT_EQ(f[7], 34);
    const auto d = flac::decode(f, 1 << 24);
    ASSERT_TRUE(d.ok);
    EXPECT_EQ(d.info.min_block, 4096u);
    EXPECT_EQ(d.info.max_block, 4096u);
    EXPECT_GT(d.info.min_frame, 0u);
    EXPECT_GE(d.info.max_frame, d.info.min_frame);
    EXPECT_EQ(d.info.bits_per_sample, 16u);
    EXPECT_EQ(d.info.md5, shrinkr::md5(pcm_bytes(a)));
}

// ---- Decoder checks -------------------------------------------------------------------

TEST(FlacDecode, RejectsDamagedFrames) {
    const Bytes good = encode(tone(2, 16, 10'000));
    for (const std::size_t at : {std::size_t{50}, good.size() / 2, good.size() - 1}) {
        Bytes bad = good;
        bad[at] ^= 0x10;
        const auto d = flac::decode(bad, 1 << 24);
        EXPECT_FALSE(d.ok) << "flip at " << at;
    }
    const auto cut = flac::decode(std::span(good).first(good.size() - 10), 1 << 24);
    EXPECT_FALSE(cut.ok);
}

TEST(FlacDecode, ChecksTheMd5) {
    Bytes f = encode(tone(1, 16, 3000));
    f[42 - 1] ^= 1;  // last MD5 byte
    const auto d = flac::decode(f, 1 << 24);
    EXPECT_FALSE(d.ok);
    EXPECT_NE(d.error.find("MD5"), std::string::npos);
}

TEST(FlacDecode, OutputLimitStopsEarly) {
    const Bytes f = encode(tone(2, 16, 50'000));
    const auto d = flac::decode(f, 1000);
    EXPECT_FALSE(d.ok);
    EXPECT_NE(d.error.find("limit"), std::string::npos);
}

TEST(FlacDecode, RejectsSamplesOutsideTheirSize) {
    // A well-formed file (good CRCs) whose order-4 fixed predictor gets huge
    // residuals: without the range check the values would grow by about 16x
    // per sample and overflow 64 bits (undefined behaviour).
    Bytes f{'f', 'L', 'a', 'C'};
    flac::detail::MsbWriter w(f);
    w.put(1, 1);
    w.put(0, 7);
    w.put(34, 24);
    w.put(32, 16);  // min and max block size
    w.put(32, 16);
    w.put(0, 24);
    w.put(0, 24);
    w.put(44100, 20);
    w.put(0, 3);   // 1 channel
    w.put(15, 5);  // 16 bits
    w.put(0, 4);
    w.put(32, 32);  // total samples
    for (int i = 0; i < 16; ++i) w.put(0, 8);  // no MD5
    const std::size_t frame_at = f.size();
    w.put(0xFFF8, 16);
    w.put(6, 4);  // block size: 8 bits of n - 1 follow
    w.put(9, 4);  // 44.1 kHz
    w.put(0, 4);  // mono
    w.put(4, 3);  // 16 bits
    w.put(0, 1);
    w.put(0, 8);   // frame number 0
    w.put(31, 8);  // n = 32
    w.put(flac::detail::crc8(std::span(f).subspan(frame_at)), 8);
    w.put(0, 1);
    w.put(12, 6);  // FIXED, order 4
    w.put(0, 1);
    for (int i = 0; i < 4; ++i) w.put_signed(0, 16);
    w.put(1, 2);   // Rice method 1 (5-bit parameters)
    w.put(0, 4);   // one partition
    w.put(30, 5);  // k = 30
    for (int i = 4; i < 32; ++i) {  // residual 2^30 - 1, folded 2^31 - 2
        w.put_unary(1);
        w.put((1u << 30) - 2, 30);
    }
    w.align();
    w.put(flac::detail::crc16(std::span(f).subspan(frame_at)), 16);

    const auto d = flac::decode(f, 1 << 20);
    EXPECT_FALSE(d.ok);
    EXPECT_NE(d.error.find("out of range"), std::string::npos) << d.error;
}

TEST(FlacDecode, RejectsNonFlac) {
    EXPECT_FALSE(flac::decode(Bytes{'R', 'I', 'F', 'F'}, 1000).ok);
    EXPECT_FALSE(flac::decode(Bytes{}, 1000).ok);
}

// ---- WAV -------------------------------------------------------------------------------

Bytes wav_header(std::uint16_t format, std::uint16_t channels, std::uint32_t rate, std::uint16_t bits, std::uint32_t data_len) {
    Bytes w;
    auto le = [&](std::uint32_t v, int n) {
        for (int i = 0; i < n; ++i) w.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    };
    w.insert(w.end(), {'R', 'I', 'F', 'F'});
    le(36 + data_len, 4);
    w.insert(w.end(), {'W', 'A', 'V', 'E', 'L', 'I', 'S', 'T'});
    le(3, 4);  // odd-sized chunk before fmt: padded to 4 bytes
    w.insert(w.end(), {'a', 'b', 'c', 0});
    w.insert(w.end(), {'f', 'm', 't', ' '});
    le(16, 4);
    le(format, 2);
    le(channels, 2);
    le(rate, 4);
    le(rate * channels * bits / 8u, 4);
    le(channels * bits / 8u, 2);
    le(bits, 2);
    w.insert(w.end(), {'d', 'a', 't', 'a'});
    le(data_len, 4);
    return w;
}

TEST(Wav, ParsesPcmAfterOtherChunks) {
    Bytes w = wav_header(1, 2, 44100, 16, 8);
    const std::size_t off = w.size();
    w.insert(w.end(), 9, 0);  // 8 data bytes plus one stray byte
    const auto info = flac::parse_wav(w, w.size());
    ASSERT_TRUE(info.ok) << info.error;
    EXPECT_EQ(info.data_offset, off);
    EXPECT_EQ(info.data_size, 8u);
    EXPECT_EQ(info.channels, 2u);
}

TEST(Wav, RejectsFloatAndBadSizes) {
    EXPECT_FALSE(flac::parse_wav(wav_header(3, 2, 44100, 32, 0), 100).ok);  // IEEE float
    EXPECT_FALSE(flac::parse_wav(wav_header(1, 2, 44100, 32, 0), 100).ok);  // 32-bit
    EXPECT_FALSE(flac::parse_wav(wav_header(1, 9, 44100, 16, 0), 100).ok);  // 9 channels
    EXPECT_FALSE(flac::parse_wav(Bytes{'R', 'I', 'F', 'F'}, 4).ok);
}

// A chunk size near 4 GiB: 20 + size wraps to 12 in 32-bit size_t (wasm),
// which looped forever. The reader must stop with an error.
TEST(Wav, HugeChunkSizeEndsWithAnError) {
    Bytes w{'R', 'I', 'F', 'F', 56, 0, 0, 0, 'W', 'A', 'V', 'E', 'J', 'U', 'N', 'K', 0xF8, 0xFF, 0xFF, 0xFF};
    w.resize(64, 0);
    const auto info = flac::parse_wav(w, w.size());
    EXPECT_FALSE(info.ok);
    EXPECT_EQ(info.error, "no WAV fmt chunk");
}

TEST(Wav, EightBitIsUnsigned) {
    Bytes w = wav_header(1, 1, 8000, 8, 4);
    w.insert(w.end(), {0, 128, 255, 129});
    const Bytes f = flac::encode_wav(w);
    const auto d = flac::decode(f, 1 << 20);
    ASSERT_TRUE(d.ok) << d.error;
    EXPECT_EQ(d.pcm, (Bytes{0x80, 0x00, 0x7F, 0x01}));  // -128, 0, 127, 1
}

}  // namespace
