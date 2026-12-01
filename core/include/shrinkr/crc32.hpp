#pragma once
// CRC-32 (IEEE 802.3, reflected polynomial 0xEDB88320), as used by gzip.

#include <cstdint>
#include <span>

namespace shrinkr {

// Running CRC-32. Feed bytes in any number of parts; value() is the same
// as one call over all the bytes.
class Crc32 {
public:
    void update(std::span<const std::uint8_t> bytes) noexcept;
    [[nodiscard]] std::uint32_t value() const noexcept { return ~state_; }

private:
    std::uint32_t state_ = 0xFFFFFFFFu;
};

// One-shot helper.
[[nodiscard]] std::uint32_t crc32(std::span<const std::uint8_t> bytes) noexcept;

}  // namespace shrinkr
