#include "shrinkr/huffman.hpp"

#include <gtest/gtest.h>

#include <queue>
#include <random>

#include "test_data.hpp"

namespace {

using shrinkr::canonical_codes;
using shrinkr::package_merge_lengths;

double kraft_sum(const std::vector<std::uint8_t>& lens) {
    double sum = 0;
    for (auto l : lens) {
        if (l) sum += 1.0 / static_cast<double>(1u << l);
    }
    return sum;
}

std::uint64_t cost(const std::vector<std::uint32_t>& f, const std::vector<std::uint8_t>& l) {
    std::uint64_t c = 0;
    for (std::size_t i = 0; i < f.size(); ++i) c += std::uint64_t{f[i]} * l[i];
    return c;
}

// Plain Huffman (no length limit) cost, for comparison.
std::uint64_t huffman_cost(const std::vector<std::uint32_t>& f) {
    std::priority_queue<std::uint64_t, std::vector<std::uint64_t>, std::greater<>> q;
    for (auto x : f) {
        if (x) q.push(x);
    }
    if (q.size() == 1) return q.top();
    std::uint64_t c = 0;
    while (q.size() > 1) {
        const auto a = q.top();
        q.pop();
        const auto b = q.top();
        q.pop();
        c += a + b;
        q.push(a + b);
    }
    return c;
}

TEST(PackageMerge, SmallExample) {
    EXPECT_EQ(package_merge_lengths(std::vector<std::uint32_t>{1, 1, 2, 4}, 15),
              (std::vector<std::uint8_t>{3, 3, 2, 1}));
}

TEST(PackageMerge, LimitForcesFlatterCode) {
    EXPECT_EQ(package_merge_lengths(std::vector<std::uint32_t>{1, 1, 2, 4}, 2),
              (std::vector<std::uint8_t>{2, 2, 2, 2}));
}

TEST(PackageMerge, UnusedSymbolsGetZeroAndOneSymbolGetsOne) {
    EXPECT_EQ(package_merge_lengths(std::vector<std::uint32_t>{0, 5, 0}, 15), (std::vector<std::uint8_t>{0, 1, 0}));
    EXPECT_EQ(package_merge_lengths(std::vector<std::uint32_t>{0, 0}, 15), (std::vector<std::uint8_t>{0, 0}));
}

TEST(PackageMerge, FibonacciWeightsRespectTheLimit) {
    // Fibonacci frequencies make the deepest Huffman tree: 30 symbols would
    // need 29 bits without a limit.
    std::vector<std::uint32_t> f(30);
    f[0] = f[1] = 1;
    for (std::size_t i = 2; i < f.size(); ++i) f[i] = f[i - 1] + f[i - 2];
    for (unsigned limit : {15u, 7u, 5u}) {
        const auto l = package_merge_lengths(f, limit);
        for (auto x : l) EXPECT_LE(x, limit);
        EXPECT_DOUBLE_EQ(kraft_sum(l), 1.0) << "limit " << limit;
    }
}

TEST(PackageMerge, MatchesHuffmanWhenTheLimitDoesNotBind) {
    testdata::Rng rng(11);
    for (int round = 0; round < 200; ++round) {
        std::vector<std::uint32_t> f(2 + rng() % 40);
        for (auto& x : f) x = (rng() % 4 == 0) ? 0 : 1 + rng() % 1000;
        f[0] = f[0] ? f[0] : 1;
        f[1] = f[1] ? f[1] : 1;
        const auto l = package_merge_lengths(f, 15);  // weights < 1000 never need 15 bits
        EXPECT_EQ(cost(f, l), huffman_cost(f)) << "round " << round;
        EXPECT_DOUBLE_EQ(kraft_sum(l), 1.0);
    }
}

TEST(PackageMerge, TooManySymbolsForTheLimitThrows) {
    EXPECT_THROW(package_merge_lengths(std::vector<std::uint32_t>(9, 1), 3), std::invalid_argument);
}

TEST(CanonicalCodes, Rfc1951Example) {
    // RFC 1951 section 3.2.2: lengths (3, 3, 3, 3, 3, 2, 4, 4).
    EXPECT_EQ(canonical_codes(std::vector<std::uint8_t>{3, 3, 3, 3, 3, 2, 4, 4}),
              (std::vector<std::uint16_t>{0b010, 0b011, 0b100, 0b101, 0b110, 0b00, 0b1110, 0b1111}));
}

}  // namespace
