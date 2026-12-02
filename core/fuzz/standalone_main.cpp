// Driver for compilers without libFuzzer (Apple clang): runs the target on
// each file given, then on random mutations of them for N seconds.
//   inflate_fuzz_standalone <seconds> <seed files...>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <random>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

int main(int argc, char** argv) {
    const double seconds = argc > 1 ? std::atof(argv[1]) : 10;
    std::vector<std::vector<std::uint8_t>> seeds;
    for (int i = 2; i < argc; ++i) {
        std::ifstream f(argv[i], std::ios::binary);
        seeds.emplace_back(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        LLVMFuzzerTestOneInput(seeds.back().data(), seeds.back().size());
    }
    if (seeds.empty()) seeds.push_back({0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 0xff, 3, 0});
    std::mt19937 rng(12345);
    const auto stop = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    std::size_t runs = 0;
    while (std::chrono::steady_clock::now() < stop) {
        auto d = seeds[rng() % seeds.size()];
        const auto edits = static_cast<unsigned>(1 + rng() % 8);
        for (unsigned e = 0; e < edits && !d.empty(); ++e) {
            const std::size_t at = rng() % d.size();
            switch (rng() % 4) {
                case 0: d[at] ^= static_cast<std::uint8_t>(1u << (rng() % 8)); break;
                case 1: d[at] = static_cast<std::uint8_t>(rng()); break;
                case 2: d.resize(at); break;
                default: d.insert(d.begin() + static_cast<std::ptrdiff_t>(at), static_cast<std::uint8_t>(rng()));
            }
        }
        LLVMFuzzerTestOneInput(d.data(), d.size());
        ++runs;
    }
    std::printf("standalone fuzz: %zu runs, no crash\n", runs);
    return 0;
}
