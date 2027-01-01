// Skins of a ground of pixels and the wall behind it: masonry, timber, plaster (see "Skins and the wall behind" in
// PixelGround.h). Only numbers per pixel; how a skin looks is said by the screen (node "Look of a skin of the ground")
#include "math/Noise.h"
#include "world/GroundPieces.h"
#include "world/PixelGround.h"

#include <algorithm>
#include <cmath>

namespace {
constexpr int kSide = PixelGround::kChunk;
constexpr uint8_t kSkinBits = 7, kBackBits = 15 << 3, kArranged = 1 << 7;

// Per row: 0 and how many rows from here on are like the one above, or the number of its runs, then for each its value and its
// length - 1 (the last one goes to the end of the row). Above the first row there is nothing
std::vector<uint8_t> packRows(const PixelGround::SkinChunk& chunk) {
    std::vector<uint8_t> out;
    std::array<uint8_t, kSide> above{};
    for (int r = 0; r < kSide;) {
        const uint8_t* row = chunk.data() + r * kSide;
        int same = 0;
        while (r + same < kSide && std::equal(above.begin(), above.end(), row + same * kSide)) ++same;
        if (same) {
            out.push_back(0), out.push_back((uint8_t)same);
            r += same;
            continue;
        }
        const size_t at = out.size();
        out.push_back(0);
        for (int c = 0; c < kSide;) {
            int n = 1;
            while (c + n < kSide && row[c + n] == row[c]) ++n;
            out.push_back(row[c]);
            if (c + n < kSide) out.push_back((uint8_t)(n - 1));
            ++out[at];
            c += n;
        }
        std::copy_n(row, kSide, above.begin());
        ++r;
    }
    return out;
}

bool unpacked(std::span<const uint8_t> bytes, PixelGround::SkinChunk& chunk) {
    std::array<uint8_t, kSide> row{};
    size_t at = 0;
    for (int r = 0; r < kSide;) {
        if (at + 1 >= bytes.size()) return false;
        const int runs = bytes[at++];
        int       rows = 1;
        if (runs == 0) rows = bytes[at++];
        else {
            int c = 0;
            for (int i = 0; i < runs; ++i) {
                const bool last = i + 1 == runs;
                if (at + (last ? 1 : 2) > bytes.size()) return false;
                const uint8_t value = bytes[at++];
                const int     n = last ? kSide - c : bytes[at++] + 1;
                if (n < 1 || c + n > kSide) return false;
                std::fill_n(row.begin() + c, n, value);
                c += n;
            }
        }
        if (rows < 1 || r + rows > kSide) return false;
        for (; rows > 0; --rows, ++r) std::copy(row.begin(), row.end(), chunk.begin() + r * kSide);
    }
    return at == bytes.size();
}

// A chunk must fit into one message: one that is too fine for that loses its smallest steps, on the server already
void simplify(PixelGround::SkinChunk& chunk) {
    for (int block = 2; block <= 8 && packRows(chunk).size() > PixelGround::kSkinBytes; block *= 2)
        for (int r = 0; r < kSide; ++r)
            for (int c = 0; c < kSide; ++c) chunk[(size_t)(r * kSide + c)] = chunk[(size_t)(r / block * block * kSide + c / block * block)];
}
} // namespace

// Whether a loose piece or a layer comes from this pixel of the map: it reads its skin there, also after the pixel has become air
bool PixelGround::lentSkin(int col, int row) const {
    const auto has = [&](const GroundLayer& l) { return l.mask && l.mask->at(col, row); };
    return std::ranges::any_of(layers_, has) || std::ranges::any_of(pieces_, [&](const GroundPiece& p) { return std::ranges::any_of(p.layers, has); });
}

template <class F> int PixelGround::dress(std::span<const Span> spans, std::vector<int>* changed, F&& fn) {
    if (empty() || spans.empty()) return 0;
    skins_.resize((size_t)chunkCount()), skinRevisions_.resize((size_t)chunkCount());
    std::vector<std::shared_ptr<SkinChunk>> made(skins_.size()); // those that change
    int  count = 0;
    Area a{width_, height_, 0, 0};
    for (const Span& s : spans)
        for (int r = s.first; r <= s.last; ++r) {
            const uint8_t was = skinByte(s.col, r), now = fn(was, s.col, r);
            const size_t  chunk = (size_t)(r / kChunk * chunkCols() + s.col / kChunk), at = (size_t)(r % kChunk) * kChunk + (size_t)(s.col % kChunk);
            if (now == was) continue; // (each pixel lies in one span at most: what was read is what there is)
            if (!made[chunk]) made[chunk] = skins_[chunk] ? std::make_shared<SkinChunk>(*skins_[chunk]) : std::make_shared<SkinChunk>();
            (*made[chunk])[at] = now;
            ++count;
            a = {std::min(a.x0, s.col), std::min(a.y0, r), std::max(a.x1, s.col + 1), std::max(a.y1, r + 1)};
        }
    for (size_t i = 0; i < made.size(); ++i) {
        if (!made[i]) continue;
        simplify(*made[i]);
        if (std::ranges::all_of(*made[i], [](uint8_t v) { return v == 0; })) skins_[i].reset();
        else skins_[i] = std::move(made[i]);
        ++skinRevisions_[i];
        const int number = chunkCount() + (int)i;
        if (changed && std::ranges::find(*changed, number) == changed->end()) changed->push_back(number);
    }
    if (count) touch(a.x0, a.y0, a.x1, a.y1);
    return count;
}

int PixelGround::skinOutline(std::span<const OutlinePoint> points, int skin, uint32_t seed, std::vector<int>* changed) {
    if (skin < 0 || skin > kSkins) return 0;
    std::vector<Span> spans;
    outlineSpans(points, 0, 0, [&](int c, int first, int last) { spans.push_back({c, first, last}); });
    const uint8_t to = (uint8_t)(skin | (skin && (seed & 1) ? kArranged : 0));
    return dress(spans, changed, [&](uint8_t was, int c, int r) {
        return solid(c, r) ? (uint8_t)((was & kBackBits) | to) : lentSkin(c, r) ? was : (uint8_t)(was & kBackBits);
    });
}

void PixelGround::skinsOfAir(std::span<const Span> spans, std::vector<int>* changed) {
    if (!skins_.empty()) dress(spans, changed, [&](uint8_t was, int c, int r) { return solid(c, r) || !(was & ~kBackBits) || lentSkin(c, r) ? was : (uint8_t)(was & kBackBits); });
}

int PixelGround::backOutline(std::span<const OutlinePoint> points, bool fill, int skin, float roughness, uint32_t seed, std::vector<int>* changed) {
    if (skin < 0 || skin > kSkins) return 0;
    std::vector<Span> spans;
    outlineSpans(points, roughness, seed, [&](int c, int first, int last) { spans.push_back({c, first, last}); });
    const uint8_t to = (uint8_t)(fill ? (skin + 1) << 3 : 0);
    return dress(spans, changed, [&](uint8_t was, int, int) { return (uint8_t)((was & ~kBackBits) | to); });
}

int PixelGround::carveBack(float x, float y, float radius, float roughness, uint32_t seed, std::vector<int>* changed) {
    if (skins_.empty() || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(radius) || !std::isfinite(roughness) || radius <= 0) return 0;
    radius = std::min(radius, 128.0f), roughness = std::clamp(roughness, 0.0f, 2.0f);
    const float most = radius + roughness;
    if (x + most < left || x - most > right() || y + most < bottom || y - most > top()) return 0;
    const int c0 = std::max(colOf(x - most), 0), c1 = std::min(colOf(x + most), width_ - 1);
    const int r0 = std::max(rowOf(y + most), 0), r1 = std::min(rowOf(y - most), height_ - 1);
    std::vector<Span> spans;
    for (int c = c0; c <= c1; ++c)
        for (int r = r0; r <= r1; ++r) {
            if (back(c, r) < 0) continue;
            const float dx = left + ((float)c + 0.5f) * pixelSize() - x, dy = top() - ((float)r + 0.5f) * pixelSize() - y;
            const float away = std::sqrt(dx * dx + dy * dy);
            if (away > most) continue;
            if (away > radius - roughness && away > radius + roughness * (2 * fbm(dx * 1.7f + x, dy * 1.7f + y, 3, seed) - 1)) continue;
            if (!spans.empty() && spans.back().col == c && spans.back().last == r - 1) spans.back().last = r;
            else spans.push_back({c, r, r});
        }
    return dress(spans, changed, [](uint8_t was, int, int) { return (uint8_t)((was & ~kBackBits) | kBroken << 3); });
}

void PixelGround::clearSkins(std::vector<int>* changed) {
    for (size_t i = 0; i < skins_.size(); ++i) {
        if (!skins_[i]) continue;
        skins_[i].reset();
        ++skinRevisions_[i];
        const int number = chunkCount() + (int)i;
        if (changed && std::ranges::find(*changed, number) == changed->end()) changed->push_back(number);
        touch(0, 0, width_, height_);
    }
}

bool PixelGround::bringSkins(const PixelGround& kept, std::vector<int>* changed) {
    if (skins_.empty() && kept.skins_.empty()) return false;
    skins_.resize((size_t)chunkCount()), skinRevisions_.resize((size_t)chunkCount());
    Area a{width_, height_, 0, 0};
    for (size_t i = 0; i < skins_.size(); ++i) {
        const std::shared_ptr<const SkinChunk> then = i < kept.skins_.size() ? kept.skins_[i] : nullptr;
        if (then == skins_[i] || (then && skins_[i] && *then == *skins_[i])) continue;
        skins_[i] = then;
        ++skinRevisions_[i];
        const int number = chunkCount() + (int)i;
        if (changed && std::ranges::find(*changed, number) == changed->end()) changed->push_back(number);
        const int x0 = (int)i % chunkCols() * kChunk, y0 = (int)i / chunkCols() * kChunk;
        a = {std::min(a.x0, x0), std::min(a.y0, y0), std::max(a.x1, std::min(x0 + kChunk, width_)), std::max(a.y1, std::min(y0 + kChunk, height_))};
    }
    if (a.x0 >= a.x1) return false;
    touch(a.x0, a.y0, a.x1, a.y1);
    return true;
}

std::vector<uint8_t> PixelGround::packSkins(int chunk) const {
    const std::shared_ptr<const SkinChunk> skins = skinChunk(chunk);
    return skins ? packRows(*skins) : std::vector<uint8_t>{};
}

bool PixelGround::setSkins(int chunk, std::span<const uint8_t> bytes, uint32_t revision) {
    if (chunk < 0 || chunk >= chunkCount() || bytes.size() > kSkinBytes) return false;
    std::shared_ptr<SkinChunk> made;
    if (!bytes.empty()) {
        made = std::make_shared<SkinChunk>();
        if (!unpacked(bytes, *made)) return false;
    }
    skins_.resize((size_t)chunkCount()), skinRevisions_.resize((size_t)chunkCount());
    skins_[(size_t)chunk] = std::move(made);
    skinRevisions_[(size_t)chunk] = revision;
    const int x0 = chunk % chunkCols() * kChunk, y0 = chunk / chunkCols() * kChunk;
    touch(x0, y0, std::min(x0 + kChunk, width_), std::min(y0 + kChunk, height_));
    return true;
}
