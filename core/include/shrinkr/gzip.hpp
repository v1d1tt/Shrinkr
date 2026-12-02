#pragma once
// gzip writer (RFC 1952) around our DEFLATE compressor.

#include <cstdint>
#include <span>
#include <vector>

#include "shrinkr/crc32.hpp"
#include "shrinkr/deflate.hpp"

namespace shrinkr {

// Streaming writer: call update() with input in any number of parts, then
// finish() once. Each call appends the bytes that are ready to `out`.
class GzipWriter {
public:
    void update(std::span<const std::uint8_t> input, std::vector<std::uint8_t>& out);
    void finish(std::vector<std::uint8_t>& out);

    [[nodiscard]] std::uint32_t crc() const noexcept { return crc_.value(); }
    [[nodiscard]] std::uint64_t input_size() const noexcept { return input_size_; }
    [[nodiscard]] bool finished() const noexcept { return finished_; }
    [[nodiscard]] const DeflateStats& stats() const noexcept { return deflater_.stats(); }

private:
    void write_header(std::vector<std::uint8_t>& out);

    Deflater deflater_;
    Crc32 crc_;
    std::uint64_t input_size_ = 0;
    bool header_written_ = false;
    bool finished_ = false;
};

// One-shot helper.
[[nodiscard]] std::vector<std::uint8_t> gzip_compress(std::span<const std::uint8_t> input);

}  // namespace shrinkr
