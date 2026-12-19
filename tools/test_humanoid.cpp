#include "game/RemotePlayers.h"
#include "models/PlayerModel.h"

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
} // namespace

int main() {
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
