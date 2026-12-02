#pragma once
// DEFLATE bit writer: bits go into each byte starting at the least
// significant bit (RFC 1951 section 3.1.1).

#include <cstdint>
#include <vector>

namespace shrinkr {

class BitWriter {
public:
    explicit BitWriter(std::vector<std::uint8_t>& out) : out_(out) {}

    // Write the low `n` bits of `value` (n <= 32), first bit = bit 0.
    void put(std::uint32_t value, unsigned n) {
        acc_ |= static_cast<std::uint64_t>(value & mask(n)) << count_;
        count_ += n;
        while (count_ >= 8) {
            out_.push_back(static_cast<std::uint8_t>(acc_ & 0xFFu));
            acc_ >>= 8;
            count_ -= 8;
        }
    }

    // Huffman codes are defined most significant bit first, so they are
    // reversed before they go into the LSB-first stream.
    void put_code(std::uint32_t code, unsigned len) { put(reverse(code, len), len); }

    // Pad with zero bits up to the next byte boundary.
    void align() {
        if (count_ > 0) put(0, 8 - count_);
    }

    [[nodiscard]] unsigned pending_bits() const noexcept { return count_; }

    static std::uint32_t reverse(std::uint32_t code, unsigned len) {
        std::uint32_t r = 0;
        for (unsigned i = 0; i < len; ++i) {
            r = (r << 1) | (code & 1u);
            code >>= 1;
        }
        return r;
    }

private:
    static std::uint32_t mask(unsigned n) { return n >= 32 ? 0xFFFFFFFFu : ((1u << n) - 1u); }

    std::vector<std::uint8_t>& out_;
    std::uint64_t acc_ = 0;
    unsigned count_ = 0;
};

}  // namespace shrinkr
