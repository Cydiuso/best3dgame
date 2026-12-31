// Loose pieces of a ground of pixels: masks, finding what hangs on nothing, moving a piece, making it ground again
// (see GroundPieces.h, and "Loose pieces" in PixelGround.h)
#include "world/GroundPieces.h"
#include "world/PixelGround.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace {
constexpr int kUnits = GroundPiece::kUnits;
constexpr int64_t kFarthest = 8192; // pixels a piece can be away from where it came loose
std::atomic<uint32_t> gNumbers{0};

int floorDiv(int a, int b) { return a >= 0 ? a / b : -((b - 1 - a) / b); }


// Runs of set bits of a row of words: fn(first, end)
template <class W, class F> void eachRun(int words, W&& wordAt, F&& fn) {
    int open = -1;
    for (int k = 0; k < words; ++k) {
        uint64_t w = wordAt(k);
        if (open >= 0) {
            if (w == ~uint64_t{0}) continue;
            const int n = std::countr_one(w);
            fn(open, k * 64 + n);
            open = -1;
            w &= ~uint64_t{0} << n;
        }
        while (w) {
            const int from = std::countr_zero(w), n = std::countr_one(w >> from);
            if (from + n == 64) {
                open = k * 64 + from;
                break;
            }
            fn(k * 64 + from, k * 64 + from + n);
            w &= ~uint64_t{0} << (from + n);
        }
    }
    if (open >= 0) fn(open, words * 64);
}
} // namespace

void packed::putNumber(std::vector<uint8_t>& out, uint32_t v) {
    for (; v >= 0x80; v >>= 7) out.push_back((uint8_t)(v | 0x80));
    out.push_back((uint8_t)v);
}

void packed::putSigned(std::vector<uint8_t>& out, int v) { putNumber(out, v < 0 ? (uint32_t)(-(v + 1)) * 2 + 1 : (uint32_t)v * 2); }

uint32_t packed::Reader::number() {
    uint32_t v = 0;
    for (int shift = 0; shift < 35 && at < bytes.size(); shift += 7) {
        const uint8_t b = bytes[at++];
        v |= (uint32_t)(b & 0x7F) << shift;
        if (!(b & 0x80)) return v;
    }
    ok = false;
    return 0;
}

int packed::Reader::signedNumber() {
    const uint32_t v = number();
    return v & 1 ? -(int)(v / 2) - 1 : (int)(v / 2);
}

using packed::putNumber, packed::putSigned;

// ---------------------------------------------------------------------------------------------------------------------
// Masks
// ---------------------------------------------------------------------------------------------------------------------
GroundMask::GroundMask(int left, int top, int wide, int high)
    : x(left), y(top), width(wide), height(high), words((wide + 63) / 64), bits((size_t)words * (size_t)high) {}

bool GroundMask::at(int col, int row) const {
    col -= x, row -= y;
    return col >= 0 && row >= 0 && col < width && row < height && (bits[(size_t)row * (size_t)words + (size_t)(col / 64)] >> (col % 64) & 1);
}

uint64_t GroundMask::word(int col, int row) const {
    col -= x, row -= y;
    if (row < 0 || row >= height || col <= -64 || col >= width) return 0;
    const uint64_t* line = bits.data() + (size_t)row * (size_t)words;
    const int       k = floorDiv(col, 64), shift = col - k * 64;
    const uint64_t  low = k >= 0 ? line[k] >> shift : 0;
    return shift && k + 1 < words ? low | line[k + 1] << (64 - shift) : low;
}

void GroundMask::add(int first, int end, int row) {
    uint64_t* line = bits.data() + (size_t)(row - y) * (size_t)words;
    for (int c = first - x; c < end - x;) {
        const int k = c / 64, from = c % 64, n = std::min(64 - from, end - x - c);
        line[k] |= (n == 64 ? ~uint64_t{0} : (uint64_t{1} << n) - 1) << from;
        c += n;
    }
}

int64_t GroundMask::count() const {
    int64_t n = 0;
    for (const uint64_t w : bits) n += std::popcount(w);
    return n;
}

GroundMask GroundMask::trimmed() const {
    int x0 = width, x1 = 0, y0 = height, y1 = 0;
    for (int r = 0; r < height; ++r)
        for (int k = 0; k < words; ++k)
            if (const uint64_t w = bits[(size_t)r * (size_t)words + (size_t)k]) {
                x0 = std::min(x0, k * 64 + std::countr_zero(w)), x1 = std::max(x1, k * 64 + 64 - std::countl_zero(w));
                y0 = std::min(y0, r), y1 = r + 1;
            }
    if (x1 <= x0) return {};
    if (x0 == 0 && y0 == 0 && x1 == width && y1 == height) return *this;
    GroundMask small(x + x0, y + y0, x1 - x0, y1 - y0);
    for (int r = 0; r < small.height; ++r)
        for (int k = 0; k < small.words; ++k) small.bits[(size_t)r * (size_t)small.words + (size_t)k] = word(small.x + k * 64, small.y + r);
    return small;
}

// Its box, then per row 0 if it is like the one above, otherwise the number of its runs + 1 and the runs: as many as above -
// how far their begin and length differ from those, else the gap before each and its length
void GroundMask::pack(std::vector<uint8_t>& out) const {
    for (int v : {x, y, width, height}) putSigned(out, v);
    std::vector<std::pair<int, int>> runs, above;
    for (int r = 0; r < height; ++r) {
        runs.clear();
        const uint64_t* line = bits.data() + (size_t)r * (size_t)words;
        eachRun(words, [&](int k) { return line[k]; }, [&](int first, int end) { runs.emplace_back(first, end - first); });
        if (r > 0 && runs == above) {
            out.push_back(0);
            continue;
        }
        putNumber(out, (uint32_t)runs.size() + 1);
        int last = 0;
        for (size_t i = 0; i < runs.size(); ++i) {
            if (runs.size() == above.size()) putSigned(out, runs[i].first - above[i].first), putSigned(out, runs[i].second - above[i].second);
            else putNumber(out, (uint32_t)(runs[i].first - last)), putNumber(out, (uint32_t)runs[i].second);
            last = runs[i].first + runs[i].second;
        }
        above.swap(runs);
    }
}

bool GroundMask::unpack(std::span<const uint8_t> bytes, GroundMask& mask) {
    packed::Reader in{bytes};
    const int left = in.signedNumber(), top = in.signedNumber(), wide = in.signedNumber(), high = in.signedNumber();
    if (!in.ok || wide < 1 || high < 1 || wide > PixelGround::kMaxWidth || high > PixelGround::kMaxHeight || std::abs(left) > 2 * kFarthest ||
        std::abs(top) > 2 * kFarthest) return false;
    mask = GroundMask(left, top, wide, high);
    std::vector<std::pair<int, int>> runs, above;
    for (int r = 0; r < high; ++r) {
        const uint32_t n = in.number();
        if (!in.ok || (int64_t)n > wide / 2 + 2) return false;
        if (n > 0) {
            runs.clear();
            int64_t last = 0;
            for (uint32_t i = 0; i + 1 < n; ++i) {
                int64_t first, length;
                if (n - 1 == above.size()) first = (int64_t)above[i].first + in.signedNumber(), length = (int64_t)above[i].second + in.signedNumber();
                else first = last + in.number(), length = in.number();
                if (!in.ok || first < last || length < 1 || first + length > wide) return false;
                last = first + length;
                runs.emplace_back((int)first, (int)length);
            }
            above.swap(runs);
        }
        for (const auto& [first, length] : above) mask.add(left + first, left + first + length, top + r);
    }
    return in.at == bytes.size();
}

bool GroundPiece::complete() {
    std::erase_if(layers, [](const GroundLayer& l) { return !l.mask || l.mask->empty(); });
    if (layers.empty()) return false;
    int x0 = INT32_MAX, x1 = INT32_MIN, y0 = INT32_MAX, y1 = INT32_MIN;
    for (const GroundLayer& l : layers) {
        x0 = std::min(x0, l.mask->x + l.dx), x1 = std::max(x1, l.mask->x + l.dx + l.mask->width);
        y0 = std::min(y0, l.mask->y + l.dy), y1 = std::max(y1, l.mask->y + l.dy + l.mask->height);
    }
    if (x1 - x0 > 2 * PixelGround::kMaxWidth || y1 - y0 > 2 * PixelGround::kMaxHeight) return false;
    GroundMask all(x0, y0, x1 - x0, y1 - y0);
    double sumX = 0, sumY = 0;
    pixels = 0;
    for (int r = 0; r < all.height; ++r)
        for (int k = 0; k < all.words; ++k) {
            uint64_t w = 0;
            for (const GroundLayer& l : layers) w |= l.word(x0 + k * 64, y0 + r);
            all.bits[(size_t)r * (size_t)all.words + (size_t)k] = w;
            const int n = std::popcount(w);
            pixels += n;
            sumY += (double)n * (y0 + r + 0.5);
            sumX += (double)n * (x0 + k * 64 + 0.5);
            for (; w; w &= w - 1) sumX += std::countr_zero(w);
        }
    if (pixels == 0) return false;
    middleX = sumX / (double)pixels, middleY = sumY / (double)pixels;
    mask = std::make_shared<const GroundMask>(all.trimmed());
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// The ground, 64 pixels at a time
// ---------------------------------------------------------------------------------------------------------------------
PixelGround::Rows::Rows(const PixelGround& g) : carved_(g.carved_.data()), words_(g.chunkCols()), height_(g.height_), lift_(g.lift_),
                                                stride_(g.chunkCols()), fills_(g.fillMaterial != 0) {
    MapBits& map = *g.mapBits_;
    std::call_once(map.once, [&] {
        const int rows = g.mapHeight();
        map.bits.assign((size_t)stride_ * (size_t)rows, 0);
        for (int r = 0; r < rows; ++r) {
            const uint8_t* cells = g.cells_->data() + (size_t)r * (size_t)g.width_;
            uint64_t*      line = map.bits.data() + (size_t)r * (size_t)stride_;
            int c = 0;
            for (; c + 8 <= g.width_; c += 8) { // (eight materials at once: no material is above 15, so + 0x7F sets the top bit of those)
                uint64_t eight = 0;
                for (int i = 0; i < 8; ++i) eight |= (uint64_t)cells[c + i] << (8 * i);
                if (eight) line[c / 64] |= (((eight + 0x7F7F7F7F7F7F7F7Full) & 0x8080808080808080ull) >> 7) * 0x0102040810204080ull >> 56 << (c % 64);
            }
            for (; c < g.width_; ++c) line[c / 64] |= (uint64_t)(cells[c] != 0) << (c % 64);
        }
        map.made = true;
    });
    map_ = map.bits.data();
}

uint64_t PixelGround::Rows::map(int word, int row) const {
    row -= lift_;
    return row < 0 ? 0 : map_[(size_t)row * (size_t)stride_ + (size_t)word];
}

uint64_t PixelGround::Rows::aligned(int word, int row) const {
    const uint64_t own = map(word, row);
    const uint64_t carved = carved_[(size_t)(row / kChunk * stride_ + word) * kChunk + (size_t)(row % kChunk)];
    return fills_ ? own ^ carved : own & ~carved;
}

uint64_t PixelGround::Rows::word(int col, int row) const {
    if (row < 0 || row >= height_ || col <= -64 || col >= words_ * 64) return 0;
    const int      k = floorDiv(col, 64), shift = col - k * 64;
    const uint64_t low = k >= 0 ? aligned(k, row) >> shift : 0;
    return shift && k + 1 < words_ ? low | aligned(k + 1, row) << (64 - shift) : low;
}

PixelGround::Runs PixelGround::connected() const {
    static_assert(kChunk == 64);
    Runs out;
    const Rows       rows(*this);
    std::vector<int> into; // run -> an earlier one it hangs together with (itself: the first of them)
    auto root = [&](int p) {
        while (into[(size_t)p] != p) p = into[(size_t)p] = into[(size_t)into[(size_t)p]];
        return p;
    };
    size_t above = 0, aboveEnd = 0;
    out.rows.reserve((size_t)height_ + 1);
    for (int r = 0; r < height_; ++r) {
        const size_t begin = out.all.size();
        size_t       a = above;
        out.rows.push_back(begin);
        eachRun(chunkCols(), [&](int k) { return rows.aligned(k, r); }, [&](int first, int end) {
            end = std::min(end, width_);
            if (first >= end) return;
            const int self = (int)out.all.size();
            into.push_back(self);
            while (a < aboveEnd && out.all[a].end <= first) ++a;
            for (size_t k = a; k < aboveEnd && out.all[k].first < end; ++k) {
                const int p = root((int)k), q = root(self);
                into[(size_t)std::max(p, q)] = std::min(p, q);
            }
            out.all.push_back({r, first, end, self});
        });
        above = begin;
        aboveEnd = out.all.size();
    }
    out.rows.push_back(out.all.size());
    out.size.assign(out.all.size(), 0);
    for (Run& run : out.all) {
        run.root = root(run.root);
        out.size[(size_t)run.root] += run.end - run.first;
    }
    return out;
}

void PixelGround::flip(const GroundMask& mask, std::vector<int>* changed) {
    if (mask.empty()) return;
    const int c0 = std::max(mask.x, 0), c1 = std::min(mask.x + mask.width, width_) - 1;
    const int r0 = std::max(mask.y, 0), r1 = std::min(mask.y + mask.height, height_) - 1;
    if (c0 > c1 || r0 > r1) return;
    for (int cy = r0 / kChunk; cy <= r1 / kChunk; ++cy)
        for (int cx = c0 / kChunk; cx <= c1 / kChunk; ++cx) {
            const int chunk = cy * chunkCols() + cx;
            bool      any = false;
            for (int r = std::max(r0, cy * kChunk); r <= std::min(r1, cy * kChunk + kChunk - 1); ++r) {
                const uint64_t w = mask.word(cx * kChunk, r);
                carved_[(size_t)chunk * kChunk + (size_t)(r % kChunk)] ^= w;
                cracked_[(size_t)chunk * kChunk + (size_t)(r % kChunk)] &= ~w;
                any |= w != 0;
            }
            if (!any) continue; // (the box of a long piece has chunks it does not touch: they need not travel)
            ++revisions_[(size_t)chunk];
            if (changed && std::find(changed->begin(), changed->end(), chunk) == changed->end()) changed->push_back(chunk);
        }
    loseInk(c0, r0, c1, r1);
    touch(c0, r0, c1 + 1, r1 + 1);
}

// ---------------------------------------------------------------------------------------------------------------------
// Pieces
// ---------------------------------------------------------------------------------------------------------------------
uint32_t PixelGround::newPieceNumber() { return ++gNumbers; }

const GroundPiece* PixelGround::piece(int slot) const {
    const auto at = std::ranges::find(pieces_, slot, &GroundPiece::slot);
    return at == pieces_.end() ? nullptr : &*at;
}

void PixelGround::clearPieces() {
    if (pieces_.empty() && layers_.empty() && ended_.empty()) return;
    pieces_.clear();
    layers_.clear();
    ended_.clear();
    ++pieceState_;
}

void PixelGround::setPieces(std::vector<GroundPiece> pieces, std::vector<GroundLayer> layers, uint32_t state) {
    std::erase_if(pieces, [](GroundPiece& p) { return p.slot < 1 || p.slot > kMaxPieces || (!p.mask && !p.complete()); });
    std::ranges::stable_sort(pieces, {}, &GroundPiece::slot);
    std::erase_if(layers, [](const GroundLayer& l) { return !l.mask || l.mask->empty(); });
    auto same = [](const GroundLayer& a, const GroundLayer& b) { return a.number == b.number && a.dx == b.dx && a.dy == b.dy; };
    // (how the ground looks changes where layers came or went)
    Area a{width_, height_, 0, 0};
    for (const auto* list : {&layers_, &layers})
        for (const GroundLayer& l : *list)
            if (const auto& other = list == &layers ? layers_ : layers; std::ranges::none_of(other, [&](const GroundLayer& o) { return same(o, l); }))
                a = {std::min(a.x0, std::max(l.mask->x + l.dx, 0)), std::min(a.y0, std::max(l.mask->y + l.dy, 0)),
                     std::max(a.x1, std::min(l.mask->x + l.dx + l.mask->width, width_)), std::max(a.y1, std::min(l.mask->y + l.dy + l.mask->height, height_))};
    const bool other = !std::ranges::equal(pieces_, pieces, {}, &GroundPiece::number, &GroundPiece::number);
    pieces_ = std::move(pieces);
    layers_ = std::move(layers);
    pieceState_ = state;
    for (GroundPiece& p : pieces_)
        if (!p.born) p.born = state;
    if (other || (a.x0 < a.x1 && a.y0 < a.y1)) touch(a.x0, a.y0, a.x1, a.y1); // (empty: only a piece came or went)
}

PixelGround::Loosened PixelGround::loosen(float depth, float area, std::span<const Anchor> anchors, std::vector<int>* changed) {
    Loosened out;
    if (empty() || !std::isfinite(depth) || !std::isfinite(area)) return out;
    const Runs runs = connected();
    std::vector<uint8_t> holds(runs.all.size(), 0); // per root
    const int foot = height_ - (int)std::ceil(std::clamp(depth, 0.0f, (float)kMaxHeight) * (float)density_ - 1e-3f); // the first row that holds
    for (size_t i = runs.rows[(size_t)std::clamp(foot, 0, height_)]; i < runs.all.size(); ++i) holds[(size_t)runs.all[i].root] = 1;
    for (const Anchor& a : anchors) {
        if (!std::isfinite(a.x) || !std::isfinite(a.y) || !(a.radius >= 0) || std::abs(a.x) > 1e5f || std::abs(a.y) > 1e5f) continue;
        const float radius = std::min(a.radius, 1000.0f);
        for (int r = std::max(rowOf(a.y + radius), 0); r <= std::min(rowOf(a.y - radius), height_ - 1); ++r) {
            // (the pixels whose nearest point to the middle is within the circle: also a very small one touches its pixel)
            const float high = top() - (float)r * pixelSize();
            const float off = a.y - std::clamp(a.y, high - pixelSize(), high);
            const float half = std::sqrt(std::max(radius * radius - off * off, 0.0f));
            const int   c0 = colOf(a.x - half), c1 = colOf(a.x + half);
            for (size_t i = runs.rows[(size_t)r]; i < runs.rows[(size_t)r + 1] && runs.all[i].first <= c1; ++i)
                if (runs.all[i].end > c0) holds[(size_t)runs.all[i].root] = 1;
        }
    }
    // Hard ground holds too (only what nothing else holds needs a look at its materials)
    if (std::ranges::any_of(materials, &Material::hard)) {
        auto hard = [&](int m) { return m > 0 && m <= (int)materials.size() && materials[(size_t)m - 1].hard; };
        const Rows rows(*this);
        const bool filled = hard(fillMaterial);
        for (const Run& run : runs.all)
            for (int c = run.first; c < run.end && !holds[(size_t)run.root]; ++c) {
                if (c % 64 == 0 && !filled) // (what the rules have filled in is not hard)
                    while (c + 64 <= run.end && !rows.map(c / 64, run.row)) c += 64;
                if (c < run.end && hard(material(c, run.row))) holds[(size_t)run.root] = 1;
            }
    }
    const auto least = (int64_t)std::ceil((double)std::clamp(area, 0.0f, 1e6f) * density_ * density_ - 1e-3);
    std::vector<int> large; // roots of what becomes a piece
    bool small = false;
    for (size_t i = 0; i < runs.all.size(); ++i) {
        if (runs.all[i].root != (int)i || holds[i]) continue;
        if (runs.size[i] >= least) large.push_back((int)i);
        else small = true;
    }
    if (large.empty() && !small) return out;
    std::ranges::stable_sort(large, std::ranges::greater{}, [&](int root) { return runs.size[(size_t)root]; });
    std::vector<int> free;
    for (int slot = 1; slot <= kMaxPieces; ++slot)
        if (!piece(slot)) free.push_back(slot);
    large.resize(std::min(large.size(), free.size()));

    // What goes, by its root: -1 crumbs, 1 .. the piece
    std::vector<int> becomes(runs.all.size(), 0);
    struct Box { int x0 = INT32_MAX, y0 = INT32_MAX, x1 = 0, y1 = 0; };
    std::vector<Box> boxes(large.size() + 1); // 0: the crumbs
    for (size_t i = 0; i < large.size(); ++i) becomes[(size_t)large[i]] = (int)i + 1;
    for (size_t i = 0; small && i < runs.all.size(); ++i)
        if (runs.all[i].root == (int)i && !holds[i] && runs.size[i] < least) becomes[i] = -1;
    auto each = [&](auto&& fn) {
        for (const Run& run : runs.all)
            if (const int b = becomes[(size_t)run.root]) fn(run, (size_t)std::max(b, 0));
    };
    each([&](const Run& run, size_t b) {
        boxes[b] = {std::min(boxes[b].x0, run.first), std::min(boxes[b].y0, run.row), std::max(boxes[b].x1, run.end), std::max(boxes[b].y1, run.row + 1)};
    });
    std::vector<GroundMask> masks(boxes.size());
    for (size_t b = 0; b < boxes.size(); ++b)
        if (boxes[b].x0 < boxes[b].x1) masks[b] = GroundMask(boxes[b].x0, boxes[b].y0, boxes[b].x1 - boxes[b].x0, boxes[b].y1 - boxes[b].y0);
    each([&](const Run& run, size_t b) { masks[b].add(run.first, run.end, run.row); });

    for (size_t b = 1; b < masks.size(); ++b) {
        const GroundMask& mask = masks[b];
        GroundPiece p{.slot = free[b - 1], .number = newPieceNumber(), .born = pieceState_ + 1};
        // The look of its pixels: that of the layer that lies on top there, else that of the map
        GroundMask left = mask;
        auto part = [&](int dx, int dy, auto&& wordOf, const GroundLayer* from) {
            GroundMask taken(mask.x - dx, mask.y - dy, mask.width, mask.height);
            bool       any = false;
            for (int r = 0; r < mask.height; ++r)
                for (int k = 0; k < mask.words; ++k) {
                    uint64_t& rest = left.bits[(size_t)r * (size_t)mask.words + (size_t)k];
                    if (!rest) continue;
                    const uint64_t w = rest & wordOf(mask.x + k * 64, mask.y + r);
                    taken.bits[(size_t)r * (size_t)mask.words + (size_t)k] = w;
                    rest &= ~w;
                    any |= w != 0;
                }
            if (!any) return;
            taken = taken.trimmed();
            if (from && taken.count() == from->mask->count()) p.layers.push_back(*from); // (all of it: whoever has it has it)
            else p.layers.push_back({newPieceNumber(), dx, dy, std::make_shared<const GroundMask>(std::move(taken))});
        };
        for (auto l = layers_.rbegin(); l != layers_.rend(); ++l)
            part(l->dx, l->dy, [&](int c, int r) { return l->word(c, r); }, &*l);
        part(0, 0, [](int, int) { return ~uint64_t{0}; }, nullptr);
        // The pictures seen in it
        for (size_t i = 0; i < prints_.size(); ++i) {
            const GroundStamp& s = prints_[i];
            const int          w = std::abs((int)s.width);
            if (s.x >= mask.x + mask.width || s.x + w <= mask.x || s.y >= mask.y + mask.height || s.y + s.height <= mask.y) continue;
            GroundPiece::Print print{.stamp = s, .ink = {}, .order = (int)i};
            if (!inks_[i].empty()) print.ink.assign(inks_[i].size(), 0);
            bool seen = false;
            for (int j = std::max(mask.y - s.y, 0); j < std::min((int)s.height, mask.y + mask.height - s.y); ++j)
                for (int c = std::max(mask.x - s.x, 0); c < std::min(w, mask.x + mask.width - s.x); ++c) {
                    if (!mask.at(s.x + c, s.y + j) || !brush_->mask[(size_t)brush_->sample(s, c, j)]) continue;
                    seen = true;
                    const size_t k = (size_t)j * (size_t)w + (size_t)c;
                    if (!print.ink.empty()) print.ink[k / 64] |= inks_[i][k / 64] & uint64_t{1} << (k % 64);
                }
            if (seen) p.prints.push_back(std::move(print));
        }
        GroundMask cracks(mask.x, mask.y, mask.width, mask.height);
        bool       cracked = false;
        for (int r = mask.y; r < mask.y + mask.height; ++r)
            for (int k = mask.x / kChunk; k <= (mask.x + mask.width - 1) / kChunk; ++k) {
                uint64_t w = cracked_[(size_t)(r / kChunk * chunkCols() + k) * kChunk + (size_t)(r % kChunk)];
                for (w = w ? w & mask.word(k * kChunk, r) : 0; w; w &= w - 1) {
                    const int c = k * kChunk + std::countr_zero(w);
                    cracks.add(c, c + 1, r), cracked = true;
                }
            }
        if (cracked) p.cracks = std::make_shared<const GroundMask>(cracks.trimmed());
        p.complete();
        pieces_.push_back(std::move(p));
    }
    std::ranges::sort(pieces_, {}, &GroundPiece::slot);
    out.pieces = (int)masks.size() - 1;
    out.pixels = (int)masks[0].count();
    for (const GroundMask& mask : masks) flip(mask, changed);
    for (const GroundMask& mask : masks)
        if (!mask.empty()) dropGone(mask.x, mask.y, mask.x + mask.width - 1, mask.y + mask.height - 1);
    dropLayers();
    ++pieceState_;
    return out;
}

void PixelGround::placePiece(uint32_t number, int32_t right, int32_t down) {
    if (const auto p = std::ranges::find(pieces_, number, &GroundPiece::number); p != pieces_.end()) p->right = right, p->down = down;
}

void PixelGround::foresee(const GroundMask& mask, int dx, int dy, bool solid, std::span<const uint8_t> chunks) {
    const int c0 = std::max(mask.x + dx, 0), c1 = std::min(mask.x + dx + mask.width, width_) - 1;
    const int r0 = std::max(mask.y + dy, 0), r1 = std::min(mask.y + dy + mask.height, height_) - 1;
    if (c0 > c1 || r0 > r1 || chunks.size() != (size_t)chunkCount()) return;
    const Rows rows(*this);
    const uint64_t edge = width_ % 64 ? (uint64_t{1} << (width_ % 64)) - 1 : ~uint64_t{0};
    bool any = false;
    for (int r = r0; r <= r1; ++r)
        for (int k = c0 / kChunk; k <= c1 / kChunk; ++k) {
            const int chunk = r / kChunk * chunkCols() + k;
            if (!chunks[(size_t)chunk]) continue;
            const uint64_t now = rows.aligned(k, r);
            uint64_t w = mask.word(k * kChunk - dx, r - dy) & (solid ? ~now : now);
            if (solid && !fillMaterial) w &= rows.map(k, r);
            if (k == chunkCols() - 1) w &= edge;
            carved_[(size_t)chunk * kChunk + (size_t)(r % kChunk)] ^= w;
            any |= w != 0;
        }
    if (any) touch(c0, r0, c1 + 1, r1 + 1);
}

PixelGround::PieceBox PixelGround::pieceBox(const GroundPiece& p) const {
    const float unit = pixelSize() / (float)kUnits, right = left + (float)p.right * unit, high = top() - (float)p.down * unit;
    const GroundMask& m = *p.mask;
    return {.x = right + (float)p.middleX * pixelSize(), .y = high - (float)p.middleY * pixelSize(), .left = right + (float)m.x * pixelSize(),
            .right = right + (float)(m.x + m.width) * pixelSize(), .bottom = high - (float)(m.y + m.height) * pixelSize(),
            .top = high - (float)m.y * pixelSize(), .area = (float)p.pixels * pixelSize() * pixelSize()};
}

bool PixelGround::pieceHits(const GroundPiece& p, int right, int down, const Rows& rows) const {
    const GroundMask& m = *p.mask;
    const int x = m.x + right, y = m.y + down;
    if (x < width_ && x + m.width > 0)
        for (int r = std::max(-y, 0); r < std::min(m.height, height_ - y); ++r) {
            const uint64_t* line = m.bits.data() + (size_t)r * (size_t)m.words;
            for (int k = 0; k < m.words; ++k)
                if (line[k] && (line[k] & rows.word(x + k * 64, y + r))) return true;
        }
    for (const GroundPiece& o : pieces_) {
        if (o.slot == p.slot) continue;
        const GroundMask& n = *o.mask;
        // (one between two pixels is in both)
        for (const int ox : {floorDiv(o.right, kUnits), -floorDiv(-o.right, kUnits)})
            for (const int oy : {floorDiv(o.down, kUnits), -floorDiv(-o.down, kUnits)}) {
                const int nx = n.x + ox, ny = n.y + oy;
                if (nx >= x + m.width || nx + n.width <= x) continue;
                for (int r = std::max(ny - y, 0); r < std::min(m.height, ny + n.height - y); ++r) {
                    const uint64_t* line = m.bits.data() + (size_t)r * (size_t)m.words;
                    for (int k = 0; k < m.words; ++k)
                        if (line[k] && (line[k] & n.word(x + k * 64 - ox, y + r - oy))) return true;
                }
            }
    }
    return false;
}

// A piece between two pixels takes up both: so what it rests on is where its pixels end, and it is never half in it
bool PixelGround::pieceFits(const GroundPiece& p, int right, int down) const {
    const Rows rows(*this);
    const int  x0 = floorDiv(right, kUnits), x1 = -floorDiv(-right, kUnits), y0 = floorDiv(down, kUnits), y1 = -floorDiv(-down, kUnits);
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            if (pieceHits(p, x, y, rows)) return false;
    return true;
}

PixelGround::Moved PixelGround::movePiece(int slot, float dx, float dy) {
    const auto p = std::ranges::find(pieces_, slot, &GroundPiece::slot);
    if (p == pieces_.end() || !std::isfinite(dx) || !std::isfinite(dy)) return {};
    const float unit = pixelSize() / (float)kUnits;
    const int64_t most = kFarthest * kUnits;
    const auto goal = [&](int32_t from, float by) {
        return (int)(std::clamp<int64_t>(from + std::llround(std::clamp(by, -1000.0f, 1000.0f) / unit), -most, most) - from);
    };
    const int goX = goal(p->right, dx), goY = goal(p->down, -dy), fromX = p->right, fromY = p->down;
    // In steps of a pixel at most, so it cannot jump over anything
    const int steps = (std::max(std::abs(goX), std::abs(goY)) + kUnits - 1) / kUnits;
    bool blocked = false;
    for (int i = 1; i <= steps && !blocked; ++i) {
        const int x = fromX + (int)((int64_t)goX * i / steps), y = fromY + (int)((int64_t)goY * i / steps);
        if (pieceFits(*p, x, y)) {
            p->right = x, p->down = y;
            continue;
        }
        blocked = true;
        // As far as the next whole pixel on each way it can still go: what stops it is behind one of the two
        const auto edge = [](int from, int to) { // the last place that takes up no new pixel
            return to > from ? std::min(to, -floorDiv(-from, kUnits) * kUnits) : to < from ? std::max(to, floorDiv(from, kUnits) * kUnits) : to;
        };
        const int ex = edge(p->right, x), ey = edge(p->down, y);
        if (ex != p->right || ey != p->down) {
            // (along the way, not beside it: the shorter part of both decides)
            double part = 1;
            if (x != p->right) part = std::min(part, (double)(ex - p->right) / (x - p->right));
            if (y != p->down) part = std::min(part, (double)(ey - p->down) / (y - p->down));
            const int nx = part * (x - p->right) == ex - p->right ? ex : p->right + (int)(part * (x - p->right));
            const int ny = part * (y - p->down) == ey - p->down ? ey : p->down + (int)(part * (y - p->down));
            if (pieceFits(*p, nx, ny)) p->right = nx, p->down = ny;
        }
    }
    return {(float)(p->right - fromX) * unit, -(float)(p->down - fromY) * unit, blocked};
}

bool PixelGround::endPiece(int slot, bool keep, std::vector<int>* changed) {
    const auto found = std::ranges::find(pieces_, slot, &GroundPiece::slot);
    if (found == pieces_.end()) return false;
    const GroundPiece p = std::move(*found);
    pieces_.erase(found);
    ++pieceState_;
    if (ended_.size() == kEnded) ended_.erase(ended_.begin());
    ended_.push_back({p.number, pieceState_, keep, p.right, p.down});
    if (!keep) {
        touch(width_, height_, 0, 0); // (no pixel of the ground, but it does not look the same without the piece)
        return true;
    }
    const int  dx = floorDiv(p.right + kUnits / 2, kUnits), dy = floorDiv(p.down + kUnits / 2, kUnits);
    GroundMask now = *p.mask;
    now.x += dx, now.y += dy;
    if (now.x >= width_ || now.x + now.width <= 0 || now.y >= height_ || now.y + now.height <= 0) return true;
    dropGone(now.x, now.y, now.x + now.width - 1, now.y + now.height - 1);
    const Rows rows(*this);
    const uint64_t edge = width_ % 64 ? (uint64_t{1} << (width_ % 64)) - 1 : ~uint64_t{0};
    // What the ground does not have yet and can hold
    GroundMask fresh(std::max(now.x, 0) / 64 * 64, std::max(now.y, 0), 0, 0);
    fresh = GroundMask(fresh.x, fresh.y, std::min(now.x + now.width, width_) - fresh.x, std::min(now.y + now.height, height_) - fresh.y);
    for (int r = 0; r < fresh.height; ++r)
        for (int k = 0; k < fresh.words; ++k) {
            const int word = fresh.x / 64 + k, row = fresh.y + r;
            uint64_t w = now.word(word * 64, row) & ~rows.aligned(word, row);
            if (!fillMaterial) w &= rows.map(word, row);
            if (word == chunkCols() - 1) w &= edge;
            fresh.bits[(size_t)r * (size_t)fresh.words + (size_t)k] = w;
        }
    flip(fresh, changed);
    for (const GroundPiece::Print& print : p.prints) {
        GroundStamp s = print.stamp;
        const int   x = s.x + dx, y = s.y + dy;
        if (std::abs(x) > INT16_MAX || std::abs(y) > INT16_MAX) continue;
        s.x = (int16_t)x, s.y = (int16_t)y;
        if (!validPrint(s)) continue; // (nothing of it lies in the ground)
        if (const auto there = std::ranges::find(prints_, s); there != prints_.end()) { // (a part of it stayed)
            auto& ink = inks_[(size_t)(there - prints_.begin())];
            for (size_t i = 0; i < ink.size() && i < print.ink.size(); ++i) ink[i] |= print.ink[i];
        } else if (prints_.size() < kGroundStamps) {
            const auto at = (std::ptrdiff_t)std::min((size_t)print.order, prints_.size());
            prints_.insert(prints_.begin() + at, s);
            inks_.insert(inks_.begin() + at, print.ink);
        }
    }
    if (p.cracks) {
        for (int r = 0; r < p.cracks->height; ++r)
            for (int c = 0; c < p.cracks->width; ++c) {
                const int col = p.cracks->x + c, row = p.cracks->y + r;
                if (p.cracks->at(col, row) && solid(col + dx, row + dy)) crackedRow(col + dx, row + dy) |= uint64_t{1} << ((col + dx) % kChunk);
            }
    }
    // Its layers stay, unless the ground there looks like that anyway (a piece put back to where it was)
    for (GroundLayer l : p.layers) {
        l.dx += dx, l.dy += dy;
        const GroundMask& m = *l.mask;
        bool same = true;
        for (int r = 0; r < m.height && same; ++r)
            for (int k = 0; k < m.words && same; ++k) {
                uint64_t rest = m.bits[(size_t)r * (size_t)m.words + (size_t)k];
                for (auto o = layers_.rbegin(); o != layers_.rend() && rest && same; ++o) {
                    const uint64_t w = rest & o->word(m.x + l.dx + k * 64, m.y + l.dy + r);
                    same = !w || (o->dx == l.dx && o->dy == l.dy);
                    rest &= ~w;
                }
                same = same && (!rest || (l.dx == 0 && l.dy == 0));
            }
        if (!same) layers_.push_back(std::move(l));
    }
    dropLayers();
    touch(std::max(now.x, 0), std::max(now.y, 0), std::min(now.x + now.width, width_), std::min(now.y + now.height, height_));
    return true;
}

void PixelGround::dropLayers() {
    if (layers_.empty()) return;
    const Rows rows(*this);
    std::vector<int64_t> left(layers_.size()); // solid pixels
    for (size_t i = 0; i < layers_.size(); ++i) {
        const GroundLayer& l = layers_[i];
        const GroundMask&  m = *l.mask;
        for (int r = 0; r < m.height; ++r)
            for (int k = 0; k < m.words; ++k)
                if (const uint64_t w = m.bits[(size_t)r * (size_t)m.words + (size_t)k])
                    left[i] += std::popcount(w & rows.word(m.x + l.dx + k * 64, m.y + l.dy + r));
    }
    std::vector<int64_t> order = left;
    std::ranges::sort(order, std::ranges::greater{});
    const int64_t least = order.size() > (size_t)kMaxLayers ? std::max<int64_t>(order[(size_t)kMaxLayers - 1], 1) : 1;
    size_t at = 0, kept = 0;
    std::erase_if(layers_, [&](const GroundLayer&) { return left[at++] < least || ++kept > (size_t)kMaxLayers; });
}
