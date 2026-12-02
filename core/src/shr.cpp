#include "shrinkr/shr.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

#include "shrinkr/bwt.hpp"
#include "shrinkr/crc32.hpp"
#include "shrinkr/rans.hpp"

namespace shrinkr {
namespace {

constexpr std::array<std::uint8_t, 4> kMagic = {0x89, 'S', 'H', 'R'};
constexpr unsigned kMinBlockLog2 = 10;
constexpr unsigned kMaxBlockLog2 = 24;
constexpr std::uint32_t kMaxTables = 16;

void put_u32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>((v >> (8 * i)) & 0xFFu));
}

void put_varint(std::vector<std::uint8_t>& out, std::uint32_t v) {
    while (v >= 0x80) {
        out.push_back(static_cast<std::uint8_t>((v & 0x7Fu) | 0x80u));
        v >>= 7;
    }
    out.push_back(static_cast<std::uint8_t>(v));
}

// Reads from untrusted bytes; any read past the end is a format error.
struct FormatError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> in) : in_(in) {}

    std::span<const std::uint8_t> bytes(std::size_t n) {
        if (n > in_.size() - at_) throw FormatError("truncated .shr file");
        const auto s = in_.subspan(at_, n);
        at_ += n;
        return s;
    }
    std::uint32_t u8() { return bytes(1)[0]; }
    std::uint32_t u32() {
        const auto b = bytes(4);
        return std::uint32_t{b[0]} | (std::uint32_t{b[1]} << 8) | (std::uint32_t{b[2]} << 16) |
               (std::uint32_t{b[3]} << 24);
    }
    std::uint64_t u64() {
        const std::uint64_t lo = u32();
        return lo | (std::uint64_t{u32()} << 32);
    }
    std::uint32_t varint() {
        std::uint64_t v = 0;
        for (unsigned shift = 0; shift < 35; shift += 7) {
            const std::uint32_t b = u8();
            v |= std::uint64_t{b & 0x7Fu} << shift;
            if (!(b & 0x80u)) {
                if (v > 0xFFFFFFFFu) break;
                return static_cast<std::uint32_t>(v);
            }
        }
        throw FormatError("bad number in .shr frequency table");
    }
    // The bytes not read yet.
    std::span<const std::uint8_t> rest() { return bytes(in_.size() - at_); }
    [[nodiscard]] bool done() const { return at_ == in_.size(); }

private:
    std::span<const std::uint8_t> in_;
    std::size_t at_ = 0;
};


// A frequency table as stored: frequencies that sum to 2^bits. The coder
// uses them shifted up to 2^15. Small blocks need less precision, and a
// smaller number takes fewer bytes in the header.
struct StoredTable {
    unsigned bits = kRansProbBits;
    std::vector<std::uint32_t> freqs;
};

// bits, used-symbol count, then (gap, frequency - 1) per used symbol.
void put_table(std::vector<std::uint8_t>& out, const StoredTable& t) {
    put_varint(out, t.bits);
    std::uint32_t used = 0;
    for (auto f : t.freqs) used += (f > 0);
    put_varint(out, used);
    std::uint32_t next = 0;  // smallest symbol the next entry can name
    for (std::uint32_t s = 0; s < t.freqs.size(); ++s) {
        if (t.freqs[s] == 0) continue;
        put_varint(out, s - next);
        put_varint(out, t.freqs[s] - 1);
        next = s + 1;
    }
}

std::vector<std::uint32_t> coder_freqs(const StoredTable& t) {
    std::vector<std::uint32_t> f(t.freqs);
    for (auto& v : f) v <<= (kRansProbBits - t.bits);
    return f;
}

// The precision with the fewest header + data bits for these counts.
// `cost` gets that total.
StoredTable best_table(std::span<const std::uint32_t> counts, double& cost) {
    std::uint32_t used = 0;
    for (auto c : counts) used += (c > 0);
    unsigned min_bits = 0;
    while ((1u << min_bits) < used) ++min_bits;
    StoredTable best;
    cost = std::numeric_limits<double>::infinity();
    std::vector<std::uint8_t> tmp;
    for (unsigned bits = min_bits; bits <= kRansProbBits; ++bits) {
        StoredTable t{bits, normalize_frequencies(counts, bits)};
        tmp.clear();
        put_table(tmp, t);
        double c = 8.0 * static_cast<double>(tmp.size());
        for (std::size_t s = 0; s < counts.size(); ++s) {
            if (counts[s]) c += counts[s] * (bits - std::log2(t.freqs[s]));
        }
        if (c < cost) {
            cost = c;
            best = std::move(t);
        }
    }
    return best;
}

// Symbols are coded in groups of 64; each group picks one of up to 16
// frequency tables (the bzip2 method, which has 50 and 6, with rANS in
// place of Huffman).
constexpr std::size_t kGroup = 64;
constexpr unsigned kModelPasses = 6;

struct BlockModel {
    std::vector<StoredTable> tables;
    std::vector<std::uint16_t> selectors;  // table of each group
    StoredTable selector_table;            // frequencies of the selectors
    double cost = 0;                       // estimated size in bits
};

// A model with K tables, chosen like k-means: start with the groups cut
// into K equal runs, then repeat: count each table's symbols over its
// groups, and move every group to the table that codes it in the fewest
// bits.
BlockModel model_with(std::span<const std::uint16_t> symbols, unsigned k_tables) {
    const std::size_t n = symbols.size();
    const std::size_t groups = (n + kGroup - 1) / kGroup;
    std::vector<std::uint16_t> sel(groups);
    for (std::size_t g = 0; g < groups; ++g) sel[g] = static_cast<std::uint16_t>(g * k_tables / groups);

    std::vector<std::array<std::uint32_t, kZrlAlphabet>> counts(k_tables);
    auto count = [&] {
        for (auto& c : counts) c.fill(0);
        for (std::size_t i = 0; i < n; ++i) ++counts[sel[i / kGroup]][symbols[i]];
    };
    std::vector<std::array<double, kZrlAlphabet>> bits(k_tables);
    for (unsigned pass = 0; pass < kModelPasses && k_tables > 1; ++pass) {
        count();
        for (unsigned k = 0; k < k_tables; ++k) {
            double total = 0;
            for (auto c : counts[k]) total += c;
            // An unused symbol is priced high, not infinite, so a group can
            // still move to a table that lacks one of its symbols.
            for (unsigned s = 0; s < kZrlAlphabet; ++s) {
                bits[k][s] = counts[k][s] ? std::log2(total / counts[k][s]) : 24.0;
            }
        }
        for (std::size_t g = 0; g < groups; ++g) {
            const std::size_t end = std::min(n, (g + 1) * kGroup);
            double best = std::numeric_limits<double>::infinity();
            for (unsigned k = 0; k < k_tables; ++k) {
                double cost = 0;
                for (std::size_t i = g * kGroup; i < end; ++i) cost += bits[k][symbols[i]];
                if (cost < best) {
                    best = cost;
                    sel[g] = static_cast<std::uint16_t>(k);
                }
            }
        }
    }
    // Final counts from the final choice, so every table has a non-zero
    // frequency for each symbol of its groups. Drop tables no group uses.
    count();
    BlockModel m;
    std::vector<std::uint16_t> renumber(k_tables, 0);
    std::vector<std::uint32_t> sel_counts;
    for (unsigned k = 0; k < k_tables; ++k) {
        bool used = false;
        for (auto c : counts[k]) used = used || c > 0;
        if (!used) continue;
        renumber[k] = static_cast<std::uint16_t>(m.tables.size());
        double cost = 0;
        m.tables.push_back(best_table(counts[k], cost));
        m.cost += cost;
        sel_counts.push_back(0);
    }
    m.selectors.resize(groups);
    for (std::size_t g = 0; g < groups; ++g) {
        m.selectors[g] = renumber[sel[g]];
        ++sel_counts[m.selectors[g]];
    }
    if (m.tables.size() > 1) {
        double cost = 0;
        m.selector_table = best_table(sel_counts, cost);
        m.cost += cost;
    }
    return m;
}

// More tables fit the data better but cost more header bytes: build the
// model for several K and keep the smallest. (Trying every K from 1 to 16
// with 10 passes was 0.07 % smaller on the Canterbury Corpus and three
// times slower.)
BlockModel build_model(std::span<const std::uint16_t> symbols) {
    const std::size_t groups = (symbols.size() + kGroup - 1) / kGroup;
    BlockModel best = model_with(symbols, 1);
    for (unsigned k : {2u, 3u, 4u, 6u, 8u, 12u, 16u}) {
        if (k > kMaxTables || k > groups) break;
        BlockModel m = model_with(symbols, k);
        if (m.cost < best.cost) best = std::move(m);
    }
    return best;
}

}  // namespace

bool is_shr(std::span<const std::uint8_t> input) noexcept {
    return input.size() >= kMagic.size() && std::equal(kMagic.begin(), kMagic.end(), input.begin());
}

ShrWriter::ShrWriter(unsigned block_log2) : block_log2_(block_log2) {
    if (block_log2 < kMinBlockLog2 || block_log2 > kMaxBlockLog2) throw std::invalid_argument("bad .shr block size");
}

void ShrWriter::write_block(std::span<const std::uint8_t> block, std::vector<std::uint8_t>& out) {
    const Bwt bwt = bwt_forward(block);
    const auto symbols = zero_run_encode(mtf_encode(bwt.last));
    const BlockModel model = build_model(symbols);

    std::vector<std::uint8_t> payload;
    put_varint(payload, static_cast<std::uint32_t>(model.tables.size()));
    for (const auto& t : model.tables) put_table(payload, t);
    if (model.tables.size() > 1) put_table(payload, model.selector_table);

    std::vector<RansTable> tables(model.tables.size());
    for (std::size_t k = 0; k < tables.size(); ++k) (void)tables[k].assign(coder_freqs(model.tables[k]));
    RansTable selector_table;
    if (tables.size() > 1) (void)selector_table.assign(coder_freqs(model.selector_table));
    // Backwards: the decoder reads each group's selector, then its symbols.
    RansEncoder enc;
    for (std::size_t g = model.selectors.size(); g-- > 0;) {
        const std::size_t first = g * kGroup;
        const std::size_t end = std::min(symbols.size(), first + kGroup);
        for (std::size_t i = end; i-- > first;) enc.put(tables[model.selectors[g]], symbols[i]);
        if (tables.size() > 1) enc.put(selector_table, model.selectors[g]);
    }
    const auto stream = enc.finish();
    payload.insert(payload.end(), stream.begin(), stream.end());

    put_u32(out, static_cast<std::uint32_t>(block.size()));
    put_u32(out, crc32(block));
    put_u32(out, bwt.primary);
    put_u32(out, static_cast<std::uint32_t>(symbols.size()));
    put_u32(out, static_cast<std::uint32_t>(payload.size()));
    out.insert(out.end(), payload.begin(), payload.end());
}

void ShrWriter::update(std::span<const std::uint8_t> input, std::vector<std::uint8_t>& out) {
    if (finished_) throw std::logic_error("ShrWriter::update after finish");
    if (!header_written_) {
        out.insert(out.end(), kMagic.begin(), kMagic.end());
        out.push_back(kShrVersion);
        out.push_back(static_cast<std::uint8_t>(block_log2_));
        header_written_ = true;
    }
    total_ += input.size();
    const std::size_t block = std::size_t{1} << block_log2_;
    while (!input.empty()) {
        const std::size_t take = std::min(block - pending_.size(), input.size());
        pending_.insert(pending_.end(), input.begin(), input.begin() + static_cast<std::ptrdiff_t>(take));
        input = input.subspan(take);
        if (pending_.size() == block) {
            write_block(pending_, out);
            pending_.clear();
        }
    }
}

void ShrWriter::finish(std::vector<std::uint8_t>& out) {
    if (finished_) throw std::logic_error("ShrWriter::finish called twice");
    update({}, out);  // writes the header if nothing came yet
    if (!pending_.empty()) write_block(pending_, out);
    pending_.clear();
    put_u32(out, 0);
    put_u32(out, static_cast<std::uint32_t>(total_ & 0xFFFFFFFFu));
    put_u32(out, static_cast<std::uint32_t>(total_ >> 32));
    finished_ = true;
}

std::vector<std::uint8_t> shr_compress(std::span<const std::uint8_t> input, unsigned block_log2) {
    ShrWriter w(block_log2);
    std::vector<std::uint8_t> out;
    w.update(input, out);
    w.finish(out);
    return out;
}

namespace {

// Read a frequency table for an alphabet of `alphabet` symbols; it must sum
// to exactly 2^15.
void read_table(Reader& rd, std::uint32_t alphabet, RansTable& table, const std::string& where) {
    std::vector<std::uint32_t> freqs(alphabet, 0);
    const std::uint32_t bits = rd.varint();
    const std::uint32_t used = rd.varint();
    if (bits > kRansProbBits || used == 0 || used > alphabet) throw FormatError("bad frequency table" + where);
    std::uint64_t next = 0;
    for (std::uint32_t k = 0; k < used; ++k) {
        const std::uint64_t sym = next + rd.varint();
        const std::uint64_t f = std::uint64_t{rd.varint()} + 1;
        if (sym >= alphabet || f > (1u << bits)) throw FormatError("bad frequency table" + where);
        freqs[static_cast<std::size_t>(sym)] = static_cast<std::uint32_t>(f << (kRansProbBits - bits));
        next = sym + 1;
    }
    if (!table.assign(freqs)) throw FormatError("bad frequency table" + where);
}

}  // namespace

InflateResult shr_decompress(std::span<const std::uint8_t> input, std::size_t max_output) {
    InflateResult r;
    try {
        if (!is_shr(input)) throw FormatError("not a .shr file");
        Reader rd(input);
        (void)rd.bytes(kMagic.size());
        const std::uint32_t version = rd.u8();
        if (version != kShrVersion) throw FormatError("unsupported .shr version " + std::to_string(version));
        const std::uint32_t block_log2 = rd.u8();
        if (block_log2 < kMinBlockLog2 || block_log2 > kMaxBlockLog2) throw FormatError("bad .shr block size");
        const std::uint32_t block_size = 1u << block_log2;

        std::vector<std::uint16_t> symbols;
        std::vector<std::uint8_t> ranks, block;
        std::vector<RansTable> tables(kMaxTables);
        RansTable selector_table;
        for (std::size_t index = 0;; ++index) {
            const std::uint32_t raw_len = rd.u32();
            if (raw_len == 0) break;
            const std::string where = " in .shr block " + std::to_string(index);
            if (raw_len > block_size) throw FormatError("block larger than the block size" + where);
            if (raw_len > max_output - r.data.size()) throw FormatError("output is larger than the limit");
            const std::uint32_t crc = rd.u32();
            const std::uint32_t primary = rd.u32();
            const std::uint32_t count = rd.u32();
            if (primary == 0 || primary > raw_len) throw FormatError("bad BWT index" + where);
            if (count == 0 || count > raw_len) throw FormatError("bad symbol count" + where);
            Reader payload(rd.bytes(rd.u32()));

            const std::uint32_t k_tables = payload.varint();
            if (k_tables == 0 || k_tables > kMaxTables) throw FormatError("bad table count" + where);
            for (std::uint32_t k = 0; k < k_tables; ++k) read_table(payload, kZrlAlphabet, tables[k], where);
            if (k_tables > 1) read_table(payload, k_tables, selector_table, where);

            RansDecoder dec;
            if (!dec.init(payload.rest())) throw FormatError("bad rANS stream" + where);
            symbols.resize(count);
            std::uint16_t table = 0;
            for (std::size_t i = 0; i < count; ++i) {
                if (i % kGroup == 0 && k_tables > 1 && !dec.get(selector_table, table)) {
                    throw FormatError("bad rANS stream" + where);
                }
                if (!dec.get(tables[table], symbols[i])) throw FormatError("bad rANS stream" + where);
            }
            if (!dec.finished_cleanly()) throw FormatError("bad rANS stream" + where);
            if (!zero_run_decode(symbols, raw_len, ranks)) throw FormatError("bad zero-run data" + where);
            if (!bwt_inverse(mtf_decode(ranks), primary, block)) throw FormatError("bad BWT data" + where);
            if (crc32(block) != crc) throw FormatError("CRC-32 mismatch" + where);
            r.data.insert(r.data.end(), block.begin(), block.end());
        }
        const std::uint64_t total = rd.u64();
        if (total != r.data.size()) throw FormatError("total size does not match");
        if (!rd.done()) throw FormatError("extra bytes after the end of the .shr file");
        r.consumed = input.size();
        r.ok = true;
    } catch (const FormatError& e) {
        r.ok = false;
        r.error = e.what();
        r.data.clear();
        return r;
    }
    return r;
}

}  // namespace shrinkr
