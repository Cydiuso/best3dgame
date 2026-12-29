// The body of a ground of pixels in depth (see GroundRelief.h)
#include "game/GroundRelief.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <optional>
#include <thread>

#include "core/Log.h"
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
        bool under = g.solid(p.stamp.x + c, p.stamp.y - 1) && !drawn(p.stamp.x + c, p.stamp.y - 1);
        for (int r = 0; r < p.stamp.height; ++r) {
            uint8_t& own = p.own[(size_t)r * (size_t)wide + (size_t)c];
            if (!g.solid(p.stamp.x + c, p.stamp.y + r)) under = false;
            else if (own) {
                if (under) own = 0, found = true;
            } else if (!under) under = !drawn(p.stamp.x + c, p.stamp.y + r);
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

} // namespace

void GroundRelief::clear() {
    for (std::vector<Tile>* list : {&tiles_, &prints_}) {
        for (Tile& t : *list)
            if (t.job.valid()) t.job.wait();
        list->clear();
    }
    meshes_.clear();
    stamps_.clear();
    whole_.reset(), held_.clear(), solid_.clear(), making_ = 0;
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
    for (const std::vector<Tile>* list : {&tiles_, &prints_})
        for (const Tile& t : *list) {
            left += t.awaited && (t.job.valid() || t.shown != t.wanted);
            pieces += t.mesh && !t.mesh->indices.empty();
        }
    const float built = parts_ > 0 ? 1 - std::min(1.0f, (float)left / (float)parts_) : 0.0f;
    // (the handing over takes some pictures, about a tenth of it all)
    const float handed = handing_ ? (float)std::min(coming_.size(), pieces) / (float)std::max(pieces, (size_t)1) : 0.0f;
    return 0.9f * built + 0.1f * handed;
}

bool GroundRelief::remember(const PixelGround& ground, const std::vector<uint64_t>& held) {
    constexpr int kChunk = PixelGround::kChunk;
    const bool fresh = !whole_ || held_.size() != held.size();
    auto next = std::make_shared<Whole>();
    next->chunkCols = ground.chunkCols();
    if (fresh) solid_.assign(held.size() * kChunk, 0);
    int added = 0;
    size_t gone = 0, solid = 0;
    for (size_t i = 0; i < held.size(); ++i) {
        if (!fresh && held[i] == held_[i]) continue;
        const int c0 = (int)i % ground.chunkCols() * kChunk, r0 = (int)i / ground.chunkCols() * kChunk;
        for (int r = 0; r < kChunk; ++r) {
            uint64_t bits = 0;
            for (int c = 0; c < kChunk; ++c) bits |= (uint64_t)ground.solid(c0 + c, r0 + r) << c;
            uint64_t& row = solid_[i * kChunk + (size_t)r];
            added += std::popcount(bits & ~row);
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
    const bool replaced = !fresh && !replacing_ && turnover_ > std::max(solid, (size_t)1) / 3 && !meshes_.empty();
    if (replaced) replacing_ = whole_wanted_ = true;
    next->rows = solid_;
    if (!fresh && making_ == 0)
        for (size_t i = 0; i < solid_.size(); ++i) next->rows[i] |= whole_->rows[i];
    whole_ = std::move(next);
    return large || replaced; // (a ground that mostly loses rock is built as a whole too)
}

const std::vector<std::shared_ptr<const ReliefMesh>>& GroundRelief::update(const PixelGround& ground, const Look& look,
                                                                          const ModelSource& models, bool wait, bool background) {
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
        replacing_ = !meshes_.empty();
        look_ = look, width_ = ground.width(), height_ = ground.height(), lookTaken_ = began;
        tiles_.resize((size_t)((width_ + kTile - 1) / kTile) * (size_t)((height_ + kTile - 1) / kTile));
        whole_wanted_ = true;
        firstAsked_ = began;
    } else if (!(look == look_) && (wait || (!pending_ && began - lookTaken_ >= kLookGap))) {
        // Another look (a script may change it in every picture): the old body stays until the new one is done, and
        // that one is finished before the next is begun
        if (look.models != look_.models || look.modelHeight != look_.modelHeight) {
            for (Tile& t : prints_)
                if (t.job.valid()) t.job.wait();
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
        std::vector<uint64_t> held((size_t)ground.chunkCount(), 1469598103934665603ull);
        for (size_t i = 0; i < held.size(); ++i)
            for (const uint64_t row : ground.chunkBits((int)i)) held[i] = (held[i] ^ row ^ row >> 29) * 1099511628211ull;
        begun |= remember(ground, held);
        for (size_t i = 0; i < held.size(); ++i) // (what was torn away shows in the rock beside it)
            for (int r = 0; r < PixelGround::kChunk; ++r) held[i] = (held[i] ^ whole_->rows[i * PixelGround::kChunk + (size_t)r]) * 1099511628211ull;
        // (only what a tile or picture sees of the chunks around it counts)
        auto stateOf = [&](int c0, int r0, int c1, int r1) {
            uint64_t h = 1469598103934665603ull ^ lookCount_ * 1099511628211ull;
            auto add = [&](uint64_t v) { h = (h ^ v) * 1099511628211ull, h ^= h >> 31; };
            for (int r = std::max(r0, 0) / PixelGround::kChunk; r <= std::min(r1, height_ - 1) / PixelGround::kChunk; ++r)
                for (int c = std::max(c0, 0) / PixelGround::kChunk; c <= std::min(c1, width_ - 1) / PixelGround::kChunk; ++c)
                    add(held[(size_t)(r * ground.chunkCols() + c)]);
            for (const Cover& p : *covers_)
                if (p.stamp.x <= c1 && p.stamp.x + std::abs((int)p.stamp.width) >= c0 && p.stamp.y <= r1 && p.stamp.y + p.stamp.height >= r0) {
                    add((uint64_t)p.stamp.x << 48 | (uint64_t)p.stamp.y << 32 | (uint64_t)(uint16_t)p.stamp.width << 16 | p.stamp.frame);
                    add(p.version);
                }
            return h | 1;
        };
        if (!look_.models.empty() && !ground.brush().mask.empty()) {
            if (stamps_ != ground.prints()) {
                // The pictures printed before stay as they are: one that is added during a match (something is built) must not
                // make the others vanish until they are done again
                const std::span<const GroundStamp> now = ground.prints();
                const size_t kept = (size_t)(std::ranges::mismatch(stamps_, now).in1 - stamps_.begin());
                for (size_t i = kept; i < prints_.size(); ++i)
                    if (prints_[i].job.valid()) prints_[i].job.wait();
                prints_.resize(kept);
                stamps_.assign(now.begin(), now.end());
                prints_.resize(stamps_.size());
                for (size_t i = kept; i < prints_.size(); ++i) prints_[i].awaited = whole_wanted_;
                auto covers = std::make_shared<Covers>();
                const int foot = (int)std::lround(kFoot * (float)ground.pixelsPerMeter());
                size_t old = 0; // in covers_, which leaves out those without a model
                for (size_t i = 0; i < stamps_.size(); ++i) {
                    const GroundStamp& p = stamps_[i];
                    if (!modelOf(p)) continue; // (without a model it is rock like the rest)
                    if (i < kept && old < covers_->size() && (*covers_)[old].stamp == p) {
                        covers->push_back((*covers_)[old++]);
                        continue;
                    }
                    const int wide = std::abs((int)p.width);
                    Cover cover{.stamp = p, .own = std::vector<uint8_t>((size_t)wide * p.height)};
                    for (int r = 0; r < p.height - foot; ++r)
                        for (int c = 0; c < wide; ++c)
                            cover.own[(size_t)r * (size_t)wide + (size_t)c] = ground.brush().mask[(size_t)ground.brush().sample(p, c, r)] != 0;
                    covers->push_back(std::move(cover));
                }
                covers_ = std::move(covers);
            }
            std::shared_ptr<Covers> next;
            for (size_t i = 0; i < covers_->size(); ++i) {
                const GroundStamp& p = (*covers_)[i].stamp;
                const uint64_t     state = stateOf(p.x, p.y, p.x + std::abs((int)p.width), p.y + p.height);
                if ((*covers_)[i].seen == state) continue;
                if (!next) next = std::make_shared<Covers>(*covers_); // (the builders may still read the old one)
                (*next)[i].version += findRock(ground, *next, (*next)[i]);
                (*next)[i].seen = state;
            }
            if (next) covers_ = std::move(next);
            for (size_t i = 0; i < stamps_.size(); ++i) {
                const GroundStamp& p = stamps_[i];
                prints_[i].wanted = stateOf(p.x, p.y, p.x + std::abs((int)p.width), p.y + p.height);
            }
        }
        const int reach = reachOf(ground.pixelSize());
        for (int r = 0; r < down; ++r)
            for (int c = 0; c < across; ++c)
                tiles_[(size_t)(r * across + c)].wanted = stateOf(c * kTile - reach, r * kTile - reach, (c + 1) * kTile + reach, (r + 1) * kTile + reach);
        // What the whole waits for is fixed here: a ground that is edited all the time would never be done otherwise
        if (begun) {
            parts_ = 0;
            for (std::vector<Tile>* list : {&tiles_, &prints_})
                for (Tile& t : *list) t.awaited = t.shown != t.wanted, t.outdated = t.job.valid(), parts_ += t.awaited;
        }
    }
    if (begun && whole_wanted_) handing_ = false, coming_.clear(), wholeAsked_ = began; // (what was on its way is outdated)
    if (!pending_ && !handing_) {
        replacing_ = false;
        return meshes_;
    }

    // Take what is done, start what is missing
    const bool   all = wait || (meshes_.empty() && !background);
    // (during a match half of the cores stay free: the frame, the sea and the own server must not wait for their turn)
    const size_t cores = std::max(2u, std::thread::hardware_concurrency());
    const size_t limit = all || !shownWhole_ ? cores - 1 : cores / 2;
    do {
        size_t running = 0;
        for (const std::vector<Tile>* list : {&tiles_, &prints_})
            running += (size_t)std::ranges::count_if(*list, [](const Tile& t) { return t.job.valid(); });
        pending_ = false;
        auto pass = [&](std::vector<Tile>& list, auto&& build) {
            for (size_t i = 0; i < list.size(); ++i) {
                Tile& t = list[i];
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
        pass(tiles_, [&](size_t i) {
            return [ground = snapshot_, covers = covers_, whole = whole_, look = look_, c = (int)i % across, r = (int)i / across] {
                const int reach = reachOf(ground->pixelSize());
                return buildTile(Mask(*ground, *covers, whole.get(), c * kTile - reach, r * kTile - reach, kTile + 2 * reach, kTile + 2 * reach), look, c, r);
            };
        });
        pass(prints_, [&](size_t i) {
            return [ground = snapshot_, covers = covers_, look = look_, model = modelOf(stamps_[i]), p = stamps_[i]] {
                if (!model) return std::make_shared<const ReliefMesh>();
                const int reach = (int)std::ceil(3 / ground->pixelSize()); // (a model may stand out over its picture)
                return buildPrint(Mask(*ground, *covers, nullptr, p.x - reach, p.y - reach, std::abs((int)p.width) + 2 * reach, p.height + 2 * reach),
                                  p, *model, look);
            };
        });
        if (all && pending_)
            for (std::vector<Tile>* list : {&tiles_, &prints_})
                for (Tile& t : *list)
                    if (t.job.valid()) {
                        t.job.wait();
                        break;
                    }
    } while (all && pending_);
    if (!pending_) snapshot_.reset();
    auto arrived = [](const Tile& t) { return !t.awaited || (!t.job.valid() && t.shown == t.wanted); };
    const bool done = !pending_ || (whole_wanted_ && std::ranges::all_of(tiles_, arrived) && std::ranges::all_of(prints_, arrived));
    const bool first = !shownWhole_ && done;
    if (done && whole_wanted_) {
        whole_wanted_ = false, handing_ = !all && !meshes_.empty();
        if (!first) logInfo("Ground in depth: built anew in {:.0f} ms", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - wholeAsked_).count());
    }
    if (handing_ || (changed_ && !whole_wanted_)) {
        std::vector<std::shared_ptr<const ReliefMesh>> pieces;
        for (const std::vector<Tile>* list : {&tiles_, &prints_})
            for (const Tile& t : *list)
                if (t.mesh && !t.mesh->indices.empty()) pieces.push_back(t.mesh);
        handing_ &= !all && coming_.size() < pieces.size();
        if (handing_) coming_.assign(pieces.begin(), pieces.begin() + (std::ptrdiff_t)std::min(coming_.size() + kHanded, pieces.size()));
        else {
            changed_ = false;
            coming_.clear();
            meshes_ = std::move(pieces);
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
