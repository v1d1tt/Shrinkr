// Max mode: the binary-tree match finder against brute force, round trips
// through our decoder and zlib, and size against fast mode.
#include "shrinkr/deflate_max.hpp"

#include <gtest/gtest.h>
#include <zlib.h>

#include <algorithm>

#include "shrinkr/gzip.hpp"
#include "shrinkr/inflate.hpp"
#include "test_data.hpp"

namespace {

using testdata::Bytes;
constexpr std::size_t kLimit = std::size_t{1} << 30;

Bytes zlib_gunzip(const Bytes& gz, std::size_t expected) {
    z_stream s{};
    EXPECT_EQ(inflateInit2(&s, 15 + 16), Z_OK);
    Bytes out(expected + 1);
    s.next_in = const_cast<Bytef*>(gz.data());
    s.avail_in = static_cast<uInt>(gz.size());
    s.next_out = out.data();
    s.avail_out = static_cast<uInt>(out.size());
    EXPECT_EQ(inflate(&s, Z_FINISH), Z_STREAM_END);
    out.resize(s.total_out);
    inflateEnd(&s);
    return out;
}

// Longest match at `pos` with distance < 32768, by trying every distance.
// The matcher does not insert the last 257 positions (see find()), so they
// are no candidates.
unsigned brute_longest(const Bytes& d, std::size_t pos) {
    const std::size_t max_len = std::min<std::size_t>(258, d.size() - pos);
    const std::size_t tail = d.size() >= 257 ? d.size() - 257 : 0;
    unsigned best = 0;
    for (std::size_t dist = 1; dist < 32768 && dist <= pos; ++dist) {
        if (pos - dist >= tail) continue;
        unsigned len = 0;
        while (len < max_len && d[pos - dist + len] == d[pos + len]) ++len;
        best = std::max(best, len);
    }
    return best;
}

Bytes make(int kind, std::size_t n, unsigned seed) {
    switch (kind) {
        case 0: return testdata::random_bytes(n, seed);
        case 1: return testdata::small_alphabet(n, seed, 2);
        case 2: return testdata::words(n, seed);
        default: return testdata::runs_and_repeats(n, seed);
    }
}

TEST(BinaryTreeMatcher, EveryMatchIsRealAndTheLongestIsFound) {
    for (int kind = 0; kind < 4; ++kind) {
        const Bytes d = make(kind, 6000, 11u + static_cast<unsigned>(kind));
        // Depth high enough that the walk is never cut short.
        shrinkr::BinaryTreeMatcher mf(d, 1u << 20);
        std::vector<shrinkr::Match> m;
        for (std::size_t pos = 0; pos < d.size(); ++pos) {
            m.clear();
            mf.find(static_cast<std::uint32_t>(pos), m);
            unsigned prev = 2;
            for (const auto& x : m) {
                ASSERT_GT(x.len, prev) << "lengths must grow, pos " << pos;
                ASSERT_GE(x.dist, 1);
                ASSERT_LE(x.dist, pos);
                ASSERT_LE(pos + x.len, d.size());
                ASSERT_TRUE(std::equal(d.begin() + static_cast<std::ptrdiff_t>(pos - x.dist),
                                       d.begin() + static_cast<std::ptrdiff_t>(pos - x.dist + x.len),
                                       d.begin() + static_cast<std::ptrdiff_t>(pos)))
                    << "kind " << kind << " pos " << pos;
                prev = x.len;
            }
            const unsigned brute = brute_longest(d, pos);
            const unsigned found = m.empty() ? 0 : m.back().len;
            ASSERT_EQ(found, brute >= 3 ? brute : 0) << "kind " << kind << " pos " << pos;
        }
    }
}

TEST(BinaryTreeMatcher, FindsNothingAfterReset) {
    const Bytes d = testdata::words(1000, 5);
    shrinkr::BinaryTreeMatcher mf(d, 64);
    std::vector<shrinkr::Match> m;
    for (std::uint32_t pos = 0; pos < 500; ++pos) mf.find(pos, m);
    mf.reset();
    m.clear();
    mf.find(500, m);
    EXPECT_TRUE(m.empty());
}

TEST(DeflateMax, RoundTripsThroughOurDecoderAndZlib) {
    for (int kind = 0; kind < 4; ++kind) {
        for (std::size_t n : {0u, 1u, 2u, 3u, 100u, 5000u, 70000u}) {
            const Bytes in = make(kind, n, static_cast<unsigned>(kind * 100) + static_cast<unsigned>(n));
            const Bytes gz = shrinkr::gzip_compress_max(in);
            const auto r = shrinkr::gunzip(gz, kLimit);
            ASSERT_TRUE(r.ok) << r.error << " kind " << kind << " n " << n;
            ASSERT_EQ(r.data, in);
            ASSERT_EQ(zlib_gunzip(gz, in.size()), in) << "kind " << kind << " n " << n;
        }
    }
}

TEST(DeflateMax, ManySegmentsAndMatchesAcrossThem) {
    // Small segments: matches reach back into the previous segment, and
    // several blocks are written.
    const Bytes in = testdata::runs_and_repeats(200000, 7);
    shrinkr::MaxParams p;
    p.segment = 10000;
    shrinkr::DeflateStats stats;
    const Bytes raw = shrinkr::deflate_max(in, p, &stats);
    const auto r = shrinkr::inflate_raw(raw, kLimit);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(r.data, in);
    EXPECT_GE(stats.dynamic_blocks + stats.fixed_blocks + stats.stored_blocks, 20u);
}

TEST(DeflateMax, SmallerThanFastModeOnText) {
    for (unsigned seed = 1; seed <= 3; ++seed) {
        const Bytes in = testdata::words(150000, seed);
        EXPECT_LT(shrinkr::gzip_compress_max(in).size(), shrinkr::gzip_compress(in).size()) << "seed " << seed;
    }
}

TEST(DeflateMax, BlockSplittingHelpsWhenTheDataChanges) {
    // Two halves with different alphabets: one Huffman table fits neither.
    Bytes in = testdata::small_alphabet(60000, 1, 4);
    const Bytes tail = testdata::random_bytes(60000, 2);
    for (auto b : tail) in.push_back(static_cast<std::uint8_t>('A' + b % 26));
    shrinkr::MaxParams one = {};
    one.max_blocks = 1;
    shrinkr::DeflateStats stats;
    const Bytes split = shrinkr::deflate_max(in, {}, &stats);
    EXPECT_GE(stats.dynamic_blocks, 2u);
    EXPECT_LT(split.size(), shrinkr::deflate_max(in, one).size());
}

TEST(DeflateMax, MorePassesNeverMakeItLarger) {
    const Bytes in = testdata::words(80000, 9);
    shrinkr::MaxParams p0, p5;
    p0.passes = 0;
    p5.passes = 5;
    EXPECT_LE(shrinkr::deflate_max(in, p5).size(), shrinkr::deflate_max(in, p0).size());
}

TEST(DeflateMax, RandomDataIsStoredAndBarelyGrows) {
    const Bytes in = testdata::random_bytes(300000, 3);
    shrinkr::DeflateStats stats;
    const Bytes raw = shrinkr::deflate_max(in, {}, &stats);
    EXPECT_EQ(stats.entropy_skips, 1u);
    EXPECT_LT(raw.size(), in.size() + in.size() / 1000);
    const auto r = shrinkr::inflate_raw(raw, kLimit);
    ASSERT_TRUE(r.ok);
    EXPECT_EQ(r.data, in);
}

TEST(DeflateMax, GzipHeaderSaysMaximumCompression) {
    const Bytes gz = shrinkr::gzip_compress_max(Bytes{'h', 'i'});
    EXPECT_EQ(gz[8], 2);  // XFL = 2
}

}  // namespace
