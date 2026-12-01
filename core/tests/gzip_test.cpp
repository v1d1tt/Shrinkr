#include "shrinkr/gzip.hpp"

#include <gtest/gtest.h>

#include <random>
#include <stdexcept>
#include <vector>

namespace {

using Bytes = std::vector<std::uint8_t>;

std::uint32_t le32(const Bytes& b, std::size_t at) {
    return static_cast<std::uint32_t>(b[at]) | (static_cast<std::uint32_t>(b[at + 1]) << 8) |
           (static_cast<std::uint32_t>(b[at + 2]) << 16) | (static_cast<std::uint32_t>(b[at + 3]) << 24);
}

// Test-only reader for gzip files made of stored blocks. It checks every
// field and throws on any error. Slice 2 replaces it with the real inflate.
Bytes read_stored_gzip(const Bytes& gz, std::size_t* blocks = nullptr) {
    if (gz.size() < 18) throw std::runtime_error("too short");
    if (gz[0] != 0x1f || gz[1] != 0x8b || gz[2] != 0x08 || gz[3] != 0x00)
        throw std::runtime_error("bad header");
    std::size_t pos = 10;
    Bytes out;
    std::size_t count = 0;
    for (bool final_block = false; !final_block;) {
        if (pos + 5 > gz.size()) throw std::runtime_error("truncated block header");
        const std::uint8_t h = gz[pos];
        if ((h & 0x06) != 0) throw std::runtime_error("not a stored block");
        final_block = (h & 0x01) != 0;
        const unsigned len = static_cast<unsigned>(gz[pos + 1] | (gz[pos + 2] << 8));
        const unsigned nlen = static_cast<unsigned>(gz[pos + 3] | (gz[pos + 4] << 8));
        if ((len ^ 0xFFFFu) != nlen) throw std::runtime_error("LEN/NLEN mismatch");
        pos += 5;
        if (pos + len > gz.size()) throw std::runtime_error("truncated block");
        out.insert(out.end(), gz.begin() + static_cast<std::ptrdiff_t>(pos),
                   gz.begin() + static_cast<std::ptrdiff_t>(pos + len));
        pos += len;
        ++count;
    }
    if (pos + 8 != gz.size()) throw std::runtime_error("bad trailer length");
    if (le32(gz, pos) != shrinkr::crc32(out)) throw std::runtime_error("CRC mismatch");
    if (le32(gz, pos + 4) != static_cast<std::uint32_t>(out.size())) throw std::runtime_error("ISIZE mismatch");
    if (blocks) *blocks = count;
    return out;
}

Bytes random_bytes(std::size_t n, unsigned seed) {
    std::mt19937 rng(seed);
    Bytes b(n);
    for (auto& x : b) x = static_cast<std::uint8_t>(rng());
    return b;
}

TEST(GzipStored, HeaderIsGzipDeflate) {
    const Bytes gz = shrinkr::gzip_stored(Bytes{'h', 'i'});
    ASSERT_GE(gz.size(), 10u);
    EXPECT_EQ(gz[0], 0x1f);
    EXPECT_EQ(gz[1], 0x8b);
    EXPECT_EQ(gz[2], 0x08);  // CM = deflate
    EXPECT_EQ(gz[9], 0xff);  // OS = unknown
}

TEST(GzipStored, EmptyInputIsOneEmptyFinalBlock) {
    const Bytes gz = shrinkr::gzip_stored({});
    // 10 header + 5 block header + 8 trailer.
    EXPECT_EQ(gz.size(), 23u);
    std::size_t blocks = 0;
    EXPECT_TRUE(read_stored_gzip(gz, &blocks).empty());
    EXPECT_EQ(blocks, 1u);
}

TEST(GzipStored, RoundTripAtBlockBoundaries) {
    constexpr std::size_t M = shrinkr::GzipWriter::kMaxStoredBlock;
    for (std::size_t n : {std::size_t{1}, M - 1, M, M + 1, 2 * M, 3 * M + 17}) {
        const Bytes in = random_bytes(n, static_cast<unsigned>(n));
        std::size_t blocks = 0;
        EXPECT_EQ(read_stored_gzip(shrinkr::gzip_stored(in), &blocks), in) << "n = " << n;
        EXPECT_EQ(blocks, (n + M - 1) / M) << "n = " << n;
    }
}

TEST(GzipStored, OverheadIsFiveBytesPerBlockPlusEighteen) {
    const Bytes in = random_bytes(200000, 1);
    const std::size_t blocks = (in.size() + 65534) / 65535;
    EXPECT_EQ(shrinkr::gzip_stored(in).size(), in.size() + 18 + 5 * blocks);
}

TEST(GzipStored, UsesFullSizeBlocks) {
    // DEFLATE allows 65 535 bytes per stored block (16-bit LEN). Written as
    // a literal so the test does not trust the constant it checks.
    std::size_t blocks = 0;
    const Bytes in = random_bytes(65535, 3);
    const Bytes gz = shrinkr::gzip_stored(in);
    EXPECT_EQ(read_stored_gzip(gz, &blocks), in);
    EXPECT_EQ(blocks, 1u);
    EXPECT_EQ(gz.size(), 65535u + 23u);
}

TEST(GzipStored, StreamingInPartsEqualsOneShot) {
    const Bytes in = random_bytes(300000, 42);
    shrinkr::GzipWriter w;
    Bytes out;
    std::span<const std::uint8_t> rest(in);
    std::mt19937 rng(7);
    while (!rest.empty()) {
        const std::size_t n = std::min<std::size_t>(rng() % 90000, rest.size());
        w.update(rest.first(n), out);
        rest = rest.subspan(n);
    }
    w.finish(out);
    EXPECT_EQ(out, shrinkr::gzip_stored(in));
    EXPECT_EQ(w.crc(), shrinkr::crc32(in));
    EXPECT_EQ(w.input_size(), in.size());
}

TEST(GzipStored, UseAfterFinishThrows) {
    shrinkr::GzipWriter w;
    Bytes out;
    w.finish(out);
    EXPECT_THROW(w.finish(out), std::logic_error);
    EXPECT_THROW(w.update(Bytes{1}, out), std::logic_error);
}

}  // namespace
