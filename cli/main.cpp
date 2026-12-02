// shrinkr-cli: native front end to the core.
//   shrinkr-cli gzip <input> <output.gz>
//   shrinkr-cli gunzip <input.gz> <output>
//   shrinkr-cli crc-bench [megabytes]
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string_view>
#include <vector>

#include "shrinkr/crc32.hpp"
#include "shrinkr/gzip.hpp"
#include "shrinkr/inflate.hpp"

namespace {

int usage() {
    std::cerr << "usage: shrinkr-cli gzip <input> <output.gz>\n"
                 "       shrinkr-cli gunzip <input.gz> <output>\n"
                 "       shrinkr-cli crc-bench [megabytes]\n";
    return 2;
}

int gzip_file(const char* in_path, const char* out_path) {
    std::ifstream in(in_path, std::ios::binary);
    std::ofstream out(out_path, std::ios::binary);
    if (!in || !out) {
        std::cerr << "cannot open files\n";
        return 1;
    }
    shrinkr::GzipWriter writer;
    std::vector<std::uint8_t> buf(1 << 20);
    std::vector<std::uint8_t> chunk;
    while (in) {
        in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
        const auto got = static_cast<std::size_t>(in.gcount());
        if (got == 0) break;
        chunk.clear();
        writer.update(std::span(buf.data(), got), chunk);
        out.write(reinterpret_cast<const char*>(chunk.data()), static_cast<std::streamsize>(chunk.size()));
    }
    chunk.clear();
    writer.finish(chunk);
    out.write(reinterpret_cast<const char*>(chunk.data()), static_cast<std::streamsize>(chunk.size()));
    return out ? 0 : 1;
}

int gunzip_file(const char* in_path, const char* out_path) {
    std::ifstream in(in_path, std::ios::binary);
    if (!in) {
        std::cerr << "cannot open " << in_path << "\n";
        return 1;
    }
    const std::vector<std::uint8_t> gz((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const auto r = shrinkr::gunzip(gz, std::size_t{1} << 32);
    if (!r.ok) {
        std::cerr << "gunzip failed: " << r.error << "\n";
        return 1;
    }
    std::ofstream out(out_path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(r.data.data()), static_cast<std::streamsize>(r.data.size()));
    return out ? 0 : 1;
}

int crc_bench(std::size_t mb) {
    std::vector<std::uint8_t> data(mb << 20);
    std::uint32_t x = 1;
    for (auto& b : data) {
        x = x * 1103515245u + 12345u;
        b = static_cast<std::uint8_t>(x >> 24);
    }
    auto time = [&](auto fn) {
        const auto t0 = std::chrono::steady_clock::now();
        const std::uint32_t v = fn(std::span<const std::uint8_t>(data));
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("%08x  %8.1f MB/s\n", v, static_cast<double>(mb) / s);
    };
    std::printf("byte table:    ");
    time(shrinkr::crc32_bytewise);
    std::printf("slicing-by-8:  ");
    time(shrinkr::crc32);
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc >= 2 && std::string_view(argv[1]) == "crc-bench") {
        return crc_bench(argc >= 3 ? std::stoul(argv[2]) : 256);
    }
    if (argc != 4) return usage();
    const std::string_view cmd = argv[1];
    if (cmd == "gzip") return gzip_file(argv[2], argv[3]);
    if (cmd == "gunzip") return gunzip_file(argv[2], argv[3]);
    return usage();
}
