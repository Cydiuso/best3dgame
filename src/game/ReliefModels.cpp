// Models and loose pieces in the scene of a ground in depth (see ReliefModels.h)
#include "game/ReliefModels.h"
#include "game/ReliefRock.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <future>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "core/Log.h"
#include "math/Random.h"
#include "scene/Scene.h"

namespace {

int8_t  snorm(float v) { return (int8_t)std::lround(std::clamp(v, -1.0f, 1.0f) * 127.0f); }
uint8_t unorm(float v) { return (uint8_t)std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f); }
float   toSrgb(float c) { return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1 / 2.4f) - 0.055f; }

void finish(ReliefMesh& mesh) {
    mesh.number = nextReliefNumber();
    mesh.lo = Vec3{1e9f, 1e9f, 1e9f}, mesh.hi = Vec3{-1e9f, -1e9f, -1e9f};
    for (const ReliefVertex& v : mesh.vertices) {
        mesh.lo = {std::min(mesh.lo.x, v.position.x), std::min(mesh.lo.y, v.position.y), std::min(mesh.lo.z, v.position.z)};
        mesh.hi = {std::max(mesh.hi.x, v.position.x), std::max(mesh.hi.y, v.position.y), std::max(mesh.hi.z, v.position.z)};
    }
}

} // namespace

ReliefModel reliefModelOf(const ModelData& model) {
    std::shared_ptr<ReliefMesh> meshes[2]; // colors, picture
    std::vector<uint32_t> moved[2];
    for (const ModelPart& part : model.parts) {
        const ReliefVertex::Kind kind = reliefKindOf(part.material);
        const int which = kind == ReliefVertex::Image;
        if (!meshes[which]) {
            meshes[which] = std::make_shared<ReliefMesh>();
            moved[which].assign(model.vertices.size(), UINT32_MAX);
        }
        ReliefMesh& mesh = *meshes[which];
        std::fill(moved[which].begin(), moved[which].end(), UINT32_MAX); // (a corner two materials share has two kinds)
        for (uint32_t i = part.firstIndex; i < part.firstIndex + part.indexCount; ++i) {
            const uint32_t from = model.indices[i];
            uint32_t& to = moved[which][from];
            if (to == UINT32_MAX) {
                const ModelVertex& v = model.vertices[from];
                const float red = v.color.x - 2 * std::floor(v.color.x * 0.5f); // (behind it stands a material number)
                to = (uint32_t)mesh.vertices.size();
                ReliefVertex out{v.position, {snorm(v.normal.x), snorm(v.normal.y), snorm(v.normal.z), 0},
                                 {unorm(toSrgb(red)), unorm(toSrgb(v.color.y)), unorm(toSrgb(v.color.z)), 255}, {kind, 255, 255, 0}};
                // A leaf moves more the higher it stands or the lower it hangs from the origin
                if (kind == ReliefVertex::Foliage) out.normal[3] = snorm(std::min(std::abs(v.position.y) * 0.25f, 0.6f));
                if (which) { // where in the picture: two numbers of 16 bits in the place of the color, its light in "along"
                    const auto u = (uint32_t)std::lround(std::clamp(v.u, 0.0f, 1.0f) * 65535.0f);
                    const auto w = (uint32_t)std::lround(std::clamp(v.v, 0.0f, 1.0f) * 65535.0f);
                    out.color[0] = (uint8_t)(u >> 8), out.color[1] = (uint8_t)u, out.color[2] = (uint8_t)(w >> 8), out.color[3] = (uint8_t)w;
                    out.extra[2] = unorm(toSrgb(std::max({red, v.color.y, v.color.z})));
                }
                mesh.vertices.push_back(out);
            }
            mesh.indices.push_back(to);
        }
    }
    for (auto& mesh : meshes)
        if (mesh) mesh->casters = (uint32_t)mesh->indices.size(), finish(*mesh);
    return {meshes[0], meshes[1]};
}

void placeRelief(ReliefInstance& instance, const ReliefPose& pose) {
    const float cy = std::cos(pose.yaw), sy = std::sin(pose.yaw), cp = std::cos(pose.pitch), sp = std::sin(pose.pitch);
    const float cr = std::cos(pose.roll), sr = std::sin(pose.roll);
    // Pressed flat: what it loses along the direction goes to the other two, its volume stays
    const float along = 1 - std::clamp(pose.squash, -0.9f, 0.9f), across = 1 / std::sqrt(along);
    const Vec3  flat{std::cos(pose.squashDirection), -std::sin(pose.squashDirection), 0};
    const auto turned = [&](Vec3 v) {
        v = {v.x * (pose.mirror ? -1.0f : 1.0f), v.y, v.z}; // (after stretching, before turning)
        v = {v.x, v.y * cp - v.z * sp, v.y * sp + v.z * cp};
        v = {v.x * cy + v.z * sy, v.y, v.z * cy - v.x * sy};
        v = {v.x * cr + v.y * sr, v.y * cr - v.x * sr, v.z};
        return v * across + flat * (dot(v, flat) * (along - across));
    };
    const Vec3 x = turned({pose.size * pose.stretch, 0, 0}), y = turned({0, pose.size, 0}), z = turned({0, 0, pose.size});
    const float rows[3][4] = {{x.x, y.x, z.x, pose.position.x}, {x.y, y.y, z.y, pose.position.y}, {x.z, y.z, z.z, pose.position.z}};
    for (int r = 0; r < 3; ++r) std::copy(std::begin(rows[r]), std::end(rows[r]), instance.place[r]);
}

// --- The ground of a scene as a small model ---

namespace {
Vec3 linearOf(uint32_t rgb) {
    const auto channel = [&](int shift) {
        const float c = (float)(rgb >> shift & 255u) / 255.0f;
        return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    };
    return {channel(16), channel(8), channel(0)};
}

std::shared_ptr<const ReliefMesh> smallBody(const PixelGround& ground, const SceneBodies::Look& look) {
    constexpr int   kShrink = 8;       // the builder works on 1 : 8, where its stones and cells are large ones of the scene
    constexpr float kBelow = 7;        // m of rock kept under the level
    GroundRelief::Look shape;
    shape.depth = look.depth / kShrink, shape.bulge = 0.35f, shape.plates = look.stones / kShrink;
    shape.roughness = look.roughness, shape.overhang = 0.22f, shape.blades = shape.leaves = 0;
    const relief::Mask mask(ground, kShrink, look.level - kBelow);
    const Vec3 rock = linearOf(look.rock), rockLow = linearOf(look.rockLow), groove = linearOf(look.groove);
    const Vec3 cover = linearOf(look.cover), coverDry = linearOf(look.coverDry);
    const auto mixed = [](const Vec3& a, const Vec3& b, float k) { return a * (1 - k) + b * k; };
    const float middle = (ground.left + ground.right()) / 2, half = std::max((ground.right() - ground.left) / 2, 1.0f);
    const float near = shape.bulge, far = -shape.depth;
    auto body = std::make_shared<ReliefMesh>();
    for (int row = 0; row * relief::kTile < mask.height; ++row)
        for (int col = 0; col * relief::kTile < mask.width; ++col) {
            const std::shared_ptr<const ReliefMesh> tile = relief::buildTile(mask, shape, col, row);
            // Only what is seen: the builder's rock goes on far below the water
            constexpr uint32_t kNone = ~0u;
            std::vector<uint32_t> places(tile->vertices.size(), kNone);
            const auto deep = [&](uint32_t i) { return tile->vertices[i].position.y * kShrink < look.level - kBelow; };
            for (size_t t = 0; t + 2 < tile->indices.size(); t += 3) {
                const uint32_t* corner = &tile->indices[t];
                if (deep(corner[0]) && deep(corner[1]) && deep(corner[2])) continue;
                for (int k = 0; k < 3; ++k) places[corner[k]] = 0;
            }
            auto next = (uint32_t)body->vertices.size();
            for (uint32_t& place : places)
                if (place != kNone) place = next++;
            for (size_t t = 0; t + 2 < tile->indices.size(); t += 3) {
                const uint32_t* corner = &tile->indices[t];
                if (deep(corner[0]) && deep(corner[1]) && deep(corner[2])) continue;
                for (int k = 0; k < 3; ++k) body->indices.push_back(places[corner[k]]);
            }
            for (size_t i = 0; i < places.size(); ++i) {
                if (places[i] == kNone) continue;
                ReliefVertex v = tile->vertices[i];
                // What the shader paints on the large rock (reliefrock.glsl), as far as the corners can hold it
                const Vec3& p = v.position;
                const float grown = std::max((float)v.color[0] / 127.5f - 1, 0.0f), edge = (float)v.color[1] / 255.0f * 0.5f, gap = (float)v.color[2] / 255.0f;
                const float upper = (float)v.color[3] / 255.0f, random = (float)v.extra[3] / 255.0f, high = p.y * kShrink - look.level;
                Vec3 color = mixed(rockLow, rock, smoothstep(-2.0f, 9.0f, high)); // (seen from above the foot would make all of it dark)
                color = color * ((0.95f + 0.40f * random) * (0.80f + 0.36f * smoothstep(0.05f, 0.95f, upper)));
                color = color * (1 + 0.55f * (1 - smoothstep(0.02f, 0.13f, edge)));
                color = mixed(color, groove, 0.7f * (1 - smoothstep(0.02f, 0.14f, gap)));
                const float fleck = relief::noiseAt(p * 1.7f);
                color = mixed(color, mixed(coverDry, cover, smoothstep(0.25f, 0.6f, fleck)) * (0.86f + 0.3f * relief::noiseAt(p * 4.1f)),
                              smoothstep(0.28f, 0.55f, grown * 1.1f + (fleck - 0.5f) * 0.3f));
                v.color[0] = unorm(toSrgb(std::min(color.x, 1.0f))), v.color[1] = unorm(toSrgb(std::min(color.y, 1.0f)));
                v.color[2] = unorm(toSrgb(std::min(color.z, 1.0f))), v.color[3] = 255;
                v.extra[0] = ReliefVertex::Model, v.extra[2] = 255, v.extra[3] = 0;
                // From above one sees that a ground is a slice: towards its front and back the island gets lower and narrower
                const float across = (p.z - (near + far) / 2) / ((near - far) / 2), t2 = std::min(across * across, 1.0f);
                const float above = std::max(high, 0.0f), along = p.x * kShrink - middle;
                v.position = {along * (1 - 0.22f * t2 * std::min(std::abs(along) / half + 0.4f, 1.0f)), std::min(high, 0.0f) + above * (1 - 0.42f * t2),
                              across * look.depth / 2};
                body->vertices.push_back(v);
            }
        }
    body->casters = (uint32_t)body->indices.size();
    finish(*body);
    return body;
}
} // namespace

std::shared_ptr<const ReliefMesh> SceneBodies::bodyOf(const std::shared_ptr<const Scene>& scene, const Look& look, bool wait) {
    if (!scene || scene->ground.empty()) return nullptr;
    auto known = std::ranges::find_if(bodies_, [&](const Body& b) { return b.scene == scene && b.look == look; });
    if (known == bodies_.end()) {
        if (bodies_.size() >= 64) bodies_.erase(bodies_.begin()); // (values that follow the time after all)
        bodies_.push_back({scene, look, nullptr, std::async(std::launch::async, [scene, look] { return smallBody(scene->ground, look); })});
        known = bodies_.end() - 1;
    }
    if (known->job.valid() && (wait || known->job.wait_for(std::chrono::seconds(0)) == std::future_status::ready)) known->mesh = known->job.get();
    return known->mesh;
}

// --- What is strewn over the rock ---

void ReliefStrewer::strewOver(ReliefPicture& scene, bool wait) {
    if (kinds_.empty()) {
        jobs_ = 0;
        return;
    }
    // (rising water does not strew everything anew at every step: only what grows at the waterline follows it closely)
    const bool  shore = std::ranges::any_of(kinds_, [](const Kind& k) { return k.place == Waterline; });
    const float steps = shore ? 0.25f : 4.0f, waterline = std::floor(std::clamp(scene.shore, -1e6f, 1e6f) / steps) * steps;
    uint64_t all = (uint64_t)(int64_t)std::lround(waterline * 4);
    const auto mix = [&](uint64_t value) { all = Random(all ^ value * 0x9E3779B97F4A7C15ull).next(); };
    for (const Kind& k : kinds_) {
        mix(k.mesh->number), mix((uint64_t)k.place), mix((uint64_t)(k.density * 1000)), mix((uint64_t)k.seed);
        mix((uint64_t)(k.smallest * 1000)), mix((uint64_t)(k.largest * 1000)), mix((uint64_t)(k.clusters * 1000));
    }
    for (auto& [number, of] : built_) ++of.unused;
    // The body as one list: the ground, and what of it moves
    std::vector<ReliefLoose> given;
    given.reserve(scene.meshes.size() + scene.loose.size());
    for (const auto& mesh : scene.meshes) given.push_back({mesh});
    given.insert(given.end(), scene.loose.begin(), scene.loose.end());
    std::unordered_set<uint64_t> there;
    for (const ReliefLoose& rock : given) {
        there.insert(rock.mesh->number);
        if (const auto known = built_.find(rock.mesh->number); known != built_.end()) known->second.unused = 0;
    }
    const auto show = [&](const std::vector<ReliefLoose>& pieces) {
        scene.meshes.clear(), scene.loose.clear();
        for (const ReliefLoose& p : pieces) {
            if (p.layer) scene.loose.push_back(p);
            else scene.meshes.push_back(p.mesh);
        }
    };
    // The pieces taken over stay the same until all of them have their plants, however many new ones arrive meanwhile: a
    // ground that is dug all the time would never be done otherwise
    // (none of them left: another ground, which must not be shown after it)
    auto kept = [&](const ReliefLoose& rock) { return there.contains(rock.mesh->number); };
    if (wait || std::ranges::none_of(next_, kept)) next_ = given;
    const auto   now = std::chrono::steady_clock::now();
    const bool   renew = now - renewed_ >= std::chrono::milliseconds(500);
    // (as GroundRelief: with something to show already, half of the cores stay free for the frame)
    const size_t cores = std::max(std::thread::hardware_concurrency(), 2u);
    const size_t most = wait || shown_.empty() ? cores - 1 : cores / 2;
    size_t running = 0;
    for (auto& [number, of] : built_) {
        if (of.job.valid() && (wait || of.job.wait_for(std::chrono::seconds(0)) == std::future_status::ready))
            of.mesh = of.job.get(), of.kinds = of.building;
        running += of.job.valid();
    }
    // (references into the map stay valid when it grows)
    std::vector<std::pair<std::shared_ptr<const ReliefMesh>, Built*>> fresh, stale;
    for (const auto& [rock, layer, right, down] : next_) {
        Built& of = built_[rock->number];
        of.unused = 0;
        if (of.job.valid() || of.kinds == all) continue;
        (of.kinds == 0 ? fresh : stale).emplace_back(rock, &of);
    }
    if (wait) { // side by side, as each takes milliseconds
        std::atomic<size_t> next = 0;
        const auto work = [&] {
            for (size_t i; (i = next++) < fresh.size();) fresh[i].second->mesh = strewn(*fresh[i].first, waterline);
        };
        std::vector<std::future<void>> helpers;
        for (size_t i = 1; i < std::min(fresh.size(), most); ++i) helpers.push_back(std::async(std::launch::async, work));
        work();
        for (std::future<void>& h : helpers) h.get();
        for (auto& [rock, of] : fresh) of->kinds = all;
        fresh.clear();
    }
    if (!renew && !wait) stale.clear();
    else if (!stale.empty()) renewed_ = now;
    for (auto* list : {&fresh, &stale})
        for (auto& [rock, of] : *list) {
            if (wait) of->mesh = strewn(*rock, waterline), of->kinds = all;
            else if (running < most) {
                of->building = all;
                of->job = std::async(std::launch::async, [rock, waterline, kinds = kinds_] {
                    ReliefStrewer worker;
                    worker.kinds_ = kinds;
                    return worker.strewn(*rock, waterline);
                });
                ++running;
            }
        }
    jobs_ = 0;
    for (const ReliefLoose& rock : next_) jobs_ += built_[rock.mesh->number].kinds == 0;
    auto grown = [&](std::vector<ReliefLoose>& pieces) { // adds the plants of each, which move with it
        for (size_t i = 0, n = pieces.size(); i < n; ++i)
            if (const auto& mesh = built_[pieces[i].mesh->number].mesh) pieces.push_back({mesh, pieces[i].layer, pieces[i].right, pieces[i].down});
    };
    if (jobs_ == 0) {
        grown(next_);
        shown_ = std::move(next_);
        next_.clear();
        show(shown_);
    } else {
        if (!shown_.empty()) show(shown_);
        else grown(given), show(given); // (nothing grown over yet: bare first is better than nothing)
        // What will be shown soon goes to the graphics card already and stays there: all at once would be a hitch
        for (const auto& [rock, layer, right, down] : next_) {
            scene.coming.push_back(rock);
            if (const Built& of = built_[rock->number]; of.kinds != 0 && of.mesh) scene.coming.push_back(of.mesh);
        }
    }
    std::erase_if(built_, [](const auto& entry) { return entry.second.unused > 4 && !entry.second.job.valid(); });
    kinds_.clear();
}

std::shared_ptr<const ReliefMesh> ReliefStrewer::strewn(const ReliefMesh& rock, float waterline) const {
    constexpr size_t kMost = 400;     // plants on one piece of rock
    constexpr size_t kMostCorners = 400000; // ... and their vertices: a detailed model strewn densely stays affordable
    constexpr float  kTall = 0.75f;   // m: what is higher does not hide the figures in the plane ...
    constexpr float  kBehind = -1.1f; // ... it stands behind this z
    constexpr float  kCasts = 0.8f;   // m: what is smaller throws no shadow
    auto out = std::make_shared<ReliefMesh>();
    std::vector<uint32_t> still; // the triangles that throw none come last
    size_t count = 0;
    bool full = false; // something did not fit any more
    const auto roomFor = [&](const ReliefMesh& mesh) {
        return out->vertices.size() + mesh.vertices.size() <= kMostCorners &&
               out->indices.size() + still.size() + mesh.indices.size() <= kMostCorners * 3;
    };
    for (size_t t = 0; t + 2 < rock.indices.size() && count < kMost; t += 3) {
        const ReliefVertex* v[3];
        for (size_t q = 0; q < 3; ++q) v[q] = &rock.vertices[rock.indices[t + q]];
        if (v[0]->extra[0] != ReliefVertex::Rock) continue;
        const Vec3 a = v[0]->position, ab = v[1]->position - a, ac = v[2]->position - a;
        const Vec3 up = cross(ab, ac);
        const float twice = std::sqrt(dot(up, up));
        if (twice < 1e-6f) continue;
        const Vec3 middle = a + (ab + ac) * (1.0f / 3);
        const float light = (float)(v[0]->extra[1] + v[1]->extra[1] + v[2]->extra[1]) / 765.0f;
        // The normals of its corners say which way is out, whatever the order of the triangle
        const Vec3 corners{(float)(v[0]->normal[0] + v[1]->normal[0] + v[2]->normal[0]), (float)(v[0]->normal[1] + v[1]->normal[1] + v[2]->normal[1]),
                           (float)(v[0]->normal[2] + v[1]->normal[2] + v[2]->normal[2])};
        const Vec3 n = up * ((dot(up, corners) < 0 ? -1.0f : 1.0f) / twice);
        for (size_t k = 0; k < kinds_.size() && count < kMost; ++k) {
            const Kind& kind = kinds_[k];
            bool fits = false;
            switch (kind.place) {
            case Top: fits = n.y > 0.72f && light > 0.35f; break;
            case Hanging: fits = n.y < -0.35f && middle.z > -2.6f; break;
            case Shade: fits = light < 0.5f && n.y > 0.25f; break;
            case Waterline: fits = std::abs(middle.y - waterline - 0.1f) < 0.7f && n.z > 0.2f; break;
            case Front: fits = n.z > 0.6f && middle.z > -0.6f && std::abs(n.y) < 0.6f && light > 0.3f; break;
            }
            if (!fits || middle.y < waterline - 0.8f) continue;
            // The same triangle gets the same plants, whatever became of the others
            const auto cell = [](float m) { return (uint64_t)(int64_t)std::lround(m * 256); };
            Random rng(cell(middle.x) * 73856093u ^ cell(middle.y) * 19349663u ^ cell(middle.z) * 83492791u ^ ((uint64_t)(int64_t)kind.seed * 977 + k) << 40);
            rng.next();
            // In clusters: twice as many where they stand and none between them
            const float away = (float)(kind.seed % 97) * 1.7f, near1 = smoothstep(0.44f, 0.62f, relief::noiseAt({middle.x * 0.20f + away, middle.y * 0.20f, away + 5.0f}));
            int times = (int)(twice * 0.5f * kind.density * (1 + kind.clusters * (2.2f * near1 - 1)) + rng.uniform());
            for (; times > 0 && count < kMost; --times) {
                if (!roomFor(*kind.mesh)) { full = true; break; }
                float s = rng.uniform(), w = rng.uniform();
                if (s + w > 1) s = 1 - s, w = 1 - w;
                const Vec3 at = a + ab * s + ac * w;
                const float size = rng.range(kind.smallest, kind.largest);
                if (kind.place == Top && kind.mesh->hi.y * size > kTall && at.z > kBehind) continue;
                // Upright on top, leaning a little with the slope; hanging straight down; standing off the wall elsewhere
                const float along = kind.place == Hanging ? 0.0f : kind.place == Top ? 0.3f : kind.place == Shade ? 0.6f : 1.0f;
                Vec3 y = normalize(Vec3{0, 1, 0} * (1 - along) + n * along);
                const float turn = rng.range(-3.1416f, 3.1416f);
                Vec3 x = Vec3{std::cos(turn), 0, std::sin(turn)};
                if (kind.place == Front) { // (its y is up the wall, its z looks out)
                    x = normalize(cross(Vec3{0, 1, 0}, n));
                    y = normalize(cross(n, x));
                    const float tilt = rng.range(-0.35f, 0.35f);
                    x = x * std::cos(tilt) + y * std::sin(tilt), y = normalize(cross(n, x));
                } else if (kind.place == Waterline) x = std::abs(y.y) < 0.9f ? normalize(cross(y, Vec3{std::sin(turn), std::cos(turn), 0.2f})) : x;
                x = normalize(x - y * dot(x, y));
                const Vec3 z = cross(x, y);
                const auto base = (uint32_t)out->vertices.size();
                const float tone = rng.range(0.86f, 1.08f), high = std::max(std::abs(kind.mesh->lo.y), kind.mesh->hi.y) + 1e-3f;
                for (ReliefVertex c : kind.mesh->vertices) {
                    const Vec3 p = c.position, m{(float)c.normal[0], (float)c.normal[1], (float)c.normal[2]};
                    c.position = at - y * 0.04f + (x * p.x + y * p.y + z * p.z) * size;
                    const Vec3 to = x * m.x + y * m.y + z * m.z;
                    c.normal[0] = (int8_t)std::clamp(to.x, -127.0f, 127.0f), c.normal[1] = (int8_t)std::clamp(to.y, -127.0f, 127.0f);
                    c.normal[2] = (int8_t)std::clamp(to.z, -127.0f, 127.0f);
                    // Darker at the foot, as if it grew there
                    const float open = kind.place == Hanging ? 1.0f : 0.62f + 0.38f * std::min(1.0f, std::abs(p.y) / high * 2.5f);
                    c.extra[1] = unorm((float)c.extra[1] / 255.0f * std::max(light, 0.15f) * open);
                    if (c.extra[0] != ReliefVertex::Glow)
                        for (int i = 0; i < 3; ++i) c.color[i] = (uint8_t)std::min((float)c.color[i] * tone, 255.0f);
                    out->vertices.push_back(c);
                }
                const bool casts = high * size > kCasts;
                for (const uint32_t i : kind.mesh->indices) (casts ? out->indices : still).push_back(base + i);
                ++count;
            }
        }
    }
    if (!count) return nullptr;
    if (static std::atomic<bool> told = false; full && !told.exchange(true))
        logInfo("Strewn models: too many vertices on one piece of the ground, the rest is left out (fewer or simpler models)");
    out->casters = (uint32_t)out->indices.size();
    out->indices.insert(out->indices.end(), still.begin(), still.end());
    finish(*out);
    return out;
}

// --- What a blast tears out ---

namespace {

constexpr float kStep = 1.0f / 120; // s, of the flight: the same at every frame rate

// An angular lump: the hull of a few random points on a flattened ball, each face with its own flat normal
// kind: ReliefVertex::Rock or a skin
void addChunk(ReliefMesh& mesh, const Vec3& at, const Vec3& half, bool grown, Random& rng, int kind) {
    constexpr int kPoints = 11;
    Vec3 points[kPoints];
    for (int i = 0; i < kPoints; ++i) { // evenly around (golden angle), then pushed about
        const float h = 1 - 2 * ((float)i + 0.5f) / kPoints, a = (float)i * 2.399963f + rng.range(-0.45f, 0.45f);
        const float r = std::sqrt(1 - h * h), out = rng.range(0.72f, 1.12f);
        points[i] = {std::cos(a) * r * half.x * out, h * half.y * out, std::sin(a) * r * half.z * out};
    }
    const uint8_t random = unorm(rng.range(0, 1));
    for (int a = 0; a < kPoints; ++a)
        for (int b = a + 1; b < kPoints; ++b)
            for (int c = b + 1; c < kPoints; ++c) { // (11 points: 165 triples)
                Vec3 n = cross(points[b] - points[a], points[c] - points[a]);
                const float size = std::sqrt(dot(n, n));
                if (size < 1e-6f) continue;
                n = n * (1 / size);
                float d = dot(n, points[a]);
                if (d < 0) n = n * -1.0f, d = -d; // (the middle lies inside)
                bool hull = true;
                for (int i = 0; i < kPoints && hull; ++i)
                    hull = i == a || i == b || i == c || dot(n, points[i]) <= d + 1e-5f;
                if (!hull) continue;
                // Three triangles about the middle of the face, which alone lies away from its edges (reliefrock.glsl)
                const Vec3  middle = (points[a] + points[b] + points[c]) * (1.0f / 3);
                const float around = length(points[b] - points[a]) + length(points[c] - points[b]) + length(points[a] - points[c]);
                const auto  first = (uint32_t)mesh.vertices.size();
                const auto  corner = [&](const Vec3& p, float edge) {
                    mesh.vertices.push_back({at + p, {snorm(n.x), snorm(n.y), snorm(n.z), 0},
                                             {(uint8_t)(grown && n.y > 0.35f ? 235 : kind == ReliefVertex::Rock ? 50 : 0), unorm(edge / 0.5f), 255, unorm(0.5f + p.y / half.y * 0.5f)},
                                             {(uint8_t)kind, 255, random, random}});
                };
                for (const int i : {a, b, c}) corner(points[i], 0);
                corner(middle, 2.4f * size / around); // (more than the circle inside: the pale edges of a small lump are narrow)
                for (const uint32_t i : {0u, 1u, 3u, 1u, 2u, 3u, 2u, 0u, 3u}) mesh.indices.push_back(first + i);
            }
}

} // namespace

void ReliefDebris::sample(const ReliefPicture& scene, const PixelGround& ground, const GroundDebris::Impact& hit) {
    pieces_.clear();
    mesh_.reset();
    auto mesh = std::make_shared<ReliefMesh>();
    Random rng((uint64_t)(int)hit.event);
    const auto gone = [&](float x, float y) {
        const int c = ground.colOf(x), r = ground.rowOf(y);
        if (!before_.solid(c, r) || ground.solid(c, r)) return false;
        // (what came loose has not been torn to pieces)
        return std::ranges::none_of(ground.pieces(), [&](const GroundPiece& p) {
            return p.mask->at(c - (p.right >> 8), r - (p.down >> 8)) || p.mask->at(c, r);
        });
    };
    const auto thrown = [&](const Vec3& at, float grade, float radius) {
        Piece p;
        p.rest = p.at = at, p.radius = radius;
        // The same blast throws a heavy lump less far and turns it slower. Some fly towards the eye
        const float push = hit.speed * (1.15f - 0.45f * grade);
        const float dx = (at.x - hit.x) / hit.radius, dy = (at.y - hit.y) / hit.radius;
        p.velocity = {(dx * 0.88f + rng.range(-0.42f, 0.42f)) * push, (rng.range(0.42f, 1.15f) + 0.22f * dy) * push,
                      rng.range(-0.15f, 0.75f) * push};
        p.axis = normalize(Vec3{rng.range(-1, 1), rng.range(-1, 1), rng.range(-1, 1)} + Vec3{0.01f, 0, 0});
        p.spin = rng.range(-12, 12) * (1.25f - 0.7f * grade);
        p.first = (uint32_t)mesh->indices.size();
        return p;
    };

    // Models of printed pictures and what grows there: their triangles, each to the nearest of a few places
    struct Triangle { const ReliefMesh* of; uint32_t at; Vec3 middle, moved; };
    std::vector<Triangle> torn;
    for (const ReliefInstance& one : bodies_) {
        const ReliefMesh* body = one.mesh.get();
        const Vec3 moved{one.place[0][3], one.place[1][3], one.place[2][3]};
        if (body->lo.x + moved.x > hit.x + hit.radius || body->hi.x + moved.x < hit.x - hit.radius || body->lo.y + moved.y > hit.y + hit.radius ||
            body->hi.y + moved.y < hit.y - hit.radius) continue;
        for (uint32_t t = body->unseen; t + 2 < body->indices.size(); t += 3) {
            const ReliefVertex* v[3];
            for (uint32_t q = 0; q < 3; ++q) v[q] = &body->vertices[body->indices[t + q]];
            if (v[0]->extra[0] == ReliefVertex::Rock || v[0]->extra[0] == ReliefVertex::Plant || v[0]->extra[0] >= ReliefVertex::Skin) continue;
            const Vec3 middle = (v[0]->position + v[1]->position + v[2]->position) * (1.0f / 3) + moved;
            const float dx = middle.x - hit.x, dy = middle.y - hit.y;
            if (dx * dx + dy * dy < hit.radius * hit.radius && gone(middle.x, middle.y)) torn.push_back({body, t, middle, moved});
        }
    }
    if (!torn.empty()) {
        const int places = std::clamp((int)torn.size() / 24, 1, std::max(hit.count / 2, 1));
        std::vector<Vec3> seeds;
        for (int i = 0; i < places; ++i) seeds.push_back(torn[(size_t)(rng.range(0, 0.9999f) * (float)torn.size())].middle);
        std::vector<std::vector<size_t>> held((size_t)places);
        for (size_t i = 0; i < torn.size(); ++i) {
            size_t best = 0;
            float  nearest = 1e9f;
            for (size_t s = 0; s < seeds.size(); ++s)
                if (const Vec3 d = torn[i].middle - seeds[s]; dot(d, d) < nearest) nearest = dot(d, d), best = s;
            held[best].push_back(i);
        }
        for (const std::vector<size_t>& cluster : held) {
            if (cluster.empty()) continue;
            Vec3 middle{};
            for (const size_t i : cluster) middle = middle + torn[i].middle * (1.0f / (float)cluster.size());
            Piece p = thrown(middle, rng.range(0.2f, 0.8f), 0.35f);
            p.rock = false;
            for (const size_t i : cluster)
                for (uint32_t q = 0; q < 3; ++q) {
                    mesh->indices.push_back((uint32_t)mesh->vertices.size());
                    mesh->vertices.push_back(torn[i].of->vertices[torn[i].of->indices[torn[i].at + q]]);
                    mesh->vertices.back().position = mesh->vertices.back().position + torn[i].moved;
                }
            p.count = (uint32_t)mesh->indices.size() - p.first;
            pieces_.push_back(p);
        }
    }

    // The rock: a few big lumps and many crumbs, spread over what is missing now
    const size_t others = pieces_.size();
    for (int attempt = 0; attempt < hit.count * 24 && (int)(pieces_.size() - others) < hit.count; ++attempt) {
        const float dx = rng.range(-1, 1), dy = rng.range(-1, 1);
        if (dx * dx + dy * dy > 1) continue;
        const float x = hit.x + dx * hit.radius, y = hit.y + dy * hit.radius;
        if (!gone(x, y)) continue;
        const float grade = std::pow(1 - ((float)(pieces_.size() - others) + rng.range(0, 1)) / (float)hit.count, 1.35f);
        const float width = std::min(hit.radius * 0.42f, hit.smallest * std::pow(std::max(1.0f, hit.largest / hit.smallest), grade));
        const Vec3  at{x, y, rng.range(-0.35f * scene.depth, 0.9f)};
        const Vec3  half{width * 0.55f, width * rng.range(0.30f, 0.5f), width * rng.range(0.35f, 0.55f)};
        if (std::ranges::any_of(pieces_, [&](const Piece& p) {
                const Vec3 d = p.rest - at;
                return p.rock && dot(d, d) < 0.25f * (width * 0.5f + p.radius) * (width * 0.5f + p.radius);
            })) continue;
        Piece p = thrown(at, grade, width * 0.5f);
        const int c = before_.colOf(x), up = before_.rowOf(y + 0.9f);
        const int skin = ground.skin(c, before_.rowOf(y)), kind = skin ? ReliefVertex::Skin + skin : ReliefVertex::Rock;
        // (with its turf if it lay at the top; timber in splinters, plates in flat pieces)
        const ReliefSkin::Pattern made = scene.skinned ? scene.skins[(size_t)skin].pattern : ReliefSkin::Rock;
        const bool wood = made == ReliefSkin::Planks, sheet = made == ReliefSkin::Panels || made == ReliefSkin::Cardboard || made == ReliefSkin::Paper || made == ReliefSkin::Board || made == ReliefSkin::Glazing;
        addChunk(*mesh, at, wood ? Vec3{half.x * 1.5f, half.y * 0.45f, half.z * 0.5f} : sheet ? Vec3{half.x * 1.25f, half.y * 1.1f, half.z * 0.22f} : half, !skin && !before_.solid(c, up), rng, kind);
        p.count = (uint32_t)mesh->indices.size() - p.first;
        pieces_.push_back(p);
    }
    if (pieces_.empty()) return;
    mesh->casters = (uint32_t)mesh->indices.size();
    finish(*mesh);
    mesh_ = std::move(mesh);
}

void ReliefDebris::step(const PixelGround& ground, float gravity, float depth) {
    const float density = (float)ground.pixelsPerMeter();
    for (Piece& p : pieces_) {
        p.velocity.y -= gravity * kStep;
        const int   n = 1 + (int)(std::max(std::abs(p.velocity.x), std::abs(p.velocity.y)) * kStep * density);
        const float dt = kStep / (float)n;
        for (int i = 0; i < n; ++i) {
            // What has left the body to the front falls past it
            const bool inside = p.at.z < 1.3f && p.at.z > -depth;
            const float x = p.at.x + p.velocity.x * dt, y = p.at.y + p.velocity.y * dt, r = p.radius * 0.62f;
            if (inside && ground.solidAt(x + std::copysign(r, p.velocity.x), p.at.y)) p.velocity.x *= -0.43f, p.spin *= -0.7f;
            else p.at.x = x;
            if (inside && ground.solidAt(p.at.x, y + std::copysign(r, p.velocity.y))) {
                p.velocity.y *= -0.38f, p.velocity.x *= 0.76f, p.velocity.z *= 0.6f;
                p.spin *= 0.6f;
            } else p.at.y = y;
            p.at.z += p.velocity.z * dt;
            p.angle += p.spin * dt;
        }
    }
}

void ReliefDebris::throwInto(ReliefPicture& scene, const PixelGround& ground, const GroundDebris::Impact& hit) {
    if (event_ != hit.event || before_.width() != ground.width() || before_.height() != ground.height() || hit.elapsed < 0) {
        pieces_.clear();
        mesh_.reset();
        sampled_ = 0, tick_ = 0, event_ = hit.event;
        if (ground.changes() != before_.changes()) before_ = ground;
        bodies_.clear(); // (shared: a few dozen pointers)
        for (const auto& mesh : scene.meshes) bodies_.emplace_back().mesh = mesh;
        for (const ReliefInstance& one : scene.instances)
            if (one.ground) bodies_.push_back(one);
        return;
    }
    if (hit.elapsed >= hit.lifetime || hit.radius <= 0 || !hit.count) return;
    // The cut and the event may arrive apart: the same random numbers against the new mask while the burst is young
    if (sampled_ != ground.changes() && (sampled_ == 0 || hit.elapsed < 0.35f)) {
        sampled_ = ground.changes(), tick_ = 0;
        sample(scene, ground, hit);
    }
    if (!mesh_) return;
    for (const int goal = (int)(hit.elapsed / kStep); tick_ < goal; ++tick_) step(ground, hit.gravity, scene.depth);
    const float left = std::clamp((1 - hit.elapsed / hit.lifetime) * 3.5f, 0.0f, 1.0f); // (they shrink to nothing)
    for (const Piece& p : pieces_) {
        ReliefInstance shown;
        shown.mesh = mesh_, shown.first = p.first, shown.count = p.count, shown.rock = p.rock;
        const Quat turn = quatFromAxisAngle(p.axis, p.angle);
        const Vec3 x = rotate(turn, {left, 0, 0}), y = rotate(turn, {0, left, 0}), z = rotate(turn, {0, 0, left});
        const Vec3 to = p.at - (x * p.rest.x + y * p.rest.y + z * p.rest.z);
        const float rows[3][4] = {{x.x, y.x, z.x, to.x}, {x.y, y.y, z.y, to.y}, {x.z, y.z, z.z, to.z}};
        for (int r = 0; r < 3; ++r) std::copy(std::begin(rows[r]), std::end(rows[r]), shown.place[r]);
        scene.instances.push_back(std::move(shown));
    }
}
