#pragma once
// rANS (range asymmetric numeral systems, Duda 2014) with a 32-bit state and
// byte-wise output (the layout of Fabian Giesen's ryg_rans). Frequencies
// are static per table and sum to 2^15; one stream may mix several tables,
// as long as the decoder picks the same table for each symbol.
//
// The state x holds the message as one large number. Coding symbol s with
// frequency f and cumulative start c maps x to (x / f) * 2^15 + c + x % f:
// x grows by a factor of about 2^15 / f, which is log2(2^15 / f) bits, the
// symbol's exact information content, with no rounding to whole bits as in
// Huffman coding. The low bytes of x go to the output to keep x in range.

#include <cstdint>
#include <span>
#include <vector>

namespace shrinkr {

inline constexpr unsigned kRansProbBits = 15;
inline constexpr std::uint32_t kRansProbScale = 1u << kRansProbBits;

// Scale counts to frequencies that sum to 2^bits (bits <= 15); every used
// symbol keeps at least 1. Needs at least one and at most 2^bits used
// symbols.
[[nodiscard]] std::vector<std::uint32_t> normalize_frequencies(std::span<const std::uint32_t> counts,
                                                               unsigned bits = kRansProbBits);

// One frequency table, with its cumulative starts and the slot -> symbol
// map the decoder needs.
class RansTable {
public:
    // Returns false (and leaves the table unusable) unless the frequencies
    // sum to exactly 2^15.
    bool assign(std::span<const std::uint32_t> freqs);
    [[nodiscard]] std::uint32_t freq(std::uint16_t s) const { return freq_[s]; }
    [[nodiscard]] std::uint32_t start(std::uint16_t s) const { return start_[s]; }
    [[nodiscard]] std::uint16_t symbol_at(std::uint32_t slot) const { return sym_of_[slot]; }
    [[nodiscard]] std::size_t size() const { return freq_.size(); }

private:
    std::vector<std::uint32_t> freq_, start_;
    std::vector<std::uint16_t> sym_of_;
};

// rANS is last in, first out: put() the symbols in REVERSE order of
// decoding. Each symbol must have a non-zero frequency in its table.
class RansEncoder {
public:
    void put(const RansTable& t, std::uint16_t s);
    // The stream: final state (4 bytes, little-endian), then the bytes.
    [[nodiscard]] std::vector<std::uint8_t> finish();

private:
    std::vector<std::uint8_t> rev_;  // output, reversed
    std::uint32_t x_ = 1u << 23;
};

class RansDecoder {
public:
    // False if the stream is too short to hold a state.
    bool init(std::span<const std::uint8_t> bytes);
    // False if the stream ends early or the state is not valid.
    bool get(const RansTable& t, std::uint16_t& s);
    // A complete stream ends in the encoder's start state with every byte
    // used.
    [[nodiscard]] bool finished_cleanly() const;

private:
    std::span<const std::uint8_t> in_;
    std::size_t at_ = 0;
    std::uint32_t x_ = 0;
};

// One-table helpers.
[[nodiscard]] std::vector<std::uint8_t> rans_encode(std::span<const std::uint16_t> symbols,
                                                    std::span<const std::uint32_t> freqs);
[[nodiscard]] bool rans_decode(std::span<const std::uint8_t> bytes, std::span<const std::uint32_t> freqs,
                               std::size_t count, std::vector<std::uint16_t>& symbols);

}  // namespace shrinkr
