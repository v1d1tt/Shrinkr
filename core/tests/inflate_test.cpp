// Decoder tests: hand-built streams and every error path.
#include "shrinkr/inflate.hpp"

#include <gtest/gtest.h>

#include "shrinkr/bit_writer.hpp"
#include "shrinkr/gzip.hpp"
#include "test_data.hpp"

namespace {

using testdata::Bytes;
constexpr std::size_t kLimit = 1 << 24;

std::string error_of(const Bytes& raw) {
    const auto r = shrinkr::inflate_raw(raw, kLimit);
    EXPECT_FALSE(r.ok);
    return r.error;
}

TEST(Inflate, FixedBlockWithAMatch) {
    // "abcabcabc": literals a b c, then length 6 distance 3, fixed codes.
    Bytes raw;
    shrinkr::BitWriter bw(raw);
    bw.put(1, 1);  // BFINAL
    bw.put(1, 2);  // fixed
    for (char c : {'a', 'b', 'c'}) bw.put_code(0x30 + static_cast<unsigned>(c), 8);  // 0-143: 0x30 + sym
    bw.put_code(260 - 256, 7);  // length 6 = symbol 260 (256-279: 7 bits, code sym - 256)
    bw.put_code(2, 5);          // distance 3 = code 2
    bw.put_code(0, 7);          // end of block (256)
    bw.align();
    const auto r = shrinkr::inflate_raw(raw, kLimit);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(std::string(r.data.begin(), r.data.end()), "abcabcabc");
    EXPECT_EQ(r.consumed, raw.size());
}

TEST(Inflate, StoredBlock) {
    const Bytes raw = {0x01, 0x03, 0x00, 0xFC, 0xFF, 'x', 'y', 'z'};
    const auto r = shrinkr::inflate_raw(raw, kLimit);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(std::string(r.data.begin(), r.data.end()), "xyz");
}

TEST(Inflate, RejectsBlockType3) { EXPECT_EQ(error_of({0x07}), "invalid block type 3"); }

TEST(Inflate, RejectsBadStoredLength) {
    EXPECT_EQ(error_of({0x01, 0x03, 0x00, 0x00, 0x00, 'x', 'y', 'z'}), "stored block length check failed");
}

TEST(Inflate, RejectsTruncatedStoredBlock) {
    EXPECT_EQ(error_of({0x01, 0x05, 0x00, 0xFA, 0xFF, 'x'}), "stored block runs past the end");
}

TEST(Inflate, RejectsEmptyInput) { EXPECT_EQ(error_of({}), "unexpected end of data"); }

TEST(Inflate, RejectsDistanceBeforeStart) {
    Bytes raw;
    shrinkr::BitWriter bw(raw);
    bw.put(1, 1);
    bw.put(1, 2);
    bw.put_code(0x30 + 'a', 8);
    bw.put_code(257 - 256, 7);  // length 3
    bw.put_code(1, 5);          // distance 2, but only 1 byte exists
    bw.put_code(0, 7);
    bw.align();
    EXPECT_EQ(error_of(raw), "distance points before the start");
}

TEST(Inflate, RejectsInvalidDistanceSymbol) {
    Bytes raw;
    shrinkr::BitWriter bw(raw);
    bw.put(1, 1);
    bw.put(1, 2);
    bw.put_code(0x30 + 'a', 8);
    bw.put_code(257 - 256, 7);
    bw.put_code(30, 5);  // distance symbols 30 and 31 do not exist
    bw.align();
    EXPECT_EQ(error_of(raw), "invalid distance symbol");
}

TEST(Inflate, RejectsOverSubscribedCode) {
    // Dynamic header where all 19 code-length codes have length 1.
    Bytes raw;
    shrinkr::BitWriter bw(raw);
    bw.put(1, 1);
    bw.put(2, 2);
    bw.put(0, 5);
    bw.put(0, 5);
    bw.put(15, 4);  // 19 code-length codes
    for (int i = 0; i < 19; ++i) bw.put(1, 3);
    bw.align();
    EXPECT_EQ(error_of(raw), "over-subscribed Huffman code");
}

TEST(Inflate, RejectsRepeatWithNoPreviousLength) {
    // Dynamic header whose first code length is symbol 16 ("repeat the
    // previous length"), but there is no previous length yet.
    Bytes raw;
    shrinkr::BitWriter bw(raw);
    bw.put(1, 1);
    bw.put(2, 2);
    bw.put(0, 5);  // HLIT = 257
    bw.put(0, 5);  // HDIST = 1
    bw.put(0, 4);  // HCLEN = 4: lengths for symbols 16, 17, 18, 0
    for (unsigned len : {1u, 1u, 0u, 0u}) bw.put(len, 3);
    bw.put_code(0, 1);  // symbol 16 (canonical code 0)
    bw.put(0, 2);       // repeat 3 times
    bw.align();
    EXPECT_EQ(error_of(raw), "repeat with no previous length");
}

TEST(Inflate, OutputLimitStopsADecompressionBomb) {
    const Bytes in(1 << 20, 'a');
    const auto gz = shrinkr::gzip_compress(in);
    EXPECT_LT(gz.size(), 5000u);
    const auto r = shrinkr::gunzip(gz, 1000);
    EXPECT_FALSE(r.ok);
    EXPECT_EQ(r.error, "output is larger than the limit");
    EXPECT_TRUE(shrinkr::gunzip(gz, in.size()).ok);
}

TEST(Gunzip, ChecksCrcAndSize) {
    auto gz = shrinkr::gzip_compress(testdata::words(1000, 1));
    auto bad_crc = gz;
    bad_crc[bad_crc.size() - 8] ^= 1;
    EXPECT_EQ(shrinkr::gunzip(bad_crc, kLimit).error, "CRC-32 does not match");
    auto bad_size = gz;
    bad_size[bad_size.size() - 1] ^= 1;
    EXPECT_EQ(shrinkr::gunzip(bad_size, kLimit).error, "ISIZE does not match");
    EXPECT_EQ(shrinkr::gunzip(Bytes{'P', 'K', 3, 4}, kLimit).error, "too short for a gzip member");
}

TEST(Gunzip, ReadsOptionalHeaderFieldsAndManyMembers) {
    const Bytes a = testdata::words(500, 1), b = testdata::words(700, 2);
    auto gz_a = shrinkr::gzip_compress(a);
    // Add FEXTRA, FNAME and FCOMMENT to the first member's header.
    gz_a[3] = 0x04 | 0x08 | 0x10;
    const Bytes extra = {3, 0, 'x', 'y', 'z', 'n', 'a', 'm', 'e', 0, 'c', 0};
    gz_a.insert(gz_a.begin() + 10, extra.begin(), extra.end());
    const auto gz_b = shrinkr::gzip_compress(b);
    Bytes both = gz_a;
    both.insert(both.end(), gz_b.begin(), gz_b.end());
    const auto r = shrinkr::gunzip(both, kLimit);
    ASSERT_TRUE(r.ok) << r.error;
    Bytes ab = a;
    ab.insert(ab.end(), b.begin(), b.end());
    EXPECT_EQ(r.data, ab);
}

}  // namespace
