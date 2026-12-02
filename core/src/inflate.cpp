#include "shrinkr/inflate.hpp"

#include <array>
#include <cstring>

#include "shrinkr/crc32.hpp"
#include "shrinkr/deflate_tables.hpp"

namespace shrinkr {
namespace {

using namespace deflate;

struct DecodeError {
    const char* what;
};

class BitReader {
public:
    explicit BitReader(std::span<const std::uint8_t> in) : in_(in) {}

    // The next n bits (n <= 32) without consuming them; missing bits past
    // the end read as 0. consume() checks that they really existed.
    std::uint32_t peek(unsigned n) {
        refill();
        return static_cast<std::uint32_t>(buf_ & ((std::uint64_t{1} << n) - 1));
    }
    void consume(unsigned n) {
        if (n > count_) throw DecodeError{"unexpected end of data"};
        buf_ >>= n;
        count_ -= n;
    }
    std::uint32_t bits(unsigned n) {
        const std::uint32_t v = peek(n);
        consume(n);
        return v;
    }
    void align() { consume(count_ % 8); }
    // Byte position of the next unread whole byte (after align()).
    [[nodiscard]] std::size_t byte_pos() const { return pos_ - count_ / 8; }
    // Raw byte copy for stored blocks (after align()).
    void copy_bytes(std::size_t n, std::vector<std::uint8_t>& out) {
        // Bytes already in the bit buffer first.
        while (n > 0 && count_ >= 8) {
            out.push_back(static_cast<std::uint8_t>(buf_ & 0xFFu));
            buf_ >>= 8;
            count_ -= 8;
            --n;
        }
        if (n > in_.size() - pos_) throw DecodeError{"stored block runs past the end"};
        out.insert(out.end(), in_.begin() + static_cast<std::ptrdiff_t>(pos_),
                   in_.begin() + static_cast<std::ptrdiff_t>(pos_ + n));
        pos_ += n;
    }

private:
    void refill() {
        while (count_ <= 56 && pos_ < in_.size()) {
            buf_ |= std::uint64_t{in_[pos_++]} << count_;
            count_ += 8;
        }
    }

    std::span<const std::uint8_t> in_;
    std::size_t pos_ = 0;
    std::uint64_t buf_ = 0;
    unsigned count_ = 0;
};

// One table entry. For a symbol: sym and the total code length. For a link
// to a second-level table: offset of that table and its index bits.
struct Entry {
    std::uint16_t sym = 0;
    std::uint8_t len = 0;     // 0 = no code here (invalid input)
    std::uint8_t sub_bits = 0;  // > 0: this is a link
    std::uint32_t sub_offset = 0;
};

class Huffman {
public:
    // Build from code lengths. Over-subscribed codes are an error; an
    // incomplete code is allowed, and its unused entries stay invalid.
    Huffman(std::span<const std::uint8_t> lengths, unsigned root) : root_(root) {
        std::array<unsigned, 16> count{};
        unsigned max_len = 0;
        for (auto l : lengths) {
            if (l > 15) throw DecodeError{"code length > 15"};
            ++count[l];
            if (l > max_len) max_len = l;
        }
        // Kraft check: no more codes of each length than are left.
        int left = 1;
        for (unsigned len = 1; len <= 15; ++len) {
            left = left * 2 - static_cast<int>(count[len]);
            if (left < 0) throw DecodeError{"over-subscribed Huffman code"};
        }
        std::array<std::uint32_t, 16> next{};
        std::uint32_t code = 0;
        count[0] = 0;
        for (unsigned len = 1; len <= 15; ++len) {
            code = (code + count[len - 1]) << 1;
            next[len] = code;
        }
        table_.assign(std::size_t{1} << root_, Entry{});
        const unsigned sub_bits = max_len > root_ ? max_len - root_ : 0;
        for (std::size_t s = 0; s < lengths.size(); ++s) {
            const unsigned len = lengths[s];
            if (len == 0) continue;
            const std::uint32_t rev = reverse(next[len]++, len);
            const Entry e{static_cast<std::uint16_t>(s), static_cast<std::uint8_t>(len), 0, 0};
            if (len <= root_) {
                for (std::uint32_t i = rev; i < (1u << root_); i += 1u << len) table_[i] = e;
            } else {
                // Copy the offset out: resize() below may move the table.
                const std::size_t link_at = rev & ((1u << root_) - 1);
                if (table_[link_at].sub_bits == 0) {
                    table_[link_at].sub_bits = static_cast<std::uint8_t>(sub_bits);
                    table_[link_at].sub_offset = static_cast<std::uint32_t>(table_.size());
                    table_.resize(table_.size() + (std::size_t{1} << sub_bits));
                }
                const std::uint32_t offset = table_[link_at].sub_offset;
                const std::uint32_t high = rev >> root_;
                const unsigned rest = len - root_;
                for (std::uint32_t i = high; i < (1u << sub_bits); i += 1u << rest) table_[offset + i] = e;
            }
        }
    }

    unsigned decode(BitReader& br) const {
        const std::uint32_t bits = br.peek(15);
        const Entry* e = &table_[bits & ((1u << root_) - 1)];
        if (e->sub_bits != 0) e = &table_[e->sub_offset + ((bits >> root_) & ((1u << e->sub_bits) - 1))];
        if (e->len == 0) throw DecodeError{"invalid Huffman code"};
        br.consume(e->len);
        return e->sym;
    }

private:
    static std::uint32_t reverse(std::uint32_t code, unsigned len) {
        std::uint32_t r = 0;
        for (unsigned i = 0; i < len; ++i) {
            r = (r << 1) | (code & 1u);
            code >>= 1;
        }
        return r;
    }

    unsigned root_;
    std::vector<Entry> table_;
};

const Huffman& fixed_litlen() {
    static const Huffman h = [] {
        std::array<std::uint8_t, 288> l{};
        for (unsigned s = 0; s < 288; ++s) l[s] = s < 144 ? 8 : s < 256 ? 9 : s < 280 ? 7 : 8;
        return Huffman(l, 9);
    }();
    return h;
}

const Huffman& fixed_dist() {
    static const Huffman h = [] {
        // 32 codes of 5 bits; symbols 30 and 31 exist in the code but are
        // invalid distances, which decode_block reports.
        std::array<std::uint8_t, 32> l{};
        l.fill(5);
        return Huffman(l, 5);
    }();
    return h;
}

void put(std::vector<std::uint8_t>& out, std::uint8_t b, std::size_t max_output) {
    if (out.size() >= max_output) throw DecodeError{"output is larger than the limit"};
    out.push_back(b);
}

void decode_block(BitReader& br, const Huffman& lit, const Huffman& dist, std::vector<std::uint8_t>& out,
                  std::size_t max_output) {
    for (;;) {
        const unsigned sym = lit.decode(br);
        if (sym < 256) {
            put(out, static_cast<std::uint8_t>(sym), max_output);
        } else if (sym == kEndOfBlock) {
            return;
        } else {
            const unsigned li = sym - 257;
            if (li >= 29) throw DecodeError{"invalid length symbol"};
            const unsigned len = kLengthBase[li] + br.bits(kLengthExtra[li]);
            const unsigned di = dist.decode(br);
            if (di >= 30) throw DecodeError{"invalid distance symbol"};
            const std::size_t d = kDistBase[di] + br.bits(kDistExtra[di]);
            if (d > out.size()) throw DecodeError{"distance points before the start"};
            if (out.size() + len > max_output) throw DecodeError{"output is larger than the limit"};
            // Byte by byte: a match may overlap the bytes it is writing.
            std::size_t from = out.size() - d;
            for (unsigned k = 0; k < len; ++k) out.push_back(out[from++]);
        }
    }
}

void decode_dynamic(BitReader& br, std::vector<std::uint8_t>& out, std::size_t max_output) {
    const unsigned hlit = br.bits(5) + 257;
    const unsigned hdist = br.bits(5) + 1;
    const unsigned hclen = br.bits(4) + 4;
    if (hlit > 286 || hdist > 30) throw DecodeError{"too many codes in a dynamic header"};
    std::array<std::uint8_t, 19> cl{};
    for (unsigned i = 0; i < hclen; ++i) cl[kCodeLenOrder[i]] = static_cast<std::uint8_t>(br.bits(3));
    const Huffman clh(cl, 7);

    std::array<std::uint8_t, 286 + 30> lens{};
    for (unsigned i = 0; i < hlit + hdist;) {
        const unsigned sym = clh.decode(br);
        unsigned repeat = 0;
        std::uint8_t value = 0;
        if (sym < 16) {
            lens[i++] = static_cast<std::uint8_t>(sym);
            continue;
        } else if (sym == 16) {
            if (i == 0) throw DecodeError{"repeat with no previous length"};
            value = lens[i - 1];
            repeat = 3 + br.bits(2);
        } else if (sym == 17) {
            repeat = 3 + br.bits(3);
        } else {
            repeat = 11 + br.bits(7);
        }
        if (i + repeat > hlit + hdist) throw DecodeError{"code lengths run past the end"};
        while (repeat-- > 0) lens[i++] = value;
    }
    if (lens[kEndOfBlock] == 0) throw DecodeError{"no end-of-block code"};
    const Huffman lit(std::span(lens.data(), hlit), 9);
    const Huffman dist(std::span(lens.data() + hlit, hdist), 6);
    decode_block(br, lit, dist, out, max_output);
}

void inflate_into(BitReader& br, std::vector<std::uint8_t>& out, std::size_t max_output) {
    bool last = false;
    while (!last) {
        last = br.bits(1) != 0;
        const unsigned type = br.bits(2);
        if (type == 0) {
            br.align();
            const unsigned len = br.bits(16);
            const unsigned nlen = br.bits(16);
            if ((len ^ 0xFFFFu) != nlen) throw DecodeError{"stored block length check failed"};
            if (out.size() + len > max_output) throw DecodeError{"output is larger than the limit"};
            br.copy_bytes(len, out);
        } else if (type == 1) {
            decode_block(br, fixed_litlen(), fixed_dist(), out, max_output);
        } else if (type == 2) {
            decode_dynamic(br, out, max_output);
        } else {
            throw DecodeError{"invalid block type 3"};
        }
    }
    br.align();
}

std::uint32_t le32(std::span<const std::uint8_t> b, std::size_t at) {
    return std::uint32_t{b[at]} | std::uint32_t{b[at + 1]} << 8 | std::uint32_t{b[at + 2]} << 16 |
           std::uint32_t{b[at + 3]} << 24;
}

}  // namespace

InflateResult inflate_raw(std::span<const std::uint8_t> input, std::size_t max_output) {
    InflateResult r;
    try {
        BitReader br(input);
        inflate_into(br, r.data, max_output);
        r.consumed = br.byte_pos();
        r.ok = true;
    } catch (const DecodeError& e) {
        r.error = e.what;
        r.data.clear();
    }
    return r;
}

InflateResult gunzip(std::span<const std::uint8_t> input, std::size_t max_output) {
    InflateResult r;
    try {
        std::size_t pos = 0;
        do {
            const auto rest = input.subspan(pos);
            if (rest.size() < 18) throw DecodeError{"too short for a gzip member"};
            if (rest[0] != 0x1f || rest[1] != 0x8b) throw DecodeError{"not a gzip file"};
            if (rest[2] != 8) throw DecodeError{"compression method is not DEFLATE"};
            const std::uint8_t flg = rest[3];
            if (flg & 0xE0) throw DecodeError{"reserved gzip flags set"};
            std::size_t p = 10;
            auto need = [&](std::size_t n) {
                if (rest.size() - p < n) throw DecodeError{"gzip header runs past the end"};
            };
            if (flg & 0x04) {  // FEXTRA
                need(2);
                const std::size_t xlen = rest[p] | (std::size_t{rest[p + 1]} << 8);
                p += 2;
                need(xlen);
                p += xlen;
            }
            for (std::uint8_t bit : {std::uint8_t{0x08}, std::uint8_t{0x10}}) {  // FNAME, FCOMMENT
                if (flg & bit) {
                    while (true) {
                        need(1);
                        if (rest[p++] == 0) break;
                    }
                }
            }
            if (flg & 0x02) {  // FHCRC
                need(2);
                p += 2;
            }
            const std::size_t start = r.data.size();
            BitReader br(rest.subspan(p));
            inflate_into(br, r.data, max_output);
            p += br.byte_pos();
            need(8);
            const auto member = std::span(r.data).subspan(start);
            if (le32(rest, p) != crc32(member)) throw DecodeError{"CRC-32 does not match"};
            if (le32(rest, p + 4) != static_cast<std::uint32_t>(member.size())) {
                throw DecodeError{"ISIZE does not match"};
            }
            pos += p + 8;
        } while (pos < input.size());
        r.consumed = pos;
        r.ok = true;
    } catch (const DecodeError& e) {
        r.error = e.what;
        r.data.clear();
    }
    return r;
}

}  // namespace shrinkr
