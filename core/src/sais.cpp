// SA-IS: suffix array by induced sorting.
//
// Types. Suffix i is S-type if it is smaller than suffix i + 1, L-type if
// larger (equal symbols take the type of the next suffix; the last suffix
// is L-type, because the virtual sentinel after it is smaller). An LMS
// position is an S-type position whose left neighbour is L-type.
//
// Induced sorting. Put the LMS positions at the ends of their symbol's
// bucket; a left-to-right scan then places every L-type suffix (from its
// right neighbour, already placed), and a right-to-left scan places every
// S-type suffix. If the LMS positions went in in their correct order, the
// whole array comes out sorted.
//
// Recursion. The first induce sorts the LMS substrings (from one LMS
// position to the next) but not whole LMS suffixes. Name each distinct LMS
// substring by its rank, solve the suffix array of the string of names (at
// most n / 2 long), and induce once more with the LMS suffixes in that
// order. T(n) = T(n / 2) + O(n) = O(n).
#include "shrinkr/sais.hpp"

#include <algorithm>
#include <stdexcept>

namespace shrinkr {
namespace {

constexpr std::size_t u(std::int32_t i) { return static_cast<std::size_t>(i); }

}  // namespace

std::vector<std::int32_t> sa_is(std::span<const std::int32_t> s, std::int32_t upper) {
    const auto n = static_cast<std::int32_t>(s.size());
    if (n == 0) return {};
    if (n == 1) return {0};
    if (n == 2) return s[0] < s[1] ? std::vector<std::int32_t>{0, 1} : std::vector<std::int32_t>{1, 0};

    std::vector<std::int32_t> sa(u(n));
    std::vector<bool> is_s(u(n));  // S-type
    for (std::int32_t i = n - 2; i >= 0; --i) {
        is_s[u(i)] = s[u(i)] == s[u(i + 1)] ? is_s[u(i + 1)] : s[u(i)] < s[u(i + 1)];
    }

    // Bucket c holds the suffixes that start with c: its L-type suffixes
    // first, then its S-type ones. start_l[c] = first slot of bucket c,
    // start_s[c] = first slot of its S-type part.
    std::vector<std::int32_t> start_l(u(upper) + 2), start_s(u(upper) + 1);
    for (std::int32_t i = 0; i < n; ++i) {
        if (!is_s[u(i)]) ++start_s[u(s[u(i)])];
        else ++start_l[u(s[u(i)]) + 1];
    }
    for (std::int32_t c = 0; c <= upper; ++c) {
        start_s[u(c)] += start_l[u(c)];
        start_l[u(c) + 1] += start_s[u(c)];
    }

    std::vector<std::int32_t> slot(u(upper) + 2);
    auto induce = [&](const std::vector<std::int32_t>& lms) {
        std::fill(sa.begin(), sa.end(), -1);
        // LMS suffixes at the front of their bucket's S-type part, in order.
        std::copy(start_s.begin(), start_s.end(), slot.begin());
        for (std::int32_t d : lms) sa[u(slot[u(s[u(d)])]++)] = d;
        // L-type suffixes, left to right; the last suffix is L-type and
        // follows the sentinel, so it comes first in its bucket.
        std::copy(start_l.begin(), start_l.end(), slot.begin());
        sa[u(slot[u(s[u(n - 1)])]++)] = n - 1;
        for (std::int32_t i = 0; i < n; ++i) {
            const std::int32_t v = sa[u(i)];
            if (v >= 1 && !is_s[u(v - 1)]) sa[u(slot[u(s[u(v - 1)])]++)] = v - 1;
        }
        // S-type suffixes, right to left, from the end of each bucket.
        std::copy(start_l.begin(), start_l.end(), slot.begin());
        for (std::int32_t i = n - 1; i >= 0; --i) {
            const std::int32_t v = sa[u(i)];
            if (v >= 1 && is_s[u(v - 1)]) sa[u(--slot[u(s[u(v - 1)]) + 1])] = v - 1;
        }
    };

    // LMS positions in text order, and each one's index in that list.
    std::vector<std::int32_t> lms_index(u(n) + 1, -1);
    std::vector<std::int32_t> lms;
    for (std::int32_t i = 1; i < n; ++i) {
        if (!is_s[u(i - 1)] && is_s[u(i)]) {
            lms_index[u(i)] = static_cast<std::int32_t>(lms.size());
            lms.push_back(i);
        }
    }
    const auto m = static_cast<std::int32_t>(lms.size());
    induce(lms);
    if (m == 0) return sa;

    // LMS positions in the order the first induce left them (sorted by
    // their LMS substrings).
    std::vector<std::int32_t> sorted;
    sorted.reserve(u(m));
    for (std::int32_t v : sa) {
        if (lms_index[u(v)] != -1) sorted.push_back(v);
    }
    // Name the substrings: equal neighbours get the same name.
    std::vector<std::int32_t> names(u(m));
    std::int32_t name = 0;
    names[u(lms_index[u(sorted[0])])] = 0;
    for (std::int32_t k = 1; k < m; ++k) {
        std::int32_t l = sorted[u(k - 1)], r = sorted[u(k)];
        const std::int32_t end_l = lms_index[u(l)] + 1 < m ? lms[u(lms_index[u(l)] + 1)] : n;
        const std::int32_t end_r = lms_index[u(r)] + 1 < m ? lms[u(lms_index[u(r)] + 1)] : n;
        bool same = end_l - l == end_r - r;
        if (same) {
            while (l < end_l && s[u(l)] == s[u(r)]) {
                ++l;
                ++r;
            }
            // Equal up to the end, and the end symbols match too (the last
            // LMS substring runs into the sentinel, which nothing equals).
            if (l == n || r == n || s[u(l)] != s[u(r)]) same = false;
        }
        if (!same) ++name;
        names[u(lms_index[u(sorted[u(k)])])] = name;
    }
    if (name + 1 < m) {
        // Some substrings repeat: sort the LMS suffixes by recursion.
        const auto rec = sa_is(names, name);
        for (std::int32_t k = 0; k < m; ++k) sorted[u(k)] = lms[u(rec[u(k)])];
    }
    // (If all names differ, `sorted` is already the order of the suffixes.)
    induce(sorted);
    return sa;
}

std::vector<std::int32_t> suffix_array(std::span<const std::uint8_t> bytes) {
    if (bytes.size() >= 0x7FFFFFFFu) throw std::length_error("suffix_array: input too large");
    const std::vector<std::int32_t> s(bytes.begin(), bytes.end());
    return sa_is(s, 255);
}

}  // namespace shrinkr
