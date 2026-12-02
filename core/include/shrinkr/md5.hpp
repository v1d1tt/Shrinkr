#pragma once
// MD5 (RFC 1321). FLAC stores the MD5 of the decoded audio in STREAMINFO, and
// Web Crypto has no MD5, so the core has its own. Not for security.

#include <array>
#include <cstdint>
#include <span>
#include <string>

namespace shrinkr {

class Md5 {
public:
    Md5() noexcept;
    void update(std::span<const std::uint8_t> data) noexcept;
    // Pads, appends the bit length and returns the 16-byte digest. Call once.
    [[nodiscard]] std::array<std::uint8_t, 16> finish() noexcept;

private:
    void block(const std::uint8_t* p) noexcept;

    std::array<std::uint32_t, 4> s_;
    std::array<std::uint8_t, 64> buf_{};
    std::size_t buf_len_ = 0;
    std::uint64_t total_ = 0;
};

[[nodiscard]] std::array<std::uint8_t, 16> md5(std::span<const std::uint8_t> data) noexcept;
[[nodiscard]] std::string to_hex(std::span<const std::uint8_t> bytes);

}  // namespace shrinkr
