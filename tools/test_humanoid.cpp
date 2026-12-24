#include "game/RemotePlayers.h"
#include "models/PlayerModel.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {
void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

std::vector<ModelInstance> sample(const PlayerPose& pose) {
    MeshData mesh;
    std::vector<ModelInstance> parts;
    appendPlayerModel(mesh, pose, nullptr, &parts);
    check(parts.size() == kPlayerJoints + (pose.equipment[kSlotTool] ? 1 : 0), "Missing joint or tool");
    // The pistol is emitted after the right hand. Check joint endpoints as drawn, including rotations.
    for (size_t base : {3u, 9u}) {
        const size_t leg = base + 3 + (base == 9 && pose.equipment[kSlotTool] ? 1 : 0);
        auto link = [&](size_t i, float metres) {
            const auto& bone = parts[i];
            const Vec3 end = bone.position + rotate(bone.turn, {0, -metres, 0});
            check(length(end - parts[i + 1].position) < 0.0001f, "Disconnected limb");
        };
        link(base, 0.28f);
        link(base + 1, 0.255f);
        link(leg, 0.42f);
        link(leg + 1, 0.40f);
    }
    return parts;
}

float flat(const Vec3&) { return 0; }

void stride(int hz, float forward, float right) {
    PlayerPose p;
    p.rig = (int)ModelId::Count;
    PlayerState s;
    s.velForward = forward;
    s.velRight = right;
    const float dt = 1.0f / hz;
    Vec3 last[2]{};
    bool planted[2]{};
    int contacts = 0, events = 0;
    for (int frame = 0; frame < 5 * hz; ++frame) {
        s.feet = s.feet + Vec3{right, 0, -forward} * dt;
        p.feet = s.feet;
        p.animation.update(s, dt, true, flat);
        const auto parts = sample(p);
        const auto& motion = p.animation.motion;
        if (frame >= hz && motion.footfall) ++events;
        for (int i = 0; i < 2; ++i) {
            const Vec3 ankle = parts[i ? 14 : 8].position;
            const bool contact = motion.feet[i].planted;
            if (contact) check(std::abs(ankle.y - 0.055f) < 0.0001f, "Floating support foot");
            if (frame >= hz && contact && planted[i]) {
                check(length(ankle - last[i]) < 0.0002f, "Support foot slid at constant speed");
                ++contacts;
            }
            last[i] = ankle;
            planted[i] = contact;
        }
    }
    check(events >= 8 && events <= 20, "Missing or duplicate footstep sounds");
    if (hz >= 60) check(contacts > 4, "No sustained foot contacts");
}

void transitions() {
    constexpr float dt = 1.0f / 60;
    PlayerPose p;
    p.rig = (int)ModelId::Count;
    PlayerState s;
    const auto& m = p.animation.motion;
    for (int frame = 0; frame < 60; ++frame)
        p.animation.update(s, dt, true, [](const Vec3& at) { return at.x < 0 ? 0.19f : 0.0f; });
    const auto still = sample(p);
    check(std::abs(still[8].position.y - still[14].position.y - 0.19f) < 0.001f, "Feet missed separate stairs");

    s.onGround = false;
    for (int frame = 0; frame < 48; ++frame) {
        s.velY = 8.0f - frame / 3.0f;
        p.animation.update(s, dt, true, flat);
        check(!m.footfall && !m.feet[0].planted && !m.feet[1].planted, "Contact in mid-air");
        sample(p);
    }
    s.onGround = true;
    s.velY = 0;
    p.animation.update(s, dt, true, flat);
    check(!m.footfall && std::min(m.feet[0].ankle.y, m.feet[1].ankle.y) < 0.056f, "Landing without support");
    float peak = 0;
    for (int frame = 0; frame < 60; ++frame) {
        p.animation.update(s, dt, true, flat);
        peak = std::max(peak, m.landing);
    }
    check(peak > 0.8f && m.landing < 0.01f, "Landing did not compress and recover");

    auto catalog = std::make_shared<ItemCatalog>();
    catalog->items.push_back({.kind = ItemKind::Tool, .modelIndex = p.rig + kPlayerJoints, .style = ItemStyle::kPistol});
    catalog->finish();
    useItems(catalog);
    p.equipment[kSlotTool] = 1;
    p.animation.fire();
    for (int frame = 0; frame < 100; ++frame) {
        s.yaw = std::remainder(frame * 0.062f, 2 * kPi);
        p.yaw = s.yaw;
        p.pitch = std::sin(frame * 0.1f) * 1.2f;
        p.animation.update(s, dt, true, flat);
        const auto parts = sample(p);
        if (frame == 2) check(m.recoil > 0.6f, "No recoil");
        if (frame >= 9 && frame < 50) {
            const auto& gun = parts[12];
            check(length(gun.position + rotate(gun.turn, {-0.049f, -0.028f, 0.026f}) - parts[5].position) < 0.0001f,
                  "Support hand lost its grip");
        }
    }
    check(m.aim == 0 && std::abs(m.recoil) < 0.001f, "Did not return to rest");
    s.feet = {80, 0, 0};
    p.animation.update(s, dt, true, flat);
    check(!m.footfall && m.move == 0 && m.turn == 0, "Respawn retained the old motion");
}

void remoteSteps() {
    RemotePlayers others;
    PlayerRigs rigs;
    rigs.fallback = (int)ModelId::Count;
    SnapshotPlayer player{.id = 3, .health = 100};
    player.state.velForward = 6.75f;
    int events = 0;
    // Thirty snapshots per second. Draw twice between successive network samples.
    for (unsigned tick = 0; tick < 240; ++tick) {
        if (tick % 2 == 0) {
            player.state.feet.z = -player.state.velForward * tick * kTickDt;
            others.onSnapshot({.serverTick = tick, .players = {player}});
        }
        others.update(kTickDt, flat, {}, &rigs);
        const auto* shown = others.find(player.id);
        check(shown && shown->footfall.has_value(), "Lost remote rig");
        if (*shown->footfall) ++events;
    }
    check(events >= 13 && events <= 17, "Remote steps did not track the interpolated run");
    ++player.lives;
    player.state = {};
    others.onSnapshot({.serverTick = 240, .players = {player}});
    others.update(kTickDt, flat, {}, &rigs);
    check(others.find(player.id)->footfall == false, "Footstep on remote respawn");
    others.update(kTickDt, flat);
    check(!others.find(player.id)->footfall.has_value(), "Built-in figure lost distance footsteps");
}

// The building blocks of a figure (rules/Race.h FigureShape): every option of every choice, with small, large and
// neutral numbers and in every pose, gives a whole mesh that stands on the ground and is as high as its shape says
void shapes() {
    std::vector<FigureShape> list(1);
    auto with = [&](auto&& change) { change(list.emplace_back()); };
    for (int i = 0; i < 8; ++i) // (the numbers beyond the last option of a choice draw nothing: still a whole figure)
        with([&](FigureShape& f) {
            f.ears = (FigureEars)std::min(i, (int)FigureEars::Flat);
            f.brows = (FigureBrows)std::min(i, (int)FigureBrows::Ridge);
            f.nose = (FigureNose)std::min(i, (int)FigureNose::Knob);
            f.mouth = (FigureMouth)std::min(i, (int)FigureMouth::Pout);
            f.teeth = (FigureTeeth)std::min(i, (int)FigureTeeth::Tusks);
            f.hair = (FigureHair)std::min(i, (int)FigureHair::Thin);
            f.beard = (FigureBeard)std::min(i, (int)FigureBeard::Long);
            f.horns = (FigureHorns)std::min(i, (int)FigureHorns::Horns);
            f.clothes = (FigureClothes)std::min(i, (int)FigureClothes::Tunic);
            f.glowingEyes = i % 2 != 0;
        });
    for (int i = 1; i <= (int)FigureHeadgear::Helmet; ++i)
        with([&](FigureShape& f) { f.headgear = (FigureHeadgear)i, f.hair = FigureHair::Long, f.beard = FigureBeard::Long; });
    with([](FigureShape& f) { f.body = {0.5f, 0.4f, 0.5f}, f.head = {2, 2, 2}, f.legLength = 0.4f, f.armLength = 0.5f, f.eyeSize = 2; });
    with([](FigureShape& f) { f.body = {2, 1.8f, 2}, f.head = {0.5f, 0.5f, 0.5f}, f.legLength = 1.4f, f.armLength = 1.4f, f.hunch = 0.6f; });
    size_t vertices = 0;
    for (FigureShape& f : list) {
        f.eyeHeight = standingEyeHeight(f);
        for (int at = 0; at < 5; ++at) { // standing, walking, running, jumping, striking
            PlayerPose pose;
            pose.shape = &f;
            pose.look = (uint8_t)at;
            pose.animation.move = at == 1 || at == 2 ? 1.0f : 0.0f;
            pose.animation.run = at == 2 ? 1.0f : 0.0f;
            pose.animation.phase = 0.7f * (float)at;
            pose.animation.air = at == 3 ? 1.0f : 0.0f;
            pose.animation.chop = at == 4 ? 0.2f : -1.0f;
            MeshData mesh;
            appendPlayerModel(mesh, pose);
            check(!mesh.vertices.empty() && mesh.indices.size() % 3 == 0, "A figure without a mesh");
            float low = 99, high = -99;
            for (const auto& v : mesh.vertices) {
                check(std::isfinite(v.position.x + v.position.y + v.position.z + v.normal.x + v.normal.y + v.normal.z), "NaN in a figure");
                low = std::min(low, v.position.y), high = std::max(high, v.position.y);
            }
            for (uint32_t index : mesh.indices) check(index < mesh.vertices.size(), "Index beyond the vertices of a figure");
            vertices = std::max(vertices, mesh.vertices.size());
            if (at != 0) continue;
            check(std::abs(low) < 0.03f * f.body.y + 0.01f, "A standing figure is not on the ground");
            check(high > f.eyeHeight - 0.35f * f.body.y && high < f.eyeHeight + 0.75f, "The eye height does not fit the figure");
        }
    }
    // What the drawing costs (built anew every frame): the neutral figure and the one with the most on it
    for (const FigureShape* f : {&list[0], &list[7]}) {
        MeshData mesh;
        const auto from = std::chrono::steady_clock::now();
        constexpr int kTimes = 2000;
        for (int i = 0; i < kTimes; ++i) {
            mesh.vertices.clear(), mesh.indices.clear();
            appendPlayerModel(mesh, {.shape = f});
        }
        const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - from).count() / kTimes;
        std::printf("Figure: %zu triangles, %.0f us\n", mesh.indices.size() / 3, us);
    }
}
} // namespace

int main() {
    shapes();
    for (int hz : {30, 60, 120}) {
        stride(hz, 1.5f, 0);
        stride(hz, 6.75f, 0);
        stride(hz, 12.15f, 0);
        stride(hz, -6.75f, 0);
        stride(hz, 0, 6.75f);
        stride(hz, -4.8f, -4.8f);
    }
    transitions();
    remoteSteps();
    std::puts("Humanoid motion checks passed");
}
