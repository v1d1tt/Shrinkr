// shrinkr-cli: native front end to the core.
//   shrinkr-cli gzip <input> <output.gz>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string_view>
#include <vector>

#include "shrinkr/gzip.hpp"

int main(int argc, char** argv) {
    if (argc != 4 || std::string_view(argv[1]) != "gzip") {
        std::cerr << "usage: shrinkr-cli gzip <input> <output.gz>\n";
        return 2;
    }
    std::ifstream in(argv[2], std::ios::binary);
    if (!in) {
        std::cerr << "cannot open " << argv[2] << "\n";
        return 1;
    }
    std::ofstream out(argv[3], std::ios::binary);
    if (!out) {
        std::cerr << "cannot write " << argv[3] << "\n";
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
