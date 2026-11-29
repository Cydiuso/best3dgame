#include "game/DefenseView.h"

#include <algorithm>
#include <cmath>
#include <format>

#include "core/Text.h"
#include "game/SceneObjects.h"
#include "models/ModelKit.h"
#include "world/World.h"

namespace {
constexpr double kDelayTicks = 6.0; // show this far in the past (100 ms, a good two MonstersMsg)

void appendMeshCopy(MeshData& to, const MeshData& from) {
    const uint32_t base = (uint32_t)to.vertices.size();
    to.vertices.insert(to.vertices.end(), from.vertices.begin(), from.vertices.end());
    for (uint32_t i : from.indices) to.indices.push_back(base + i);
}
} // namespace

void DefenseView::clear() {
    *this = DefenseView{};
}

const BedView* DefenseView::bedOf(uint8_t owner) const {
    for (const BedView& b : beds_)
        if (b.owner == owner) return &b;
    return nullptr;
}

const DefenseView::Shown* DefenseView::find(uint16_t id) const {
    for (const Shown& s : shown_)
        if (s.id == id) return &s;
    return nullptr;
}

Vec3 DefenseView::nexus(const World& world) const {
    return {state_.nexusX, nexusY_ ? *nexusY_ : world.terrain().heightAt(state_.nexusX, state_.nexusZ), state_.nexusZ};
}

void DefenseView::onDefense(const DefenseMsg& msg, std::vector<std::string>& notices, const Bindings& keys, uint8_t features) {
    const DefenseState& s = msg.state;
    const bool changed = hasState_ && s.changes != state_.changes;
    // The notices are those of a defense in rounds: each only if the match has what it speaks of
    const bool nexus = features & kFeatureNexus, rounds = features & kFeatureRounds, vote = features & kFeatureVote;
    const bool beds = features & kFeatureBeds;
    const bool nexusHit = nexus && hasState_ && s.nexusHealth < state_.nexusHealth && s.phase == DefensePhase::Attack;
    if (rounds && (changed || !hasState_)) {
        switch (s.phase) {
        case DefensePhase::Setup:
            if (changed && state_.phase == DefensePhase::Setup) break; // only the nexus was moved
            if (beds && vote)
                notices.push_back(trf("Preparation: set up your bed ({}), gather and build, then vote ({}). "
                                      "{} rounds.", keys.label(Command::Bed), keys.label(Command::Ready), s.rounds));
            if (nexus && s.nexusMovable)
                notices.push_back(trf("Before the first round you can move the nexus once ({}).", keys.label(Command::Nexus)));
            break;
        case DefensePhase::Prepare:
            if (!vote) break;
            notices.push_back(changed ? trf("Round {} survived! Everyone is healed. Next round in {:.0f} minutes "
                                            "({}: ready).", s.round - 1, std::ceil(s.secondsLeft / 60.0f), keys.label(Command::Ready))
                                      : trf("Preparation for round {} ({}: ready).", s.round, keys.label(Command::Ready)));
            break;
        case DefensePhase::Attack:
            notices.push_back(trf("Round {} of {}: the attack begins! ({} enemies)", s.round, s.rounds,
                                          s.enemiesLeft));
            break;
        case DefensePhase::Won:
            if (nexus) notices.push_back(tr("Won! The nexus survived all rounds."));
            break;
        case DefensePhase::Lost:
            if (nexus) notices.push_back(tr("Lost – the nexus has fallen."));
            break;
        }
    }
    if (nexusHit && state_.nexusHealth > 30 && s.nexusHealth <= 30)
        notices.push_back(tr("The nexus is badly damaged!"));
    if (nexus && changed && s.phase == DefensePhase::Setup && state_.phase == DefensePhase::Setup && state_.nexusMovable &&
        !s.nexusMovable)
        notices.push_back(tr("The nexus was moved – its place is now fixed."));
    beds_ = msg.beds;
    state_ = s;
    secondsLeft_ = s.secondsLeft;
    hasState_ = true;
}

void DefenseView::onMonsters(const MonstersMsg& msg) {
    if (msg.serverTick < latestTick_ && latestTick_ - msg.serverTick < 0x80000000u) return; // outdated
    latestTick_ = msg.serverTick;
    for (auto& [id, m] : monsters_) m.seen = false;
    for (const MonsterView& v : msg.monsters) {
        auto [it, inserted] = monsters_.try_emplace(v.id);
        Monster& m = it->second;
        if (inserted) {
            m.kind = v.kind;
            m.health = v.health;
            m.swings = v.swings;
            m.lastFeet = v.feet;
            m.pose.look = v.id;
        }
        m.seen = true;
        m.maxHealth = v.maxHealth;
        m.moving = v.moving;
        m.pose.missed = v.missed;
        // Events: hit and death from the health, blow from the counter
        if (v.health < m.health) {
            events_.push_back({v.health == 0 ? Event::Kind::Died : Event::Kind::Hurt, v.id, v.feet, m.health - v.health});
            if (v.health == 0) m.pose.death = 0;
            else if (m.predicted <= 0) m.pose.hurt = 0;
            if (m.predicted <= 0) m.flash = modelkit::kHitFlashSeconds;
            m.predicted = 0;
        }
        if (v.swings != m.swings) {
            m.pose.attack = 0;
            events_.push_back({Event::Kind::Swing, v.id, v.feet});
        }
        m.health = v.health;
        m.swings = v.swings;
        m.samples.push_back({msg.serverTick, v.feet, v.yaw});
        while (m.samples.size() > 8) m.samples.pop_front();
    }
    std::erase_if(monsters_, [](const auto& entry) { return !entry.second.seen; }); // defeated and gone
}

void DefenseView::predictHit(uint16_t id) {
    auto it = monsters_.find(id);
    if (it == monsters_.end()) return;
    it->second.flash = modelkit::kHitFlashSeconds;
    it->second.pose.hurt = 0;
    it->second.predicted = 0.8f; // longer than ping plus interpolation
}

void DefenseView::update(float dt, std::optional<double> serverSeconds) {
    time_ += dt;
    if (secondsLeft_ > 0) secondsLeft_ = std::max(0.0f, secondsLeft_ - dt);
    renderTick_ = serverSeconds ? *serverSeconds * kTickRate - kDelayTicks : (double)latestTick_ - kDelayTicks;

    shown_.clear();
    for (auto& [id, m] : monsters_) {
        if (m.samples.empty()) continue;
        // Interpolate between the two samples around renderTick_ (otherwise the nearest)
        Vec3 feet = m.samples.back().feet;
        float yaw = m.samples.back().yaw;
        for (size_t i = 0; i + 1 < m.samples.size(); ++i) {
            const Sample& a = m.samples[i];
            const Sample& b = m.samples[i + 1];
            if (renderTick_ < (double)a.tick) {
                feet = a.feet;
                yaw = a.yaw;
                break;
            }
            if (renderTick_ <= (double)b.tick) {
                const float t = b.tick == a.tick ? 1.0f : (float)((renderTick_ - a.tick) / (double)(b.tick - a.tick));
                feet = a.feet + (b.feet - a.feet) * t;
                yaw = a.yaw + std::remainder(b.yaw - a.yaw, 2.0f * kPi) * t;
                break;
            }
        }
        // Animation: step cycle from the distance covered, blow, hit and death run in seconds
        const float moved = length(Vec3{feet.x - m.lastFeet.x, 0, feet.z - m.lastFeet.z});
        m.lastFeet = feet;
        const float speed = dt > 0 ? moved / dt : 0.0f;
        m.pose.move += ((speed > 0.4f ? 1.0f : 0.0f) - m.pose.move) * std::min(1.0f, dt * 6.0f);
        m.pose.walk = std::fmod(m.pose.walk + moved * 2.4f, 2.0f * kPi);
        m.flash = std::max(0.0f, m.flash - dt);
        m.predicted = std::max(0.0f, m.predicted - dt);
        for (float* t : {&m.pose.attack, &m.pose.hurt, &m.pose.death})
            if (*t >= 0) *t += dt;
        if (m.pose.attack > kMonsterAttackSeconds) m.pose.attack = -1;
        if (m.pose.hurt > 0.5f) m.pose.hurt = -1;
        m.pose.time = time_;
        m.pose.kind = m.kind;
        m.pose.feet = feet;
        m.pose.yaw = yaw;
        shown_.push_back({id, m.kind, feet, yaw, m.health, m.maxHealth});
    }
}

void DefenseView::appendMeshes(MeshData& mesh, std::vector<ModelInstance>* models, const World& world, uint32_t seed,
                               float time, const std::vector<PlayerInfo>& roster, std::span<const MonsterDef> defs,
                               std::vector<ModelInstance>& figures, const Vec3& eye, bool nexusShown) {
    if (!hasState_) return;
    if (nexusShown) appendNexus(mesh, nexus(world), (float)state_.nexusHealth / (float)kNexusHealth, time);
    for (const BedView& b : beds_) {
        uint32_t blanket = 0x7A6A58; // owner not here: undyed wool
        for (const PlayerInfo& p : roster)
            if (p.id == b.owner) blanket = kPlayerColors[p.color % kPlayerColorCount];
        if (models) { // model from the file; blanket somewhat muted as with the fallback model (0.85)
            models->push_back({.model = ModelId::Bed,
                               .position = {b.x, bedGroundHeight(world, b.x, b.z, b.yaw), b.z}, // like the collision
                               .yaw = b.yaw,
                               .tint = linearColorFromHex(blanket) * 0.85f});
        } else {
            appendBed(mesh, {b.x, world.terrain().heightAt(b.x, b.z), b.z}, b.yaw, blanket);
        }
    }
    for (auto& [id, m] : monsters_) {
        if (m.samples.empty() || length(m.pose.feet - eye) > kFigureRange) continue;
        const size_t first = mesh.vertices.size();
        if (!defs.empty()) m.pose.style = defs[std::min((size_t)m.kind, defs.size() - 1)].style;
        if (m.pose.style.modelIndex >= 0) { // own model from the project
            figures.push_back(monsterModelInstance(m.pose));
            continue;
        }
        appendMonsterModel(mesh, m.pose);
        if (m.flash > 0) modelkit::flashVertices(mesh, first);
    }
    if (state_.phase != DefensePhase::Attack) return;
    // (no village placed yet – a game mode without waves, e.g. a race: villageFor never places one at the origin)
    if (state_.villageX == 0 && state_.villageZ == 0) return;
    if (state_.villageX != villageX_ || state_.villageZ != villageZ_) { // new village: build once
        village_ = {};
        villageX_ = state_.villageX;
        villageZ_ = state_.villageZ;
        appendVillage(village_, world.terrain(), {villageX_, 0, villageZ_}, seed + state_.round);
    }
    appendMeshCopy(mesh, village_);
}
