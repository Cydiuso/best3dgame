#include "game/MatchView.h"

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

void MatchView::clear() {
    *this = MatchView{};
}

const StructureView* MatchView::spawnOf(uint8_t owner, std::span<const StructureDef> defs) const {
    for (const StructureView& s : structures_)
        if (s.owner == owner && owner != 255 && structureDef(defs, s.kind).spawn) return &s;
    return nullptr;
}

bool MatchView::onStructures(const StructuresMsg& msg, std::span<const StructureDef> defs, const Terrain& terrain) {
    if (msg.revision == structuresRevision_) return false; // already taken over (the server repeats every 2 s)
    if (msg.revision != incomingRevision_) {              // new state: collect parts
        incomingRevision_ = msg.revision;
        incomingParts_ = 0;
        structuresIncoming_.clear();
    }
    if (incomingParts_ & (1u << msg.part)) return false;
    incomingParts_ |= 1u << msg.part;
    structuresIncoming_.insert(structuresIncoming_.end(), msg.structures.begin(), msg.structures.end());
    if (incomingParts_ != (msg.parts >= 32 ? 0xFFFFFFFFu : (1u << msg.parts) - 1u)) return false;
    for (StructureView& s : structuresIncoming_) {
        const StructureDef& def = structureDef(defs, s.kind);
        s.maxHealth = (uint16_t)std::clamp(def.health, 0, 65535);
        if (s.grid) { // (it travels as its cell: the center on the terrain as the server has it)
            s.position = gridCenter(def, s.i, s.j, s.dir, terrain);
            s.yaw = (float)s.dir * kPi * 0.5f;
        }
    }
    std::ranges::sort(structuresIncoming_, {}, &StructureView::id); // (parts may arrive in any order)
    structures_ = std::move(structuresIncoming_);
    structuresIncoming_.clear();
    structuresRevision_ = msg.revision;
    return true;
}

const MatchView::Shown* MatchView::find(uint16_t id) const {
    for (const Shown& s : shown_)
        if (s.id == id) return &s;
    return nullptr;
}

void MatchView::onMatch(const MatchMsg& msg) {
    const MatchState& s = msg.state;
    state_ = s;
    secondsLeft_ = s.secondsLeft;
    hasState_ = true;
}

void MatchView::onMonsters(const MonstersMsg& msg) {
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

void MatchView::predictHit(uint16_t id) {
    auto it = monsters_.find(id);
    if (it == monsters_.end()) return;
    it->second.flash = modelkit::kHitFlashSeconds;
    it->second.pose.hurt = 0;
    it->second.predicted = 0.8f; // longer than ping plus interpolation
}

float MatchView::delaySeconds() { return (float)(kDelayTicks / kTickRate); }

void MatchView::update(float dt, std::optional<double> serverSeconds, float ahead) {
    time_ += dt;
    if (secondsLeft_ > 0) secondsLeft_ = std::max(0.0f, secondsLeft_ - dt);
    renderTick_ = serverSeconds ? *serverSeconds * kTickRate - kDelayTicks : (double)latestTick_ - kDelayTicks;
    renderTick_ += (double)ahead * kTickRate;
    constexpr double kMaxAheadTicks = 0.3 * kTickRate; // (moved on at most this far beyond the last sample)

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
        // Beyond the last sample (only when shown ahead): on along the motion between the last two
        if (m.samples.size() >= 2 && renderTick_ > (double)m.samples.back().tick && m.health > 0) {
            const Sample& a = m.samples[m.samples.size() - 2];
            const Sample& b = m.samples.back();
            if (b.tick > a.tick) {
                const double beyond = std::min(renderTick_ - (double)b.tick, kMaxAheadTicks);
                feet = b.feet + (b.feet - a.feet) * (float)(beyond / (double)(b.tick - a.tick));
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
        shown_.push_back(
            {id, m.kind, feet, yaw, m.health, m.maxHealth, m.pose.hurt, m.pose.death, m.pose.attack, m.moving});
    }
}

void MatchView::appendMeshes(MeshData& mesh, bool bedModel, const World& world, uint32_t seed,
                               float time, const std::vector<PlayerInfo>& roster, std::span<const MonsterDef> defs,
                               std::vector<ModelInstance>& figures, const Vec3& eye,
                               std::span<const StructureDef> structureDefs) {
    if (!hasState_) return;
    // Structures whose picture can change: a few per match, each a small mesh built anew per frame (the crystal
    // moves) or a model
    for (const StructureView& s : structures_) {
        const StructureDef& def = structureDef(structureDefs, s.kind);
        if (structureIsStatic(def) || length(s.position - eye) > kFigureRange) continue;
        StructureDraw draw{.time = time, .bedModel = bedModel}; // owner not here: undyed wool
        for (const PlayerInfo& p : roster)
            if (p.id == s.owner) draw.blanket = kPlayerColors[p.color % kPlayerColorCount];
        appendStructure(mesh, figures, def, s, &world.terrain(), draw);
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
    if (state_.phase != PhaseKind::Attack) return;
    // (no village placed yet – a game mode without waves, e.g. a race: villageFor never places one at the origin)
    if (state_.villageX == 0 && state_.villageZ == 0) return;
    if (state_.villageX != villageX_ || state_.villageZ != villageZ_) { // new village: build once
        village_ = {};
        villageX_ = state_.villageX;
        villageZ_ = state_.villageZ;
        // (another village at another place: the place varies its look)
        appendVillage(village_, world.terrain(), {villageX_, 0, villageZ_},
                      seed + (uint32_t)(int32_t)std::lround(villageX_ * 7.0f + villageZ_ * 13.0f));
    }
    appendMeshCopy(mesh, village_);
}
