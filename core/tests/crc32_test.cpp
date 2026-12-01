#include "shrinkr/crc32.hpp"

#include <gtest/gtest.h>

#include <string_view>
#include <vector>

namespace {

std::span<const std::uint8_t> bytes(std::string_view s) {
    return {reinterpret_cast<const std::uint8_t*>(s.data()), s.size()};
}

TEST(Crc32, EmptyInputIsZero) {
    EXPECT_EQ(shrinkr::crc32({}), 0x00000000u);
}

TEST(Crc32, StandardCheckValue) {
    // The CRC-32 "check" value from the catalogue of CRC parameters.
    EXPECT_EQ(shrinkr::crc32(bytes("123456789")), 0xCBF43926u);
}

TEST(Crc32, KnownSentence) {
    EXPECT_EQ(shrinkr::crc32(bytes("The quick brown fox jumps over the lazy dog")), 0x414FA339u);
}

TEST(Crc32, PartsGiveTheSameValueAsOneCall) {
    std::vector<std::uint8_t> data(10000);
    for (std::size_t i = 0; i < data.size(); ++i) data[i] = static_cast<std::uint8_t>(i * 31 + 7);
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
