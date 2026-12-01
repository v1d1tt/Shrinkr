#pragma once
// gzip writer (RFC 1952) around a DEFLATE stream (RFC 1951).
// Slice 1: DEFLATE "stored" blocks only (no compression yet). The output
// is a valid .gz file that any gunzip opens.

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "shrinkr/crc32.hpp"

namespace shrinkr {

// Streaming writer: call update() with input in any number of parts, then
// finish() once. Each call appends the bytes that are ready to `out`.
class GzipWriter {
public:
    // A stored block holds at most 65 535 bytes (LEN is 16 bits).
    static constexpr std::size_t kMaxStoredBlock = 65535;

    void update(std::span<const std::uint8_t> input, std::vector<std::uint8_t>& out);
    void finish(std::vector<std::uint8_t>& out);

    [[nodiscard]] std::uint32_t crc() const noexcept { return crc_.value(); }
    [[nodiscard]] std::uint64_t input_size() const noexcept { return input_size_; }
    [[nodiscard]] bool finished() const noexcept { return finished_; }

private:
    void write_header(std::vector<std::uint8_t>& out);
    void write_stored_block(bool final_block, std::vector<std::uint8_t>& out);

    std::vector<std::uint8_t> pending_;  // input not yet written as a block
    Crc32 crc_;
    std::uint64_t input_size_ = 0;
    bool header_written_ = false;
    bool finished_ = false;
};

// One-shot helper.
[[nodiscard]] std::vector<std::uint8_t> gzip_stored(std::span<const std::uint8_t> input);

}  // namespace shrinkr
