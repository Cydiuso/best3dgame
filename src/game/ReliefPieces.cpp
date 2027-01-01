// Loose pieces of the ground as they are shown (see ReliefPieces.h)
#include "game/ReliefPieces.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "game/ReliefRock.h"

using namespace relief;

// ---------------------------------------------------------------------------------------------------------------------
// Where they are shown (times in ticks of the server, 60 a second)
// ---------------------------------------------------------------------------------------------------------------------
namespace {
constexpr double kResting = 15; // no other place for so long: it lay still
constexpr double kSpare = 2;    // what a message may be late
} // namespace

void PieceMotion::follow(const PixelGround& ground, uint32_t tick, float seconds) {
    if (ground.pieces().empty() && ground.layers().empty()) {
        if (!layers_.empty()) clear();
        return;
    }
    if (tick != tick_ || state_ != ground.pieceState() || layers_.empty()) {
        if (shownTick_ < 0) shownTick_ = (double)tick - apart_ - kSpare;
        const bool atRest = std::ranges::all_of(layers_, [&](const auto& l) { return l.second.samples.back().tick <= shownTick_; });
        bool begins = false;
        std::vector<uint32_t> there;
        auto add = [&](uint32_t number, float right, float down) {
            there.push_back(number);
            Layer& l = layers_[number];
            if (l.samples.empty()) l.first = l.now = {right, down};
            else {
                const Sample last = l.samples.back();
                if (last.place.right == right && last.place.down == down) return;
                const double since = (double)tick - last.tick;
                if (since > kResting) l.samples.push_back({(double)tick - apart_, last.place}), begins = true;
                else if (since <= 0) l.samples.pop_back();
                else apart_ = since > apart_ ? since : apart_ + (since - apart_) * 0.2;
            }
            l.samples.push_back({(double)tick, {right, down}});
            if (l.samples.size() > 12) l.samples.erase(l.samples.begin());
        };
        for (const GroundPiece& p : ground.pieces())
            for (const GroundLayer& l : p.layers)
                add(l.number, (float)l.dx + (float)p.right / GroundPiece::kUnits, (float)l.dy + (float)p.down / GroundPiece::kUnits);
        for (const GroundLayer& l : ground.layers()) add(l.number, (float)l.dx, (float)l.dy);
        // (one that is gone stays a while: its body may be shown until the ground without it is built)
        std::erase_if(layers_, [&](const auto& l) {
            return std::ranges::find(there, l.first) == there.end() && (double)tick - l.second.samples.back().tick > 300;
        });
        tick_ = tick, state_ = ground.pieceState();
        late_ = (double)tick - apart_ - kSpare - shownTick_;
        if (late_ > 30 || (atRest && begins && late_ > 0)) shownTick_ += std::exchange(late_, 0.0);
    }
    // The clock runs by itself; how far it was off at the last message it makes up gently (they take now longer, now
    // shorter to come)
    const double made = late_ * std::min(1.0, seconds * 6.0);
    shownTick_ = std::min(shownTick_ + seconds * 60.0 + made, (double)tick_); // (nothing moves: no messages)
    late_ -= made;
    for (auto& [number, l] : layers_) {
        const auto next = std::ranges::find_if(l.samples, [&](const Sample& s) { return s.tick >= shownTick_; });
        if (next == l.samples.end()) l.now = l.samples.back().place;
        else if (next == l.samples.begin()) l.now = next->place;
        else {
            const Sample& before = *(next - 1);
            const float   k = (float)((shownTick_ - before.tick) / (next->tick - before.tick));
            l.now = {before.place.right + (next->place.right - before.place.right) * k, before.place.down + (next->place.down - before.place.down) * k};
        }
        if (!l.drawn) l.behind = {l.first.right - l.now.right, l.first.down - l.now.down};
        else {
            const float far = std::hypot(l.behind.right, l.behind.down);
            const float less = far > 0 ? std::max(1 - std::max(seconds * 12.0f, seconds * 30.0f / far), 0.0f) : 0.0f;
            l.behind = {l.behind.right * less, l.behind.down * less};
        }
    }
}

PieceMotion::Place PieceMotion::at(uint32_t layer) const {
    const auto l = layers_.find(layer);
    return l == layers_.end() ? Place{} : Place{l->second.now.right + l->second.behind.right, l->second.now.down + l->second.behind.down};
}

PieceMotion::Place PieceMotion::draw(uint32_t layer) {
    if (const auto l = layers_.find(layer); l != layers_.end()) l->second.drawn = true;
    return at(layer);
}

bool PieceMotion::arrived(uint32_t layer) const {
    const auto l = layers_.find(layer);
    if (l == layers_.end()) return true;
    const Place& to = l->second.samples.back().place;
    const Place  is = at(layer);
    return std::abs(to.right - is.right) + std::abs(to.down - is.down) < 0.05f;
}

Vec3 PieceMotion::offset(const PixelGround& ground, const GroundPiece& piece) const {
    if (piece.layers.empty()) return {};
    const GroundLayer& l = piece.layers.front();
    if (const auto known = layers_.find(l.number); known == layers_.end() || !known->second.drawn) return {};
    const Place is = at(l.number);
    return {(is.right - (float)l.dx - (float)piece.right / GroundPiece::kUnits) * ground.pixelSize(),
            -(is.down - (float)l.dy - (float)piece.down / GroundPiece::kUnits) * ground.pixelSize(), 0};
}

// ---------------------------------------------------------------------------------------------------------------------
// What has to be built
// ---------------------------------------------------------------------------------------------------------------------
namespace {
GroundMask grown(const GroundMask& m, int by) { return GroundMask(m.x - by, m.y - by, m.width + 2 * by, m.height + 2 * by); }

// fn(word, column of its first pixel, row): makes the words of a mask
template <class F> void fill(GroundMask& m, F&& fn) {
    for (int r = 0; r < m.height; ++r)
        for (int k = 0; k < m.words; ++k) {
            uint64_t w = fn(m.x + k * 64, m.y + r);
            if (k == m.words - 1 && m.width % 64) w &= (uint64_t{1} << (m.width % 64)) - 1;
            m.bits[(size_t)r * (size_t)m.words + (size_t)k] = w;
        }
}

uint64_t wholeWord(const GroundRelief::Whole& whole, int width, int height, int col, int row) {
    if (row < 0 || row >= height) return 0;
    auto at = [&](int k) { return k < 0 || k * 64 >= width ? 0 : whole.rows[(size_t)(row / 64 * whole.chunkCols + k) * 64 + (size_t)(row % 64)]; };
    const int k = col >> 6, shift = col - k * 64;
    return shift ? at(k) >> shift | at(k + 1) << (64 - shift) : at(k);
}

uint64_t mixed(uint64_t h, uint64_t v) { return h = (h ^ v) * 1099511628211ull, h ^ h >> 31; }

// Takes the pixels a model stands for out of the rock. right, down: where the picture lies for the mask
void uncover(GroundMask& rock, const GroundStamp& s, const std::vector<uint8_t>& own, int right, int down) {
    const int wide = std::abs((int)s.width);
    for (int r = 0; r < s.height; ++r)
        for (int c = 0; c < wide; ++c) {
            const int x = s.x + c + right - rock.x, y = s.y + r + down - rock.y;
            if (x < 0 || y < 0 || x >= rock.width || y >= rock.height || !own[(size_t)r * (size_t)wide + (size_t)c]) continue;
            rock.bits[(size_t)y * (size_t)rock.words + (size_t)(x / 64)] &= ~(uint64_t{1} << (x % 64));
        }
}
} // namespace

std::vector<LooseTile> ReliefPieces::plan(const PixelGround& ground, const GroundRelief::Covers& covers, const GroundRelief::Covers& before,
                                          const GroundRelief::Whole* whole, bool pictures, int foot) {
    std::vector<LooseTile> out;
    const PixelGround::Rows rows(ground);
    const int reach = reachOf(ground.pixelSize());
    std::vector<uint32_t> there;

    // What came loose since last time was not torn out of the layer it was in
    for (const GroundPiece& p : ground.pieces()) {
        if (std::ranges::find(seen_, p.number) != seen_.end()) continue;
        for (const GroundLayer& l : settled_) {
            const auto torn = torn_.find(l.number);
            if (torn == torn_.end()) continue;
            GroundMask& left = torn->second.left;
            if (left.empty()) left = GroundMask(l.mask->x, l.mask->y, l.mask->width, l.mask->height);
            fill(left, [&](int c, int r) { return left.word(c, r) | (l.mask->word(c, r) & p.mask->word(c + l.dx, r + l.dy)); });
        }
    }
    // Of layer i of the ground: its pixels that lie on top, and those of them that are gone
    auto topOf = [&](const std::vector<GroundLayer>& layers, size_t i) {
        const GroundLayer& l = layers[i];
        GroundMask mine = *l.mask;
        fill(mine, [&](int c, int r) {
            uint64_t w = l.mask->word(c, r);
            for (size_t k = i + 1; k < layers.size() && w; ++k) w &= ~layers[k].word(c + l.dx, r + l.dy);
            return w;
        });
        return mine;
    };
    auto dugOf = [&](const GroundLayer& l, const GroundMask& mine) {
        GroundMask dug = mine;
        const auto torn = torn_.find(l.number);
        fill(dug, [&](int c, int r) {
            const uint64_t w = mine.word(c, r) & ~rows.word(c + l.dx, r + l.dy);
            return torn == torn_.end() ? w : w & ~torn->second.left.word(c, r);
        });
        return dug;
    };
    // What was torn away around a layer that has just come loose. One that breaks out of a layer takes the face it had there
    auto tornOf = [&](const GroundLayer& l) {
        const GroundMask& m = *l.mask;
        GroundMask torn = grown(m, reach);
        int first = m.x;
        while (first < m.x + m.width && !m.at(first, m.y)) ++first; // (its box is the smallest: there is one)
        for (size_t i = settled_.size(); i-- > 0;) {
            const GroundLayer& from = settled_[i];
            if (from.dx != l.dx || from.dy != l.dy || !from.mask->at(first, m.y)) continue;
            const GroundMask dug = dugOf(from, topOf(settled_, i));
            const auto known = torn_.find(from.number);
            fill(torn, [&](int c, int r) { return dug.word(c, r) | (known == torn_.end() ? 0 : known->second.around.word(c, r)); });
            return torn.trimmed();
        }
        if (whole)
            fill(torn, [&](int c, int r) {
                uint64_t w = wholeWord(*whole, ground.width(), ground.height(), c + l.dx, r + l.dy) & ~rows.word(c + l.dx, r + l.dy);
                for (const GroundPiece& o : ground.pieces())
                    if (w) w &= ~o.mask->word(c + l.dx, r + l.dy);
                return w;
            });
        return torn.trimmed();
    };

    // The tiles a layer has rock in, and what each of them sees
    auto tiles = [&](const GroundLayer& l, uint32_t piece, std::shared_ptr<const LooseTile::Masks> masks) {
        const GroundMask& m = masks->rock;
        const int beside = std::min(reach, kTile);
        auto down = [](int v) { return v >= 0 ? v / kTile : -((kTile - 1 - v) / kTile); };
        for (int row = down(m.y - beside); row <= down(m.y + m.height - 1 + beside); ++row)
            for (int col = down(m.x - beside); col <= down(m.x + m.width - 1 + beside); ++col) {
                uint64_t h = 1469598103934665603ull;
                bool     any = false;
                for (int r = row * kTile - reach; r < (row + 1) * kTile + reach; ++r)
                    for (int c = col * kTile - reach; c < (col + 1) * kTile + reach; c += 64) {
                        const int      n = (col + 1) * kTile + reach - c;
                        const uint64_t only = n < 64 ? (uint64_t{1} << n) - 1 : ~uint64_t{0};
                        const uint64_t rock = m.word(c, r) & only;
                        any |= rock != 0;
                        h = mixed(mixed(h, rock), masks->torn.word(c, r) & only);
                    }
                if (any) out.push_back({.layer = l.number, .col = col, .row = row, .piece = piece, .masks = masks, .wanted = h | 1});
            }
    };

    std::vector<Cover> kept;
    for (const GroundPiece& p : ground.pieces()) {
        // Its pictures: what of them is a model was found out when they were ground
        kept.reserve(kept.size() + p.prints.size() + covers_.size() + 1);
        for (size_t i = 0; pictures && i < p.prints.size(); ++i) {
            const GroundStamp& s = p.prints[i].stamp;
            const auto known = std::ranges::find_if(covers_, [&](const Cover& c) { return c.piece == p.number && c.stamp == s; });
            if (known != covers_.end()) kept.push_back(*known);
            else {
                Cover c{p.number, s, {}};
                if (const auto was = std::ranges::find(before, s, &GroundRelief::Cover::stamp); was != before.end()) c.own = was->own;
                else {
                    const int wide = std::abs((int)s.width);
                    c.own.resize((size_t)wide * s.height);
                    const int stands = ground.skin(s.x + wide / 2, s.y + s.height) ? 0 : foot;
                    for (int r = 0; r < s.height - stands; ++r)
                        for (int x = 0; x < wide; ++x)
                            c.own[(size_t)r * (size_t)wide + (size_t)x] = ground.brush().mask[(size_t)ground.brush().sample(s, x, r)] != 0;
                }
                kept.push_back(std::move(c));
            }
        }
        for (const GroundLayer& l : p.layers) {
            there.push_back(l.number);
            auto masks = std::make_shared<LooseTile::Masks>();
            masks->solid = *l.mask;
            masks->rock = *l.mask;
            for (const Cover& c : kept)
                if (c.piece == p.number) uncover(masks->rock, c.stamp, c.own, -l.dx, -l.dy);
            if (!torn_.contains(l.number)) torn_[l.number].around = tornOf(l);
            Torn& torn = torn_[l.number];
            torn.left = {};
            masks->torn = torn.around;
            tiles(l, p.number, std::move(masks));
        }
        if (p.layers.empty()) continue;
        auto solid = std::make_shared<LooseTile::Masks>();
        for (size_t i = 0; pictures && i < p.prints.size(); ++i) {
            if (solid->solid.empty()) solid->solid = *p.mask;
            const GroundStamp& s = p.prints[i].stamp;
            uint64_t h = 1469598103934665603ull;
            for (const uint64_t v : {(uint64_t)(uint16_t)s.x << 32 | (uint16_t)s.y, (uint64_t)(uint16_t)s.width << 32 | s.height, (uint64_t)s.frame}) h = mixed(h, v);
            out.push_back({.layer = p.layers[0].number, .right = -p.layers[0].dx, .down = -p.layers[0].dy, .print = (int)i, .piece = p.number,
                           .stamp = s, .masks = solid, .wanted = h | 1});
        }
    }
    for (size_t i = 0; i < ground.layers().size(); ++i) {
        const GroundLayer& l = ground.layers()[i];
        there.push_back(l.number);
        auto masks = std::make_shared<LooseTile::Masks>();
        torn_.try_emplace(l.number);
        // What is left of it and lies on top
        GroundMask mine = topOf(ground.layers(), i), dug = dugOf(l, mine);
        fill(mine, [&](int c, int r) { return mine.word(c, r) & rows.word(c + l.dx, r + l.dy); });
        masks->solid = masks->rock = mine;
        for (const GroundRelief::Cover& c : covers) uncover(masks->rock, c.stamp, c.own, -l.dx, -l.dy);
        const GroundMask& around = torn_[l.number].around;
        if (around.empty()) masks->torn = std::move(dug);
        else {
            masks->torn = grown(*l.mask, reach);
            fill(masks->torn, [&](int c, int r) { return around.word(c, r) | dug.word(c, r); });
        }
        tiles(l, 0, std::move(masks));
    }
    std::erase_if(torn_, [&](const auto& t) { return std::ranges::find(there, t.first) == there.end(); });
    // (those of pieces that have just ended are still asked for: ownOf)
    for (Cover& c : covers_)
        if (std::ranges::none_of(ground.pieces(), [&](const GroundPiece& p) { return p.number == c.piece; }) && kept.size() < 256) kept.push_back(std::move(c));
    covers_ = std::move(kept);
    settled_.assign(ground.layers().begin(), ground.layers().end());
    seen_.clear();
    for (const GroundPiece& p : ground.pieces()) seen_.push_back(p.number);
    return out;
}

const std::vector<uint8_t>* ReliefPieces::ownOf(const PixelGround& ground, const GroundStamp& stamp) const {
    for (const Cover& c : covers_)
        if (c.stamp.width == stamp.width && c.stamp.height == stamp.height && c.stamp.frame == stamp.frame &&
            std::ranges::none_of(ground.pieces(), [&](const GroundPiece& p) { return p.number == c.piece; })) return &c.own;
    return nullptr;
}
