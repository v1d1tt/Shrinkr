// SA-IS against a naive suffix sort, and round trips of each .shr stage.
#include "shrinkr/bwt.hpp"
#include "shrinkr/rans.hpp"
#include "shrinkr/sais.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <numeric>

#include "test_data.hpp"

namespace {

using testdata::Bytes;

// O(n^2 log n) reference: sort the start positions by comparing suffixes.
// std::lexicographical_compare puts a proper prefix first, which is the
// end-marker convention of sa_is.
std::vector<std::int32_t> naive_sa(const std::vector<std::int32_t>& s) {
    std::vector<std::int32_t> sa(s.size());
    std::iota(sa.begin(), sa.end(), 0);
    std::sort(sa.begin(), sa.end(), [&](std::int32_t a, std::int32_t b) {
        return std::lexicographical_compare(s.begin() + a, s.end(), s.begin() + b, s.end());
    });
    return sa;
}

TEST(SaIs, MatchesNaiveSortOnRandomInputs) {
    testdata::Rng rng(2026);
    int cases = 0;
    for (std::int32_t alphabet : {1, 2, 3, 4, 7, 256, 5000}) {
        for (int round = 0; round < 60; ++round) {
            const std::size_t n = rng() % (round < 30 ? 40u : 1500u);
            std::vector<std::int32_t> s(n);
            for (auto& x : s) x = static_cast<std::int32_t>(rng() % static_cast<std::uint32_t>(alphabet));
            ASSERT_EQ(shrinkr::sa_is(s, alphabet - 1), naive_sa(s)) << "alphabet " << alphabet << " n " << n;
            ++cases;
        }
    }
    EXPECT_EQ(cases, 420);
}

TEST(SaIs, MatchesNaiveSortOnStructuredInputs) {
    // Runs, periodic strings and Fibonacci words: deep recursion, many equal
    // LMS substrings.
    std::vector<Bytes> inputs = {Bytes(1000, 'a'), testdata::runs_and_repeats(3000, 1)};
    Bytes periodic;
    for (int i = 0; i < 900; ++i) periodic.push_back(static_cast<std::uint8_t>("abcab"[i % 5]));
    inputs.push_back(periodic);
    std::string fa = "a", fb = "ab";
    while (fb.size() < 2000) {
        const std::string next = fb + fa;
        fa = fb;
        fb = next;
    }
    inputs.emplace_back(fb.begin(), fb.end());
    for (const auto& in : inputs) {
        const std::vector<std::int32_t> s(in.begin(), in.end());
        ASSERT_EQ(shrinkr::suffix_array(in), naive_sa(s)) << "size " << in.size();
    }
}

TEST(SaIs, LinearTimeOnAMillionEqualBytes) {
    // Prefix doubling or a comparison sort would take far longer here.
    const Bytes in(1 << 20, 'z');
    const auto sa = shrinkr::suffix_array(in);
    ASSERT_EQ(sa.size(), in.size());
    EXPECT_EQ(sa.front(), (1 << 20) - 1);  // the shortest suffix sorts first
    EXPECT_EQ(sa.back(), 0);
}

TEST(Bwt, KnownExample) {
    const std::string t = "banana";
    const auto r = shrinkr::bwt_forward(Bytes(t.begin(), t.end()));
    // Rotations of banana$ sorted: $banana, a$banan, ana$ban, anana$b,
    // banana$, na$bana, nana$ba. Last column: annb$aa.
    EXPECT_EQ(std::string(r.last.begin(), r.last.end()), "annbaa");
    EXPECT_EQ(r.primary, 4u);
}

TEST(Bwt, RoundTrips) {
    for (std::size_t n : {0u, 1u, 2u, 3u, 17u, 1000u, 70000u}) {
        for (unsigned seed = 1; seed <= 3; ++seed) {
            for (const Bytes& in : {testdata::random_bytes(n, seed), testdata::small_alphabet(n, seed, 2),
                                    testdata::runs_and_repeats(n, seed)}) {
                const auto r = shrinkr::bwt_forward(in);
                Bytes back;
                ASSERT_TRUE(shrinkr::bwt_inverse(r.last, r.primary, back)) << "n " << n;
                ASSERT_EQ(back, in);
            }
        }
    }
}

TEST(Bwt, InverseRejectsWhatNoStringTransformsTo) {
    Bytes out;
    EXPECT_FALSE(shrinkr::bwt_inverse(Bytes{'a', 'b'}, 0, out));  // index 0 needs empty input
    EXPECT_FALSE(shrinkr::bwt_inverse(Bytes{'a', 'b'}, 3, out));  // past the end
    // BWT of "aa" is "aa" with the marker in row 2. With the marker in row 1
    // the LF walk reaches it after one byte: not a single cycle.
    EXPECT_FALSE(shrinkr::bwt_inverse(Bytes{'a', 'a'}, 1, out));
    EXPECT_TRUE(shrinkr::bwt_inverse(Bytes{'a', 'a'}, 2, out));
    EXPECT_EQ(out, (Bytes{'a', 'a'}));
}

TEST(Mtf, RoundTripsAndTurnsRunsIntoZeros) {
    const Bytes in = {'a', 'a', 'a', 'b', 'b', 'a'};
    const auto ranks = shrinkr::mtf_encode(in);
    EXPECT_EQ(ranks, (Bytes{'a', 0, 0, 'b', 0, 1}));
    EXPECT_EQ(shrinkr::mtf_decode(ranks), in);
    const Bytes r = testdata::random_bytes(5000, 4);
    EXPECT_EQ(shrinkr::mtf_decode(shrinkr::mtf_encode(r)), r);
}

TEST(ZeroRun, RunLengthsInBijectiveBaseTwo) {
    using Syms = std::vector<std::uint16_t>;
    EXPECT_EQ(shrinkr::zero_run_encode(Bytes{0}), (Syms{0}));          // 1 = A
    EXPECT_EQ(shrinkr::zero_run_encode(Bytes{0, 0}), (Syms{1}));       // 2 = B
    EXPECT_EQ(shrinkr::zero_run_encode(Bytes{0, 0, 0}), (Syms{0, 0}));  // 3 = A + 2A
    EXPECT_EQ(shrinkr::zero_run_encode(Bytes(6, 0)), (Syms{1, 1}));     // 6 = B + 2B
    EXPECT_EQ(shrinkr::zero_run_encode(Bytes{5, 0, 255}), (Syms{6, 0, 256}));
    for (std::size_t run = 0; run < 3000; run += 7) {
        Bytes in(run, 0);
        in.push_back(9);
        in.insert(in.end(), run / 3, 0);
        Bytes back;
        ASSERT_TRUE(shrinkr::zero_run_decode(shrinkr::zero_run_encode(in), in.size(), back));
        ASSERT_EQ(back, in);
    }
}

TEST(ZeroRun, DecodeRejectsWrongLengths) {
    Bytes out;
    const std::vector<std::uint16_t> six_zeros = {1, 1};
    EXPECT_FALSE(shrinkr::zero_run_decode(six_zeros, 5, out));
    EXPECT_FALSE(shrinkr::zero_run_decode(six_zeros, 7, out));
    EXPECT_FALSE(shrinkr::zero_run_decode(std::vector<std::uint16_t>(64, 1), 1000, out));  // 2^65 zeros
    EXPECT_FALSE(shrinkr::zero_run_decode(std::vector<std::uint16_t>{257}, 1, out));      // not a symbol
    // 64 digits that spell 2^64 + 5: a 64-bit counter would wrap to 5.
    // Digits (least significant first): A B B, then 61 A.
    std::vector<std::uint16_t> wraps = {0, 1, 1};
    wraps.insert(wraps.end(), 61, 0);
    EXPECT_FALSE(shrinkr::zero_run_decode(wraps, 5, out));
}

TEST(Rans, RoundTripsAndBeatsWholeBitsOnSkewedData) {
    // 95 % symbol 0: Huffman needs at least 1 bit per symbol; rANS needs
    // about 0.37 (the entropy).
    testdata::Rng rng(7);
    std::vector<std::uint16_t> syms(100000);
    std::vector<std::uint32_t> counts(4, 0);
    for (auto& s : syms) {
        s = static_cast<std::uint16_t>(rng() % 100 < 95 ? 0 : 1 + rng() % 3);
        ++counts[s];
    }
    const auto freqs = shrinkr::normalize_frequencies(counts);
    const auto bytes = shrinkr::rans_encode(syms, freqs);
    EXPECT_LT(bytes.size() * 8, syms.size() * 4 / 10);
    std::vector<std::uint16_t> back;
    ASSERT_TRUE(shrinkr::rans_decode(bytes, freqs, syms.size(), back));
    EXPECT_EQ(back, syms);
}

TEST(Rans, NormalizedFrequenciesSumToTheScaleAndKeepRareSymbols) {
    std::vector<std::uint32_t> counts(257, 0);
    counts[0] = 1000000;
    for (unsigned s = 1; s < 257; ++s) counts[s] = 1;
    for (unsigned bits : {9u, 12u, 15u}) {
        const auto f = shrinkr::normalize_frequencies(counts, bits);
        EXPECT_EQ(std::accumulate(f.begin(), f.end(), 0u), 1u << bits);
        for (unsigned s = 0; s < 257; ++s) EXPECT_GE(f[s], 1u);
    }
}

TEST(Rans, DecodeRejectsDamagedStreams) {
    std::vector<std::uint16_t> syms = {0, 1, 2, 1, 0, 0, 2, 1};
    const std::vector<std::uint32_t> freqs = {1u << 14, 1u << 13, 1u << 13};
    auto bytes = shrinkr::rans_encode(syms, freqs);
    std::vector<std::uint16_t> back;
    EXPECT_FALSE(shrinkr::rans_decode(std::span(bytes).first(bytes.size() - 1), freqs, syms.size(), back));
    EXPECT_FALSE(shrinkr::rans_decode(bytes, freqs, syms.size() + 1, back));
    EXPECT_FALSE(shrinkr::rans_decode(bytes, freqs, syms.size() - 1, back));  // state not back at the start
    auto longer = bytes;
    longer.push_back(0);
    EXPECT_FALSE(shrinkr::rans_decode(longer, freqs, syms.size(), back));  // a byte left over
    const std::vector<std::uint32_t> bad = {1, 2, 3};  // does not sum to 2^15
    EXPECT_FALSE(shrinkr::rans_decode(bytes, bad, syms.size(), back));
}

}  // namespace
