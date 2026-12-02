// The .shr format: round trips, the header layout, and damaged input.
#include "shrinkr/shr.hpp"

#include <gtest/gtest.h>

#include "shrinkr/gzip.hpp"
#include "test_data.hpp"

namespace {

using testdata::Bytes;
constexpr std::size_t kLimit = std::size_t{1} << 30;

Bytes make(int kind, std::size_t n, unsigned seed) {
    switch (kind) {
        case 0: return testdata::random_bytes(n, seed);
        case 1: return testdata::small_alphabet(n, seed);
        case 2: return testdata::words(n, seed);
        default: return testdata::runs_and_repeats(n, seed);
    }
}

TEST(Shr, RoundTripsAtManySizes) {
    for (int kind = 0; kind < 4; ++kind) {
        for (std::size_t n : {0u, 1u, 2u, 49u, 50u, 51u, 1000u, 40000u}) {
            const Bytes in = make(kind, n, static_cast<unsigned>(n) + 3u);
            const auto r = shrinkr::shr_decompress(shrinkr::shr_compress(in), kLimit);
            ASSERT_TRUE(r.ok) << r.error << " kind " << kind << " n " << n;
            ASSERT_EQ(r.data, in);
        }
    }
}

TEST(Shr, ManySmallBlocksAndStreamingParts) {
    // 1 KB blocks; input fed in odd-sized parts.
    const Bytes in = testdata::runs_and_repeats(25000, 8);
    shrinkr::ShrWriter w(10);
    Bytes out;
    for (std::size_t at = 0; at < in.size(); at += 777) {
        w.update(std::span(in).subspan(at, std::min<std::size_t>(777, in.size() - at)), out);
    }
    w.finish(out);
    EXPECT_EQ(out, shrinkr::shr_compress(in, 10));
    const auto r = shrinkr::shr_decompress(out, kLimit);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(r.data, in);
}

TEST(Shr, HeaderLayout) {
    const Bytes f = shrinkr::shr_compress(Bytes{'h', 'i'});
    ASSERT_GE(f.size(), 6u + 20u + 12u);
    EXPECT_EQ(f[0], 0x89);
    EXPECT_EQ(f[1], 'S');
    EXPECT_EQ(f[2], 'H');
    EXPECT_EQ(f[3], 'R');
    EXPECT_EQ(f[4], 1);   // version
    EXPECT_EQ(f[5], 20);  // 1 MiB blocks
    EXPECT_EQ(f[6], 2);   // first block: 2 bytes
    EXPECT_TRUE(shrinkr::is_shr(f));
    // End: raw_len 0, then the total as 64 bits.
    const Bytes end(f.end() - 12, f.end());
    EXPECT_EQ(end, (Bytes{0, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0}));
}

TEST(Shr, SmallerThanGzipOnText) {
    const Bytes in = testdata::words(200000, 4);
    EXPECT_LT(shrinkr::shr_compress(in).size(), shrinkr::gzip_compress(in).size());
}

TEST(Shr, LargeBlocksUseSeveralTables) {
    // Byte 6 is the first block; its payload starts after 20 bytes with
    // the number of tables.
    // Two parts with different statistics.
    Bytes mixed = testdata::words(150000, 5);
    const Bytes other = testdata::small_alphabet(150000, 6, 3);
    mixed.insert(mixed.end(), other.begin(), other.end());
    const Bytes big = shrinkr::shr_compress(mixed);
    EXPECT_GT(big[6 + 20], 1);
    const Bytes tiny = shrinkr::shr_compress(testdata::words(300, 5));
    EXPECT_EQ(tiny[6 + 20], 1);
}

TEST(Shr, RejectsOtherFilesAndNewerVersions) {
    EXPECT_EQ(shrinkr::shr_decompress(Bytes{'h', 'i'}, kLimit).error, "not a .shr file");
    Bytes f = shrinkr::shr_compress(Bytes{'h', 'i'});
    f[4] = 2;
    EXPECT_EQ(shrinkr::shr_decompress(f, kLimit).error, "unsupported .shr version 2");
}

TEST(Shr, FindsTheDamagedBlockByItsCrc) {
    const Bytes in = testdata::words(5000, 2);
    Bytes f = shrinkr::shr_compress(in, 10);
    f[6 + 4] ^= 1;  // the first block's CRC-32
    const auto r = shrinkr::shr_decompress(f, kLimit);
    EXPECT_FALSE(r.ok);
    EXPECT_EQ(r.error, "CRC-32 mismatch in .shr block 0");
}

TEST(Shr, EveryTruncationAndEveryFlippedByteFailsCleanly) {
    const Bytes in = testdata::words(3000, 6);
    const Bytes f = shrinkr::shr_compress(in, 10);
    for (std::size_t len = 0; len < f.size(); ++len) {
        EXPECT_FALSE(shrinkr::shr_decompress(std::span(f).first(len), kLimit).ok) << "length " << len;
    }
    for (std::size_t i = 0; i < f.size(); ++i) {
        Bytes g = f;
        g[i] ^= 0x10;
        const auto r = shrinkr::shr_decompress(g, kLimit);
        // A flip may still decode (for example in an unused bit), but only
        // to the original bytes: every block has a CRC-32.
        if (r.ok) {
            EXPECT_EQ(r.data, in) << "byte " << i;
        }
    }
}

TEST(Shr, ExtraBytesAndTheOutputLimit) {
    const Bytes in = testdata::words(4000, 1);
    Bytes f = shrinkr::shr_compress(in);
    EXPECT_EQ(shrinkr::shr_decompress(f, in.size() - 1).error, "output is larger than the limit");
    EXPECT_TRUE(shrinkr::shr_decompress(f, in.size()).ok);
    f.push_back(0);
    EXPECT_EQ(shrinkr::shr_decompress(f, kLimit).error, "extra bytes after the end of the .shr file");
}

}  // namespace
