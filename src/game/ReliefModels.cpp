// Models and loose pieces in the scene of a ground in depth (see ReliefModels.h)
#include "game/ReliefModels.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

#include "math/Random.h"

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

// --- What a blast tears out ---

namespace {

constexpr float kStep = 1.0f / 120; // s, of the flight: the same at every frame rate

// An angular lump: the hull of a few random points on a flattened ball, each face with its own flat normal
void addChunk(ReliefMesh& mesh, const Vec3& at, const Vec3& half, bool grown, Random& rng) {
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
                for (const int i : {a, b, c}) {
                    mesh.indices.push_back((uint32_t)mesh.vertices.size());
                    mesh.vertices.push_back({at + points[i], {snorm(n.x), snorm(n.y), snorm(n.z), 0},
                                             {(uint8_t)(grown && n.y > 0.35f ? 220 : 0), 0, 128, 255},
                                             {ReliefVertex::Rock, 255, 255, random}});
                }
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
        return before_.solid(c, r) && !ground.solid(c, r);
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
    struct Triangle { const ReliefMesh* of; uint32_t at; Vec3 middle; };
    std::vector<Triangle> torn;
    for (const auto& body : bodies_) {
        if (body->lo.x > hit.x + hit.radius || body->hi.x < hit.x - hit.radius || body->lo.y > hit.y + hit.radius || body->hi.y < hit.y - hit.radius) continue;
        for (uint32_t t = 0; t + 2 < body->indices.size(); t += 3) {
            const ReliefVertex* v[3];
            for (uint32_t q = 0; q < 3; ++q) v[q] = &body->vertices[body->indices[t + q]];
            if (v[0]->extra[0] == ReliefVertex::Rock || v[0]->extra[0] == ReliefVertex::Plant) continue;
            const Vec3 middle = (v[0]->position + v[1]->position + v[2]->position) * (1.0f / 3);
            const float dx = middle.x - hit.x, dy = middle.y - hit.y;
            if (dx * dx + dy * dy < hit.radius * hit.radius && gone(middle.x, middle.y)) torn.push_back({body.get(), t, middle});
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
        addChunk(*mesh, at, half, !before_.solid(c, up), rng); // (with its turf if it lay at the top)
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
        bodies_ = scene.meshes; // (shared: a few dozen pointers)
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
