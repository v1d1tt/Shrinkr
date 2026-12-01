#include "shrinkr/gzip.hpp"

#include <algorithm>
#include <stdexcept>

namespace shrinkr {
namespace {

void put_le16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    out.push_back(static_cast<std::uint8_t>(v >> 8));
}

void put_le32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<std::uint8_t>((v >> (8 * i)) & 0xFFu));
    }
}

}  // namespace

void GzipWriter::write_header(std::vector<std::uint8_t>& out) {
    // ID1 ID2 = 1f 8b, CM = 8 (deflate), FLG = 0 (no name, no extra),
    // MTIME = 0 (unknown), XFL = 0, OS = 255 (unknown).
    const std::uint8_t header[10] = {0x1f, 0x8b, 0x08, 0x00, 0, 0, 0, 0, 0x00, 0xff};
    out.insert(out.end(), std::begin(header), std::end(header));
    header_written_ = true;
}

void GzipWriter::write_stored_block(bool final_block, std::vector<std::uint8_t>& out) {
    const std::size_t len = pending_.size();  // always <= kMaxStoredBlock
    // Block header: BFINAL in bit 0, BTYPE = 00 (stored) in bits 1-2. Every
    // block starts on a byte boundary here, so the rest of the byte is
    // padding and LEN/NLEN follow at once.
    out.push_back(final_block ? 0x01 : 0x00);
    put_le16(out, static_cast<std::uint16_t>(len));
    put_le16(out, static_cast<std::uint16_t>(~len & 0xFFFFu));
    out.insert(out.end(), pending_.begin(), pending_.end());
    pending_.clear();
}

void GzipWriter::update(std::span<const std::uint8_t> input, std::vector<std::uint8_t>& out) {
    if (finished_) throw std::logic_error("GzipWriter::update after finish");
    if (!header_written_) write_header(out);
    crc_.update(input);
    input_size_ += input.size();
    // pending_ never holds more than one block. A full block is written
    // only when more input arrives, because only finish() knows which
    // block is the final one. O(n) in total.
    while (!input.empty()) {
        if (pending_.size() == kMaxStoredBlock) write_stored_block(false, out);
        const std::size_t take = std::min(kMaxStoredBlock - pending_.size(), input.size());
        pending_.insert(pending_.end(), input.begin(), input.begin() + static_cast<std::ptrdiff_t>(take));
        input = input.subspan(take);
    }
}

void GzipWriter::finish(std::vector<std::uint8_t>& out) {
    if (finished_) throw std::logic_error("GzipWriter::finish called twice");
    if (!header_written_) write_header(out);
    write_stored_block(true, out);  // may be empty (LEN = 0) for empty input
    put_le32(out, crc_.value());
    put_le32(out, static_cast<std::uint32_t>(input_size_ & 0xFFFFFFFFu));  // ISIZE = size mod 2^32
    finished_ = true;
}

std::vector<std::uint8_t> gzip_stored(std::span<const std::uint8_t> input) {
    GzipWriter w;
    std::vector<std::uint8_t> out;
    w.update(input, out);
    w.finish(out);
    return out;
}

}  // namespace shrinkr
