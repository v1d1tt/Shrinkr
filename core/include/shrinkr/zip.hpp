#pragma once
// ZIP archive writer and reader (PKWARE APPNOTE 6.3), no ZIP64.
//
// Layout: for each file a local header (30 bytes + name) and its data,
// then the central directory (46 bytes + name per file) and the end
// record (22 bytes). Each file is DEFLATE (method 8) from our own
// compressor, or stored (method 0) when DEFLATE would make it larger.
// Names are UTF-8 (general purpose flag bit 11).
//
// The reader treats every input as untrusted: every offset and size is
// checked in 64-bit arithmetic before use, and errors are reported, never
// undefined behaviour (fuzzed with libFuzzer + ASan/UBSan).

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace shrinkr {

class ZipWriter {
public:
    // max_mode: DEFLATE with max mode instead of fast mode.
    explicit ZipWriter(bool max_mode = false) : max_mode_(max_mode) {}

    // MS-DOS date (high 16 bits) and time (low 16 bits): 1980-01-01 00:00.
    static constexpr std::uint32_t kDos1980 = 0x00210000u;
    // Without ZIP64, sizes and offsets must stay below 0xFFFFFFFF and the
    // archive holds at most 65 535 files.
    static constexpr std::uint64_t kMaxSize = 0xFFFFFFFEu;
    static constexpr std::size_t kMaxEntries = 0xFFFF;

    // Compress `data` and append it as one file. Throws std::length_error
    // when a limit above is passed, std::invalid_argument for an empty name
    // or one longer than 65 535 bytes, std::logic_error after finish().
    void add(std::string_view name, std::span<const std::uint8_t> data, std::uint32_t dos_time = kDos1980);

    // Write the central directory and the end record; returns the archive.
    [[nodiscard]] std::vector<std::uint8_t> finish();

    [[nodiscard]] std::size_t entries() const noexcept { return central_count_; }

private:
    bool max_mode_;
    bool finished_ = false;
    std::vector<std::uint8_t> out_;      // local headers and data
    std::vector<std::uint8_t> central_;  // central directory
    std::size_t central_count_ = 0;
};

// One-shot helper for a single file.
[[nodiscard]] std::vector<std::uint8_t> zip_compress(std::string_view name, std::span<const std::uint8_t> data,
                                                     bool max_mode = false);

struct ZipEntry {
    std::string name;
    std::uint16_t method = 0;  // 0 stored, 8 DEFLATE
    std::uint32_t crc32 = 0;
    std::uint64_t packed_size = 0;
    std::vector<std::uint8_t> data;  // decoded bytes
};

struct ZipReadResult {
    bool ok = false;
    std::string error;  // set when !ok
    std::vector<ZipEntry> entries;
};

// Read every file of a ZIP archive and check each CRC-32. All decoded
// files together larger than `max_output` bytes is an error.
[[nodiscard]] ZipReadResult zip_read(std::span<const std::uint8_t> input, std::size_t max_output);

}  // namespace shrinkr
