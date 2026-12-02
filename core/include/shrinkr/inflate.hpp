#pragma once
// DEFLATE decoder (RFC 1951) and gzip reader (RFC 1952).
//
// Huffman decoding uses two-level lookup tables: the first `root` bits of
// the stream index a primary table; codes longer than that point to a
// second table for the remaining bits. One lookup decodes most symbols.
// Every input is untrusted: all errors are reported, never undefined
// behaviour (fuzzed with libFuzzer + ASan/UBSan).

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace shrinkr {

struct InflateResult {
    bool ok = false;
    std::string error;               // set when !ok
    std::vector<std::uint8_t> data;  // decoded bytes
    std::size_t consumed = 0;        // input bytes used (whole bytes)
};

// Decode one raw DEFLATE stream. Output larger than `max_output` is an error.
InflateResult inflate_raw(std::span<const std::uint8_t> input, std::size_t max_output);

// Decode a .gz file (one or more members); checks CRC-32 and ISIZE.
InflateResult gunzip(std::span<const std::uint8_t> input, std::size_t max_output);

}  // namespace shrinkr
