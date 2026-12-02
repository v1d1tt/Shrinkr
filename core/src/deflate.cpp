#include "shrinkr/deflate.hpp"

#include <algorithm>
#include <stdexcept>

#include "deflate_block.hpp"
#include "shrinkr/deflate_tables.hpp"

namespace shrinkr {
namespace {

using namespace deflate;

constexpr unsigned kHashBits = 15;
constexpr std::uint32_t kHashSize = 1u << kHashBits;
constexpr std::uint64_t kTooFar = 4096;  // a 3-byte match farther than this costs more than 3 literals

std::uint32_t hash3(const std::uint8_t* p) {
    return ((std::uint32_t{p[0]} << 10) ^ (std::uint32_t{p[1]} << 5) ^ std::uint32_t{p[2]}) & (kHashSize - 1);
}

}  // namespace

Deflater::Deflater(MatchParams params)
    : params_(params), head_(kHashSize, -1), prev_(kWindow, -1) {
    tokens_.reserve(kMaxTokens);
}

void Deflater::insert(std::uint64_t pos) {
    const std::uint32_t h = hash3(at(pos));
    prev_[pos & (kWindow - 1)] = head_[h];
    head_[h] = static_cast<std::int64_t>(pos);
}

std::uint32_t Deflater::longest_match(std::uint64_t pos, std::uint64_t data_end, unsigned prev_len,
                                      std::uint32_t& dist) const {
    const unsigned max_len = static_cast<unsigned>(std::min<std::uint64_t>(kMaxMatch, data_end - pos));
    if (max_len < kMinMatch) return 0;
    unsigned chain = params_.max_chain;
    if (prev_len >= params_.good_length) chain >>= 2;
    const unsigned nice = std::min(params_.nice_length, max_len);
    const std::uint64_t limit = std::max<std::uint64_t>(base_, pos > kWindow ? pos - kWindow : 0);
    const std::uint8_t* cur = at(pos);

    unsigned best = std::max(prev_len, kMinMatch - 1);
    // No longer match can fit in the bytes left (and cur[best] below would
    // read past the end of the data).
    if (best >= max_len) return 0;
    std::uint32_t best_dist = 0;
    std::int64_t cand = head_[hash3(cur)];
    while (cand >= 0 && static_cast<std::uint64_t>(cand) >= limit && chain-- > 0) {
        const std::uint64_t c = static_cast<std::uint64_t>(cand);
        if (c >= pos) break;
        const std::uint8_t* p = at(c);
        // Quick check of the byte that would make this match longer.
        if (p[best] == cur[best] && p[0] == cur[0] && p[1] == cur[1]) {
            unsigned len = 2;
            while (len < max_len && p[len] == cur[len]) ++len;
            if (len > best) {
                best = len;
                best_dist = static_cast<std::uint32_t>(pos - c);
                if (len >= nice) break;
            }
        }
        const std::int64_t next = prev_[c & (kWindow - 1)];
        if (next >= cand) break;  // stale entry from an older window
        cand = next;
    }
    if (best_dist == 0) return 0;
    if (best == kMinMatch && best_dist > kTooFar) return 0;
    dist = best_dist;
    return best;
}

void Deflater::push_literal(std::uint64_t pos) {
    tokens_.push_back({*at(pos), 0});
    token_end_ = pos + 1;
    if (tokens_.size() == kMaxTokens) flush_block(false);
}

void Deflater::push_match(std::uint64_t pos, unsigned len, unsigned dist) {
    tokens_.push_back({static_cast<std::uint16_t>(len), static_cast<std::uint16_t>(dist)});
    token_end_ = pos + len;
    if (tokens_.size() == kMaxTokens) flush_block(false);
}

void Deflater::compress_until(std::uint64_t end, bool final) {
    const std::uint64_t data_end = base_ + buf_.size();
    if (!final && detail::looks_incompressible(at(pos_), end - pos_)) {
        if (!tokens_.empty()) flush_block(false);
        detail::write_stored(bits_, out_, at(pos_), end - pos_, false, stats_);
        ++stats_.entropy_skips;
        pos_ = end;
        block_start_ = token_end_ = end;
        return;
    }

    std::uint64_t i = pos_;
    unsigned prev_len = 0;
    std::uint32_t prev_dist = 0;
    bool have_prev = false;  // the byte at i - 1 is waiting for a decision
    while (i < end) {
        std::uint32_t dist = 0;
        unsigned len = 0;
        if (i + kMinMatch <= data_end) {
            if (prev_len < params_.max_lazy) len = longest_match(i, data_end, have_prev ? prev_len : 0, dist);
            insert(i);
        }
        if (have_prev && prev_len >= kMinMatch && len <= prev_len) {
            // The match that starts at i - 1 is at least as good: take it.
            const std::uint64_t start = i - 1;
            push_match(start, prev_len, prev_dist);
            for (std::uint64_t p = i + 1; p < start + prev_len; ++p) {
                if (p + kMinMatch <= data_end) insert(p);
            }
            i = start + prev_len;
            have_prev = false;
            prev_len = 0;
        } else {
            if (have_prev) push_literal(i - 1);
            have_prev = true;
            prev_len = len;
            prev_dist = dist;
            ++i;
        }
    }
    if (have_prev) {
        if (prev_len >= kMinMatch) {
            const std::uint64_t start = i - 1;
            push_match(start, prev_len, prev_dist);
            for (std::uint64_t p = i; p < start + prev_len; ++p) {
                if (p + kMinMatch <= data_end) insert(p);
            }
            i = start + prev_len;
        } else {
            push_literal(i - 1);
        }
    }
    pos_ = i;
    if (final) flush_block(true);
}

void Deflater::flush_block(bool final) {
    // A block can start before the window when its tokens span more than
    // one chunk; its bytes are gone then, so it cannot be stored.
    const std::uint8_t* raw = block_start_ >= base_ ? at(block_start_) : nullptr;
    detail::write_block(bits_, out_, tokens_, raw, token_end_ - block_start_, final, stats_);
    tokens_.clear();
    block_start_ = token_end_;
}

void Deflater::slide_window() {
    // Keep the last 32 KB before pos_ for matches; drop the rest once it is
    // at least one chunk, so the copy cost stays O(1) per input byte.
    if (pos_ < base_ + kWindow) return;
    const std::uint64_t drop = pos_ - kWindow - base_;
    if (drop < kChunk) return;
    buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(drop));
    base_ += drop;
}

void Deflater::update(std::span<const std::uint8_t> input, std::vector<std::uint8_t>& out) {
    if (finished_) throw std::logic_error("Deflater::update after finish");
    buf_.insert(buf_.end(), input.begin(), input.end());
    // Compress a chunk only when a full match's worth of bytes follows it.
    while (base_ + buf_.size() >= pos_ + kChunk + kMaxMatch) {
        compress_until(pos_ + kChunk, false);
        slide_window();
    }
    out.insert(out.end(), out_.begin(), out_.end());
    out_.clear();
}

void Deflater::finish(std::vector<std::uint8_t>& out) {
    if (finished_) throw std::logic_error("Deflater::finish called twice");
    const std::uint64_t end = base_ + buf_.size();
    while (end - pos_ > kChunk) compress_until(pos_ + kChunk, false);
    compress_until(end, true);
    bits_.align();
    finished_ = true;
    out.insert(out.end(), out_.begin(), out_.end());
    out_.clear();
}

}  // namespace shrinkr
