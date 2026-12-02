#include "shrinkr/gzip.hpp"

#include <stdexcept>

namespace shrinkr {

void GzipWriter::write_header(std::vector<std::uint8_t>& out) {
    // ID1 ID2 = 1f 8b, CM = 8 (deflate), FLG = 0 (no name, no extra),
    // MTIME = 0 (unknown), XFL = 0, OS = 255 (unknown).
    const std::uint8_t header[10] = {0x1f, 0x8b, 0x08, 0x00, 0, 0, 0, 0, 0x00, 0xff};
    out.insert(out.end(), std::begin(header), std::end(header));
    header_written_ = true;
}

void GzipWriter::update(std::span<const std::uint8_t> input, std::vector<std::uint8_t>& out) {
    if (finished_) throw std::logic_error("GzipWriter::update after finish");
    if (!header_written_) write_header(out);
    crc_.update(input);
    input_size_ += input.size();
    deflater_.update(input, out);
}

void GzipWriter::finish(std::vector<std::uint8_t>& out) {
    if (finished_) throw std::logic_error("GzipWriter::finish called twice");
    if (!header_written_) write_header(out);
    deflater_.finish(out);
    const std::uint32_t trailer[2] = {crc_.value(), static_cast<std::uint32_t>(input_size_ & 0xFFFFFFFFu)};
    for (std::uint32_t v : trailer) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>((v >> (8 * i)) & 0xFFu));
    }
    finished_ = true;
}

std::vector<std::uint8_t> gzip_compress(std::span<const std::uint8_t> input) {
    GzipWriter w;
    std::vector<std::uint8_t> out;
    w.update(input, out);
    w.finish(out);
    return out;
}

}  // namespace shrinkr
