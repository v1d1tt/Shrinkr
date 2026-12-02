// Differential tests against zlib, the reference implementation:
// our decoder must read zlib's output, and zlib must read ours.
#include <gtest/gtest.h>
#include <zlib.h>

#include "shrinkr/gzip.hpp"
#include "shrinkr/inflate.hpp"
#include "test_data.hpp"

namespace {

using testdata::Bytes;

Bytes zlib_gzip(const Bytes& in, int level, int strategy) {
    z_stream s{};
    // windowBits 15 + 16 = gzip wrapper.
    EXPECT_EQ(deflateInit2(&s, level, Z_DEFLATED, 15 + 16, 8, strategy), Z_OK);
    Bytes out(deflateBound(&s, static_cast<uLong>(in.size())) + 64);
    s.next_in = const_cast<Bytef*>(in.data());
    s.avail_in = static_cast<uInt>(in.size());
    s.next_out = out.data();
    s.avail_out = static_cast<uInt>(out.size());
    EXPECT_EQ(deflate(&s, Z_FINISH), Z_STREAM_END);
    out.resize(s.total_out);
    deflateEnd(&s);
    return out;
}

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

std::vector<Bytes> samples() {
    return {Bytes{},
            Bytes{'x'},
            testdata::words(100000, 1),
            testdata::small_alphabet(80000, 2),
            testdata::runs_and_repeats(300000, 3),
            testdata::random_bytes(70000, 4)};
}

TEST(ZlibDiff, OurInflateReadsZlibAtEveryLevelAndStrategy) {
    for (const auto& in : samples()) {
        for (int level = 0; level <= 9; ++level) {
            for (int strategy : {Z_DEFAULT_STRATEGY, Z_FILTERED, Z_HUFFMAN_ONLY, Z_RLE, Z_FIXED}) {
                const auto r = shrinkr::gunzip(zlib_gzip(in, level, strategy), in.size());
                ASSERT_TRUE(r.ok) << r.error << " level " << level << " strategy " << strategy;
                ASSERT_EQ(r.data, in);
            }
        }
    }
}

TEST(ZlibDiff, ZlibReadsOurOutput) {
    for (const auto& in : samples()) {
        EXPECT_EQ(zlib_gunzip(shrinkr::gzip_compress(in), in.size()), in);
    }
}

}  // namespace
