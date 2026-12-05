#include "shrinkr/zip.hpp"

#include <stdexcept>

#include "shrinkr/crc32.hpp"
#include "shrinkr/deflate.hpp"
#include "shrinkr/deflate_max.hpp"
#include "shrinkr/inflate.hpp"

namespace shrinkr {

namespace {

constexpr std::uint32_t kLocalSig = 0x04034b50u;
constexpr std::uint32_t kCentralSig = 0x02014b50u;
constexpr std::uint32_t kEndSig = 0x06054b50u;
constexpr std::uint16_t kUtf8 = 0x0800;  // general purpose flag bit 11
constexpr std::size_t kLocalSize = 30;
constexpr std::size_t kCentralSize = 46;
constexpr std::size_t kEndSize = 22;

void put16(std::vector<std::uint8_t>& out, std::uint64_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
}
void put32(std::vector<std::uint8_t>& out, std::uint64_t v) {
    put16(out, v & 0xFFFFu);
    put16(out, (v >> 16) & 0xFFFFu);
}

std::vector<std::uint8_t> deflate_fast(std::span<const std::uint8_t> data) {
    Deflater d;
    std::vector<std::uint8_t> out;
    d.update(data, out);
    d.finish(out);
    return out;
}

}  // namespace

void ZipWriter::add(std::string_view name, std::span<const std::uint8_t> data, std::uint32_t dos_time) {
    if (finished_) throw std::logic_error("ZipWriter::add after finish");
    if (name.empty() || name.size() > 0xFFFF) throw std::invalid_argument("ZIP file name must be 1-65535 bytes");
    if (central_count_ >= kMaxEntries) throw std::length_error("ZIP holds at most 65535 files");
    if (data.size() > kMaxSize) throw std::length_error("ZIP file over 4 GiB (no ZIP64)");
    const std::uint64_t offset = out_.size();
    if (offset > kMaxSize) throw std::length_error("ZIP archive over 4 GiB (no ZIP64)");

    const std::uint32_t crc = crc32(data);
    std::vector<std::uint8_t> packed = max_mode_ ? deflate_max(data) : deflate_fast(data);
    // Store fallback: keep the bytes as they are when DEFLATE is not smaller.
    const bool stored = packed.size() >= data.size();
    const std::uint16_t method = stored ? 0 : 8;
    const std::uint16_t version = stored ? 10 : 20;
    const std::span<const std::uint8_t> body = stored ? data : std::span<const std::uint8_t>(packed);
    if (offset + kLocalSize + name.size() + body.size() > kMaxSize) {
        throw std::length_error("ZIP archive over 4 GiB (no ZIP64)");
    }

    // Fields shared by the local header and the central directory entry,
    // from "version needed" to "extra field length".
    auto common = [&](std::vector<std::uint8_t>& o) {
        put16(o, version);
        put16(o, kUtf8);
        put16(o, method);
        put32(o, dos_time);
        put32(o, crc);
        put32(o, body.size());
        put32(o, data.size());
        put16(o, name.size());
        put16(o, 0);
    };

    put32(out_, kLocalSig);
    common(out_);
    out_.insert(out_.end(), name.begin(), name.end());
    out_.insert(out_.end(), body.begin(), body.end());

    put32(central_, kCentralSig);
    put16(central_, 20);  // version made by: MS-DOS, 2.0
    common(central_);
    put16(central_, 0);  // comment length
    put16(central_, 0);  // disk number
    put16(central_, 0);  // internal attributes
    put32(central_, 0);  // external attributes
    put32(central_, offset);
    central_.insert(central_.end(), name.begin(), name.end());
    ++central_count_;
}

std::vector<std::uint8_t> ZipWriter::finish() {
    if (finished_) throw std::logic_error("ZipWriter::finish called twice");
    finished_ = true;
    const std::uint64_t dir_offset = out_.size();
    if (dir_offset + central_.size() > kMaxSize) throw std::length_error("ZIP archive over 4 GiB (no ZIP64)");
    std::vector<std::uint8_t> out = std::move(out_);
    out.insert(out.end(), central_.begin(), central_.end());
    put32(out, kEndSig);
    put16(out, 0);  // this disk
    put16(out, 0);  // disk with the directory
    put16(out, central_count_);
    put16(out, central_count_);
    put32(out, central_.size());
    put32(out, dir_offset);
    put16(out, 0);  // comment length
    central_.clear();
    return out;
}

std::vector<std::uint8_t> zip_compress(std::string_view name, std::span<const std::uint8_t> data, bool max_mode) {
    ZipWriter w(max_mode);
    w.add(name, data);
    return w.finish();
}

namespace {

// Bounds-checked little-endian reads; `at` is 64-bit so sums cannot wrap.
struct Reader {
    std::span<const std::uint8_t> in;
    [[nodiscard]] std::uint16_t u16(std::uint64_t at) const {
        const auto i = static_cast<std::size_t>(at);
        return static_cast<std::uint16_t>(in[i] | in[i + 1] << 8);
    }
    [[nodiscard]] std::uint32_t u32(std::uint64_t at) const {
        return static_cast<std::uint32_t>(u16(at)) | static_cast<std::uint32_t>(u16(at + 2)) << 16;
    }
};

ZipReadResult fail(std::string msg) {
    ZipReadResult r;
    r.error = std::move(msg);
    return r;
}

}  // namespace

ZipReadResult zip_read(std::span<const std::uint8_t> input, std::size_t max_output) {
    const Reader rd{input};
    if (input.size() < kEndSize) return fail("too short for a ZIP");

    // The end record is the last 22 bytes, plus a comment of up to 65 535.
    std::uint64_t end = input.size() - kEndSize;
    const std::uint64_t lowest = end > 0xFFFF ? end - 0xFFFF : 0;
    while (true) {
        if (rd.u32(end) == kEndSig && end + kEndSize + rd.u16(end + 20) == input.size()) break;
        if (end == lowest) return fail("no ZIP end record");
        --end;
    }
    if (rd.u16(end + 4) != 0 || rd.u16(end + 6) != 0) return fail("multi-disk ZIP is not supported");
    const std::uint16_t count = rd.u16(end + 10);
    if (rd.u16(end + 8) != count) return fail("entry counts in the end record differ");
    const std::uint64_t dir_size = rd.u32(end + 12);
    const std::uint64_t dir_offset = rd.u32(end + 16);
    if (dir_offset + dir_size > end) return fail("central directory outside the archive");

    ZipReadResult result;
    std::uint64_t total = 0;
    std::uint64_t at = dir_offset;
    const std::uint64_t dir_end = dir_offset + dir_size;
    for (std::uint32_t i = 0; i < count; ++i) {
        if (at + kCentralSize > dir_end || rd.u32(at) != kCentralSig) return fail("bad central directory entry");
        const std::uint16_t flags = rd.u16(at + 8);
        const std::uint16_t method = rd.u16(at + 10);
        const std::uint32_t crc = rd.u32(at + 16);
        const std::uint64_t packed = rd.u32(at + 20);
        const std::uint64_t size = rd.u32(at + 24);
        const std::uint64_t name_len = rd.u16(at + 28);
        const std::uint64_t next = at + kCentralSize + name_len + rd.u16(at + 30) + rd.u16(at + 32);
        const std::uint64_t local = rd.u32(at + 42);
        if (next > dir_end) return fail("central directory entry too long");
        if (flags & 1u) return fail("encrypted ZIP entries are not supported");
        if (method != 0 && method != 8) return fail("unknown ZIP method " + std::to_string(method));
        if (packed == 0xFFFFFFFFu || size == 0xFFFFFFFFu || local == 0xFFFFFFFFu) {
            return fail("ZIP64 is not supported");
        }

        ZipEntry e;
        e.name.assign(reinterpret_cast<const char*>(input.data()) + static_cast<std::size_t>(at + kCentralSize),
                      static_cast<std::size_t>(name_len));
        e.method = method;
        e.crc32 = crc;
        e.packed_size = packed;

        if (local + kLocalSize > dir_offset || rd.u32(local) != kLocalSig) return fail("bad local header: " + e.name);
        const std::uint64_t data_at = local + kLocalSize + rd.u16(local + 26) + rd.u16(local + 28);
        if (data_at + packed > dir_offset) return fail("ZIP entry data outside the archive: " + e.name);

        total += size;
        if (total > max_output) return fail("ZIP contents larger than the limit");
        const auto body = input.subspan(static_cast<std::size_t>(data_at), static_cast<std::size_t>(packed));
        if (method == 0) {
            if (packed != size) return fail("stored entry sizes differ: " + e.name);
            e.data.assign(body.begin(), body.end());
        } else {
            InflateResult r = inflate_raw(body, static_cast<std::size_t>(size));
            if (!r.ok) return fail(e.name + ": " + r.error);
            e.data = std::move(r.data);
        }
        if (e.data.size() != size) return fail("wrong size: " + e.name);
        if (crc32(e.data) != crc) return fail("CRC-32 mismatch: " + e.name);
        result.entries.push_back(std::move(e));
        at = next;
    }
    result.ok = true;
    return result;
}

}  // namespace shrinkr
