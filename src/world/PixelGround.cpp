// The ground of pixels of a map in 2D: what it is made of, collision queries, carving, chunks (see PixelGround.h;
// its loose pieces: GroundPieces.cpp, its skins and the wall behind it: GroundSkins.cpp)
#include "world/PixelGround.h"
#include "math/Noise.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <istream>
#include <ostream>

namespace {
constexpr float kEps = 1e-4f; // m: "exactly on the edge of a pixel" is not inside it
std::atomic<uint64_t> gStates{0}; // (the numbers of the states of all grounds: none twice)
} // namespace

void PixelGround::resize(int width, int height) {
    prints_.clear();
    inks_.clear();
    width_ = std::clamp(width, 0, kMaxWidth);
    height_ = std::clamp(height, 0, kMaxHeight);
    lift_ = 0;
    cells_ = std::make_shared<std::vector<uint8_t>>((size_t)width_ * (size_t)height_, (uint8_t)0);
    mapBits_ = std::make_shared<MapBits>();
    clearPieces();
    skins_.clear(), skinRevisions_.clear();
    carved_.assign((size_t)chunkCount() * kChunk, 0);
    cracked_.assign((size_t)chunkCount() * kChunk, 0);
    revisions_.assign((size_t)chunkCount(), 0);
    readRow_ = 0;
    touch(0, 0, width_, height_);
}

void PixelGround::setHeight(int height) {
    if (empty()) return;
    height = std::clamp(height, 1, kMaxHeight);
    lift_ += height - height_;
    height_ = height;
    prints_.clear();
    inks_.clear();
    skins_.clear(), skinRevisions_.clear();
    carved_.assign((size_t)chunkCount() * kChunk, 0);
    cracked_.assign((size_t)chunkCount() * kChunk, 0);
    revisions_.assign((size_t)chunkCount(), 0);
    history_.clear(); // (the rows of the changes before were others)
    clearPieces();
    touch(0, 0, width_, height_);
}

int PixelGround::material(int col, int row) const {
    if (col < 0 || row < 0 || col >= width_ || row >= height_) return 0;
    const int m = cell(col, row);
    return !m && fillMaterial && isCarved(col, row) ? fillMaterial : m;
}

std::vector<uint8_t>& PixelGround::cellsToWrite() {
    if (cells_.use_count() > 1) { // (a copy still had them)
        cells_ = std::make_shared<std::vector<uint8_t>>(*cells_);
        mapBits_ = std::make_shared<MapBits>();
    } else if (mapBits_->made) mapBits_ = std::make_shared<MapBits>();
    return *cells_;
}

void PixelGround::set(int col, int row, int material) {
    if ((row -= lift_) < 0) return; // (above the map there is only what a match fills)
    cellsToWrite()[(size_t)row * (size_t)width_ + (size_t)col] = (uint8_t)std::clamp(material, 0, kMaxMaterials);
}

void PixelGround::setMaterial(int col, int row, int material) {
    if (col < 0 || row < 0 || col >= width_ || row >= height_) return;
    set(col, row, material);
    touch(col, row, col + 1, row + 1);
}

void PixelGround::paint(float x, float y, float radius, int material) {
    const int c0 = std::max(colOf(x - radius), 0), c1 = std::min(colOf(x + radius), width_ - 1);
    const int r0 = std::max(rowOf(y + radius), 0), r1 = std::min(rowOf(y - radius), height_ - 1);
    if (c0 > c1 || r0 > r1) return;
    for (int r = r0; r <= r1; ++r)
        for (int c = c0; c <= c1; ++c) {
            const float px = left + ((float)c + 0.5f) * pixelSize() - x, py = top() - ((float)r + 0.5f) * pixelSize() - y;
            if (px * px + py * py <= radius * radius) set(c, r, material);
        }
    touch(c0, r0, c1 + 1, r1 + 1); // (once for the circle: the look composes only its box anew)
}

void PixelGround::reframe(float newLeft, float newBottom, int width, int height) {
    const PixelGround old = *this; // (shares the pixels: resize gives this one new ones)
    left = std::round(newLeft * (float)pixelsPerMeter()) * pixelSize();
    bottom = std::round(newBottom * (float)pixelsPerMeter()) * pixelSize();
    resize(width, height);
    for (int r = 0; r < height_; ++r)
        for (int c = 0; c < width_; ++c) {
            const float x = left + ((float)c + 0.5f) * pixelSize(), y = top() - ((float)r + 0.5f) * pixelSize();
            if (const int m = old.material(old.colOf(x), old.rowOf(y)); m != 0) set(c, r, m);
        }
    touch(0, 0, width_, height_);
}

int PixelGround::colOf(float x) const { return (int)std::floor((x - left) * (float)pixelsPerMeter()); }
int PixelGround::rowOf(float y) const { return (int)std::floor((top() - y) * (float)pixelsPerMeter()); }

uint64_t& PixelGround::carvedRow(int col, int row) {
    const int chunk = row / kChunk * chunkCols() + col / kChunk;
    return carved_[(size_t)chunk * kChunk + (size_t)(row % kChunk)];
}

bool PixelGround::firstSolid(float x0, float y0, float x1, float y1, float radius, int& col, int& row) const {
    if (empty() || radius <= 0) return false;
    const int c0 = std::max(colOf(std::min(x0, x1) - radius), 0), c1 = std::min(colOf(std::max(x0, x1) + radius), width_ - 1);
    const int r0 = std::max(rowOf(std::max(y0, y1) + radius), 0), r1 = std::min(rowOf(std::min(y0, y1) - radius), height_ - 1);
    const float dx = x1 - x0, dy = y1 - y0, length2 = dx * dx + dy * dy;
    float best = 1e9f;
    for (int r = r0; r <= r1; ++r)
        for (int c = c0; c <= c1; ++c) {
            if (!solid(c, r)) continue;
            const float px = left + ((float)c + 0.5f) * pixelSize(), py = top() - ((float)r + 0.5f) * pixelSize();
            const float t = length2 > 0 ? std::clamp(((px - x0) * dx + (py - y0) * dy) / length2, 0.0f, 1.0f) : 0.0f;
            const float ex = px - (x0 + dx * t), ey = py - (y0 + dy * t);
            if (ex * ex + ey * ey > radius * radius) continue;
            const float closeness = (px - x0) * (px - x0) + (py - y0) * (py - y0);
            if (closeness < best) best = closeness, col = c, row = r;
        }
    return best < 1e9f;
}

uint64_t& PixelGround::crackedRow(int col, int row) {
    const int chunk = row / kChunk * chunkCols() + col / kChunk;
    return cracked_[(size_t)chunk * kChunk + (size_t)(row % kChunk)];
}

bool PixelGround::cracked(int col, int row) const {
    if (col < 0 || row < 0 || col >= width_ || row >= height_) return false;
    const int chunk = row / kChunk * chunkCols() + col / kChunk;
    return (cracked_[(size_t)chunk * kChunk + (size_t)(row % kChunk)] >> (col % kChunk) & 1u) != 0;
}

bool PixelGround::isCarved(int col, int row) const {
    const int chunk = row / kChunk * chunkCols() + col / kChunk;
    return (carved_[(size_t)chunk * kChunk + (size_t)(row % kChunk)] >> (col % kChunk) & 1u) != 0;
}

bool PixelGround::solid(int col, int row) const {
    if (col < 0 || row < 0 || col >= width_ || row >= height_) return false;
    const bool original = cell(col, row) != 0;
    return original ? !isCarved(col, row) : fillMaterial && isCarved(col, row);
}

bool PixelGround::solidAt(float x, float y) const { return solid(colOf(x), rowOf(y)); }

bool PixelGround::overlaps(float x0, float y0, float x1, float y1) const {
    if (empty() || x1 <= x0 || y1 <= y0) return false;
    const int c0 = std::max(colOf(x0 + kEps), 0), c1 = std::min(colOf(x1 - kEps), width_ - 1);
    const int r0 = std::max(rowOf(y1 - kEps), 0), r1 = std::min(rowOf(y0 + kEps), height_ - 1);
    for (int r = r0; r <= r1; ++r)
        for (int c = c0; c <= c1; ++c)
            if (solid(c, r)) return true;
    return false;
}

float PixelGround::surfaceBelow(float x0, float x1, float y, float depth) const {
    if (empty()) return kNone;
    const int c0 = std::max(colOf(x0 + kEps), 0), c1 = std::min(colOf(x1 - kEps), width_ - 1);
    if (c0 > c1) return kNone;
    // The top of row r is top() - r * pixelSize(): the first row whose top is no higher than y, then downwards
    const int first = std::max((int)std::ceil((top() - y) * (float)pixelsPerMeter() - kEps * pixelsPerMeter()), 0);
    const int last = std::min((int)std::floor((top() - (y - depth)) * (float)pixelsPerMeter()), height_ - 1);
    for (int r = first; r <= last; ++r)
        for (int c = c0; c <= c1; ++c)
            if (solid(c, r)) return top() - (float)r * pixelSize();
    return kNone;
}

PixelGround::Probe PixelGround::probe(float x, float y, float radius, float depth) const {
    // Limit the work per call. Reject far-away coordinates before converting them to integer pixel indices.
    if (empty() || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(radius) || !std::isfinite(depth)) return {};
    const float r = std::clamp(radius, 0.0f, 2.0f);
    depth = std::clamp(depth, 0.0f, 256.0f);
    if (x + r < left || x - r > right() || y + r < bottom || y - std::max(depth, r) > top()) return {};
    const float lo = r <= kEps ? left + (float)colOf(x) * pixelSize() : x - r;
    const float hi = r <= kEps ? lo + pixelSize() : x + r;
    Probe hit{r <= kEps ? solidAt(x, y) : overlaps(lo, y - r, hi, y + r), surfaceBelow(lo, hi, y, depth)};
    if (hit.height == kNone || prints_.empty()) return hit;
    const int row = rowOf(hit.height - pixelSize() * .5f);
    for (auto it = prints_.rbegin(); it != prints_.rend(); ++it) {
        const auto& p = *it;
        if (row < p.y || row >= p.y + p.height) continue;
        const int end = std::min(p.x + std::abs((int)p.width), colOf(hi - kEps) + 1);
        for (int c = std::max((int)p.x, colOf(lo + kEps)); c < end; ++c)
            if (solid(c, row) && brush_->mask[(size_t)brush_->sample(p, c - p.x, row - p.y)]) {
                hit.frame = p.frame;
                return hit;
            }
    }
    return hit;
}

template <class F> PixelGround::Contact PixelGround::contactOf(float x, float y, float r, float size, float left, float top, int c0,
                                                              int c1, int r0, int r1, F&& solid) {
    // The direction is the middle of all the ground inside the circle, the deeper the heavier: it turns smoothly
    // while the circle moves, where the nearest pixel alone would jump from one to the next.
    float sumX = 0, sumY = 0, nearest = r, nearX = 0, nearY = 0;
    for (int row = r0; row <= r1; ++row) {
        for (int col = c0; col <= c1; ++col) {
            if (!solid(col, row)) continue;
            const float px = left + (float)col * size, py = top - (float)(row + 1) * size; // its bottom left corner
            const float dx = std::clamp(x, px, px + size) - x, dy = std::clamp(y, py, py + size) - y; // nearest point
            const float distance = std::sqrt(dx * dx + dy * dy);
            if (distance >= r) continue;
            const float mx = px + size * 0.5f - x, my = py + size * 0.5f - y;
            const float weight = r - distance;
            sumX += mx * weight;
            sumY += my * weight;
            if (distance < nearest) nearest = distance, nearX = mx, nearY = my;
        }
    }
    if (nearest >= r) return {};
    // Ground on all sides (in a narrow shaft, or the middle itself is in it) has no middle to one side
    if (sumX * sumX + sumY * sumY < 1e-8f) sumX = nearX, sumY = nearY;
    return {true, std::atan2(sumY, sumX) * 57.29578f, r - nearest};
}

PixelGround::Contact PixelGround::contact(float x, float y, float radius) const {
    if (empty() || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(radius)) return {};
    const float r = std::clamp(radius, 0.0f, 2.0f);
    if (r <= kEps || x + r < left || x - r > right() || y + r < bottom || y - r > top()) return {};
    // (at most 64 x 64 pixels: 2 m at 16 pixels per metre)
    const int c0 = std::max(colOf(x - r), 0), c1 = std::min(colOf(x + r), width_ - 1);
    const int r0 = std::max(rowOf(y + r), 0), r1 = std::min(rowOf(y - r), height_ - 1);
    return contactOf(x, y, r, pixelSize(), left, top(), c0, c1, r0, r1, [&](int col, int row) { return solid(col, row); });
}

// (a piece that has moved: the circle is taken to where the piece came loose)
PixelGround::Contact PixelGround::pieceContact(int slot, float x, float y, float radius) const {
    const GroundPiece* p = piece(slot);
    if (!p || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(radius)) return {};
    const float r = std::clamp(radius, 0.0f, 2.0f), unit = pixelSize() / (float)GroundPiece::kUnits;
    x -= (float)p->right * unit;
    y += (float)p->down * unit;
    const GroundMask& m = *p->mask;
    if (r <= kEps || x + r < left + (float)m.x * pixelSize() || x - r > left + (float)(m.x + m.width) * pixelSize() ||
        y - r > top() - (float)m.y * pixelSize() || y + r < top() - (float)(m.y + m.height) * pixelSize()) return {};
    return contactOf(x, y, r, pixelSize(), left, top(), colOf(x - r), colOf(x + r), rowOf(y + r), rowOf(y - r),
                     [&](int col, int row) { return m.at(col, row); });
}

PixelGround::PieceProbe PixelGround::pieceProbe(int slot, float x, float y, float depth) const {
    const GroundPiece* p = piece(slot);
    if (!p || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(depth) || std::abs(x) > 1e5f || std::abs(y) > 1e5f) return {};
    const float unit = pixelSize() / (float)GroundPiece::kUnits, right = (float)p->right * unit, down = (float)p->down * unit;
    const GroundMask& m = *p->mask;
    const int col = colOf(x - right);
    const float high = y + down; // (as the piece has not moved)
    const int first = std::max((int)std::ceil((top() - high) * (float)density_ - kEps * (float)density_), m.y);
    const int last = std::min((int)std::floor((top() - (high - std::clamp(depth, 0.0f, 512.0f))) * (float)density_), m.y + m.height - 1);
    for (int r = first; r <= last; ++r) {
        if (!m.at(col, r)) continue;
        int end = r + 1;
        while (m.at(col, end)) ++end;
        return {true, top() - (float)r * pixelSize() - down, top() - (float)end * pixelSize() - down};
    }
    return {};
}

float PixelGround::ceilingAbove(float x0, float x1, float y, float up) const {
    if (empty()) return std::numeric_limits<float>::max();
    const int c0 = std::max(colOf(x0 + kEps), 0), c1 = std::min(colOf(x1 - kEps), width_ - 1);
    // The bottom of row r is top() - (r + 1) * pixelSize(): the first row whose bottom is no lower than y, then upwards
    const int first = std::min((int)std::floor((top() - y) * (float)pixelsPerMeter() + kEps * pixelsPerMeter()) - 1,
                               height_ - 1);
    const int last = std::max((int)std::floor((top() - (y + up)) * (float)pixelsPerMeter()), 0);
    if (c0 <= c1)
        for (int r = first; r >= last; --r)
            for (int c = c0; c <= c1; ++c)
                if (solid(c, r)) return top() - (float)(r + 1) * pixelSize();
    return std::numeric_limits<float>::max();
}

PixelGround::Dug PixelGround::dig(float x0, float y0, float x1, float y1, float radius, std::vector<int>* changed) {
    Dug dug;
    if (empty() || radius <= 0) return dug;
    const int c0 = std::max(colOf(std::min(x0, x1) - radius), 0), c1 = std::min(colOf(std::max(x0, x1) + radius), width_ - 1);
    const int r0 = std::max(rowOf(std::max(y0, y1) + radius), 0), r1 = std::min(rowOf(std::min(y0, y1) - radius), height_ - 1);
    const float dx = x1 - x0, dy = y1 - y0, length2 = dx * dx + dy * dy;
    for (int r = r0; r <= r1; ++r)
        for (int c = c0; c <= c1; ++c) {
            if (!solid(c, r)) continue;
            // (the distance of the pixel's middle to the nearest point of the line)
            const float px = left + ((float)c + 0.5f) * pixelSize(), py = top() - ((float)r + 0.5f) * pixelSize();
            const float t = length2 > 0 ? std::clamp(((px - x0) * dx + (py - y0) * dy) / length2, 0.0f, 1.0f) : 0.0f;
            const float ex = px - (x0 + dx * t), ey = py - (y0 + dy * t);
            if (ex * ex + ey * ey > radius * radius) continue;
            const int m = material(c, r);
            const Material* def = m <= (int)materials.size() ? &materials[(size_t)m - 1] : nullptr;
            if (def && def->hard) continue;
            const uint64_t bit = uint64_t{1} << (c % kChunk);
            if (def && def->hits >= 2 && (crackedRow(c, r) & bit) == 0) {
                crackedRow(c, r) |= bit;
                ++dug.cracked;
            } else {
                crackedRow(c, r) &= ~bit;
                carvedRow(c, r) ^= bit;
                ++dug.gone;
            }
        }
    if (dug.gone == 0 && dug.cracked == 0) return dug;
    changedArea(c0, r0, c1, r1, changed);
    return dug;
}

int PixelGround::stamp(float x, float y, float rx, float ry, bool fill, float roughness, uint32_t seed,
                       std::vector<int>* changed) {
    if (empty() || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(rx) || !std::isfinite(ry) ||
        !std::isfinite(roughness) || rx < .01f || ry < .01f) return 0;
    rx = std::min(rx, 128.f);
    ry = std::min(ry, 128.f);
    const float noise = std::clamp(roughness, 0.f, std::min(2.f, ry));
    if (x + rx < left || x - rx > right() || y + ry + noise < bottom || y - ry - noise > top()) return 0;
    const int c0 = std::max(colOf(x - rx), 0), c1 = std::min(colOf(x + rx), width_ - 1);
    const int r0 = std::max(rowOf(y + ry + noise), 0), r1 = std::min(rowOf(y - ry - noise), height_ - 1);
    if (fill) dropGone(c0, r0, c1, r1);
    int count = 0;
    for (int c = c0; c <= c1; ++c) {
        const float u = (left + ((float)c + .5f) * pixelSize() - x) / rx;
        if (std::abs(u) > 1) continue;
        const float half = ry * std::sqrt(1 - u * u);
        const float centre = y + (noise ? noise * (2 * fbm(c * pixelSize(), 0, 4, seed) - 1) : 0);
        const int first = std::max(r0, (int)std::ceil((top() - centre - half) * density_ - .5f));
        const int last = std::min(r1, (int)std::floor((top() - centre + half) * density_ - .5f));
        for (int r = first; r <= last; ++r) count += shape(c, r, fill);
        if (fill) paintedOver(c, first, last);
    }
    if (count) changedArea(c0, r0, c1, r1, changed);
    return count;
}

// One pixel of a stamped shape: whether it changed
bool PixelGround::shape(int c, int r, bool fill) {
    if (solid(c, r) == fill) return false;
    const int m = material(c, r);
    if (fill && !m && !fillMaterial) return false;
    if (!fill && m > 0 && m <= (int)materials.size() && materials[(size_t)m - 1].hard) return false;
    const uint64_t bit = uint64_t{1} << (c % kChunk);
    carvedRow(c, r) ^= bit;
    crackedRow(c, r) &= ~bit;
    return true;
}

int PixelGround::clearCrumbs(float area, std::vector<int>* changed) {
    if (empty() || !(area > 0)) return 0;
    const Runs runs = connected();
    const auto least = (int64_t)(std::min(area, 1e6f) * (float)density_ * (float)density_);
    int count = 0, x0 = width_, x1 = 0, y0 = height_, y1 = 0;
    for (const Run& run : runs.all) {
        if (runs.size[(size_t)run.root] >= least) continue;
        for (int c = run.first; c < run.end; ++c) count += shape(c, run.row, false);
        x0 = std::min(x0, run.first), x1 = std::max(x1, run.end - 1), y0 = std::min(y0, run.row), y1 = std::max(y1, run.row);
    }
    if (count) changedArea(x0, y0, x1, y1, changed);
    return count;
}

void PixelGround::outlineSpans(std::span<const OutlinePoint> given, float roughness, uint32_t seed,
                               const std::function<void(int col, int first, int last)>& span) const {
    struct Point { float x, y; };
    constexpr float kFar = 1000, kStep = .2f; // metres: farther away no point counts; the line is made of straights so long
    if (empty() || !std::isfinite(roughness) || given.size() > kOutlinePoints) return;
    std::vector<OutlinePoint> points; // (without the ones on top of each other: they have no direction)
    for (const OutlinePoint& p : given) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || std::abs(p.x) > kFar || std::abs(p.y) > kFar) return;
        if (points.empty() || std::hypot(p.x - points.back().x, p.y - points.back().y) > .01f) points.push_back(p);
    }
    while (points.size() > 1 && std::hypot(points[0].x - points.back().x, points[0].y - points.back().y) <= .01f) points.pop_back();
    const size_t n = points.size();
    if (n < 3) return;
    auto at = [&](size_t i) -> const OutlinePoint& { return points[i % n]; };
    auto length = [&](size_t i) { return std::hypot(at(i + 1).x - at(i).x, at(i + 1).y - at(i).y); }; // of the piece behind i
    // The direction of the line in a point it swings through: between those to both neighbours, more like that to the closer one
    auto direction = [&](size_t i) {
        const float before = length(i + n - 1), behind = length(i), all = before + behind;
        const OutlinePoint &a = at(i + n - 1), &b = at(i), &c = at(i + 1);
        return Point{((b.x - a.x) / before * behind + (c.x - b.x) / behind * before) / all,
                     ((b.y - a.y) / before * behind + (c.y - b.y) / behind * before) / all};
    };
    std::vector<Point> line;
    for (size_t i = 0; i < n; ++i) {
        const OutlinePoint &a = at(i), &b = at(i + 1);
        const float l = length(i);
        const Point straight{(b.x - a.x) / l, (b.y - a.y) / l};
        Point from = a.corner ? straight : direction(i), to = b.corner ? straight : direction(i + 1);
        if (a.corner && !b.corner) from = {(3 * straight.x - to.x) / 2, (3 * straight.y - to.y) / 2}; // (a bow without a kink)
        if (b.corner && !a.corner) to = {(3 * straight.x - from.x) / 2, (3 * straight.y - from.y) / 2};
        const int steps = std::max(1, (int)std::ceil(l / kStep));
        for (int k = 0; k < steps; ++k) {
            const float t = (float)k / (float)steps, t2 = t * t, t3 = t2 * t;
            const float h0 = 2 * t3 - 3 * t2 + 1, h1 = (t3 - 2 * t2 + t) * l, h2 = 3 * t2 - 2 * t3, h3 = (t3 - t2) * l;
            line.push_back({h0 * a.x + h1 * from.x + h2 * b.x + h3 * to.x, h0 * a.y + h1 * from.y + h2 * b.y + h3 * to.y});
        }
    }
    if (const float noise = std::clamp(roughness, 0.f, 2.f); noise > 0) {
        const std::vector<Point> smooth = line;
        for (size_t i = 0; i < line.size(); ++i) {
            const Point &a = smooth[(i + line.size() - 1) % line.size()], &b = smooth[(i + 1) % line.size()];
            const float  l = std::max(std::hypot(b.x - a.x, b.y - a.y), 1e-4f);
            const float  off = noise * (2 * fbm(smooth[i].x, smooth[i].y, 4, seed) - 1); // (by the place: closes without a step)
            line[i].x += (b.y - a.y) / l * off;
            line[i].y -= (b.x - a.x) / l * off;
        }
    }
    float x0 = kFar, x1 = -kFar, y0 = kFar, y1 = -kFar;
    for (const Point& p : line) x0 = std::min(x0, p.x), x1 = std::max(x1, p.x), y0 = std::min(y0, p.y), y1 = std::max(y1, p.y);
    if (x1 < left || x0 > right() || y1 < bottom || y0 > top()) return;
    const int c0 = std::max(colOf(x0), 0), c1 = std::min(colOf(x1), width_ - 1);
    const int r0 = std::max(rowOf(y1), 0), r1 = std::min(rowOf(y0), height_ - 1);
    if (c1 < c0 || r1 < r0) return;
    // Where the line crosses the middle of every column, and whether it runs to the right there or back
    struct Crossing { float row; int way; };
    std::vector<std::vector<Crossing>> crossings((size_t)(c1 - c0 + 1));
    for (size_t i = 0; i < line.size(); ++i) {
        const Point &a = line[i], &b = line[(i + 1) % line.size()];
        const bool   rightward = a.x < b.x;
        const Point &l = rightward ? a : b, &r = rightward ? b : a;
        const int    first = std::max(c0, (int)std::ceil((l.x - left) * density_ - .5f));
        const int    last = std::min(c1, (int)std::ceil((r.x - left) * density_ - .5f) - 1);
        for (int c = first; c <= last; ++c) {
            const float t = (left + ((float)c + .5f) * pixelSize() - l.x) / (r.x - l.x);
            crossings[(size_t)(c - c0)].push_back({(top() - (l.y + (r.y - l.y) * t)) * density_ - .5f, rightward ? 1 : -1});
        }
    }
    for (int c = c0; c <= c1; ++c) {
        auto& in = crossings[(size_t)(c - c0)];
        std::ranges::sort(in, {}, &Crossing::row);
        int turns = 0;
        for (size_t i = 0; i + 1 < in.size(); ++i) {
            turns += in[i].way;
            if (turns == 0) continue;
            const int first = std::max(r0, (int)std::ceil(in[i].row)), last = std::min(r1, (int)std::ceil(in[i + 1].row) - 1);
            if (first <= last) span(c, first, last);
        }
    }
}

int PixelGround::outline(std::span<const OutlinePoint> given, bool fill, float roughness, uint32_t seed, std::vector<int>* changed) {
    std::vector<Span> spans;
    int c0 = width_, c1 = -1, r0 = height_, r1 = -1;
    outlineSpans(given, roughness, seed, [&](int c, int first, int last) {
        spans.push_back({c, first, last});
        c0 = std::min(c0, c), c1 = std::max(c1, c), r0 = std::min(r0, first), r1 = std::max(r1, last);
    });
    if (spans.empty()) return 0;
    if (fill) dropGone(c0, r0, c1, r1);
    int count = 0;
    for (const Span& s : spans) {
        for (int r = s.first; r <= s.last; ++r) count += shape(s.col, r, fill);
        if (fill) paintedOver(s.col, s.first, s.last);
    }
    if (count) changedArea(c0, r0, c1, r1, changed);
    if (!fill) skinsOfAir(spans, changed);
    return count;
}

bool PixelGround::takeMapPixels(const PixelGround& from) {
    if (from.width_ != width_ || from.height_ != height_ || from.lift_ != lift_) return false;
    cells_ = from.cells_;
    changes_ = from.changes_;
    history_ = from.history_;
    // Anything else the look shows of the ground: all of it anew
    const bool same = left == from.left && bottom == from.bottom && density_ == from.density_ && detail == from.detail &&
                      std::ranges::equal(materials, from.materials, [](const Material& a, const Material& b) {
                          return a.fill == b.fill && a.top == b.top;
                      });
    if (!same) touch(0, 0, width_, height_);
    return true;
}

void PixelGround::setMapPixels(std::span<const uint8_t> pixels) {
    if (pixels.size() != (size_t)width_ * (size_t)mapHeight()) return;
    cells_ = std::make_shared<std::vector<uint8_t>>(pixels.begin(), pixels.end());
    touch(0, 0, width_, height_);
}

int PixelGround::Brush::sample(const GroundStamp& stamp, int x, int y) const {
    const int width = std::abs((int)stamp.width);
    int u = (2 * x + 1) * w / (2 * width);
    if (stamp.width < 0) u = w - 1 - u;
    const int v = (2 * y + 1) * h / (2 * stamp.height);
    const int cell = stamp.frame - 1;
    return (cell / cols * h + v) * (cols * w) + cell % cols * w + u;
}

bool PixelGround::validPrint(const GroundStamp& p) const {
    return p.frame && p.frame <= brush_->cols * brush_->rows && p.width && p.height &&
           p.x < width_ && p.y < height_ && p.x + std::abs((int)p.width) > 0 && p.y + p.height > 0;
}

void PixelGround::setPrints(std::span<const GroundStamp> prints) {
    if (prints.size() > kGroundStamps || std::ranges::equal(prints_, prints)) return;
    for (const auto& p : prints) if (!validPrint(p)) return;
    // Only the pictures that are new or gone have to be painted: one more during a match must not cost the whole ground
    const auto [was, now] = std::ranges::mismatch(prints_, prints);
    Area a{width_, height_, 0, 0};
    auto add = [&](const GroundStamp& p) {
        a = {std::min(a.x0, (int)p.x), std::min(a.y0, (int)p.y), std::max(a.x1, p.x + std::abs((int)p.width)), std::max(a.y1, p.y + p.height)};
    };
    std::for_each(was, prints_.end(), add);
    std::for_each(now, prints.end(), add);
    inks_.resize((size_t)(was - prints_.begin())); // (of the others nothing is known)
    inks_.resize(prints.size());
    prints_.assign(prints.begin(), prints.end());
    touch(std::max(a.x0, 0), std::max(a.y0, 0), std::min(a.x1, width_), std::min(a.y1, height_));
}

int PixelGround::print(float x, float y, float width, float height, int frame, bool mirror, std::vector<int>* changed) {
    if (prints_.size() >= kGroundStamps) dropGone(0, 0, width_ - 1, height_ - 1);
    if (prints_.size() >= kGroundStamps || !fillMaterial || frame < 1 || frame > brush_->cols * brush_->rows ||
        !(width > 0 && width <= width_ * pixelSize() && height > 0 && height <= height_ * pixelSize() &&
          x > left - width && x < right() + width && y > bottom - height && y < top())) return 0;
    const int w = (int)std::lround(width * density_), h = (int)std::lround(height * density_);
    const int x0 = (int)std::lround((x - left) * density_ - w * .5f);
    const int y0 = (int)std::lround((top() - y) * density_) - h;
    if (!w || !h || x0 >= width_ || y0 >= height_ || x0 + w <= 0 || y0 + h <= 0) return 0;
    const GroundStamp p{(int16_t)x0, (int16_t)y0, (int16_t)(mirror ? -w : w), (uint16_t)h, (uint8_t)frame};
    int count = 0;
    std::vector<uint64_t> ink(((size_t)w * (size_t)h + 63) / 64);
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) {
            if (!brush_->mask[(size_t)brush_->sample(p, i, j)]) continue;
            const int c = x0 + i, r = y0 + j;
            if (c < 0 || r < 0 || c >= width_ || r >= height_ || solid(c, r)) continue; // (what reaches over the edge is cut off)
            const uint64_t bit = uint64_t{1} << (c % kChunk);
            carvedRow(c, r) ^= bit;
            crackedRow(c, r) &= ~bit;
            const size_t k = (size_t)j * (size_t)w + (size_t)i;
            ink[k / 64] |= uint64_t{1} << (k % 64);
            ++count;
        }
    if (count) {
        prints_.push_back(p);
        inks_.push_back(std::move(ink));
        changedArea(x0, y0, x0 + w - 1, y0 + h - 1, changed);
    }
    return count;
}

template <class F> void PixelGround::eachInk(const GroundStamp& p, F&& fn) const {
    const int w = std::abs((int)p.width);
    for (int j = 0; j < p.height; ++j)
        for (int i = 0; i < w; ++i)
            if (brush_->mask[(size_t)brush_->sample(p, i, j)]) fn((size_t)j * (size_t)w + (size_t)i, p.x + i, p.y + j);
}

int PixelGround::removePrint(float x, float y, std::vector<int>* changed) {
    if (empty() || !(x >= left && x < right() && y > bottom && y <= top())) return 0;
    const int col = colOf(x), row = rowOf(y);
    if (!solid(col, row)) return 0;
    auto covers = [&](const GroundStamp& p, int c, int r) {
        return c >= p.x && r >= p.y && c < p.x + std::abs((int)p.width) && r < p.y + p.height &&
               brush_->mask[(size_t)brush_->sample(p, c - p.x, r - p.y)] != 0;
    };
    size_t at = prints_.size();
    while (at > 0 && !covers(prints_[at - 1], col, row)) --at;
    if (at-- == 0) return 0;
    const GroundStamp gone = prints_[at];
    const std::vector<uint64_t>& ink = inks_[at];
    eachInk(gone, [&](size_t k, int c, int r) {
        if (!solid(c, r) || !(ink.empty() ? isCarved(c, r) : (ink[k / 64] >> (k % 64) & 1) != 0)) return;
        for (size_t later = at + 1; later < prints_.size(); ++later) {
            const GroundStamp& p = prints_[later];
            if (!covers(p, c, r)) continue;
            const size_t bit = (size_t)(r - p.y) * (size_t)std::abs((int)p.width) + (size_t)(c - p.x);
            if (!inks_[later].empty()) inks_[later][bit / 64] |= uint64_t{1} << (bit % 64);
            return;
        }
        const uint64_t bit = uint64_t{1} << (c % kChunk);
        carvedRow(c, r) ^= bit;
        crackedRow(c, r) &= ~bit;
    });
    prints_.erase(prints_.begin() + (std::ptrdiff_t)at);
    inks_.erase(inks_.begin() + (std::ptrdiff_t)at);
    changedArea(gone.x, gone.y, gone.x + std::abs((int)gone.width) - 1, gone.y + gone.height - 1, changed);
    return gone.frame;
}

void PixelGround::dropGone(int c0, int r0, int c1, int r1) {
    for (size_t n = prints_.size(); n-- > 0;) {
        const GroundStamp& p = prints_[n];
        const int w = std::abs((int)p.width);
        if (p.x > c1 || p.x + w <= c0 || p.y > r1 || p.y + p.height <= r0) continue;
        bool left = false;
        for (int j = 0; j < p.height && !left; ++j)
            for (int i = 0; i < w && !left; ++i)
                left = solid(p.x + i, p.y + j) && brush_->mask[(size_t)brush_->sample(p, i, j)];
        if (left) continue;
        prints_.erase(prints_.begin() + (std::ptrdiff_t)n);
        inks_.erase(inks_.begin() + (std::ptrdiff_t)n);
    }
}

void PixelGround::loseInk(int c0, int r0, int c1, int r1) {
    for (size_t n = 0; n < prints_.size(); ++n) {
        const GroundStamp& p = prints_[n];
        std::vector<uint64_t>& ink = inks_[n];
        const int w = std::abs((int)p.width);
        const int x0 = std::max(c0, (int)p.x), x1 = std::min(c1, p.x + w - 1);
        if (ink.empty() || x0 > x1) continue;
        for (int r = std::max(r0, (int)p.y); r <= std::min(r1, p.y + p.height - 1); ++r)
            for (int c = x0; c <= x1; ++c) {
                const size_t k = (size_t)(r - p.y) * (size_t)w + (size_t)(c - p.x);
                if ((ink[k / 64] >> (k % 64) & 1) && !solid(c, r)) ink[k / 64] &= ~(uint64_t{1} << (k % 64));
            }
    }
}

void PixelGround::paintedOver(int col, int first, int last) {
    for (size_t n = 0; n < prints_.size(); ++n) {
        const GroundStamp& p = prints_[n];
        const int w = std::abs((int)p.width);
        if (inks_[n].empty() || col < p.x || col >= p.x + w) continue;
        for (int r = std::max(first, (int)p.y); r <= std::min(last, p.y + p.height - 1); ++r) {
            const size_t k = (size_t)(r - p.y) * (size_t)w + (size_t)(col - p.x);
            inks_[n][k / 64] &= ~(uint64_t{1} << (k % 64));
        }
    }
}

std::vector<uint32_t> PixelGround::inkRuns(size_t print) const {
    return print < prints_.size() ? inkRuns(prints_[print], inks_[print]) : std::vector<uint32_t>{};
}

std::vector<uint32_t> PixelGround::inkRuns(const GroundStamp& stamp, const std::vector<uint64_t>& ink) const {
    std::vector<uint32_t> runs;
    if (ink.empty()) return runs;
    runs.push_back(0);
    eachInk(stamp, [&](size_t k, int, int) {
        const bool own = (ink[k / 64] >> (k % 64) & 1) != 0;
        if (own != (runs.size() % 2 == 1)) runs.push_back(0);
        ++runs.back();
    });
    if (runs.size() > 1 && runs.size() % 2 == 0) runs.pop_back(); // (the last ones are not)
    return runs;
}

void PixelGround::setInkRuns(size_t print, std::span<const uint32_t> runs) {
    if (print < prints_.size() && !runs.empty()) inks_[print] = inkFrom(prints_[print], runs);
}

std::vector<uint64_t> PixelGround::inkFrom(const GroundStamp& stamp, std::span<const uint32_t> runs) const {
    if (runs.empty()) return {};
    std::vector<uint64_t> ink(((size_t)std::abs((int)stamp.width) * stamp.height + 63) / 64);
    size_t   run = 0;
    uint32_t left = runs[0];
    eachInk(stamp, [&](size_t k, int, int) {
        while (left == 0 && run + 1 < runs.size()) left = runs[++run];
        if (left == 0) return;
        --left;
        if (run % 2 == 0) ink[k / 64] |= uint64_t{1} << (k % 64);
    });
    return ink;
}

uint64_t PixelGround::mapNumber() const {
    uint64_t h = 0xCBF29CE484222325u;
    auto add = [&](uint64_t v) { h = (h ^ v) * 0x100000001B3u; };
    for (int v : {width_, mapHeight(), density_, fillMaterial, (int)std::lround(left * density_), (int)std::lround(bottom * density_)})
        add((uint64_t)(int64_t)v);
    int run = 0, last = -1; // (runs of one material: a map is mostly large areas of it)
    for (uint8_t m : *cells_) {
        if (m != last) add((uint64_t)run << 8 | (uint64_t)(last + 1)), last = m, run = 0;
        ++run;
    }
    add((uint64_t)run << 8 | (uint64_t)(last + 1));
    return h;
}

void PixelGround::changedArea(int c0, int r0, int c1, int r1, std::vector<int>* changed) {
    c0 = std::max(c0, 0), r0 = std::max(r0, 0), c1 = std::min(c1, width_ - 1), r1 = std::min(r1, height_ - 1);
    // (every chunk the shape touches gets a new revision, also where nothing changed: cheap, and simple to follow)
    for (int cy = r0 / kChunk; cy <= r1 / kChunk; ++cy)
        for (int cx = c0 / kChunk; cx <= c1 / kChunk; ++cx) {
            const int chunk = cy * chunkCols() + cx;
            ++revisions_[(size_t)chunk];
            if (changed && std::find(changed->begin(), changed->end(), chunk) == changed->end()) changed->push_back(chunk);
        }
    loseInk(c0, r0, c1, r1);
    touch(c0, r0, c1 + 1, r1 + 1);
}

void PixelGround::uncarveAll(std::vector<int>* changed) {
    clearPieces();
    clearSkins(changed);
    prints_.clear();
    inks_.clear();
    for (int chunk = 0; chunk < chunkCount(); ++chunk) {
        uint64_t* rows = carved_.data() + (size_t)chunk * kChunk;
        uint64_t* cracks = cracked_.data() + (size_t)chunk * kChunk;
        auto none = [](const uint64_t* w) { return std::all_of(w, w + kChunk, [](uint64_t v) { return v == 0; }); };
        if (none(rows) && none(cracks)) continue;
        std::fill(rows, rows + kChunk, 0);
        std::fill(cracks, cracks + kChunk, 0);
        ++revisions_[(size_t)chunk];
        if (changed && std::find(changed->begin(), changed->end(), chunk) == changed->end()) changed->push_back(chunk);
    }
    touch(0, 0, width_, height_);
}

int PixelGround::bringBack(const PixelGround& kept, std::vector<int>* changed) {
    if (kept.width_ != width_ || kept.height_ != height_ || kept.density_ != density_) return 0;
    int   different = 0;
    Area  a{width_, height_, 0, 0};
    for (int chunk = 0; chunk < chunkCount(); ++chunk) {
        const size_t at = (size_t)chunk * kChunk;
        const auto   same = [&](const std::vector<uint64_t>& now, const std::vector<uint64_t>& then) {
            return std::equal(now.begin() + (std::ptrdiff_t)at, now.begin() + (std::ptrdiff_t)(at + kChunk), then.begin() + (std::ptrdiff_t)at);
        };
        if (same(carved_, kept.carved_) && same(cracked_, kept.cracked_)) continue;
        std::copy_n(kept.carved_.begin() + (std::ptrdiff_t)at, kChunk, carved_.begin() + (std::ptrdiff_t)at);
        std::copy_n(kept.cracked_.begin() + (std::ptrdiff_t)at, kChunk, cracked_.begin() + (std::ptrdiff_t)at);
        ++revisions_[(size_t)chunk];
        ++different;
        if (changed && std::find(changed->begin(), changed->end(), chunk) == changed->end()) changed->push_back(chunk);
        const int x0 = chunk % chunkCols() * kChunk, y0 = chunk / chunkCols() * kChunk;
        a = {std::min(a.x0, x0), std::min(a.y0, y0), std::max(a.x1, std::min(x0 + kChunk, width_)), std::max(a.y1, std::min(y0 + kChunk, height_))};
    }
    if (different) touch(a.x0, a.y0, a.x1, a.y1);
    if (!pieces_.empty() || !layers_.empty() || !kept.pieces_.empty() || !kept.layers_.empty()) { // (its state only ever grows)
        setPieces(kept.pieces_, kept.layers_, pieceState_ + 1);
        ++different;
    }
    different += bringSkins(kept, changed);
    setPrints(kept.prints_);
    if (prints_ == kept.prints_) inks_ = kept.inks_;
    return different;
}

int PixelGround::take(const PixelGround& other, std::vector<int>* changed) {
    if (empty()) return 0;
    setPrints({});
    clearPieces();
    clearSkins(changed);
    std::vector<int> from((size_t)width_); // the column of the other ground at each of ours (outside: air)
    for (int c = 0; c < width_; ++c) from[(size_t)c] = other.empty() ? -1 : other.colOf(left + ((float)c + 0.5f) * pixelSize());
    int  count = 0;
    Area a{width_, height_, 0, 0};
    for (int chunk = 0; chunk < chunkCount(); ++chunk) {
        const int x0 = chunk % chunkCols() * kChunk, y0 = chunk / chunkCols() * kChunk;
        const int x1 = std::min(x0 + kChunk, width_), y1 = std::min(y0 + kChunk, height_);
        int       here = 0;
        for (int r = y0; r < y1; ++r) {
            const int row = other.empty() ? -1 : other.rowOf(top() - ((float)r + 0.5f) * pixelSize());
            uint64_t  bits = 0;
            for (int c = x0; c < x1; ++c) {
                const bool own = cell(c, r) != 0; // (of the map, whatever was dug or filled)
                const bool wanted = other.material(from[(size_t)c], row) > 0;
                if (own != wanted && (own || fillMaterial)) bits |= uint64_t{1} << (c % kChunk);
            }
            uint64_t& now = carvedRow(x0, r);
            uint64_t& cracks = crackedRow(x0, r);
            here += std::popcount(now ^ bits) + std::popcount(cracks);
            now = bits;
            cracks = 0;
        }
        if (!here) continue;
        count += here;
        ++revisions_[(size_t)chunk];
        if (changed && std::find(changed->begin(), changed->end(), chunk) == changed->end()) changed->push_back(chunk);
        a = {std::min(a.x0, x0), std::min(a.y0, y0), std::max(a.x1, x1), std::max(a.y1, y1)};
    }
    if (count) touch(a.x0, a.y0, a.x1, a.y1);
    return count;
}

bool PixelGround::carved() const {
    auto any = [](const std::vector<uint64_t>& v) { return std::any_of(v.begin(), v.end(), [](uint64_t w) { return w != 0; }); };
    if (std::ranges::any_of(skins_, [](const auto& chunk) { return chunk != nullptr; })) return true;
    return !prints_.empty() || !pieces_.empty() || !layers_.empty() || any(carved_) || any(cracked_);
}

std::span<const uint64_t> PixelGround::chunkBits(int chunk) const {
    if (chunk < 0 || chunk >= chunkCount()) return {};
    return {carved_.data() + (size_t)chunk * kChunk, (size_t)kChunk};
}

std::span<const uint64_t> PixelGround::chunkCracks(int chunk) const {
    if (chunk < 0 || chunk >= chunkCount()) return {};
    return {cracked_.data() + (size_t)chunk * kChunk, (size_t)kChunk};
}

uint32_t PixelGround::revision(int chunk) const {
    if (chunk >= chunkCount() && chunk - chunkCount() < (int)skinRevisions_.size()) return skinRevisions_[(size_t)(chunk - chunkCount())];
    return chunk >= 0 && chunk < chunkCount() ? revisions_[(size_t)chunk] : 0;
}

void PixelGround::setChunk(int chunk, std::span<const uint64_t> bits, std::span<const uint64_t> cracks, uint32_t revision) {
    if (chunk < 0 || chunk >= chunkCount() || bits.size() != (size_t)kChunk) return;
    std::copy(bits.begin(), bits.end(), carved_.begin() + (std::ptrdiff_t)chunk * kChunk);
    if (cracks.size() == (size_t)kChunk) std::copy(cracks.begin(), cracks.end(), cracked_.begin() + (std::ptrdiff_t)chunk * kChunk);
    else std::fill_n(cracked_.begin() + (std::ptrdiff_t)chunk * kChunk, kChunk, 0);
    revisions_[(size_t)chunk] = revision;
    const int x0 = chunk % chunkCols() * kChunk, y0 = chunk / chunkCols() * kChunk;
    touch(x0, y0, std::min(x0 + kChunk, width_), std::min(y0 + kChunk, height_));
}

void PixelGround::touch(int x0, int y0, int x1, int y1) {
    if (history_.size() == kHistory) history_.erase(history_.begin());
    history_.push_back({changes_, {x0, y0, x1, y1}});
    changes_ = ++gStates;
}

PixelGround::Area PixelGround::changedSince(uint64_t changes) const {
    if (changes == changes_) return {};
    Area a{width_, height_, 0, 0};
    for (auto c = history_.rbegin(); c != history_.rend(); ++c) { // (back to that state)
        a = {std::min(a.x0, c->area.x0), std::min(a.y0, c->area.y0), std::max(a.x1, c->area.x1),
             std::max(a.y1, c->area.y1)};
        if (c->before == changes) return a;
    }
    return {0, 0, width_, height_}; // (long ago, or another ground)
}

// ---------------------------------------------------------------------------
// File: three kinds of lines of the scene
//   ground LEFT BOTTOM WIDTH HEIGHT [DETAIL [DENSITY]]  (density: 8 or 16 pixels per m)
//   material FILE                     (material 1, 2, ...: a picture of the project that fills it)
//   materialtop FILE                  (of the material before: a picture that grows out of its surface)
//   materialhard                      (the material before cannot be dug)
//   materialhits N                    (blows the material before takes to be dug: 2 = cracked by the first)
//   groundrow COUNT MATERIAL ...      (one per row from the top: runs of pixels of one material, 0 = air;
//                                      a row may end early - the rest is air)
// ---------------------------------------------------------------------------
void PixelGround::write(std::ostream& out, bool pixels) const {
    if (empty()) return;
    out << "ground " << left << " " << bottom << " " << width_ << " " << mapHeight(); // (the map, whatever a match made of it)
    if (detail == 2 || density_ != kPixelsPerMeter) out << " " << detail;
    if (density_ != kPixelsPerMeter) out << " " << density_;
    out << "\n";
    if (fillMaterial) out << "groundfill " << fillMaterial << "\n";
    if (!brush_->mask.empty()) {
        const auto& b = *brush_;
        out << "groundbrush " << b.cols << " " << b.rows << " " << b.w << " " << b.h << " " << b.image << "\n";
        const int stride = b.cols * b.w;
        for (int y = 0; y < b.rows * b.h; ++y) {
            out << "brushrow ";
            for (int x = 0; x < stride; x += 4) {
                int bits = 0;
                for (int i = 0; i < 4 && x + i < stride; ++i)
                    bits |= b.mask[(size_t)(y * stride + x + i)] << (3 - i);
                out << "0123456789abcdef"[bits];
            }
            out << "\n";
        }
    }
    for (const Material& m : materials) {
        out << "material " << m.fill << "\n";
        if (!m.top.empty()) out << "materialtop " << m.top << "\n";
        if (m.hard) out << "materialhard\n";
        if (m.hits > 1) out << "materialhits " << m.hits << "\n";
    }
    for (int r = 0; pixels && r < mapHeight(); ++r) {
        out << "groundrow";
        const uint8_t* row = cells_->data() + (size_t)r * (size_t)width_;
        int end = width_;
        while (end > 0 && row[end - 1] == 0) --end; // (air at the end of a row is left out)
        for (int c = 0; c < end;) {
            int n = 1;
            while (c + n < end && row[c + n] == row[c]) ++n;
            out << " " << n << " " << (int)row[c];
            c += n;
        }
        out << "\n";
    }
}

bool PixelGround::readLine(std::string_view key, std::istream& rest) {
    if (key == "ground") {
        float l = 0, b = 0;
        int w = 0, h = 0;
        rest >> l >> b >> w >> h;
        int scale = 1;
        detail = (rest >> scale) && scale == 2 ? 2 : 1;
        int density = kPixelsPerMeter;
        density_ = (rest >> density) && density == 16 ? 16 : kPixelsPerMeter;
        fillMaterial = 0;
        brush_ = std::make_shared<Brush>();
        brushRow_ = 0;
        materials.clear();
        left = std::round(l * (float)pixelsPerMeter()) * pixelSize(); // (on whole pixels of the pictures)
        bottom = std::round(b * (float)pixelsPerMeter()) * pixelSize();
        resize(w, h);
        return true;
    }
    if (key == "groundbrush") {
        Brush b;
        if (rest >> b.cols >> b.rows >> b.w >> b.h && std::getline(rest >> std::ws, b.image) &&
            b.cols > 0 && b.rows > 0 && b.cols <= 255 / b.rows && b.w > 0 && b.h > 0 &&
            b.w <= kBrushSide / b.cols && b.h <= kBrushSide / b.rows) {
            b.mask.resize((size_t)(b.cols * b.rows * b.w * b.h));
            brush_ = std::make_shared<Brush>(std::move(b));
            brushRow_ = 0;
        }
        return true;
    }
    if (key == "brushrow") {
        const int stride = brush_->cols * brush_->w;
        if (brushRow_ >= brush_->rows * brush_->h) return true;
        if (brush_.use_count() != 1) brush_ = std::make_shared<Brush>(*brush_);
        const int start = brushRow_++ * stride;
        std::string hex;
        if (rest >> hex && hex.size() == (size_t)(stride + 3) / 4) {
            for (int i = 0; i < stride; ++i) {
                const auto n = std::string_view("0123456789abcdef").find(hex[(size_t)i / 4]);
                if (n != std::string_view::npos) brush_->mask[(size_t)(start + i)] = (n >> (3 - i % 4)) & 1;
            }
        }
        return true;
    }
    if (key == "groundfill") {
        int m = 0;
        if (rest >> m) fillMaterial = std::clamp(m, 0, kMaxMaterials);
        return true;
    }
    if (key == "material") {
        std::string file;
        std::getline(rest >> std::ws, file);
        if ((int)materials.size() < kMaxMaterials) materials.push_back({file, {}}); // (no picture: a plain colour)
        return true;
    }
    if (key == "materialhits") { // (blows the material before it takes)
        int hits = 1;
        rest >> hits;
        if (!materials.empty()) materials.back().hits = std::clamp(hits, 1, kMaxHits);
        return true;
    }
    if (key == "materialhard") { // (the material before it cannot be dug)
        if (!materials.empty()) materials.back().hard = true;
        return true;
    }
    if (key == "materialtop") { // (of the material before it)
        std::string file;
        std::getline(rest >> std::ws, file);
        if (!materials.empty()) materials.back().top = file;
        return true;
    }
    if (key == "groundrow") {
        if (readRow_ < height_) {
            int col = 0, count = 0, m = 0;
            while (col < width_ && rest >> count >> m)
                for (int i = 0; i < count && col < width_; ++i, ++col) set(col, readRow_, m);
            touch(0, readRow_, width_, readRow_ + 1);
            ++readRow_;
        }
        return true;
    }
    return false;
}
