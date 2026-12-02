// Round-trip property tests for our compressor and decoder.
#include "shrinkr/gzip.hpp"
#include "shrinkr/inflate.hpp"

#include <gtest/gtest.h>

#include <random>

#include "test_data.hpp"

namespace {

using testdata::Bytes;
constexpr std::size_t kLimit = std::size_t{1} << 30;

Bytes roundtrip(const Bytes& in) {
    const auto gz = shrinkr::gzip_compress(in);
    const auto r = shrinkr::gunzip(gz, kLimit);
    EXPECT_TRUE(r.ok) << r.error;
    return r.data;
}

Bytes make(int kind, std::size_t n, unsigned seed) {
    switch (kind) {
        case 0: return testdata::random_bytes(n, seed);
        case 1: return testdata::small_alphabet(n, seed);
        case 2: return testdata::words(n, seed);
        default: return testdata::runs_and_repeats(n, seed);
    }
}

TEST(Gzip, HeaderIsGzipDeflate) {
    const Bytes gz = shrinkr::gzip_compress(Bytes{'h', 'i'});
    ASSERT_GE(gz.size(), 10u);
    EXPECT_EQ(gz[0], 0x1f);
    EXPECT_EQ(gz[1], 0x8b);
    EXPECT_EQ(gz[2], 0x08);  // CM = deflate
    EXPECT_EQ(gz[9], 0xff);  // OS = unknown
}

TEST(Gzip, EmptyInput) {
    EXPECT_TRUE(roundtrip({}).empty());
    // 10 header + 2 bytes for an empty fixed block + 8 trailer.
    EXPECT_EQ(shrinkr::gzip_compress({}).size(), 20u);
}

TEST(Gzip, RoundTripPropertyOnRandomInputs) {
    testdata::Rng rng(2026);
    for (int round = 0; round < 120; ++round) {
        const int kind = round % 4;
        const std::size_t n = rng() % (round < 100 ? 5000 : 400000);
        const Bytes in = make(kind, n, rng());
        ASSERT_EQ(roundtrip(in), in) << "round " << round << " kind " << kind << " n " << n;
    }
}

TEST(Gzip, RoundTripAcrossChunksAndWindowSlides) {
    // More than several 256 KB chunks, so the window slides many times.
    Bytes in = testdata::words(900000, 1);
    const Bytes r = testdata::random_bytes(600000, 2);
    in.insert(in.end(), r.begin(), r.end());
    const Bytes t = testdata::runs_and_repeats(700000, 3);
    in.insert(in.end(), t.begin(), t.end());
    EXPECT_EQ(roundtrip(in), in);
}

TEST(Gzip, StreamingInPartsEqualsOneShot) {
    const Bytes in = testdata::runs_and_repeats(1200000, 42);
    shrinkr::GzipWriter w;
    Bytes out;
    std::span<const std::uint8_t> rest(in);
    testdata::Rng rng(7);
    while (!rest.empty()) {
        const std::size_t n = std::min<std::size_t>(rng() % 200000, rest.size());
        w.update(rest.first(n), out);
        rest = rest.subspan(n);
    }
    w.finish(out);
    EXPECT_EQ(out, shrinkr::gzip_compress(in));
    EXPECT_EQ(w.crc(), shrinkr::crc32(in));
    EXPECT_EQ(w.input_size(), in.size());
}

TEST(Gzip, TextCompressesWithDynamicBlocks) {
    const Bytes in = testdata::words(200000, 9);
    shrinkr::GzipWriter w;
    Bytes out;
    w.update(in, out);
    w.finish(out);
    EXPECT_LT(out.size(), in.size() / 4);
    EXPECT_GT(w.stats().dynamic_blocks, 0u);
}

TEST(Gzip, RandomDataIsStoredAndBarelyGrows) {
    const Bytes in = testdata::random_bytes(1000000, 10);
    shrinkr::GzipWriter w;
    Bytes out;
    w.update(in, out);
    w.finish(out);
    EXPECT_LE(out.size(), in.size() + in.size() / 1000 + 64);
    EXPECT_GT(w.stats().stored_blocks, 0u);
    EXPECT_GT(w.stats().entropy_skips, 0u);  // the match search was skipped
    EXPECT_EQ(roundtrip(in), in);
}

TEST(Gzip, SmallRandomDataIsStoredByTheBlockCostChoice) {
    // Too small for the entropy check: only the per-block cost comparison
    // can pick a stored block here.
    const Bytes in = testdata::random_bytes(20000, 12);
    shrinkr::GzipWriter w;
    Bytes out;
    w.update(in, out);
    w.finish(out);
    EXPECT_EQ(w.stats().entropy_skips, 0u);
    EXPECT_GT(w.stats().stored_blocks, 0u);
    // 20 000 literals = 2 blocks (16 384 tokens each at most): 5 bytes of
    // stored-block header per block, plus the 18-byte gzip frame.
    EXPECT_EQ(w.stats().stored_blocks, 2u);
    EXPECT_EQ(out.size(), in.size() + 18 + 2 * 5);
}

TEST(Gzip, LongestMatchesAndFarDistances) {
    // 258-byte matches, and a match exactly 32768 bytes back.
    Bytes in = testdata::random_bytes(32768, 4);
    in.insert(in.end(), in.begin(), in.begin() + 3000);
    in.insert(in.end(), 5000, 'z');
    EXPECT_EQ(roundtrip(in), in);
    EXPECT_LT(shrinkr::gzip_compress(in).size(), in.size() - 7000);
}

TEST(Gzip, UseAfterFinishThrows) {
    shrinkr::GzipWriter w;
    Bytes out;
    w.finish(out);
    EXPECT_THROW(w.finish(out), std::logic_error);
    EXPECT_THROW(w.update(Bytes{1}, out), std::logic_error);
}

}  // namespace
