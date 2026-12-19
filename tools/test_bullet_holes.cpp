#include "effects/BulletHoles.h"
#include "net/Protocol.h"
#include "world/Terrain.h"

#include <cstdio>
#include <cstdlib>

namespace {
void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}
bool close(Vec3 a, Vec3 b) { return length(a - b) < 0.0002f; }

void packet() {
    ProjectilesMsg shots;
    for (ProjectileImpact impact : {ProjectileImpact::None, ProjectileImpact::Hit, ProjectileImpact::Static, ProjectileImpact::Terrain})
        shots.ends.push_back({(uint16_t)shots.ends.size(), {1.5f, 4, 3}, impact});
    auto bytes = encode(ServerMessage{shots});
    const auto decoded = decodeServerMessage(bytes);
    check(decoded && std::holds_alternative<ProjectilesMsg>(*decoded), "Cannot decode projectile ends");
    const auto& ends = std::get<ProjectilesMsg>(*decoded).ends;
    check(ends.size() == shots.ends.size(), "Lost projectile ends");
    for (size_t i = 0; i < ends.size(); ++i)
        check(ends[i].impact == shots.ends[i].impact && ends[i].id == i && close(ends[i].position, shots.ends[i].position),
              "Wrong projectile impact");
    check(bytes.size() == encode(ServerMessage{ProjectilesMsg{}}).size() + 15 * ends.size(), "End byte grew");
    bytes.back() = 0xff;
    check(!decodeServerMessage(bytes), "Accepted invalid impact");
}

void modelHits() {
    // At local Z = 0.20 a fixed plate, in front of it a spinning blade and transparent glass.
    ModelData model;
    for (float z : {0.2f, 0.3f, 0.4f}) {
        const auto first = (uint32_t)model.vertices.size();
        for (Vec3 point : {Vec3{-1, -1, z}, Vec3{1, -1, z}, Vec3{0, 1, z}}) {
            model.indices.push_back((uint32_t)model.vertices.size());
            model.vertices.push_back({.position = point});
        }
        model.nodes.push_back({"part", {}, model.parts.size(), first, 3, first, 3, z == 0.3f ? 1u : 0u});
        model.parts.push_back({.firstIndex = first, .indexCount = 3});
    }
    model.parts.back().blendOpacity = 0.4f;
    model.spins.push_back({{}, {0, 0, 1}, 60});
    BulletHoles holes;
    const auto id = holes.addModel(model);
    holes.place(id, {0, 3, 10}, 0, 1);
    holes.place(id, {5, 3, 0}, radians(90), 2);
    float t = 5.29f;
    Vec3 n;
    check(holes.trace({0, 3, 0}, {1, 0, 0}, t, n) && std::abs(t - 4.6f) < 0.0002f && close(n, {-1, 0, 0}),
          "Placed model: spin, blend, scale or yaw was ignored");
    t = 3.1f;
    check(holes.trace({0, 3, 7}, {0, 0, 1}, t, n) && std::abs(t - 3.2f) < 0.0002f && close(n, {0, 0, -1}),
          "Back face should face the shooter, including a slightly recessed surface");
    t = 6;
    check(!holes.trace({0, 3, 7}, {0, 0, 1}, t, n) && t == 6, "Marked another surface far in front of the collider");
}

void worldHits() {
    MeshData wall;
    SurfaceMesh floor;
    wall.vertices = {{{-2, 0, 7}}, {{2, 0, 7}}, {{0, 4, 7}}};
    wall.indices = {0, 1, 2};
    floor.vertices = {{{-2, 0, -2}}, {{2, 0, -2}}, {{0, 0, 2}}};
    floor.indices = {0, 1, 2};
    BulletHoles holes;
    holes.addWorld(wall, floor);
    float t = 7.31f;
    Vec3 n;
    check(holes.trace({0, 1, 0}, {0, 0, 1}, t, n) && t == 7 && close(n, {0, 0, -1}), "Missed a fixed wall");
    t = 1.32f;
    check(holes.trace({0, 1, 0}, {0, -1, 0}, t, n) && t == 1 && close(n, {0, 1, 0}), "Missed a covered floor");
    auto grid = std::make_shared<HeightGrid>();
    grid->reset(50, 2);
    const Terrain terrain(1, grid);
    t = 2.39f;
    check(BulletHoles::traceGround(terrain, {0, 4, 0}, {0, -1, 0}, t, n) &&
          std::abs(t - 2) < 0.0002f && close(n, {0, 1, 0}), "Terrain mark sunk into the ground");
}

void marks() {
    BulletHoles holes;
    const Vec3 n{0, 1, 0};
    holes.stamp({}, n, -n, 1);
    holes.stamp({0.001f, 0, 0}, n, -n, 2);
    check(holes.marks().size() == 1 && holes.marks()[0].phase == 1, "Stacked marks at the same spot");
    for (uint16_t i = 1; i <= BulletHoles::kMaxMarks; ++i)
        holes.stamp({(float)i, 0, 0}, n, normalize(Vec3{1, -1, 0}), i);
    const auto hits = holes.marks();
    check(hits.size() == BulletHoles::kMaxMarks && hits.front().position.x == 1, "Wrong eviction order");
    check(hits.front().seed != hits.back().seed && hits.back().phase > 1, "Missing variation at glancing hits");
    holes = {};
    check(holes.marks().empty(), "Marks survived scene reset");
}
}

int main() {
    packet();
    modelHits();
    worldHits();
    marks();
    std::puts("Bullet impact checks passed");
}
