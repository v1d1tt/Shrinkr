#pragma once
// Input generators shared by the tests.
#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace testdata {

using Bytes = std::vector<std::uint8_t>;

// std::mt19937 always makes 32-bit values, but its result_type is
// uint_fast32_t: 32 bits on macOS, 64 bits (unsigned long) on Linux. Giving
// it to an unsigned int then narrows on Linux only, which -Wconversion
// -Werror rejects. This wrapper returns std::uint32_t on every platform;
// the values are the same as std::mt19937's.
class Rng {
public:
    explicit Rng(std::uint32_t seed) : gen_(seed) {}
    std::uint32_t operator()() { return static_cast<std::uint32_t>(gen_()); }

private:
    std::mt19937 gen_;
};

inline Bytes random_bytes(std::size_t n, unsigned seed) {
    Rng rng(seed);
    Bytes b(n);
    for (auto& x : b) x = static_cast<std::uint8_t>(rng());
    return b;
}

// Few distinct bytes: compresses with Huffman, few long matches.
inline Bytes small_alphabet(std::size_t n, unsigned seed, unsigned alphabet = 4) {
    Rng rng(seed);
    Bytes b(n);
    for (auto& x : b) x = static_cast<std::uint8_t>('a' + rng() % alphabet);
    return b;
}

// English-like text from a fixed word list: many matches.
inline Bytes words(std::size_t n, unsigned seed) {
    static const char* kWords[] = {"the ",   "quick ", "brown ", "fox ",   "jumps ", "over ",  "lazy ",
                                   "dog ",   "and ",   "then ",  "runs ",  "far ",   "away ",  "from ",
                                   "home. ", "Shrinkr ", "packs ", "bytes ", "into ",  "gzip\n"};
    Rng rng(seed);
    std::string s;
    while (s.size() < n) s += kWords[rng() % 20];
    s.resize(n);
    return Bytes(s.begin(), s.end());
}

// Long runs and repeats at many distances, incl. the 32 KB window edge.
inline Bytes runs_and_repeats(std::size_t n, unsigned seed) {
    Rng rng(seed);
    Bytes b;
    b.reserve(n);
    while (b.size() < n) {
        switch (rng() % 3) {
            case 0: b.insert(b.end(), 1 + rng() % 600, static_cast<std::uint8_t>(rng())); break;
            case 1:
                if (!b.empty()) {
                    const std::size_t back = 1 + rng() % std::min<std::size_t>(b.size(), 33000);
                    const std::size_t len = 3 + rng() % 300;
                    for (std::size_t k = 0; k < len; ++k) b.push_back(b[b.size() - back]);
                }
                break;
            default:
                for (unsigned k = 0; k < 1 + rng() % 50; ++k) b.push_back(static_cast<std::uint8_t>(rng()));
        }
    }
    b.resize(n);
    return b;
}

}  // namespace testdata
