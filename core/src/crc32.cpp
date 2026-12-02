#include "shrinkr/crc32.hpp"

#include <array>

namespace shrinkr {
namespace {

using Tables = std::array<std::array<std::uint32_t, 256>, 8>;

// t[0][n] = CRC of the single byte n.
// t[k][n] = CRC of byte n followed by k zero bytes, so eight table
// lookups advance the CRC over eight bytes at once.
constexpr Tables make_tables() {
    Tables t{};
    for (std::uint32_t n = 0; n < 256; ++n) {
        std::uint32_t c = n;
        for (int k = 0; k < 8; ++k) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        t[0][n] = c;
    }
    for (std::uint32_t n = 0; n < 256; ++n) {
        for (std::size_t k = 1; k < 8; ++k) t[k][n] = t[0][t[k - 1][n] & 0xFFu] ^ (t[k - 1][n] >> 8);
    }
    return t;
}

constexpr Tables kT = make_tables();

std::uint32_t update_bytewise(std::uint32_t c, const std::uint8_t* p, std::size_t n) noexcept {
    for (std::size_t i = 0; i < n; ++i) c = kT[0][(c ^ p[i]) & 0xFFu] ^ (c >> 8);
    return c;
}

std::uint32_t update_slice8(std::uint32_t c, const std::uint8_t* p, std::size_t n) noexcept {
    while (n >= 8) {
        // Little-endian reads, written out so the code does not depend on
        // the machine's byte order or on unaligned loads.
        const std::uint32_t lo = c ^ (std::uint32_t{p[0]} | std::uint32_t{p[1]} << 8 |
                                      std::uint32_t{p[2]} << 16 | std::uint32_t{p[3]} << 24);
        const std::uint32_t hi = std::uint32_t{p[4]} | std::uint32_t{p[5]} << 8 | std::uint32_t{p[6]} << 16 |
                                 std::uint32_t{p[7]} << 24;
        c = kT[7][lo & 0xFFu] ^ kT[6][(lo >> 8) & 0xFFu] ^ kT[5][(lo >> 16) & 0xFFu] ^ kT[4][lo >> 24] ^
            kT[3][hi & 0xFFu] ^ kT[2][(hi >> 8) & 0xFFu] ^ kT[1][(hi >> 16) & 0xFFu] ^ kT[0][hi >> 24];
        p += 8;
        n -= 8;
    }
    return update_bytewise(c, p, n);
}

}  // namespace

void Crc32::update(std::span<const std::uint8_t> bytes) noexcept {
    state_ = update_slice8(state_, bytes.data(), bytes.size());
}

std::uint32_t crc32(std::span<const std::uint8_t> bytes) noexcept {
    Crc32 c;
    c.update(bytes);
    return c.value();
}

std::uint32_t crc32_bytewise(std::span<const std::uint8_t> bytes) noexcept {
    return ~update_bytewise(0xFFFFFFFFu, bytes.data(), bytes.size());
}

}  // namespace shrinkr
