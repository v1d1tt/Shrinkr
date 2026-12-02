#include "shrinkr/huffman.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <stdexcept>

namespace shrinkr {
namespace {

// One item in a package-merge list: a leaf (a symbol) or a package that
// joins two items of the list one level down.
struct Node {
    std::uint64_t weight;
    std::int32_t symbol;  // >= 0 for a leaf, -1 for a package
    std::int32_t left;    // packages: indices into the node arena
    std::int32_t right;
};

}  // namespace

std::vector<std::uint8_t> package_merge_lengths(std::span<const std::uint32_t> freqs, unsigned max_bits) {
    std::vector<std::uint8_t> lengths(freqs.size(), 0);
    std::vector<std::int32_t> used;
    for (std::size_t s = 0; s < freqs.size(); ++s) {
        if (freqs[s] > 0) used.push_back(static_cast<std::int32_t>(s));
    }
    if (used.empty()) return lengths;
    if (used.size() == 1) {
        lengths[static_cast<std::size_t>(used[0])] = 1;
        return lengths;
    }
    if (max_bits >= 32 || (std::size_t{1} << max_bits) < used.size()) {
        throw std::invalid_argument("package_merge_lengths: max_bits too small");
    }

    // Leaves sorted by weight (ties by symbol, so the result is stable).
    std::stable_sort(used.begin(), used.end(), [&](std::int32_t a, std::int32_t b) {
        return freqs[static_cast<std::size_t>(a)] < freqs[static_cast<std::size_t>(b)];
    });

    std::vector<Node> arena;
    arena.reserve(used.size() * 2 * max_bits);
    std::vector<std::int32_t> leaves;
    for (std::int32_t s : used) {
        leaves.push_back(static_cast<std::int32_t>(arena.size()));
        arena.push_back({freqs[static_cast<std::size_t>(s)], s, -1, -1});
    }

    // Level max_bits holds only leaves. Each level up: pair neighbours of
    // the list below into packages, then merge them with the leaves.
    std::vector<std::int32_t> list = leaves;
    for (unsigned level = 1; level < max_bits; ++level) {
        std::vector<std::int32_t> packages;
        for (std::size_t i = 0; i + 1 < list.size(); i += 2) {
            const auto& a = arena[static_cast<std::size_t>(list[i])];
            const auto& b = arena[static_cast<std::size_t>(list[i + 1])];
            packages.push_back(static_cast<std::int32_t>(arena.size()));
            arena.push_back({a.weight + b.weight, -1, list[i], list[i + 1]});
        }
        std::vector<std::int32_t> merged;
        merged.reserve(leaves.size() + packages.size());
        std::merge(leaves.begin(), leaves.end(), packages.begin(), packages.end(), std::back_inserter(merged),
                   [&](std::int32_t a, std::int32_t b) {
                       return arena[static_cast<std::size_t>(a)].weight < arena[static_cast<std::size_t>(b)].weight;
                   });
        list = std::move(merged);
    }

    // The first 2n - 2 items of the top list are the chosen coins. A leaf's
    // code length is how many chosen items contain it.
    const std::size_t take = 2 * used.size() - 2;
    std::vector<std::int32_t> stack(list.begin(), list.begin() + static_cast<std::ptrdiff_t>(take));
    while (!stack.empty()) {
        const Node& n = arena[static_cast<std::size_t>(stack.back())];
        stack.pop_back();
        if (n.symbol >= 0) {
            ++lengths[static_cast<std::size_t>(n.symbol)];
        } else {
            stack.push_back(n.left);
            stack.push_back(n.right);
        }
    }
    return lengths;
}

std::vector<std::uint16_t> canonical_codes(std::span<const std::uint8_t> lengths) {
    std::array<std::uint16_t, 16> bl_count{};
    for (std::uint8_t len : lengths) {
        if (len > 15) throw std::invalid_argument("canonical_codes: length > 15");
        ++bl_count[len];
    }
    bl_count[0] = 0;
    std::array<std::uint16_t, 16> next_code{};
    std::uint32_t code = 0;
    for (unsigned bits = 1; bits <= 15; ++bits) {
        code = (code + bl_count[bits - 1]) << 1;
        next_code[bits] = static_cast<std::uint16_t>(code);
    }
    std::vector<std::uint16_t> codes(lengths.size(), 0);
    for (std::size_t s = 0; s < lengths.size(); ++s) {
        if (lengths[s] != 0) codes[s] = next_code[lengths[s]]++;
    }
    return codes;
}

}  // namespace shrinkr
