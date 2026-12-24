#include "game/RemotePlayers.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <set>

#include "core/Text.h"
#include "rules/Combat.h"
#include "world/Felling.h" // kChopInterval
#include "models/ModelKit.h"
#include "models/SproutModel.h"
#include "rules/SideScroller.h"
#include "models/PlayerModel.h"

namespace {
constexpr double kInterpolationDelay = 0.1 * kTickRate; // 100 ms in ticks
constexpr size_t kMaxSamples = 40;                       // ~1.3 s at 30 Hz
constexpr double kClockCatchUp = 1.5;                    // 1/s: share of the deviation of the clock made up per second
constexpr float  kMaxLead = 0.35f;                       // s: a vehicle is moved on at most this far
constexpr float  kLeadSmoothing = 0.5f;                  // s: time constant with which the lead follows the ping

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

// How fast the heading turns at sample k (rad/s): from the samples before and after it
template <class Samples> float turnRateAt(const Samples& samples, size_t k) {
    const size_t before = k > 0 ? k - 1 : k, after = k + 1 < samples.size() ? k + 1 : k;
    if (samples[after].tick == samples[before].tick) return 0.0f;
    return std::remainder(samples[after].state.yaw - samples[before].state.yaw, 2.0f * kPi) /
           ((float)(samples[after].tick - samples[before].tick) / (float)kTickRate);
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
    swings_.clear();
    hasRoster_ = false;
    timeSynced_ = false;
    clockError_ = 0;
    latestTick_ = 0;
}

void RemotePlayers::onSnapshot(const SnapshotMsg& snapshot) {
    if (timeSynced_ && snapshot.serverTick - latestTick_ >= 0x80000000u) return; // outdated/swapped
    latestTick_ = snapshot.serverTick;

    // Follow the server time: a large deviation jumps, a small one only goes into clockError_ (averaged over the
    // snapshots), which update works off a little in every frame. Adjusting the clock itself per snapshot would make it
    // jump 30 times per second: a snapshot is noticed only in the next frame, so the deviation varies by up to a frame
    // – and a vehicle at 30 m/s moves half a meter per tick
    const double diff = (double)snapshot.serverTick - serverTime_;
    if (!timeSynced_ || std::abs(diff) > kTickRate) {
        serverTime_ = snapshot.serverTick;
        clockError_ = 0;
    } else {
        clockError_ += (diff - clockError_) * 0.1;
    }
    timeSynced_ = true;

    std::set<uint8_t> present;
    for (const SnapshotPlayer& p : snapshot.players) {
        if (p.id == localId_) continue;
        present.insert(p.id);
        Remote& r = remotes_[p.id];
        if (r.valid && p.lives != r.lives) { // revived: do not glide across the map or keep the old foot contacts
            r.samples.clear();
            r.animation = {};
        }
        r.samples.push_back({snapshot.serverTick, p.state});
        if (r.samples.size() > kMaxSamples) r.samples.pop_front();
        if (!r.valid) {
            r.current = p.state;
            r.valid = true;
        } else if (p.chops != r.chops) {
            // Play the blow at the speed of the equipment, the way the player sees it themselves
            const PlayerInfo* info = findInfo(roster_, p.id);
            const float seconds = info ? swingSeconds(info->equipment, vitalsOf(p.state.character)) : kChopInterval;
            r.animation.startChop(kChopInterval / seconds);
            swings_.push_back({p.id, seconds});
        }
        r.chops = p.chops;
        r.lives = p.lives;
        r.health = p.health;
    }
    // Whoever is missing in the snapshot is no longer here
    std::erase_if(remotes_, [&](const auto& entry) { return !present.contains(entry.first); });
}

void RemotePlayers::startHurt(uint8_t id) {
    if (auto it = remotes_.find(id); it != remotes_.end()) {
        it->second.animation.startHurt();
        it->second.flash = modelkit::kHitFlashSeconds;
        it->second.hurt = 0;
    }
}

const RemotePlayers::Shown* RemotePlayers::find(uint8_t id) const {
    for (const Shown& s : shown_)
        if (s.id == id) return &s;
    return nullptr;
}

void RemotePlayers::onPlayerList(const PlayerListMsg& list, std::vector<std::string>& events) {
    if (hasRoster_) {
        for (const PlayerInfo& p : list.players) {
            const PlayerInfo* old = findInfo(roster_, p.id);
            if ((!old || old->name != p.name) && p.id != localId_ && !p.npc)
                events.push_back(trf("{} joined", p.name));
        }
        for (const PlayerInfo& p : roster_) {
            const PlayerInfo* now = findInfo(list.players, p.id);
            if ((!now || now->name != p.name) && p.id != localId_ && !p.npc)
                events.push_back(trf("{} left the game", p.name));
        }
    }
    roster_ = list.players;
    std::ranges::sort(roster_, {}, &PlayerInfo::id);
    hasRoster_ = true;
}

void RemotePlayers::update(float frameTime, const std::function<float(const Vec3&)>& ground,
                           const std::function<float(const PlayerState&)>& lead, const PlayerRigs* rigs) {
    if (timeSynced_) {
        // The clock runs with the frames and catches up with the averaged deviation within about a second
        const double fix = clockError_ * std::min(1.0, (double)frameTime * kClockCatchUp);
        serverTime_ += frameTime * kTickRate + fix;
        clockError_ -= fix;
    }
    const double renderTick = serverTime_ - kInterpolationDelay;

    shown_.clear();
    for (auto& [id, r] : remotes_) {
        r.flash = std::max(0.0f, r.flash - frameTime);
        if (r.hurt >= 0) r.hurt = std::min(r.hurt + frameTime, 60.0f);
        if (r.samples.empty()) continue;

        // Find the two samples around renderTick; hold at the edge outside of them
        size_t ia = 0, ib = 0;
        for (size_t k = 0; k < r.samples.size(); ++k) {
            if ((double)r.samples[k].tick <= renderTick) ia = k;
            ib = k;
            if ((double)r.samples[k].tick >= renderTick) break;
        }
        const Sample* a = &r.samples[ia];
        const Sample* b = &r.samples[ib];
        float t = 0;
        if (b->tick != a->tick) t = (float)std::clamp((renderTick - a->tick) / (double)(b->tick - a->tick), 0.0, 1.0);
        r.current = interpolate(a->state, b->state, t);

        // Moved on to the present (vehicles): along the arc it drives – its motion turned by half of what its heading
        // turns in that time. How fast it turns is known at every sample (from its neighbors) and blended between two
        // of them, so it changes without steps; smoothed on top: steering changes at once, the picture must not jump
        const float turning = turnRateAt(r.samples, ia) + (turnRateAt(r.samples, ib) - turnRateAt(r.samples, ia)) * t;
        r.turnRate += (turning - r.turnRate) * (1.0f - std::exp(-12.0f * frameTime));
        // How far ahead: it follows the wish of the game (100 ms + ping) softly – the ping is measured anew several
        // times per second, and every millisecond it changes by moves a vehicle at 30 m/s by 3 cm at once
        const float wanted = lead ? std::clamp(lead(r.current), 0.0f, kMaxLead) : 0.0f;
        if (wanted <= 0 || r.lead <= 0) r.lead = wanted; // (begins or ends at once: not a vehicle any more)
        else r.lead += (wanted - r.lead) * (1.0f - std::exp(-frameTime / kLeadSmoothing));
        if (const float ahead = r.lead; ahead > 0) {
            PlayerState halfway = r.current;
            halfway.yaw += r.turnRate * ahead * 0.5f;
            const Vec3 motion = worldVelocity(halfway);
            r.current.feet.x += motion.x * ahead;
            r.current.feet.z += motion.z * ahead;
            r.current.yaw += r.turnRate * ahead;
            // Its height: what carries it there (up a ramp), in the air its fall
            const float carried = ground && r.current.onGround ? ground(r.current.feet + Vec3{0, 1.0f, 0}) : 1e9f;
            if (std::abs(carried - r.current.feet.y) < 1.5f) r.current.feet.y = carried;
            else r.current.feet.y += r.current.velY * ahead;
        }

        const bool rigged = rigs && rigs->forPlayer(r.current) >= 0;
        r.animation.update(r.current, frameTime, rigged, ground);
        if (isVehicleFigure(r.current.figure)) {
            float below[4];
            for (int wheel = 0; wheel < 4; ++wheel)
                below[wheel] = ground ? ground(carWheelSpot(r.current, wheel)) : r.current.feet.y;
            r.car.update(r.current, below, frameTime);
        }

        const PlayerInfo* info = findInfo(roster_, id);
        shown_.push_back({
            .id = id,
            .name = info ? info->name : trf("Player {}", id + 1),
            .color = kPlayerColors[(info ? info->color : id) % kPlayerColorCount],
            .feet = r.current.feet,
            .faction = info ? info->faction : Faction::First,
            .race = info ? info->race : Race::First,
            .health = r.health,
            .maxHealth = maxHealth(info ? info->equipment : EquipmentIds{}, vitalsOf(r.current.character)),
            .lying = r.current.lying,
            .yaw = r.current.yaw,
            .vehicle = isVehicleFigure(r.current.figure),
            .character = r.current.character,
            .figure = r.current.figure,
            .pick = r.current.pick,
            .velocity = worldVelocity(r.current),
            .flash = r.flash,
            .hurt = r.hurt,
            .onGround = r.current.onGround,
            .crouched = (r.current.sideFlags & kSideCrouched) != 0,
            .burst = (r.current.sideFlags & kSideBurst) != 0,
            .swing = r.animation.chop,
            .footfall = rigged ? std::optional(r.animation.motion.footfall) : std::nullopt,
        });
    }
}

namespace {
constexpr float kNoMuzzle = 1e30f; // (no gun in the hand: appendPlayerModel left the muzzle as it was)
}

void RemotePlayers::appendMeshes(MeshData& mesh, std::vector<TorchFlame>* torches, MeshData* toon,
                                 const std::function<bool(const Shown&)>& hide, std::vector<ModelInstance>* held,
                                 std::map<uint8_t, Vec3>* muzzles, const PlayerRigs* rigs) const {
    for (const Shown& s : shown_) {
        if (s.health <= 0 || (hide && hide(s))) continue;
        const Remote& r = remotes_.at(s.id);
        const PlayerInfo* info = findInfo(roster_, s.id);
        Vec3 flame, muzzle{kNoMuzzle, 0, 0};
        const bool torch = info && givesLight(info->equipment[kSlotTool]);
        const size_t first = mesh.vertices.size();
        const uint8_t figure = figureOf(r.current.figure);
        const FigureShape& shape = figureShape(r.current.figure, r.current.pick, s.race);
        if (toon && figure == kFigureSprout) { // the sprout (like the own figure)
            appendSproutFigure(*toon, r.current.feet, r.current.yaw, r.animation);
            continue;
        }
        if (isVehicleFigure(figure)) { // a vehicle (movement Drive): the car, or a kart with its driver
            PlayerPose driver;
            driver.shirtColor = s.color;
            driver.look = info ? info->color : s.id;
            driver.animation = r.animation;
            driver.shape = &shape;
            appendVehicleModel(mesh, toon, figure, r.current.feet, r.current.yaw, s.color, r.car, driver);
            if (r.flash > 0) modelkit::flashVertices(mesh, first);
            continue;
        }
        appendPlayerModel(mesh, {
            .feet = r.current.feet,
            .yaw = r.current.yaw,
            .pitch = r.current.pitch,
            .animation = r.animation,
            .shirtColor = s.color,
            .look = info ? info->color : s.id,
            .equipment = info ? info->equipment : EquipmentIds{},
            .shape = &shape, // of the figure of the character (otherwise of the race)
            .lying = r.current.lying, // in bed (the direction of the bed is then in yaw)
            .rig = rigs ? rigs->forPlayer(r.current) : -1,
        }, torch ? &flame : nullptr, held, muzzles ? &muzzle : nullptr);
        if (muzzles && muzzle.x != kNoMuzzle) (*muzzles)[s.id] = muzzle;
        if (r.flash > 0) modelkit::flashVertices(mesh, first);
        if (torch && torches)
            torches->push_back({flame, torchSeed(s.id),
                                shinesAhead(info->equipment[kSlotTool]) ? forwardFromYawPitch(r.current.yaw, r.current.pitch)
                                                                        : Vec3{}});
    }
}
