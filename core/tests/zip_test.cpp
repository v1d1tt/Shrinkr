// ZIP writer and reader: layout, round trips, store fallback, limits, and
// the reader on damaged archives.
#include "shrinkr/zip.hpp"

#include <gtest/gtest.h>
#include <zlib.h>

#include <stdexcept>
#include <string>

#include "shrinkr/crc32.hpp"
#include "test_data.hpp"

namespace {

using testdata::Bytes;
constexpr std::size_t kLimit = std::size_t{1} << 30;

std::uint32_t u32(const Bytes& b, std::size_t at) {
    return static_cast<std::uint32_t>(b[at]) | static_cast<std::uint32_t>(b[at + 1]) << 8 |
           static_cast<std::uint32_t>(b[at + 2]) << 16 | static_cast<std::uint32_t>(b[at + 3]) << 24;
}
std::uint16_t u16(const Bytes& b, std::size_t at) {
    return static_cast<std::uint16_t>(b[at] | b[at + 1] << 8);
}
void put32(Bytes& b, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(v >> (8 * i));
}

Bytes text(const std::string& s) { return {s.begin(), s.end()}; }

TEST(Zip, EmptyArchiveIsOnlyTheEndRecord) {
    shrinkr::ZipWriter w;
    const Bytes z = w.finish();
    ASSERT_EQ(z.size(), 22u);
    EXPECT_EQ(u32(z, 0), 0x06054b50u);
    const auto r = shrinkr::zip_read(z, kLimit);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_TRUE(r.entries.empty());
}

TEST(Zip, OneFileLayout) {
    const Bytes data = testdata::words(20000, 3);
    const Bytes z = shrinkr::zip_compress("alice.txt", data);
    // Local header.
    EXPECT_EQ(u32(z, 0), 0x04034b50u);
    EXPECT_EQ(u16(z, 4), 20u);        // version needed: 2.0 (DEFLATE)
    EXPECT_EQ(u16(z, 6), 0x0800u);    // UTF-8 names
    EXPECT_EQ(u16(z, 8), 8u);         // method: DEFLATE
    EXPECT_EQ(u32(z, 10), shrinkr::ZipWriter::kDos1980);
    EXPECT_EQ(u32(z, 14), shrinkr::crc32(data));
    EXPECT_EQ(u32(z, 22), data.size());
    EXPECT_EQ(u16(z, 26), 9u);        // name length
    EXPECT_EQ(std::string(z.begin() + 30, z.begin() + 39), "alice.txt");
    // End record: one file; the directory sits right before it.
    const std::size_t end = z.size() - 22;
    EXPECT_EQ(u32(z, end), 0x06054b50u);
    EXPECT_EQ(u16(z, end + 8), 1u);
    EXPECT_EQ(u16(z, end + 10), 1u);
    EXPECT_EQ(u32(z, end + 16) + u32(z, end + 12), end);
    EXPECT_EQ(u32(z, u32(z, end + 16)), 0x02014b50u);
}

TEST(Zip, RoundTripSeveralFilesInOrder) {
    shrinkr::ZipWriter w;
    const Bytes a = testdata::words(50000, 1);
    const Bytes b{};
    const Bytes c = testdata::small_alphabet(300000, 2);
    w.add("a.txt", a);
    w.add("empty.bin", b);
    w.add("c.dat", c);
    EXPECT_EQ(w.entries(), 3u);
    const auto r = shrinkr::zip_read(w.finish(), kLimit);
    ASSERT_TRUE(r.ok) << r.error;
    ASSERT_EQ(r.entries.size(), 3u);
    EXPECT_EQ(r.entries[0].name, "a.txt");
    EXPECT_EQ(r.entries[0].data, a);
    EXPECT_EQ(r.entries[1].name, "empty.bin");
    EXPECT_TRUE(r.entries[1].data.empty());
    EXPECT_EQ(r.entries[2].name, "c.dat");
    EXPECT_EQ(r.entries[2].data, c);
}

TEST(Zip, MaxModeIsAtMostFastModeAndRoundTrips) {
    const Bytes data = testdata::words(200000, 7);
    const Bytes fast = shrinkr::zip_compress("w.txt", data, false);
    const Bytes max = shrinkr::zip_compress("w.txt", data, true);
    EXPECT_LE(max.size(), fast.size());
    const auto r = shrinkr::zip_read(max, kLimit);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(r.entries.at(0).data, data);
}

TEST(Zip, RandomDataIsStoredNotDeflated) {
    const Bytes data = testdata::random_bytes(70000, 5);
    const Bytes z = shrinkr::zip_compress("noise.bin", data);
    EXPECT_EQ(u16(z, 8), 0u);   // method: stored
    EXPECT_EQ(u16(z, 4), 10u);  // version needed: 1.0
    EXPECT_EQ(u32(z, 18), data.size());
    // 30 + name, data, 46 + name, 22.
    EXPECT_EQ(z.size(), 30 + 9 + data.size() + 46 + 9 + 22);
    const auto r = shrinkr::zip_read(z, kLimit);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(r.entries.at(0).method, 0u);
    EXPECT_EQ(r.entries.at(0).data, data);
}

TEST(Zip, ZlibInflatesOurEntries) {
    // Differential: each DEFLATE entry is a raw stream that zlib decodes.
    const Bytes data = testdata::runs_and_repeats(120000, 9);
    for (const bool max : {false, true}) {
        const Bytes z = shrinkr::zip_compress("r.bin", data, max);
        ASSERT_EQ(u16(z, 8), 8u);
        const std::size_t packed = u32(z, 18);
        Bytes out(data.size());
        z_stream s{};
        ASSERT_EQ(inflateInit2(&s, -15), Z_OK);
        s.next_in = const_cast<Bytef*>(z.data() + 30 + 5);
        s.avail_in = static_cast<uInt>(packed);
        s.next_out = out.data();
        s.avail_out = static_cast<uInt>(out.size());
        EXPECT_EQ(inflate(&s, Z_FINISH), Z_STREAM_END);
        EXPECT_EQ(s.total_out, data.size());
        inflateEnd(&s);
        EXPECT_EQ(out, data);
    }
}

TEST(Zip, Utf8NamesKeepTheirBytes) {
    const std::string name = "r\xC3\xA9sum\xC3\xA9 \xE0\xA4\xA8.txt";
    const auto r = shrinkr::zip_read(shrinkr::zip_compress(name, text("hi")), kLimit);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(r.entries.at(0).name, name);
}

TEST(Zip, WriterRejectsBadNamesAndUseAfterFinish) {
    shrinkr::ZipWriter w;
    EXPECT_THROW(w.add("", text("x")), std::invalid_argument);
    EXPECT_THROW(w.add(std::string(70000, 'n'), text("x")), std::invalid_argument);
    w.add("ok.txt", text("x"));
    (void)w.finish();
    EXPECT_THROW(w.add("late.txt", text("x")), std::logic_error);
    EXPECT_THROW((void)w.finish(), std::logic_error);
}

TEST(Zip, ReaderRespectsTheOutputLimit) {
    const Bytes data(100000, 'a');
    const Bytes z = shrinkr::zip_compress("a.txt", data);
    EXPECT_TRUE(shrinkr::zip_read(z, 100000).ok);
    const auto r = shrinkr::zip_read(z, 99999);
    EXPECT_FALSE(r.ok);
}

TEST(Zip, ReaderRejectsDamagedArchives) {
    const Bytes good = shrinkr::zip_compress("a.txt", testdata::words(5000, 4));
    const std::size_t end = good.size() - 22;
    const std::size_t dir = u32(good, end + 16);

    auto bad = [&](auto&& change, const char* what) {
        Bytes z = good;
        change(z);
        const auto r = shrinkr::zip_read(z, kLimit);
        EXPECT_FALSE(r.ok) << what;
        EXPECT_FALSE(r.error.empty()) << what;
    };
    bad([](Bytes& z) { z.resize(10); }, "too short");
    bad([&](Bytes& z) { z[end] = 0; }, "no end record");
    bad([&](Bytes& z) { put32(z, end + 16, 0xFFFFFFF0u); }, "directory offset past the end");
    bad([&](Bytes& z) { put32(z, end + 12, 0xFFFFFFF0u); }, "directory size wraps");
    bad([&](Bytes& z) { z[end + 10] = 9; z[end + 8] = 9; }, "more entries than the directory holds");
    bad([&](Bytes& z) { put32(z, dir + 42, 0xFFFFFFF0u); }, "local header offset past the end");
    bad([&](Bytes& z) { put32(z, dir + 20, 0xFFFFFFF0u); }, "packed size past the end");
    bad([&](Bytes& z) { put32(z, dir + 16, u32(z, dir + 16) ^ 1u); }, "CRC mismatch");
    bad([&](Bytes& z) { put32(z, dir + 24, u32(z, dir + 24) + 1); }, "wrong size");
    bad([&](Bytes& z) { z[dir + 10] = 14; }, "unknown method");
    bad([&](Bytes& z) { z[dir + 8] |= 1; }, "encrypted");
    bad([&](Bytes& z) { z[40] ^= 0xFF; }, "broken DEFLATE data");
}

TEST(Zip, EveryTruncationIsAnErrorNotACrash) {
    shrinkr::ZipWriter w;
    w.add("a", testdata::words(3000, 1));
    w.add("b", testdata::random_bytes(500, 2));
    const Bytes z = w.finish();
    for (std::size_t n = 0; n < z.size(); ++n) {
        const Bytes part(z.begin(), z.begin() + static_cast<std::ptrdiff_t>(n));
        EXPECT_FALSE(shrinkr::zip_read(part, kLimit).ok) << n;
    }
}

}  // namespace
