#pragma once
// Big-endian byte tools for MP4 boxes (all MP4 integers are big-endian).

#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace shrinkr::mp4::detail {

struct ParseError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class Cursor {
public:
    explicit Cursor(std::span<const std::uint8_t> d) : d_(d) {}

    std::uint8_t u8() { return need(1)[0]; }
    std::uint16_t u16() {
        const auto* p = need(2);
        return static_cast<std::uint16_t>(p[0] << 8 | p[1]);
    }
    std::uint32_t u24() {
        const auto* p = need(3);
        return static_cast<std::uint32_t>(p[0]) << 16 | static_cast<std::uint32_t>(p[1]) << 8 | p[2];
    }
    std::uint32_t u32() {
        const auto* p = need(4);
        return static_cast<std::uint32_t>(p[0]) << 24 | static_cast<std::uint32_t>(p[1]) << 16 |
               static_cast<std::uint32_t>(p[2]) << 8 | p[3];
    }
    std::uint64_t u64() {
        const std::uint64_t hi = u32();
        return hi << 32 | u32();
    }
    std::string fourcc() {
        const auto* p = need(4);
        return std::string(reinterpret_cast<const char*>(p), 4);
    }
    std::span<const std::uint8_t> bytes(std::size_t n) { return {need(n), n}; }
    void skip(std::size_t n) { (void)need(n); }
    [[nodiscard]] std::size_t left() const noexcept { return d_.size() - pos_; }
    [[nodiscard]] std::size_t pos() const noexcept { return pos_; }
    [[nodiscard]] std::span<const std::uint8_t> rest() const noexcept { return d_.subspan(pos_); }

private:
    const std::uint8_t* need(std::size_t n) {
        if (n > left()) throw ParseError("box is shorter than its contents");
        const auto* p = d_.data() + pos_;
        pos_ += n;
        return p;
    }

    std::span<const std::uint8_t> d_;
    std::size_t pos_ = 0;
};

class Writer {
public:
    void u8(std::uint32_t v) { b_.push_back(static_cast<std::uint8_t>(v)); }
    void u16(std::uint32_t v) {
        u8(v >> 8);
        u8(v);
    }
    void u24(std::uint32_t v) {
        u8(v >> 16);
        u16(v & 0xFFFFu);
    }
    void u32(std::uint32_t v) {
        u16(v >> 16);
        u16(v & 0xFFFFu);
    }
    void u64(std::uint64_t v) {
        u32(static_cast<std::uint32_t>(v >> 32));
        u32(static_cast<std::uint32_t>(v));
    }
    void fourcc(const char* t) { b_.insert(b_.end(), t, t + 4); }
    void zeros(std::size_t n) { b_.insert(b_.end(), n, 0); }
    void bytes(std::span<const std::uint8_t> d) { b_.insert(b_.end(), d.begin(), d.end()); }

    // Start a box; returns its position for end().
    std::size_t begin(const char* type) {
        const std::size_t at = b_.size();
        u32(0);
        fourcc(type);
        return at;
    }
    std::size_t begin_full(const char* type, std::uint32_t version, std::uint32_t flags) {
        const std::size_t at = begin(type);
        u8(version);
        u24(flags);
        return at;
    }
    void end(std::size_t at) {
        const auto size = static_cast<std::uint32_t>(b_.size() - at);
        b_[at] = static_cast<std::uint8_t>(size >> 24);
        b_[at + 1] = static_cast<std::uint8_t>(size >> 16);
        b_[at + 2] = static_cast<std::uint8_t>(size >> 8);
        b_[at + 3] = static_cast<std::uint8_t>(size);
    }

    [[nodiscard]] std::vector<std::uint8_t>& data() noexcept { return b_; }

private:
    std::vector<std::uint8_t> b_;
};

}  // namespace shrinkr::mp4::detail
