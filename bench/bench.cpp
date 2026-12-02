// shrinkr-bench: Shrinkr against gzip -9, zopfli, bzip2 -9 and xz -9 on a
// corpus (the Canterbury Corpus in CI).
//
//   shrinkr-bench <corpus dir> [--gate]
//
// Ratio: each file is compressed on its own; the table sums the sizes.
// Speed: all files joined into one input (2.8 MB for Canterbury),
// compressed and decompressed whole, best of 3 runs (1 for the slow ones).
// Shrinkr runs in this process. The other tools run as programs through a
// temporary file, so their time includes the file and the process start
// (a few milliseconds). Every result is decoded and compared with the input.
//
// --gate: exit 1 unless max mode is smaller than gzip -9 in total.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include <unistd.h>

#include "shrinkr/deflate_max.hpp"
#include "shrinkr/gzip.hpp"
#include "shrinkr/inflate.hpp"
#include "shrinkr/shr.hpp"

namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;

namespace {

Bytes read_file(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void write_file(const fs::path& p, const Bytes& b) {
    std::ofstream out(p, std::ios::binary);
    out.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}

[[noreturn]] void fail(const std::string& why) {
    std::cerr << "shrinkr-bench: " << why << "\n";
    std::exit(2);
}

using Fn = std::function<Bytes(const Bytes&)>;

struct Codec {
    std::string name;
    Fn compress;
    Fn decompress;
    int runs = 3;
};

Bytes checked(const shrinkr::InflateResult& r) {
    if (!r.ok) fail("decode failed: " + r.error);
    return r.data;
}

// An outside tool: `compress` and `decompress` are shell commands that read
// standard input and write standard output.
Fn tool(const fs::path& tmp, const std::string& cmd) {
    return [tmp, cmd](const Bytes& in) {
        const fs::path src = tmp / "in", dst = tmp / "out";
        write_file(src, in);
        const std::string full = cmd + " < '" + src.string() + "' > '" + dst.string() + "'";
        if (std::system(full.c_str()) != 0) fail("command failed: " + full);
        return read_file(dst);
    };
}

std::string first_line(const std::string& cmd) {
    std::string out;
    if (FILE* p = popen((cmd + " 2>&1").c_str(), "r")) {
        char buf[256];
        if (std::fgets(buf, sizeof buf, p)) out = buf;
        pclose(p);
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
}

double best_seconds(const std::function<void()>& fn, int runs) {
    double best = 1e300;
    for (int r = 0; r < runs; ++r) {
        const auto t0 = std::chrono::steady_clock::now();
        fn();
        best = std::min(best, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    }
    return best;
}

std::string with_commas(std::uint64_t v) {
    std::string s = std::to_string(v);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<std::size_t>(i), ",");
    return s;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: shrinkr-bench <corpus dir> [--gate]\n";
        return 2;
    }
    const bool gate = argc > 2 && std::string(argv[2]) == "--gate";
    std::vector<fs::path> files;
    for (const auto& e : fs::directory_iterator(argv[1])) {
        const std::string name = e.path().filename().string();
        if (e.is_regular_file() && name[0] != '.') files.push_back(e.path());
    }
    std::sort(files.begin(), files.end());
    if (files.empty()) fail("no files in the corpus folder");

    const fs::path tmp = fs::temp_directory_path() / ("shrinkr-bench-" + std::to_string(::getpid()));
    fs::create_directories(tmp);

    const std::size_t big = std::size_t{1} << 32;
    const std::vector<Codec> codecs = {
        {"gzip -9", tool(tmp, "gzip -9 -c"), tool(tmp, "gzip -d -c"), 3},
        {"zopfli", tool(tmp, "zopfli -c /dev/stdin"), tool(tmp, "gzip -d -c"), 1},
        {"Shrinkr fast (.gz)", [](const Bytes& b) { return shrinkr::gzip_compress(b); },
         [&](const Bytes& b) { return checked(shrinkr::gunzip(b, big)); }, 3},
        {"Shrinkr max (.gz)", [](const Bytes& b) { return shrinkr::gzip_compress_max(b); },
         [&](const Bytes& b) { return checked(shrinkr::gunzip(b, big)); }, 1},
        {"bzip2 -9", tool(tmp, "bzip2 -9 -c"), tool(tmp, "bzip2 -d -c"), 3},
        {"Shrinkr .shr", [](const Bytes& b) { return shrinkr::shr_compress(b); },
         [&](const Bytes& b) { return checked(shrinkr::shr_decompress(b, big)); }, 3},
        {"xz -9", tool(tmp, "xz -9 -c"), tool(tmp, "xz -d -c"), 3},
    };

    // Sizes, file by file.
    std::vector<Bytes> inputs;
    Bytes joined;
    std::uint64_t original = 0;
    for (const auto& f : files) {
        inputs.push_back(read_file(f));
        joined.insert(joined.end(), inputs.back().begin(), inputs.back().end());
        original += inputs.back().size();
    }
    std::vector<std::vector<std::uint64_t>> sizes(codecs.size());
    std::vector<std::uint64_t> totals(codecs.size(), 0);
    std::vector<double> comp_mbs(codecs.size()), decomp_mbs(codecs.size());
    for (std::size_t c = 0; c < codecs.size(); ++c) {
        for (const auto& in : inputs) {
            const Bytes out = codecs[c].compress(in);
            if (codecs[c].decompress(out) != in) fail(codecs[c].name + " did not round-trip");
            sizes[c].push_back(out.size());
            totals[c] += out.size();
        }
        Bytes packed;
        const double mb = static_cast<double>(joined.size()) / 1e6;
        comp_mbs[c] = mb / best_seconds([&] { packed = codecs[c].compress(joined); }, codecs[c].runs);
        decomp_mbs[c] = mb / best_seconds([&] {
            if (codecs[c].decompress(packed) != joined) fail(codecs[c].name + " did not round-trip");
        }, 3);
    }
    fs::remove_all(tmp);

    std::printf("| Compressor | Total bytes | Ratio | vs `gzip -9` | Compress MB/s | Decompress MB/s |\n");
    std::printf("|---|---:|---:|---:|---:|---:|\n");
    for (std::size_t c = 0; c < codecs.size(); ++c) {
        const double ratio = 100.0 * static_cast<double>(totals[c]) / static_cast<double>(original);
        const double vs = 100.0 * (static_cast<double>(totals[c]) - static_cast<double>(totals[0])) /
                          static_cast<double>(totals[0]);
        std::printf("| %s | %s | %.2f %% | %+.2f %% | %.1f | %.1f |\n", codecs[c].name.c_str(),
                    with_commas(totals[c]).c_str(), ratio, vs, comp_mbs[c], decomp_mbs[c]);
    }
    std::printf("\nOriginal: %s bytes in %zu files. Ratio = compressed size / original size.\n\n",
                with_commas(original).c_str(), files.size());

    std::printf("| File | Original |");
    for (const auto& c : codecs) std::printf(" %s |", c.name.c_str());
    std::printf("\n|---|---:|");
    for (std::size_t c = 0; c < codecs.size(); ++c) std::printf("---:|");
    std::printf("\n");
    for (std::size_t f = 0; f < files.size(); ++f) {
        std::printf("| %s | %s |", files[f].filename().string().c_str(), with_commas(inputs[f].size()).c_str());
        for (std::size_t c = 0; c < codecs.size(); ++c) std::printf(" %s |", with_commas(sizes[c][f]).c_str());
        std::printf("\n");
    }
    std::printf("\nTools: %s; %s; %s; %s.\n", first_line("gzip --version").c_str(), first_line("bzip2 --help").c_str(),
                first_line("xz --version").c_str(), "zopfli (15 iterations, its default)");

    if (gate) {
        if (totals[3] >= totals[0]) {
            std::printf("\nFAIL: max mode (%s) is not smaller than gzip -9 (%s)\n", with_commas(totals[3]).c_str(),
                        with_commas(totals[0]).c_str());
            return 1;
        }
        std::printf("\nOK: max mode is smaller than gzip -9 in total.\n");
    }
    return 0;
}
