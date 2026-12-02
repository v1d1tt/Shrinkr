#include "shrinkr/crc32.hpp"

#include <gtest/gtest.h>

#include <string_view>

#include "test_data.hpp"

namespace {

std::span<const std::uint8_t> bytes(std::string_view s) {
    return {reinterpret_cast<const std::uint8_t*>(s.data()), s.size()};
}

TEST(Crc32, EmptyInputIsZero) {
    EXPECT_EQ(shrinkr::crc32({}), 0x00000000u);
    EXPECT_EQ(shrinkr::crc32_bytewise({}), 0x00000000u);
}

TEST(Crc32, StandardCheckValue) {
    // The CRC-32 "check" value from the catalogue of CRC parameters.
    EXPECT_EQ(shrinkr::crc32(bytes("123456789")), 0xCBF43926u);
    EXPECT_EQ(shrinkr::crc32_bytewise(bytes("123456789")), 0xCBF43926u);
}

TEST(Crc32, KnownSentence) {
    EXPECT_EQ(shrinkr::crc32(bytes("The quick brown fox jumps over the lazy dog")), 0x414FA339u);
}

TEST(Crc32, SlicingBy8EqualsByteTableForEveryLengthAndOffset) {
    const auto data = testdata::random_bytes(300, 5);
    for (std::size_t off = 0; off < 9; ++off) {
        for (std::size_t len = 0; off + len <= data.size(); len += 7) {
            const auto part = std::span(data).subspan(off, len);
            ASSERT_EQ(shrinkr::crc32(part), shrinkr::crc32_bytewise(part)) << off << " " << len;
        }
    }
}

TEST(Crc32, PartsGiveTheSameValueAsOneCall) {
    const auto data = testdata::random_bytes(10000, 6);
    shrinkr::Crc32 c;
    std::span<const std::uint8_t> rest(data);
    for (std::size_t part = 1; !rest.empty(); part = part * 3 + 1) {
        const auto n = std::min(part, rest.size());
        c.update(rest.first(n));
        rest = rest.subspan(n);
    }
    EXPECT_EQ(c.value(), shrinkr::crc32(data));
}

}  // namespace
