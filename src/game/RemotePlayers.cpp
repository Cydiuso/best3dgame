#include "game/RemotePlayers.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <set>

#include "game/PlayerModel.h"

namespace {
constexpr double kInterpolationDelay = 0.1 * kTickRate; // 100 ms in Ticks
constexpr size_t kMaxSamples = 40;                       // ~1,3 s bei 30 Hz

float lerpAngle(float a, float b, float t) { return a + std::remainder(b - a, 2.0f * kPi) * t; }

PlayerState interpolate(const PlayerState& a, const PlayerState& b, float t) {
    PlayerState s = t < 0.5f ? a : b;
    s.feet = a.feet + (b.feet - a.feet) * t;
    s.yaw = lerpAngle(a.yaw, b.yaw, t);
    s.pitch = a.pitch + (b.pitch - a.pitch) * t;
    s.velForward = a.velForward + (b.velForward - a.velForward) * t;
    s.velRight = a.velRight + (b.velRight - a.velRight) * t;
    return s;
}

const PlayerInfo* findInfo(const std::vector<PlayerInfo>& roster, uint8_t id) {
    for (const PlayerInfo& p : roster)
        if (p.id == id) return &p;
    return nullptr;
}
} // namespace

void RemotePlayers::clear() {
    remotes_.clear();
    roster_.clear();
    shown_.clear();
    hasRoster_ = false;
    timeSynced_ = false;
    latestTick_ = 0;
}

void RemotePlayers::onSnapshot(const SnapshotMsg& snapshot) {
    if (timeSynced_ && snapshot.serverTick - latestTick_ >= 0x80000000u) return; // veraltet/vertauscht
    latestTick_ = snapshot.serverTick;

    // Serverzeit nachführen: große Abweichung -> springen, sonst sanft angleichen
    double diff = (double)snapshot.serverTick - serverTime_;
    if (!timeSynced_ || std::abs(diff) > kTickRate) serverTime_ = snapshot.serverTick;
    else serverTime_ += diff * 0.1;
    timeSynced_ = true;

    std::set<uint8_t> present;
    for (const SnapshotPlayer& p : snapshot.players) {
        if (p.id == localId_) continue;
        present.insert(p.id);
        Remote& r = remotes_[p.id];
        r.samples.push_back({snapshot.serverTick, p.state});
        if (r.samples.size() > kMaxSamples) r.samples.pop_front();
        if (!r.valid) {
            r.current = p.state;
            r.valid = true;
        }
    }
    // Wer im Snapshot fehlt, ist nicht mehr da
    std::erase_if(remotes_, [&](const auto& entry) { return !present.contains(entry.first); });
}

void RemotePlayers::onPlayerList(const PlayerListMsg& list, std::vector<std::string>& events) {
    if (hasRoster_) {
        for (const PlayerInfo& p : list.players) {
            const PlayerInfo* old = findInfo(roster_, p.id);
            if ((!old || old->name != p.name) && p.id != localId_) events.push_back(std::format("{} ist beigetreten", p.name));
        }
        for (const PlayerInfo& p : roster_) {
            const PlayerInfo* now = findInfo(list.players, p.id);
            if ((!now || now->name != p.name) && p.id != localId_) events.push_back(std::format("{} hat das Spiel verlassen", p.name));
        }
    }
    roster_ = list.players;
    std::ranges::sort(roster_, {}, &PlayerInfo::id);
    hasRoster_ = true;
}

void RemotePlayers::update(float frameTime) {
    if (timeSynced_) serverTime_ += frameTime * kTickRate;
    const double renderTick = serverTime_ - kInterpolationDelay;

    shown_.clear();
    for (auto& [id, r] : remotes_) {
        if (r.samples.empty()) continue;

        // Die zwei Samples um renderTick suchen; außerhalb davon am Rand festhalten
        const Sample* a = &r.samples.front();
        const Sample* b = a;
        for (const Sample& s : r.samples) {
            if ((double)s.tick <= renderTick) a = &s;
            if ((double)s.tick >= renderTick) {
                b = &s;
                break;
            }
            b = &s;
        }
        float t = 0;
        if (b->tick != a->tick) t = (float)std::clamp((renderTick - a->tick) / (double)(b->tick - a->tick), 0.0, 1.0);
        r.current = interpolate(a->state, b->state, t);

        // Schritte passend zur Geschwindigkeit
        float speed = r.current.horizontalSpeed();
        r.walkPhase = std::remainder(r.walkPhase + speed * frameTime * 2.4f, 2.0f * kPi);
        float target = r.current.onGround ? std::clamp(speed / 5.0f, 0.0f, 1.0f) : 0.0f;
        r.walkAmount += (target - r.walkAmount) * (1.0f - std::exp(-10.0f * frameTime));

        const PlayerInfo* info = findInfo(roster_, id);
        shown_.push_back({
            .id = id,
            .name = info ? info->name : std::format("Spieler {}", id + 1),
            .color = kPlayerColors[(info ? info->color : id) % kPlayerColorCount],
            .feet = r.current.feet,
        });
    }
}

void RemotePlayers::appendMeshes(MeshData& mesh) const {
    for (const Shown& s : shown_) {
        const Remote& r = remotes_.at(s.id);
        appendPlayerModel(mesh, {
            .feet = r.current.feet,
            .yaw = r.current.yaw,
            .pitch = r.current.pitch,
            .walkPhase = r.walkPhase,
            .walkAmount = r.walkAmount,
            .inAir = !r.current.onGround,
            .shirtColor = linearColorFromHex(s.color),
        });
    }
}
