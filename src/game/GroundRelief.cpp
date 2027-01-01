// The body of a ground of pixels in depth (see GroundRelief.h)
#include "game/GroundRelief.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_set>

#include "core/Log.h"
#include "game/ReliefPieces.h"
#include "game/ReliefRock.h"

using namespace relief;

namespace {

constexpr float kFoot = 0.75f;   // m: the foot of a printed picture is rock, so it stands on something
constexpr int   kMaking = 45;    // calls after a large part of the ground was added in which nothing counts as torn away
constexpr size_t kHanded = 8;     // pieces of a new body that go to the GPU per picture before it is shown
constexpr auto  kLookGap = std::chrono::milliseconds(500); // a script that changes the look all the time: this often

// Takes from the pixels of a picture those where rock was before it: in a column everything under solid ground that is not
// drawn by a picture, down to the next air. Rock stays rock once found, so a crater on top of it changes nothing.
// True if there were any
bool findRock(const PixelGround& g, const GroundRelief::Covers& covers, GroundRelief::Cover& p) {
    const int wide = std::abs((int)p.stamp.width);
    auto drawn = [&](int c, int r) { // by any picture with a model
        for (const GroundRelief::Cover& o : covers) {
            const int x = c - o.stamp.x, y = r - o.stamp.y;
            if (x >= 0 && y >= 0 && x < std::abs((int)o.stamp.width) && y < o.stamp.height &&
                g.brush().mask[(size_t)g.brush().sample(o.stamp, x, y)]) return true;
        }
        return false;
    };
    bool found = false;
    for (int c = 0; c < wide; ++c) {
        // (a ceiling that was built is no rock the picture was put into: a pillar reaches up to it)
        bool under = g.solid(p.stamp.x + c, p.stamp.y - 1) && !drawn(p.stamp.x + c, p.stamp.y - 1) && !g.skin(p.stamp.x + c, p.stamp.y - 1);
        for (int r = 0; r < p.stamp.height; ++r) {
            uint8_t& own = p.own[(size_t)r * (size_t)wide + (size_t)c];
            if (!g.solid(p.stamp.x + c, p.stamp.y + r)) under = false;
            else if (own) {
                if (under) own = 0, found = true;
            } else if (!under) under = !drawn(p.stamp.x + c, p.stamp.y + r) && !g.skin(p.stamp.x + c, p.stamp.y + r);
        }
    }
    return found;
}

// --- The model in the place of a printed picture: without the triangles whose ground was blown away ---

std::shared_ptr<const ReliefMesh> buildPrint(const Mask& m, const GroundStamp& p, const ModelData& model, const GroundRelief::Look& look) {
    auto mesh = std::make_shared<ReliefMesh>();
    const float high = (float)p.height * m.pixel, scale = look.modelHeight > 0 ? high / look.modelHeight : 1.0f;
    const float wide = (float)std::abs((int)p.width) * m.pixel, flip = p.width < 0 ? -1.0f : 1.0f;
    const Vec3  foot{m.left + (float)p.x * m.pixel + wide / 2, m.top - (float)(p.y + p.height) * m.pixel, 0};
    const int   near = std::max(1, (int)std::lround(0.28f / m.pixel));
    auto stands = [&](const Vec3& at) { // whether solid ground is left within 0.28 m
        const int c = (int)std::floor((at.x - m.left) / m.pixel), r = (int)std::floor((m.top - at.y) / m.pixel);
        for (int j = -near; j <= near; j += 2)
            for (int i = -near; i <= near; i += 2)
                if (i * i + j * j <= near * near && m.isSolid(c + i, r + j)) return true;
        return m.isSolid(c, r);
    };
    std::vector<uint32_t> moved(model.vertices.size(), UINT32_MAX);
    for (const ModelPart& part : model.parts) {
        const ReliefVertex::Kind kind = reliefKindOf(part.material);
        const bool leaf = kind == ReliefVertex::Foliage;
        for (uint32_t t = part.firstIndex; t + 2 < part.firstIndex + part.indexCount; t += 3) {
            Vec3 middle{};
            for (int q = 0; q < 3; ++q) middle = middle + model.vertices[model.indices[t + (uint32_t)q]].position * (1.0f / 3);
            if (!stands(foot + Vec3{middle.x * flip, middle.y, middle.z} * scale)) continue;
            for (int q = 0; q < 3; ++q) {
                // (mirrored: the corners the other way round, so its front stays the front)
                const uint32_t from = model.indices[t + (uint32_t)(flip < 0 ? 2 - q : q)];
                if (moved[from] == UINT32_MAX) {
                    const ModelVertex& v = model.vertices[from];
                    auto srgb = [](float c) { return unorm(c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1 / 2.4f) - 0.055f); };
                    const float red = v.color.x - 2 * std::floor(v.color.x * 0.5f);
                    const Vec3  at = foot + Vec3{v.position.x * flip, v.position.y, v.position.z} * scale;
                    moved[from] = (uint32_t)mesh->vertices.size();
                    mesh->vertices.push_back(vertexOf(at, {v.normal.x * flip, v.normal.y, v.normal.z}, leaf ? 0.5f : 0.0f,
                        (uint32_t)srgb(red) << 16 | (uint32_t)srgb(v.color.y) << 8 | srgb(v.color.z), kind == ReliefVertex::Image ? ReliefVertex::Gloss : kind,
                        1, 1, unit(hashOf((int)(at.x * 2), (int)(at.y * 2), (int)(at.z * 2)))));
                }
                mesh->indices.push_back(moved[from]);
            }
        }
    }
    mesh->casters = (uint32_t)mesh->indices.size();
    finish(*mesh);
    return mesh;
}

// Tiles of rock that are shown somewhere, by all that their shape follows from: where a piece comes loose or becomes ground
// again, most of its body is the same as before, and nothing is built, uploaded or strewn with plants for it
class SameTiles {
public:
    std::shared_ptr<const ReliefMesh> build(const Mask& m, const GroundRelief::Look& look, uint64_t looks, int col, int row) {
        uint64_t h = 1469598103934665603ull;
        const auto mix = [&](uint64_t v) { h = (h ^ v) * 1099511628211ull, h ^= h >> 31; };
        for (const uint64_t v : {looks, (uint64_t)(uint32_t)col << 32 | (uint32_t)row, (uint64_t)std::bit_cast<uint32_t>(m.left) << 32 | std::bit_cast<uint32_t>(m.top),
                                 (uint64_t)std::bit_cast<uint32_t>(m.pixel) << 32 | (uint64_t)m.width}) mix(v);
        for (const std::vector<uint8_t>* of : {&m.rock, &m.broken, &m.roofed, &m.landed}) {
            mix(of->size());
            for (size_t i = 0; i < of->size(); i += 64) {
                uint64_t bits = 0;
                for (size_t k = i; k < std::min(i + 64, of->size()); ++k) bits |= (uint64_t)((*of)[k] != 0) << (k - i);
                mix(bits);
            }
        }
        for (size_t i = 0; i + 8 <= m.skins.size(); i += 8) { // (a tile is a multiple of 8 pixels wide)
            uint64_t bytes = 0;
            std::memcpy(&bytes, m.skins.data() + i, 8);
            mix(bytes);
        }
        {
            const std::scoped_lock lock(mutex_);
            if (const auto known = tiles_.find(h); known != tiles_.end())
                if (auto same = known->second.lock()) return same;
        }
        auto made = buildTile(m, look, col, row);
        const std::scoped_lock lock(mutex_);
        if (tiles_.size() > 4096) std::erase_if(tiles_, [](const auto& t) { return t.second.expired(); });
        tiles_[h] = made;
        return made;
    }

private:
    std::mutex mutex_;
    std::unordered_map<uint64_t, std::weak_ptr<const ReliefMesh>> tiles_;
};

// What a tile of a loose piece is built from, as the builders of the ground want it
Mask looseMask(const LooseTile& t, float pixel, float left, float top, int c0, int r0, int width, int height) {
    Mask m;
    m.c0 = c0, m.r0 = r0, m.width = width, m.height = height, m.pixel = pixel, m.left = left, m.top = top;
    const auto bytes = [&](const GroundMask& from, std::vector<uint8_t>& to) {
        to.assign((size_t)width * (size_t)height, 0);
        bool any = false;
        for (int r = 0; r < height; ++r)
            for (int c = 0; c < width; c += 64)
                if (const uint64_t w = from.empty() ? 0 : from.word(c0 + c, r0 + r))
                    for (int k = 0; k < std::min(64, width - c); ++k) to[(size_t)r * (size_t)width + (size_t)(c + k)] = w >> k & 1, any |= w >> k & 1;
        return any;
    };
    bytes(t.masks->rock, m.rock);
    bytes(t.masks->solid, m.solid);
    if (!bytes(t.masks->torn, m.broken)) m.broken.clear();
    return m;
}

// Another number for other skins of the ground; of the wall behind, which no loose piece has, only where there is one
uint64_t skinState(const PixelGround& ground) {
    uint64_t h = 0;
    for (int i = 0; ground.skinned() && i < ground.chunkCount(); ++i)
        if (const auto chunk = ground.skinChunk(i))
            for (size_t k = 0; k < chunk->size(); k += 8) {
                uint64_t bytes = 0;
                std::memcpy(&bytes, chunk->data() + k, 8);
                const uint64_t behind = bytes & 0x7878787878787878ull; // (bits 3-6: 0 none, 15 a hole)
                const uint64_t is = (behind + 0x7878787878787878ull) & ~(behind + 0x0808080808080808ull) & 0x8080808080808080ull;
                h = (h ^ ((bytes & 0x8787878787878787ull) | is >> 4)) * 1099511628211ull, h ^= h >> 31;
            }
    return h;
}

} // namespace

// The bodies of what came loose, and what of the state of its pieces has been worked into the lists
struct GroundRelief::Loose {
    struct Body {
        LooseTile what;
        Tile      tile;
    };
    // Where pixels of the ground were as part of a piece: what is there now has not been added, only put back
    struct Known {
        std::shared_ptr<const GroundMask> mask;
        int right = 0, down = 0;
    };
    std::vector<Body>          bodies;
    std::vector<uint32_t>      state;   // the numbers of the pieces and layers
    std::vector<uint32_t>      taken;   // pieces whose pixels are out of solid_ and whole_
    std::vector<Known>         known;
    std::vector<uint64_t>      layered; // as Whole::rows: what lies elsewhere than in the map
    ReliefPieces               pieces;
    std::shared_ptr<SameTiles> same = std::make_shared<SameTiles>();
};

GroundRelief::GroundRelief() : loose_(std::make_unique<Loose>()) {}
GroundRelief::~GroundRelief() = default;

template <class F> void GroundRelief::everyTile(F&& fn) {
    for (std::vector<Tile>* list : {&tiles_, &prints_})
        for (Tile& t : *list) fn(t);
    for (Loose::Body& b : loose_->bodies) fn(b.tile);
}

void GroundRelief::leave(Tile& t) {
    if (t.job.valid()) left_.push_back(std::move(t.job));
}

void GroundRelief::clear() {
    everyTile([](Tile& t) {
        if (t.job.valid()) t.job.wait();
    });
    left_.clear(); // (waits for them)
    tiles_.clear(), prints_.clear(), looseShown_.clear();
    *loose_ = {};
    arriving_ = false;
    meshes_.clear();
    stamps_.clear();
    whole_.reset(), held_.clear(), solid_.clear(), skins_.clear(), making_ = 0;
    covers_ = std::make_shared<const Covers>();
    snapshot_.reset();
    models_.clear();
    changes_ = 0, width_ = height_ = 0;
    pending_ = false;
    whole_wanted_ = shownWhole_ = handing_ = replacing_ = false;
    turnover_ = parts_ = 0;
    coming_.clear();
}

float GroundRelief::progress() const {
    if (shownWhole_ && !replacing_) return 1;
    size_t left = 0, pieces = 0;
    const_cast<GroundRelief*>(this)->everyTile([&](const Tile& t) {
        left += t.awaited && (t.job.valid() || t.shown != t.wanted);
        pieces += t.mesh && !t.mesh->indices.empty();
    });
    const float built = parts_ > 0 ? 1 - std::min(1.0f, (float)left / (float)parts_) : 0.0f;
    // (the handing over takes some pictures, about a tenth of it all)
    const float handed = handing_ ? (float)std::min(coming_.size(), pieces) / (float)std::max(pieces, (size_t)1) : 0.0f;
    return 0.9f * built + 0.1f * handed;
}

bool GroundRelief::planLoose(const PixelGround& ground, const Covers& before) {
    Loose& l = *loose_;
    std::vector<uint32_t> state;
    for (const GroundPiece& p : ground.pieces()) state.push_back(p.number);
    state.push_back(0);
    for (const GroundLayer& layer : ground.layers()) state.push_back(layer.number);
    const bool other = state != l.state && (state.size() > 1 || l.state.size() > 1);
    l.state = std::move(state);
    std::vector<LooseTile> plan = l.pieces.plan(ground, *covers_, before, whole_.get(), !look_.models.empty(), (int)std::lround(kFoot * (float)ground.pixelsPerMeter()));
    std::vector<Loose::Body> next;
    next.reserve(plan.size());
    size_t from = 0;
    const uint64_t skins = plan.empty() ? 0 : skinState(ground);
    for (LooseTile& t : plan) {
        Loose::Body b;
        // (in the same order as last time, most of them)
        for (size_t k = 0; k < l.bodies.size(); ++k)
            if (Loose::Body& old = l.bodies[(from + k) % l.bodies.size()]; old.what.masks && old.what.same(t)) {
                b.tile = std::move(old.tile);
                old.what.masks.reset();
                from = from + k + 1;
                break;
            }
        b.tile.wanted = (t.wanted ^ lookCount_ * 1099511628211ull ^ skins) | 1;
        b.what = std::move(t);
        next.push_back(std::move(b));
    }
    for (Loose::Body& old : l.bodies)
        if (old.what.masks) leave(old.tile), changed_ = true;
    l.bodies = std::move(next);
    l.known.clear();
    for (const GroundPiece& p : ground.pieces()) l.known.push_back({p.mask});
    for (const GroundLayer& layer : ground.layers()) l.known.push_back({layer.mask, layer.dx, layer.dy});
    return other;
}

bool GroundRelief::remember(const PixelGround& ground, const std::vector<uint64_t>& held, const std::vector<uint64_t>& base) {
    constexpr int kChunk = PixelGround::kChunk;
    const bool fresh = !whole_ || held_.size() != held.size();
    auto next = std::make_shared<Whole>();
    next->chunkCols = ground.chunkCols();
    if (fresh) solid_.assign(held.size() * kChunk, 0);
    // What came loose has not been torn away: the rock beside it keeps its face
    std::shared_ptr<Whole> less;
    Loose& loose = *loose_;
    for (const GroundPiece& p : ground.pieces()) {
        if (fresh || std::ranges::find(loose.taken, p.number) != loose.taken.end()) continue;
        if (!less) less = std::make_shared<Whole>(*whole_);
        const GroundMask& m = *p.mask;
        for (int r = std::max(m.y, 0); r < std::min(m.y + m.height, ground.height()); ++r)
            for (int k = std::max(m.x, 0) / kChunk; k <= (std::min(m.x + m.width, ground.width()) - 1) / kChunk; ++k) {
                const uint64_t w = m.word(k * kChunk, r);
                const size_t   i = (size_t)(r / kChunk * ground.chunkCols() + k) * kChunk + (size_t)(r % kChunk);
                solid_[i] &= ~w, less->rows[i] &= ~w;
            }
    }
    if (less) whole_ = std::move(less);
    loose.taken.clear();
    for (const GroundPiece& p : ground.pieces()) loose.taken.push_back(p.number);
    int added = 0;
    size_t gone = 0, solid = 0;
    for (size_t i = 0; i < held.size(); ++i) {
        if (!fresh && held[i] == held_[i]) continue;
        const int c0 = (int)i % ground.chunkCols() * kChunk, r0 = (int)i / ground.chunkCols() * kChunk;
        for (int r = 0; r < kChunk; ++r) {
            const uint64_t bits = base[i * kChunk + (size_t)r];
            uint64_t& row = solid_[i * kChunk + (size_t)r];
            uint64_t  more = bits & ~row;
            for (size_t k = 0; k < loose.known.size() && more; ++k)
                more &= ~loose.known[k].mask->word(c0 - loose.known[k].right, r0 + r - loose.known[k].down);
            added += std::popcount(more);
            gone += std::popcount(row & ~bits);
            row = bits;
        }
    }
    held_ = held;
    if (making_ == 0) turnover_ = 0;
    turnover_ += (size_t)added + gone;
    for (const uint64_t row : solid_) solid += (size_t)std::popcount(row);
    const bool large = (float)added * ground.pixelSize() * ground.pixelSize() > 8;
    // An island is made of many large pieces, which may come over several pictures; what players build is small
    if (large) making_ = kMaking, whole_wanted_ = true;
    // (more than a third of what there is: no explosion does that)
    const bool replaced = !fresh && !replacing_ && turnover_ > std::max(solid, (size_t)1) / 3 && shows();
    if (replaced) replacing_ = whole_wanted_ = true;
    next->rows = solid_;
    if (!fresh && making_ == 0)
        for (size_t i = 0; i < solid_.size(); ++i) next->rows[i] |= whole_->rows[i];
    whole_ = std::move(next);
    return large || replaced; // (a ground that mostly loses rock is built as a whole too)
}

const std::vector<std::shared_ptr<const ReliefMesh>>& GroundRelief::update(const PixelGround& ground, const Look& look,
                                                                          const ModelSource& models, bool wait, bool background,
                                                                          const PieceMotion* motion) {
    if (ground.empty()) {
        clear();
        return meshes_;
    }
    const auto began = std::chrono::steady_clock::now();
    // A ground of another size: nothing of the old body fits
    const bool fresh = width_ != ground.width() || height_ != ground.height();
    bool relook = false;
    if (fresh) {
        // (a map of another size: the old body is shown until the new one is built - but never in a picture of a test run)
        std::vector<std::shared_ptr<const ReliefMesh>> old = wait ? decltype(meshes_){} : std::move(meshes_);
        clear();
        meshes_ = std::move(old);
        replacing_ = shows();
        look_ = look, width_ = ground.width(), height_ = ground.height(), lookTaken_ = began;
        tiles_.resize((size_t)((width_ + kTile - 1) / kTile) * (size_t)((height_ + kTile - 1) / kTile));
        whole_wanted_ = true;
        firstAsked_ = began;
    } else if (!(look == look_) && (wait || (!pending_ && began - lookTaken_ >= kLookGap))) {
        // Another look (a script may change it in every picture): the old body stays until the new one is done, and
        // that one is finished before the next is begun
        if (look.models != look_.models || look.modelHeight != look_.modelHeight || look.built != look_.built) {
            for (Tile& t : prints_) leave(t);
            prints_.clear(), stamps_.clear(), models_.clear();
            covers_ = std::make_shared<const Covers>();
        }
        look_ = look, lookTaken_ = began, ++lookCount_;
        relook = whole_wanted_ = true;
    }
    const int across = (width_ + kTile - 1) / kTile, down = (height_ + kTile - 1) / kTile;
    auto modelOf = [&](const GroundStamp& p) -> std::shared_ptr<const ModelData> { // null: there is none
        if (look_.models.empty()) return nullptr;
        std::string file = look_.models;
        if (const size_t mark = file.find('#'); mark != std::string::npos) file.replace(mark, 1, std::to_string(p.frame));
        const auto known = models_.find(file);
        if (known != models_.end()) return known->second;
        ModelData model = models(file);
        return models_[file] = model.indices.empty() ? nullptr : std::make_shared<const ModelData>(std::move(model));
    };

    making_ = std::max(making_ - 1, 0);
    bool begun = fresh || relook; // a build of the whole begins with this call
    if (fresh || relook || changes_ != ground.changes()) {
        changes_ = ground.changes();
        pending_ = true;
        snapshot_.reset();
        // What the chunks hold, not their revisions: those begin anew with every ground
        // held: where it was in the map; there: wherever it is
        constexpr int kChunk = PixelGround::kChunk;
        std::vector<uint64_t> held((size_t)ground.chunkCount(), 1469598103934665603ull), there = held;
        std::vector<uint64_t> base(held.size() * kChunk);
        for (const GroundLayer& l : ground.layers()) {
            const GroundMask& m = *l.mask;
            for (int r = std::max(m.y + l.dy, 0); r < std::min(m.y + l.dy + m.height, height_); ++r)
                for (int k = std::max(m.x + l.dx, 0) / kChunk; k <= (std::min(m.x + l.dx + m.width, width_) - 1) / kChunk; ++k)
                    base[(size_t)(r / kChunk * ground.chunkCols() + k) * kChunk + (size_t)(r % kChunk)] |= m.word(k * kChunk - l.dx, r - l.dy);
        }
        const PixelGround::Rows rows(ground);
        for (size_t i = 0; i < held.size(); ++i)
            for (int r = 0; r < kChunk; ++r) {
                const int      line = (int)i / ground.chunkCols() * kChunk + r;
                const uint64_t row = line < height_ ? rows.aligned((int)i % ground.chunkCols(), line) : 0;
                uint64_t&      own = base[i * kChunk + (size_t)r];
                own = row & ~own;
                there[i] = (there[i] ^ row ^ row >> 29) * 1099511628211ull, held[i] = (held[i] ^ own ^ own >> 29) * 1099511628211ull;
            }
        begun |= remember(ground, held, base);
        if (ground.skinned()) { // (the chunks are kept: one that is the same has the same numbers in it)
            skins_.resize(held.size());
            for (size_t i = 0; i < held.size(); ++i) {
                auto chunk = ground.skinChunk((int)i);
                if (chunk != skins_[i].first) {
                    uint64_t h = 0;
                    for (size_t k = 0; chunk && k < chunk->size(); k += 8) {
                        uint64_t bytes = 0;
                        std::memcpy(&bytes, chunk->data() + k, 8);
                        h = (h ^ bytes) * 1099511628211ull, h ^= h >> 31;
                    }
                    skins_[i] = {std::move(chunk), h};
                }
                held[i] = (held[i] ^ skins_[i].second) * 1099511628211ull;
                if (skins_[i].first) held[i] = (held[i] ^ there[i]) * 1099511628211ull; // (a piece that came to rest there keeps daylight out)
            }
        } else skins_.clear();
        for (size_t i = 0; i < held.size(); ++i) // (what was torn away shows in the rock beside it)
            for (int r = 0; r < PixelGround::kChunk; ++r) held[i] = (held[i] ^ whole_->rows[i * PixelGround::kChunk + (size_t)r]) * 1099511628211ull;
        // (only what a tile or picture sees of the chunks around it counts)
        auto stateOf = [&](const std::vector<uint64_t>& held, int c0, int r0, int c1, int r1) {
            uint64_t h = 1469598103934665603ull ^ lookCount_ * 1099511628211ull;
            auto add = [&](uint64_t v) { h = (h ^ v) * 1099511628211ull, h ^= h >> 31; };
            for (int r = std::max(r0, 0) / PixelGround::kChunk; r <= std::min(r1, height_ - 1) / PixelGround::kChunk; ++r)
                for (int c = std::max(c0, 0) / PixelGround::kChunk; c <= std::min(c1, width_ - 1) / PixelGround::kChunk; ++c)
                    add(held[(size_t)(r * ground.chunkCols() + c)]);
            for (const Cover& p : *covers_)
                if (p.stamp.x <= c1 && p.stamp.x + std::abs((int)p.stamp.width) >= c0 && p.stamp.y <= r1 && p.stamp.y + p.stamp.height >= r0) {
                    add((uint64_t)(uint16_t)p.stamp.x << 48 | (uint64_t)(uint16_t)p.stamp.y << 32 | (uint64_t)(uint16_t)p.stamp.width << 16 | p.stamp.frame);
                    add(p.version);
                }
            return h | 1;
        };
        // (what stands on a floor that was built needs no rock under it)
        const auto onFloor = [&](const GroundStamp& p) { return ground.skin(p.x + std::abs((int)p.width) / 2, p.y + p.height) != 0; };
        const auto shownRows = [&](Cover& c, int first, int end) { // what its picture shows there belongs to the model
            const int wide = std::abs((int)c.stamp.width);
            for (int r = std::max(first, 0); r < end; ++r)
                for (int x = 0; x < wide; ++x)
                    c.own[(size_t)r * (size_t)wide + (size_t)x] = ground.brush().mask[(size_t)ground.brush().sample(c.stamp, x, r)] != 0;
        };
        const std::shared_ptr<const Covers> before = covers_;
        if (!look_.models.empty() && !ground.brush().mask.empty()) {
            if (stamps_ != ground.prints()) {
                // The pictures printed before stay as they are: one that is added during a match (something is built), or
                // goes with a loose piece, must not make the others vanish until they are done again
                const std::vector<GroundStamp> old = std::exchange(stamps_, {ground.prints().begin(), ground.prints().end()});
                std::vector<Tile> tiles = std::exchange(prints_, {});
                std::vector<bool> used(old.size());
                auto covers = std::make_shared<Covers>();
                const int foot = (int)std::lround(kFoot * (float)ground.pixelsPerMeter());
                for (size_t i = 0, next = 0; i < stamps_.size(); ++i) {
                    const GroundStamp& p = stamps_[i];
                    size_t was = next; // (they keep their order)
                    while (was < old.size() && (used[was] || !(old[was] == p))) ++was;
                    if (was < old.size()) used[was] = true, next = was + 1, prints_.push_back(std::move(tiles[was]));
                    else prints_.emplace_back().awaited = whole_wanted_;
                    if (!modelOf(p)) continue; // (without a model it is rock like the rest)
                    if (const auto known = std::ranges::find(*covers_, p, &Cover::stamp); was < old.size() && known != covers_->end()) {
                        covers->push_back(*known);
                        continue;
                    }
                    const int wide = std::abs((int)p.width);
                    Cover cover{.stamp = p, .own = std::vector<uint8_t>((size_t)wide * p.height)};
                    if (const std::vector<uint8_t>* own = loose_->pieces.ownOf(ground, p)) {
                        cover.own = *own; // (it came down with a piece)
                        covers->push_back(std::move(cover));
                        arriving_ = motion != nullptr;
                        continue;
                    }
                    cover.foot = onFloor(p) ? 0 : foot;
                    shownRows(cover, 0, p.height - cover.foot);
                    covers->push_back(std::move(cover));
                }
                covers_ = std::move(covers);
                for (Tile& t : tiles) leave(t); // (moved ones have none)
                changed_ = true;
            }
            std::shared_ptr<Covers> next;
            for (size_t i = 0; i < covers_->size(); ++i) {
                const GroundStamp& p = (*covers_)[i].stamp;
                const uint64_t     state = stateOf(there, p.x, p.y, p.x + std::abs((int)p.width), p.y + p.height);
                if ((*covers_)[i].seen == state) continue;
                if (!next) next = std::make_shared<Covers>(*covers_); // (the builders may still read the old one)
                // (who joins gets the pictures before the skins: the floor is known only now)
                if (Cover& c = (*next)[i]; c.foot > 0 && onFloor(p)) shownRows(c, p.height - std::exchange(c.foot, 0), p.height), ++c.version;
                // (rock over a tree was there before the tree; over what is built it may have come down later, and it
                // must not turn a post into rock)
                if (!(look_.built > 0 && p.frame >= look_.built)) (*next)[i].version += findRock(ground, *next, (*next)[i]);
                (*next)[i].seen = state;
            }
            if (next) covers_ = std::move(next);
            for (size_t i = 0; i < stamps_.size(); ++i) {
                const GroundStamp& p = stamps_[i];
                prints_[i].wanted = stateOf(there, p.x, p.y, p.x + std::abs((int)p.width), p.y + p.height);
            }
        }
        const int reach = reachOf(ground.pixelSize());
        for (int r = 0; r < down; ++r)
            for (int c = 0; c < across; ++c)
                tiles_[(size_t)(r * across + c)].wanted = stateOf(held, c * kTile - reach, r * kTile - reach, (c + 1) * kTile + reach, (r + 1) * kTile + reach);
        // The ground without a piece and the piece are shown in the same picture, however long each of them takes
        if (planLoose(ground, *before) && shows()) begun = whole_wanted_ = true;
        // What the whole waits for is fixed here: a ground that is edited all the time would never be done otherwise
        if (begun) {
            parts_ = 0;
            everyTile([&](Tile& t) { t.awaited = t.shown != t.wanted, t.outdated = t.job.valid(), parts_ += t.awaited; });
        }
    }
    if (begun && whole_wanted_) handing_ = false, coming_.clear(), wholeAsked_ = began; // (what was on its way is outdated)
    const auto dropLeft = [&] { std::erase_if(left_, [](auto& job) { return job.wait_for(std::chrono::seconds(0)) == std::future_status::ready; }); };
    dropLeft();
    if (!pending_ && !handing_ && !whole_wanted_ && !changed_) {
        replacing_ = false;
        return meshes_;
    }

    // Take what is done, start what is missing
    const bool   all = wait || (!shows() && !background);
    // (during a match half of the cores stay free: the frame, the sea and the own server must not wait for their turn)
    const size_t cores = std::max(2u, threads ? threads : std::thread::hardware_concurrency());
    const size_t limit = all || !shownWhole_ ? cores - 1 : cores / 2;
    do {
        size_t running = left_.size();
        everyTile([&](const Tile& t) { running += t.job.valid(); });
        pending_ = false;
        auto pass = [&](size_t count, auto&& tileOf, auto&& build) {
            for (size_t i = 0; i < count; ++i) {
                Tile& t = tileOf(i);
                if (t.job.valid() && (all && running >= limit ? (t.job.wait(), true) : t.job.wait_for(std::chrono::seconds(0)) == std::future_status::ready)) {
                    t.mesh = t.job.get();
                    t.shown = t.building;
                    if (!std::exchange(t.outdated, false)) t.awaited = false;
                    changed_ = true;
                    --running;
                }
                if (!t.job.valid() && t.shown != t.wanted && running < limit) {
                    if (!snapshot_) snapshot_ = std::make_shared<const PixelGround>(ground); // (it may be dug meanwhile)
                    t.building = t.wanted;
                    t.job = std::async(std::launch::async, build(i));
                    ++running;
                }
                pending_ |= t.job.valid() || t.shown != t.wanted;
            }
        };
        pass(tiles_.size(), [&](size_t i) -> Tile& { return tiles_[i]; }, [&](size_t i) {
            return [ground = snapshot_, covers = covers_, whole = whole_, look = look_, c = (int)i % across, r = (int)i / across,
                    same = loose_->same, looks = lookCount_] {
                const int reach = reachOf(ground->pixelSize());
                return same->build(Mask(*ground, *covers, whole.get(), c * kTile - reach, r * kTile - reach, kTile + 2 * reach, kTile + 2 * reach),
                                   look, looks, c, r);
            };
        });
        pass(loose_->bodies.size(), [&](size_t i) -> Tile& { return loose_->bodies[i].tile; }, [&](size_t i) {
            const LooseTile& t = loose_->bodies[i].what;
            return [t, look = look_, model = t.print >= 0 ? modelOf(t.stamp) : nullptr, same = loose_->same, looks = lookCount_,
                    pixel = ground.pixelSize(), left = ground.left, top = ground.top(), ground = snapshot_]() -> std::shared_ptr<const ReliefMesh> {
                const auto mask = [&](int c, int r, int w, int h, int reach) {
                    Mask m = looseMask(t, pixel, left, top, c - reach, r - reach, w + 2 * reach, h + 2 * reach);
                    m.readSkins(*ground, 0x87); // (the skin of the place it comes from, without the wall behind that)
                    m.markTorn();
                    return m;
                };
                if (t.print < 0) return same->build(mask(t.col * kTile, t.row * kTile, kTile, kTile, reachOf(pixel)), look, looks, t.col, t.row);
                if (!model) return std::make_shared<const ReliefMesh>();
                return buildPrint(mask(t.stamp.x, t.stamp.y, std::abs((int)t.stamp.width), t.stamp.height, (int)std::ceil(3 / pixel)), t.stamp, *model, look);
            };
        });
        pass(prints_.size(), [&](size_t i) -> Tile& { return prints_[i]; }, [&](size_t i) {
            return [ground = snapshot_, covers = covers_, look = look_, model = modelOf(stamps_[i]), p = stamps_[i]] {
                if (!model) return std::make_shared<const ReliefMesh>();
                const int reach = (int)std::ceil(3 / ground->pixelSize()); // (a model may stand out over its picture)
                return buildPrint(Mask(*ground, *covers, nullptr, p.x - reach, p.y - reach, std::abs((int)p.width) + 2 * reach, p.height + 2 * reach),
                                  p, *model, look);
            };
        });
        if (all && pending_) {
            bool waited = false;
            everyTile([&](Tile& t) {
                if (!waited && t.job.valid()) t.job.wait(), waited = true;
            });
            // (jobs nobody waits for any more may take up every thread there is: the next one starts when one of them ends)
            if (!waited && !left_.empty()) left_.front().wait();
            dropLeft();
        }
    } while (all && pending_);
    if (!pending_) snapshot_.reset();
    bool done = true;
    everyTile([&](const Tile& t) { done &= !t.awaited || (!t.job.valid() && t.shown == t.wanted); });
    done = !pending_ || (whole_wanted_ && done);
    if (done && arriving_) {
        arriving_ = motion && std::ranges::any_of(ground.layers(), [&](const GroundLayer& l) { return !motion->arrived(l.number); });
        done = !arriving_;
    }
    const bool first = !shownWhole_ && done;
    if (done && whole_wanted_) {
        whole_wanted_ = false, handing_ = !all && shows();
        if (!first && parts_ > 32) logInfo("Ground in depth: built anew in {:.0f} ms", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - wholeAsked_).count());
    }
    if (handing_ || (changed_ && !whole_wanted_)) {
        std::vector<std::shared_ptr<const ReliefMesh>> pieces, fresh;
        for (const std::vector<Tile>* list : {&tiles_, &prints_})
            for (const Tile& t : *list)
                if (t.mesh && !t.mesh->indices.empty()) pieces.push_back(t.mesh);
        std::vector<ReliefLoose> moved;
        for (const Loose::Body& b : loose_->bodies)
            if (b.tile.mesh && !b.tile.mesh->indices.empty()) moved.push_back({b.tile.mesh, b.what.layer, (float)b.what.right, (float)b.what.down});
        if (handing_) { // (what is shown already is on the GPU)
            std::unordered_set<uint64_t> shown;
            for (const auto& mesh : meshes_) shown.insert(mesh->number);
            for (const ReliefLoose& l : looseShown_) shown.insert(l.mesh->number);
            for (const auto& mesh : pieces)
                if (!shown.contains(mesh->number)) fresh.push_back(mesh);
            for (const ReliefLoose& l : moved)
                if (!shown.contains(l.mesh->number)) fresh.push_back(l.mesh);
            handing_ = !all && coming_.size() < fresh.size();
        }
        if (handing_) coming_.assign(fresh.begin(), fresh.begin() + (std::ptrdiff_t)std::min(coming_.size() + kHanded, fresh.size()));
        else {
            changed_ = false;
            coming_.clear();
            meshes_ = std::move(pieces);
            looseShown_ = std::move(moved);
            replacing_ = false;
        }
    }
    if (!pending_ && !handing_ && !changed_) replacing_ = false;
    shownWhole_ |= first;
    if (first) {
        size_t rock = 0, grown = 0, printed = 0; // triangles
        for (const Tile& t : tiles_)
            if (t.mesh) rock += t.mesh->casters / 3, grown += (t.mesh->indices.size() - t.mesh->casters) / 3;
        for (const Tile& t : prints_)
            if (t.mesh) printed += t.mesh->indices.size() / 3;
        logInfo("Ground in depth: {} pieces, triangles: rock {}, growth {}, models {}, built in {:.0f} ms", meshes_.size(), rock, grown, printed,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - firstAsked_).count());
    }
    return meshes_;
}
