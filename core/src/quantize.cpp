#include "shrinkr/quantize.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace shrinkr {

// ---- k-d tree ---------------------------------------------------------------

KdTree::KdTree(std::span<const Color> points) : points_(points) {
    std::vector<std::uint32_t> ids(points.size());
    for (std::size_t i = 0; i < ids.size(); ++i) ids[i] = static_cast<std::uint32_t>(i);
    nodes_.reserve(points.size());
    root_ = build(ids, 0, ids.size());
}

std::int32_t KdTree::build(std::vector<std::uint32_t>& ids, std::size_t lo, std::size_t hi) {
    if (lo >= hi) return -1;
    // Split on the axis where the points spread the most.
    std::uint8_t axis = 0;
    int widest = -1;
    for (std::uint8_t a = 0; a < 4; ++a) {
        int mn = 255, mx = 0;
        for (std::size_t i = lo; i < hi; ++i) {
            mn = std::min<int>(mn, points_[ids[i]][a]);
            mx = std::max<int>(mx, points_[ids[i]][a]);
        }
        if (mx - mn > widest) {
            widest = mx - mn;
            axis = a;
        }
    }
    const std::size_t mid = lo + (hi - lo) / 2;
    std::nth_element(ids.begin() + static_cast<std::ptrdiff_t>(lo), ids.begin() + static_cast<std::ptrdiff_t>(mid),
                     ids.begin() + static_cast<std::ptrdiff_t>(hi),
                     [&](std::uint32_t a, std::uint32_t b) { return points_[a][axis] < points_[b][axis]; });
    const auto n = static_cast<std::int32_t>(nodes_.size());
    Node node;
    const Color& c = points_[ids[mid]];
    node.p = {float(c[0]), float(c[1]), float(c[2]), float(c[3])};
    node.index = ids[mid];
    node.axis = axis;
    nodes_.push_back(node);
    const std::int32_t left = build(ids, lo, mid);
    const std::int32_t right = build(ids, mid + 1, hi);
    nodes_[static_cast<std::size_t>(n)].left = left;
    nodes_[static_cast<std::size_t>(n)].right = right;
    return n;
}

void KdTree::search(std::int32_t n, const std::array<float, 4>& q, Hit& best) const {
    if (n < 0) return;
    ++visits_;
    const Node& node = nodes_[static_cast<std::size_t>(n)];
    float d2 = 0;
    for (unsigned a = 0; a < 4; ++a) {
        const float d = q[a] - node.p[a];
        d2 += d * d;
    }
    if (d2 < best.dist2) best = {node.index, d2};
    const float diff = q[node.axis] - node.p[node.axis];
    const std::int32_t near_side = diff < 0 ? node.left : node.right;
    const std::int32_t far_side = diff < 0 ? node.right : node.left;
    search(near_side, q, best);
    // The far side can only hold a closer point if the splitting plane is
    // closer than the best distance so far.
    if (diff * diff < best.dist2) search(far_side, q, best);
}

KdTree::Hit KdTree::nearest(const std::array<float, 4>& q) const {
    visits_ = 0;
    Hit best{0, std::numeric_limits<float>::infinity()};
    search(root_, q, best);
    return best;
}

// ---- Palette ----------------------------------------------------------------

namespace {

struct Entry {
    Color c;
    std::uint32_t n;  // pixels with this colour
};

std::uint32_t key(const std::uint8_t* p) {
    if (p[3] == 0) return 0;  // every fully transparent pixel is one colour
    return std::uint32_t{p[0]} << 24 | std::uint32_t{p[1]} << 16 | std::uint32_t{p[2]} << 8 | p[3];
}

Color unkey(std::uint32_t k) {
    return {static_cast<std::uint8_t>(k >> 24), static_cast<std::uint8_t>(k >> 16), static_cast<std::uint8_t>(k >> 8),
            static_cast<std::uint8_t>(k)};
}

std::vector<Entry> histogram(const Image& img) {
    std::unordered_map<std::uint32_t, std::uint32_t> h;
    for (std::size_t i = 0; i < img.pixels(); ++i) ++h[key(&img.rgba[i * 4])];
    std::vector<Entry> v;
    v.reserve(h.size());
    for (const auto& [k, n] : h) v.push_back({unkey(k), n});
    std::sort(v.begin(), v.end(), [](const Entry& a, const Entry& b) { return a.c < b.c; });  // deterministic
    return v;
}

// A median-cut box: entries [lo, hi) of the histogram.
struct Box {
    std::size_t lo, hi;
    double weight = 0;
    std::array<double, 4> sum{}, sum2{};
    double error = 0;  // sum of squared distances to the mean

    void measure(const std::vector<Entry>& e) {
        weight = 0;
        sum = {};
        sum2 = {};
        for (std::size_t i = lo; i < hi; ++i) {
            weight += e[i].n;
            for (unsigned a = 0; a < 4; ++a) {
                sum[a] += double(e[i].n) * e[i].c[a];
                sum2[a] += double(e[i].n) * e[i].c[a] * e[i].c[a];
            }
        }
        error = 0;
        for (unsigned a = 0; a < 4; ++a) error += variance(a);
    }
    [[nodiscard]] double variance(unsigned a) const { return sum2[a] - sum[a] * sum[a] / weight; }
    [[nodiscard]] Color mean() const {
        Color c;
        for (unsigned a = 0; a < 4; ++a) c[a] = static_cast<std::uint8_t>(std::lround(sum[a] / weight));
        return c;
    }
};

std::vector<Color> median_cut(std::vector<Entry>& e, unsigned k) {
    std::vector<Box> boxes{{0, e.size()}};
    boxes[0].measure(e);
    while (boxes.size() < k) {
        // The splittable box with the largest error.
        std::size_t pick = boxes.size();
        for (std::size_t b = 0; b < boxes.size(); ++b) {
            if (boxes[b].hi - boxes[b].lo < 2) continue;
            if (pick == boxes.size() || boxes[b].error > boxes[pick].error) pick = b;
        }
        if (pick == boxes.size()) break;
        Box box = boxes[pick];
        unsigned axis = 0;
        for (unsigned a = 1; a < 4; ++a) {
            if (box.variance(a) > box.variance(axis)) axis = a;
        }
        const auto first = e.begin() + static_cast<std::ptrdiff_t>(box.lo);
        const auto last = e.begin() + static_cast<std::ptrdiff_t>(box.hi);
        std::sort(first, last, [&](const Entry& x, const Entry& y) {
            return x.c[axis] != y.c[axis] ? x.c[axis] < y.c[axis] : x.c < y.c;
        });
        // Weighted median: the first entry where half the pixels are behind.
        double acc = 0;
        std::size_t cut = box.lo + 1;
        for (std::size_t i = box.lo; i < box.hi - 1; ++i) {
            acc += e[i].n;
            cut = i + 1;
            if (acc >= box.weight / 2) break;
        }
        Box a{box.lo, cut}, b{cut, box.hi};
        a.measure(e);
        b.measure(e);
        boxes[pick] = a;
        boxes.push_back(b);
    }
    std::vector<Color> palette;
    for (const Box& b : boxes) palette.push_back(b.mean());
    return palette;
}

std::array<float, 4> to_float(const Color& c) { return {float(c[0]), float(c[1]), float(c[2]), float(c[3])}; }

// Mean squared error per pixel of mapping every entry to its nearest colour.
double mapping_mse(const std::vector<Entry>& e, const std::vector<Color>& palette) {
    const KdTree tree(palette);
    double err = 0, n = 0;
    for (const Entry& x : e) {
        err += double(x.n) * tree.nearest(to_float(x.c)).dist2;
        n += x.n;
    }
    return n > 0 ? err / n : 0;
}

}  // namespace

std::vector<Color> make_palette(const Image& img, const QuantizeOptions& options, QuantizeStats* stats) {
    std::vector<Entry> e = histogram(img);
    const unsigned k = std::clamp(options.colors, 2u, 256u);
    QuantizeStats s;
    s.colors_in = static_cast<unsigned>(e.size());
    std::vector<Color> palette;
    if (e.size() <= k) {  // nothing to reduce
        for (const Entry& x : e) palette.push_back(x.c);
    } else {
        palette = median_cut(e, k);
        s.mse_median_cut = mapping_mse(e, palette);
        // k-means: assign, then move each entry to the mean of its colours.
        for (unsigned pass = 0; pass < options.kmeans_passes; ++pass) {
            const KdTree tree(palette);
            std::vector<std::array<double, 5>> acc(palette.size());
            for (const Entry& x : e) {
                auto& a = acc[tree.nearest(to_float(x.c)).index];
                for (unsigned c = 0; c < 4; ++c) a[c] += double(x.n) * x.c[c];
                a[4] += x.n;
            }
            bool moved = false;
            for (std::size_t i = 0; i < palette.size(); ++i) {
                if (acc[i][4] == 0) continue;  // an empty cell keeps its colour
                Color c;
                for (unsigned ch = 0; ch < 4; ++ch) c[ch] = static_cast<std::uint8_t>(std::lround(acc[i][ch] / acc[i][4]));
                if (c != palette[i]) moved = true;
                palette[i] = c;
            }
            ++s.kmeans_passes;
            if (!moved) break;
        }
        // Two cells can end on the same colour: keep one of each.
        std::sort(palette.begin(), palette.end());
        palette.erase(std::unique(palette.begin(), palette.end()), palette.end());
    }
    s.palette = static_cast<unsigned>(palette.size());
    s.mse_kmeans = mapping_mse(e, palette);
    if (stats) *stats = s;
    return palette;
}

Image remap(const Image& img, std::span<const Color> palette, bool dither) {
    const KdTree tree(palette);
    Image out{img.width, img.height, 8, std::vector<std::uint8_t>(img.pixels() * 4)};
    const auto put = [&](std::size_t i, std::uint32_t idx) {
        for (unsigned c = 0; c < 4; ++c) out.rgba[i * 4 + c] = palette[idx][c];
    };
    if (!dither) {
        std::unordered_map<std::uint32_t, std::uint32_t> cache;
        for (std::size_t i = 0; i < img.pixels(); ++i) {
            const std::uint32_t k = key(&img.rgba[i * 4]);
            auto it = cache.find(k);
            if (it == cache.end()) it = cache.emplace(k, tree.nearest(to_float(unkey(k))).index).first;
            put(i, it->second);
        }
        return out;
    }
    // Floyd-Steinberg, serpentine (rows go left-right, then right-left).
    const std::size_t w = img.width;
    std::vector<std::array<float, 4>> err_cur(w + 2), err_next(w + 2);  // +1 border each side
    for (std::size_t y = 0; y < img.height; ++y) {
        const bool ltr = y % 2 == 0;
        std::fill(err_next.begin(), err_next.end(), std::array<float, 4>{});
        for (std::size_t step = 0; step < w; ++step) {
            const std::size_t x = ltr ? step : w - 1 - step;
            const std::size_t i = y * w + x;
            const std::uint8_t* p = &img.rgba[i * 4];
            if (p[3] == 0) {  // fully transparent: no colour to keep, no error to spread
                put(i, tree.nearest({0, 0, 0, 0}).index);
                continue;
            }
            std::array<float, 4> v;
            for (unsigned c = 0; c < 4; ++c) v[c] = std::clamp(float(p[c]) + err_cur[x + 1][c], 0.0f, 255.0f);
            const std::uint32_t idx = tree.nearest(v).index;
            put(i, idx);
            const std::size_t fwd = ltr ? x + 2 : x;   // x + 1 or x - 1, in the +1 border frame
            const std::size_t back = ltr ? x : x + 2;
            for (unsigned c = 0; c < 4; ++c) {
                const float e = v[c] - float(palette[idx][c]);
                err_cur[fwd][c] += e * (7.0f / 16);
                err_next[back][c] += e * (3.0f / 16);
                err_next[x + 1][c] += e * (5.0f / 16);
                err_next[fwd][c] += e * (1.0f / 16);
            }
        }
        std::swap(err_cur, err_next);
    }
    return out;
}

Image quantize(const Image& img, const QuantizeOptions& options, QuantizeStats* stats) {
    const Image src = to_rgba8(img);
    return remap(src, make_palette(src, options, stats), options.dither);
}

}  // namespace shrinkr
