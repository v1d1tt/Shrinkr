#pragma once
// CRC-32 (IEEE 802.3, reflected polynomial 0xEDB88320), as used by gzip.

#include <cstdint>
#include <span>

namespace shrinkr {

// Running CRC-32. Feed bytes in any number of parts; value() is the same
// as one call over all the bytes. Uses slicing-by-8: eight 256-entry
// tables, eight input bytes per step.
class Crc32 {
public:
    void update(std::span<const std::uint8_t> bytes) noexcept;
    [[nodiscard]] std::uint32_t value() const noexcept { return ~state_; }

private:
    std::uint32_t state_ = 0xFFFFFFFFu;
};

// One-shot helper (slicing-by-8).
[[nodiscard]] std::uint32_t crc32(std::span<const std::uint8_t> bytes) noexcept;

// The textbook version: one table, one byte per step. Kept to test and
// benchmark slicing-by-8 against.
[[nodiscard]] std::uint32_t crc32_bytewise(std::span<const std::uint8_t> bytes) noexcept;

}  // namespace shrinkr
