#pragma once
// FLAC bit tools. FLAC packs bits most significant bit first (RFC 9639
// section 9), the opposite of DEFLATE, so it has its own writer and reader.

#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace shrinkr::flac::detail {

// CRC-8, polynomial x^8 + x^2 + x + 1 (0x07), init 0: the frame header check.
std::uint8_t crc8(std::span<const std::uint8_t> data) noexcept;
// CRC-16, polynomial x^16 + x^15 + x^2 + 1 (0x8005), init 0: the frame check.
std::uint16_t crc16(std::span<const std::uint8_t> data) noexcept;

class MsbWriter {
public:
    explicit MsbWriter(std::vector<std::uint8_t>& out) : out_(out) {}

    // Write the low `n` bits of `v` (n <= 32), highest bit first.
    void put(std::uint64_t v, unsigned n) {
        if (n == 0) return;
        acc_ = (acc_ << n) | (v & ((std::uint64_t{1} << n) - 1));
        count_ += n;
        while (count_ >= 8) {
            count_ -= 8;
            out_.push_back(static_cast<std::uint8_t>(acc_ >> count_));
        }
        acc_ &= (std::uint64_t{1} << count_) - 1;
    }
    // Two's complement in `n` bits.
    void put_signed(std::int64_t v, unsigned n) { put(static_cast<std::uint64_t>(v), n); }
    // `q` zero bits, then a one bit.
    void put_unary(std::uint64_t q) {
        while (q >= 32) {
            put(0, 32);
            q -= 32;
        }
        put(1, static_cast<unsigned>(q) + 1);
    }
    void align() {
        if (count_ > 0) put(0, 8 - count_);
    }
    [[nodiscard]] bool aligned() const noexcept { return count_ == 0; }

private:
    std::vector<std::uint8_t>& out_;
    std::uint64_t acc_ = 0;
    unsigned count_ = 0;
};

struct FormatError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class MsbReader {
public:
    explicit MsbReader(std::span<const std::uint8_t> data) : data_(data) {}

    std::uint32_t get(unsigned n) {  // n <= 32
        std::uint64_t v = 0;
        for (unsigned i = 0; i < n; ++i) v = (v << 1) | bit();
        return static_cast<std::uint32_t>(v);
    }
    std::uint64_t get64(unsigned n) {  // n <= 64
        std::uint64_t v = 0;
        for (unsigned i = 0; i < n; ++i) v = (v << 1) | bit();
        return v;
    }
    std::int64_t get_signed(unsigned n) {
        if (n == 0) return 0;
        const std::uint64_t v = get64(n);
        const std::uint64_t sign = std::uint64_t{1} << (n - 1);
        return static_cast<std::int64_t>(v ^ sign) - static_cast<std::int64_t>(sign);
    }
    std::uint64_t get_unary() {
        std::uint64_t q = 0;
        while (bit() == 0) ++q;
        return q;
    }
    void align() { bitpos_ = (bitpos_ + 7) & ~std::size_t{7}; }
    // Skip whole bytes (the reader must be byte aligned).
    void skip_bytes(std::size_t n) {
        if (n > data_.size() - (bitpos_ >> 3)) throw FormatError("unexpected end of FLAC data");
        bitpos_ += n * 8;
    }
    [[nodiscard]] std::size_t byte_pos() const noexcept { return bitpos_ >> 3; }
    [[nodiscard]] bool aligned() const noexcept { return (bitpos_ & 7) == 0; }

private:
    std::uint32_t bit() {
        if ((bitpos_ >> 3) >= data_.size()) throw FormatError("unexpected end of FLAC data");
        const std::uint32_t b = (data_[bitpos_ >> 3] >> (7 - (bitpos_ & 7))) & 1u;
        ++bitpos_;
        return b;
    }

    std::span<const std::uint8_t> data_;
    std::size_t bitpos_ = 0;
};

}  // namespace shrinkr::flac::detail
