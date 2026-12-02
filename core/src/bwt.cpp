#include "shrinkr/bwt.hpp"

#include <array>
#include <numeric>

#include "shrinkr/sais.hpp"

namespace shrinkr {

// Row 0 of the sorted rotations of T$ is "$T" (the $ sorts first); its last
// byte is T[n - 1]. Row i + 1 is the rotation that starts at suffix SA[i];
// its last byte is the one before that suffix, or the $ if SA[i] = 0.
Bwt bwt_forward(std::span<const std::uint8_t> data) {
    Bwt r;
    const std::size_t n = data.size();
    if (n == 0) return r;
    const auto sa = suffix_array(data);
    r.last.reserve(n);
    r.last.push_back(data[n - 1]);
    for (std::size_t i = 0; i < n; ++i) {
        const auto p = static_cast<std::size_t>(sa[i]);
        if (p == 0) r.primary = static_cast<std::uint32_t>(i + 1);
        else r.last.push_back(data[p - 1]);
    }
    return r;
}

// LF-mapping: the k-th occurrence of byte c in the last column is the k-th
// occurrence of c in the first column, which is sorted, so its row there is
// C[c] + k, where C[c] counts the rows that start with a smaller symbol
// (the $ row included). Starting from row 0 ("$T", last byte T[n - 1]) and
// following LF from row to row reads T backwards.
bool bwt_inverse(std::span<const std::uint8_t> last, std::uint32_t primary, std::vector<std::uint8_t>& out) {
    const std::size_t n = last.size();
    out.assign(n, 0);
    if (n == 0) return primary == 0;
    if (primary == 0 || primary > n) return false;

    std::array<std::uint32_t, 256> next_row{};  // C[c], then counts up
    for (std::uint8_t c : last) ++next_row[c];
    std::uint32_t sum = 1;  // row 0 starts with the $
    for (auto& c : next_row) {
        const std::uint32_t count = c;
        c = sum;
        sum += count;
    }
    // lf[j]: the row reached from the row whose last byte is last[j]. Rows
    // number 0..n; the $ row (primary) has no entry in `last`.
    std::vector<std::uint32_t> lf(n);
    for (std::size_t j = 0; j < n; ++j) lf[j] = next_row[last[j]]++;

    std::size_t row = 0;
    for (std::size_t k = n; k-- > 0;) {
        if (row == primary) return false;  // reached the $ too early: not a BWT
        const std::size_t j = row < primary ? row : row - 1;
        out[k] = last[j];
        row = lf[j];
    }
    return row == primary;
}

std::vector<std::uint8_t> mtf_encode(std::span<const std::uint8_t> data) {
    std::array<std::uint8_t, 256> list;
    std::iota(list.begin(), list.end(), std::uint8_t{0});
    std::vector<std::uint8_t> out;
    out.reserve(data.size());
    for (std::uint8_t b : data) {
        std::uint8_t k = 0;
        while (list[k] != b) ++k;
        out.push_back(k);
        for (; k > 0; --k) list[k] = list[k - 1];
        list[0] = b;
    }
    return out;
}

std::vector<std::uint8_t> mtf_decode(std::span<const std::uint8_t> ranks) {
    std::array<std::uint8_t, 256> list;
    std::iota(list.begin(), list.end(), std::uint8_t{0});
    std::vector<std::uint8_t> out;
    out.reserve(ranks.size());
    for (std::uint8_t k : ranks) {
        const std::uint8_t b = list[k];
        out.push_back(b);
        for (; k > 0; --k) list[k] = list[k - 1];
        list[0] = b;
    }
    return out;
}

std::vector<std::uint16_t> zero_run_encode(std::span<const std::uint8_t> ranks) {
    std::vector<std::uint16_t> out;
    out.reserve(ranks.size() / 2);
    std::size_t run = 0;
    auto flush = [&] {
        while (run > 0) {
            if (run & 1) {
                out.push_back(0);  // RUNA, digit 1
                run = (run - 1) / 2;
            } else {
                out.push_back(1);  // RUNB, digit 2
                run = (run - 2) / 2;
            }
        }
    };
    for (std::uint8_t v : ranks) {
        if (v == 0) {
            ++run;
        } else {
            flush();
            out.push_back(static_cast<std::uint16_t>(v + 1));
        }
    }
    flush();
    return out;
}

bool zero_run_decode(std::span<const std::uint16_t> symbols, std::size_t n, std::vector<std::uint8_t>& ranks) {
    ranks.clear();
    ranks.reserve(n);
    std::size_t run = 0, weight = 1;
    auto flush = [&] {
        if (run > n - ranks.size()) return false;
        ranks.insert(ranks.end(), run, 0);
        run = 0;
        weight = 1;
        return true;
    };
    for (std::uint16_t s : symbols) {
        if (s <= 1) {
            // run += digit * 2^k; stop before the sum can pass n.
            if (weight > n) return false;
            run += (s + 1u) * weight;
            weight <<= 1;
        } else {
            if (s >= kZrlAlphabet || !flush() || ranks.size() == n) return false;
            ranks.push_back(static_cast<std::uint8_t>(s - 1));
        }
    }
    return flush() && ranks.size() == n;
}

}  // namespace shrinkr
