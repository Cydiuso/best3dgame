// What runes do on the server beyond the flow of the match (ServerLogic.cpp): live objects of the map (doors, lifts,
// platforms the logic moves – each can have a rune of its own), the behavior of enemies (orders), abilities
// (projectiles, pushes, values per player), sounds, time of day and weather. Part of the class Server (Server.h).
//
// Performance: rules still only run on an event. What runs per tick here is C++ and small: moving a handful of live
// objects (and rebuilding their few colliders while they move), flying projectiles (at most kMaxProjectiles), and –
// only if a rule asks for it – "who touches which object" (a sphere test per player and object) and the event "Enemy
// thinks" twice per second per enemy.
#include "server/Server.h"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "server/ServerLog.h"

namespace {
constexpr float  kUseReach = 3.5f;        // m from the edge of an object within which "use" counts (the client: 2.5)
constexpr float  kProjectileRadius = 0.3f; // m
// m/s: the fastest a projectile flies (a bullet: some hundred; it is checked every 0.4 m of its way, against the
// parts of the map near the way of the tick only - updateProjectiles)
constexpr double kMaxProjectileSpeed = 1000.0;
constexpr double kDegrees = 180.0 / 3.14159265358979323846;

Vec3 lerpVec(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }
} // namespace

double Server::logicTextOf(std::string_view text) const {
    const auto it = std::find(logicTexts_.begin(), logicTexts_.end(), text);
    return it == logicTexts_.end() ? -2.0 : (double)(it - logicTexts_.begin());
}

bool Server::logicWants(LogicEvent event) const {
    for (const LogicVm& vm : logics_)
        for (const LogicProgram::Entry& entry : vm.program().entries)
            if (entry.event == (uint8_t)event) return true;
    return false;
}

void Server::fireEnemyLogic(LogicEvent event, const Monster& m, std::initializer_list<double> args) {
    fireLogic(event, args);
    logicQueue_.back().templateKind = (int)m.kind;
}

void Server::fireObjectLogic(LogicEvent event, int object, std::initializer_list<double> args) {
    fireLogic(event, args);
    logicQueue_.back().object = object;
}

// ---------------------------------------------------------------------------------------------------------------------
// Live objects
// ---------------------------------------------------------------------------------------------------------------------
void Server::loadObjects() {
    fixedShapes_ = scene_ ? scene_->shapes(world_.terrain()) : std::vector<ShapeCollider>{};
    roads_ = scene_ ? scene_->roadSegments(world_.terrain()) : std::vector<RoadSegment>{};
    if (!roads_.empty()) serverLog("Map: {} pieces of road (driving beside them is slower)", roads_.size());
    if (scene_) {
        const std::vector<LooseSpot> loose = scene_->looseProps(world_.terrain());
        props_.build(world_.terrain(), loose, roads_, fixedShapes_, scene_->solidBoxes(world_.terrain()), scene_->flat);
        propsMoving_.assign(props_.size(), 0);
        crateTops_.clear();
        props_.standTops(crateTops_);
        if (!loose.empty()) serverLog("Map: {} loose objects (physics)", loose.size());
    }
    // Where computer players on foot can walk: over the fixed shapes and blocks (a map of halls and stairs; a map in 2D
    // or one without shapes has none - there they go straight)
    walkGrid_ = WalkGrid{};
    if (scene_ && !scene_->flat && !fixedShapes_.empty()) {
        const auto began = std::chrono::steady_clock::now();
        walkGrid_.build(world_.terrain(), fixedShapes_, blockBoxes_);
        serverLog("Map: ways of the computer players over {} cells, {} places to stand ({:.0f} ms)", walkGrid_.cellCount(),
                  walkGrid_.placeCount(),
                  std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
    }
    // A map without a ground: falling below it ends at 10 m under its lowest shape, block, volume or spawn point
    fallDepth_ = -1e9f;
    if (scene_ && scene_->noGround) {
        constexpr float kBelowTheMap = 10.0f; // m
        float lowest = 0;
        for (const ShapeCollider& s : fixedShapes_) lowest = std::min(lowest, s.bottom);
        for (const BoxCollider& b : blockBoxes_) lowest = std::min(lowest, b.bottom);
        for (const SceneVolume& v : volumes_) lowest = std::min(lowest, v.center.y - v.half.y);
        for (const Vec3& spawn : scene_->spawns(world_.terrain())) lowest = std::min(lowest, spawn.y);
        fallDepth_ = lowest - kBelowTheMap;
        serverLog("Map: no ground - whoever falls below {:.1f} m has fallen off", fallDepth_);
    }
    motions_.assign(live_.objects().size(), ObjectMotion());
    shapes_ = fixedShapes_;
    shapes_.insert(shapes_.end(), live_.shapes.begin(), live_.shapes.end());
    wantsTouch_ = logicWants(LogicEvent::ObjectTouched);
    wantsThink_ = logicWants(LogicEvent::EnemyThinks);
    wantsProjectileHit_ = logicWants(LogicEvent::ProjectileHit);
    wasNight_ = clock_.isNight();
    if (live_.empty()) return;
    int withRune = 0, usable = 0;
    for (const LiveObject& o : live_.objects()) {
        withRune += !o.rune.empty();
        usable += o.usable;
    }
    serverLog("Map: {} live objects ({} with a rune, {} usable), {} of their parts collide", live_.objects().size(),
              withRune, usable, live_.boxes.size() + live_.shapes.size());
}

void Server::mergeBoxes() {
    boxes_.clear();
    furniture_.clear();
    appendStructureColliders(structureViews(), structureDefs_, world_, boxes_, furniture_);
    boxes_.insert(boxes_.end(), blockBoxes_.begin(), blockBoxes_.end()); // blocks of the map
    boxes_.insert(boxes_.end(), live_.boxes.begin(), live_.boxes.end()); // blocks the logic moves
}

void Server::objectsChanged() {
    live_.rebuild(*scene_, world_.terrain());
    mergeBoxes(); // (the paths of the enemies do not know live blocks: only structures in the grid count there)
    shapes_ = fixedShapes_;
    shapes_.insert(shapes_.end(), live_.shapes.begin(), live_.shapes.end());
    if (!volumes_.empty()) volumes_ = scene_->volumes(world_.terrain()); // a volume may ride along
    objectsDirty_ = true;
}

void Server::updateObjects(double now) {
    if (live_.empty()) return;
    bool changed = false, moving = false;
    for (size_t i = 0; i < motions_.size(); ++i) {
        ObjectMotion& m = motions_[i];
        LiveObject& o = live_.objects()[i];
        if (m.end <= 0 && m.turnEnd <= 0) continue;
        Vec3 offset = o.offset;
        float turn = o.turn;
        Vec3 velocity{};
        bool arrived = false;
        if (m.end > 0) {
            const double length = m.end - m.start;
            const float t = length > 1e-6 ? (float)std::clamp((now - m.start) / length, 0.0, 1.0) : 1.0f;
            offset = lerpVec(m.from, m.to, t);
            if (t >= 1.0f) {
                m.end = 0;
                arrived = true;
            } else {
                velocity = (m.to - m.from) * (float)(1.0 / length);
            }
        }
        if (m.turnEnd > 0) {
            const double length = m.turnEnd - m.turnStart;
            const float t = length > 1e-6 ? (float)std::clamp((now - m.turnStart) / length, 0.0, 1.0) : 1.0f;
            turn = m.turnFrom + (m.turnTo - m.turnFrom) * t;
            if (t >= 1.0f) {
                m.turnEnd = 0;
                arrived = true;
            }
        }
        const bool velocityChanged = length(o.velocity - velocity) > 1e-5f;
        o.velocity = velocity;
        changed |= live_.set(*scene_, (int)i, offset, turn, o.hidden, o.model) || velocityChanged;
        moving |= m.end > 0 || m.turnEnd > 0;
        if (arrived && m.end <= 0 && m.turnEnd <= 0) fireObjectLogic(LogicEvent::ObjectArrived, (int)i, {logicTextOf(o.name)});
    }
    objectsMoving_ = moving;
    if (changed) objectsChanged();

    // Who touches which object (only if a rule asks): standing on or leaning against one of its parts
    if (!wantsTouch_) return;
    for (size_t id = 0; id < clients_.size(); ++id) {
        Client& c = clients_[id];
        if (!c.active) continue;
        if (!c.life.alive()) {
            c.touching = 0;
            continue;
        }
        const Vec3& feet = c.state.feet;
        constexpr float kNear = kPlayerRadius + 0.08f; // m beside a part
        uint64_t touching = 0;
        for (size_t i = 0; i < live_.objects().size(); ++i) {
            const LiveObject& o = live_.objects()[i];
            if (length(feet + Vec3{0, 0.9f, 0} - o.center) > o.radius + 1.5f) continue;
            bool touch = false;
            for (size_t b = o.firstBox; b < o.firstBox + o.boxCount && !touch; ++b) {
                const BoxCollider& box = live_.boxes[b];
                touch = feet.x > box.minX - kNear && feet.x < box.maxX + kNear && feet.z > box.minZ - kNear &&
                        feet.z < box.maxZ + kNear && feet.y < box.top + 0.2f && feet.y + 1.8f > box.bottom;
            }
            for (size_t s = o.firstShape; s < o.firstShape + o.shapeCount && !touch; ++s) {
                const ShapeCollider& shape = live_.shapes[s];
                float x = feet.x - shape.x, z = feet.z - shape.z;
                const float sn = std::sin(-shape.yaw), cs = std::cos(-shape.yaw); // into the axes of the shape
                const float lx = x * cs - z * sn, lz = x * sn + z * cs;
                const float top = std::max({shape.top[0], shape.top[1], shape.top[2], shape.top[3]});
                touch = std::abs(lx) < shape.halfWidth + kNear && std::abs(lz) < shape.halfLength + kNear &&
                        feet.y < top + 0.2f && feet.y + 1.8f > shape.bottom;
            }
            if (touch) touching |= 1ull << i;
        }
        const uint64_t fresh = touching & ~c.touching;
        c.touching = touching;
        for (size_t i = 0; fresh != 0 && i < live_.objects().size(); ++i)
            if (fresh & (1ull << i))
                fireObjectLogic(LogicEvent::ObjectTouched, (int)i, {(double)id, logicTextOf(live_.objects()[i].name)});
    }
}

void Server::sendObjects() {
    objectsDirty_ = false;
    ObjectsMsg msg;
    for (const LiveObject& o : live_.objects())
        msg.objects.push_back({.offset = o.offset, .turn = o.turn, .velocity = o.velocity, .hidden = o.hidden, .model = (uint8_t)o.model});
    sendToAll(msg);
}

int Server::modelNumber(const std::string& file) {
    if (file.empty()) return 0;
    const auto it = std::ranges::find(live_.models, file);
    if (it != live_.models.end() && it - live_.models.begin() < 255) return (int)(it - live_.models.begin()) + 1;
    if (missingModels_.insert(file).second)
        logInfo("Object with another model: no template names \"{}\", the players do not have it", file);
    return 0;
}

int Server::objectByText(double text) const {
    const int index = (int)text;
    const std::string_view name = index >= 0 && (size_t)index < logicTexts_.size() ? std::string_view(logicTexts_[(size_t)index]) : "";
    if (name.empty()) // "this object": the one the running rune belongs to
        return logicRunning_ >= 0 && (size_t)logicRunning_ < logicScopes_.size() ? logicScopes_[(size_t)logicRunning_].object : -1;
    return live_.find(name);
}

void Server::handleUseObject(Client& client, int object) {
    if (object < 0 || (size_t)object >= live_.objects().size() || !client.life.alive()) return;
    const LiveObject& o = live_.objects()[(size_t)object];
    if (!o.usable || live_.hiddenNow(object)) return;
    if (length(client.state.feet + Vec3{0, 0.9f, 0} - o.center) > o.radius + kUseReach) return; // too far away
    fireObjectLogic(LogicEvent::ObjectUsed, object, {(double)(&client - clients_.data()), logicTextOf(o.name)});
}

void Server::handleButton(Client& client, const PlayerAction& action) {
    const int button = action.index;
    const std::vector<std::string> names = screenButtonNames(styles_.screen); // (only on a click)
    if (button < 0 || (size_t)button >= names.size()) return;
    const double player = (double)(&client - clients_.data()), name = logicTextOf(names[(size_t)button]);
    if (action.kind == PlayerAction::Kind::SubmitText) {
        fireLogic(LogicEvent::TextSubmitted, {player, name, (double)action.number, (double)action.letters.size()});
        logicQueue_.back().letters = action.letters;
    } else {
        fireLogic(LogicEvent::ButtonPressed, {player, name, (double)action.number});
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Projectiles
// ---------------------------------------------------------------------------------------------------------------------
constexpr float kVehicleShotHeight = 0.8f; // m above the ground: a projectile shot by a vehicle
void Server::shoot(const Vec3& from, const Vec3& direction, float speed, int damage, float range, int player, int name) {
    const float len = length(direction);
    if (len < 1e-4f || projectiles_.size() >= (size_t)kMaxProjectiles) return;
    Projectile p;
    p.id = nextProjectile_++;
    if (nextProjectile_ == 0) nextProjectile_ = 1;
    p.position = from;
    p.origin = from;
    p.velocity = direction * (std::clamp(speed, 1.0f, (float)kMaxProjectileSpeed) / len);
    p.left = std::clamp(range, 1.0f, 300.0f);
    p.damage = std::clamp(damage, 0, 100000);
    p.player = player;
    p.name = name;
    projectiles_.push_back(p);
}

void Server::updateProjectiles(double now) {
    std::vector<const ShapeCollider*> nearShapes; // the shapes and boxes near the way of one projectile in this tick
    std::vector<const BoxCollider*>   nearBoxes;
    for (Projectile& p : projectiles_) {
        const float speed = length(p.velocity), path = std::min(speed * kTickDt, p.left);
        const int steps = std::max(1, (int)std::ceil(path / 0.4f)); // in small pieces, so nothing thin is skipped
        const Vec3 step = p.velocity * (path / std::max(speed, 1e-4f) / (float)steps);
        // A fast bullet takes dozens of pieces per tick: only what lies near its way is tested at each of them
        const Vec3 from = p.position, to = p.position + step * (float)steps;
        const float lowX = std::min(from.x, to.x), highX = std::max(from.x, to.x), lowZ = std::min(from.z, to.z),
                    highZ = std::max(from.z, to.z);
        // (nothing whose bottom is above the way; a vehicle's shot follows the ground up and down: no limit for it)
        const float highY = p.grounded ? 1e9f : std::max(from.y, to.y);
        nearShapes.clear();
        for (const ShapeCollider& shape : shapes_) {
            const float reach = shape.halfWidth + shape.halfLength;
            if (shape.x + reach < lowX || shape.x - reach > highX || shape.z + reach < lowZ || shape.z - reach > highZ ||
                shape.bottom > highY)
                continue;
            nearShapes.push_back(&shape);
        }
        nearBoxes.clear();
        for (const BoxCollider& box : boxes_)
            if (box.maxX >= lowX && box.minX <= highX && box.maxZ >= lowZ && box.minZ <= highZ && box.bottom <= highY)
                nearBoxes.push_back(&box);
        ProjectileImpact impact = ProjectileImpact::None;
        for (int k = 0; k < steps && impact == ProjectileImpact::None; ++k) {
            p.position = p.position + step;
            if (p.grounded) { // shot by a vehicle: along the ground and the roads (up a ramp, over a bridge)
                MoveObstacles ground;
                ground.roads = roads_;
                p.position.y = standingHeight(world_, p.position + Vec3{0, 0.4f, 0}, ground) + kVehicleShotHeight;
            }
            const Vec3& at = p.position;
            if (at.y < world_.terrain().heightAt(at.x, at.z)) impact = ProjectileImpact::Terrain;
            for (const BoxCollider* b : nearBoxes) {
                const BoxCollider& box = *b;
                if (at.x > box.minX && at.x < box.maxX && at.z > box.minZ && at.z < box.maxZ &&
                    at.y > box.bottom && at.y < box.top) {
                    // mergeBoxes: structures, fixed blocks of the map, then the live blocks.
                    const size_t index = (size_t)(b - boxes_.data()), end = boxes_.size() - live_.boxes.size();
                    impact = index < end && end - index <= blockBoxes_.size() ? ProjectileImpact::Static : ProjectileImpact::Hit;
                    break;
                }
            }
            for (const ShapeCollider* s : nearShapes) {
                const ShapeCollider& shape = *s;
                if (std::abs(at.x - shape.x) > shape.halfWidth + shape.halfLength || std::abs(at.z - shape.z) > shape.halfWidth + shape.halfLength)
                    continue;
                const float sn = std::sin(-shape.yaw), cs = std::cos(-shape.yaw);
                const float x = at.x - shape.x, z = at.z - shape.z, lx = x * cs - z * sn, lz = x * sn + z * cs;
                if (std::abs(lx) < shape.halfWidth && std::abs(lz) < shape.halfLength && at.y > shape.bottom &&
                    at.y < shapeTopAt(shape, lx, lz)) {
                    impact = (size_t)(s - shapes_.data()) < fixedShapes_.size() ? ProjectileImpact::Static : ProjectileImpact::Hit;
                    break;
                }
            }
            if (impact != ProjectileImpact::None) break;
            if (p.player >= 0) { // a player shot: the first enemy in the way
                for (Monster& m : monsters_) {
                    if (!m.life.alive()) continue;
                    const MonsterDef& def = defOf(m);
                    if (std::hypot(at.x - m.state.feet.x, at.z - m.state.feet.z) > def.radius + kProjectileRadius ||
                        at.y < m.state.feet.y || at.y > m.state.feet.y + def.height)
                        continue;
                    damageMonster(m, p.damage, p.player, now);
                    impact = ProjectileImpact::Hit;
                    break;
                }
                // ... or the first other player, if a rule wants to know (it decides what the hit does)
                for (size_t id = 0; id < clients_.size() && wantsProjectileHit_ && impact == ProjectileImpact::None; ++id) {
                    const Client& c = clients_[id];
                    if (!c.active || (int)id == p.player || !c.life.alive()) continue;
                    const DriveRules* driving = styles_.character(c.character).driveRules();
                    const DriveRules  vehicle = driving ? vehicleRules(*driving, c.state.figure) : DriveRules{};
                    const DriveRules* drive = driving ? &vehicle : nullptr;
                    const float away = // m from the figure, or from the body of a vehicle
                        drive ? outlineDistance(vehicleOutline(c.state.feet, c.state.yaw, drive->bodyRadius, drive->bodyLength), at.x, at.z)
                              : std::hypot(at.x - c.state.feet.x, at.z - c.state.feet.z) - kPlayerRadius;
                    if (away > kProjectileRadius || at.y < c.state.feet.y || at.y > c.state.feet.y + 1.9f) continue;
                    fireLogic(LogicEvent::ProjectileHit, {(double)p.player, (double)p.name, (double)id});
                    impact = ProjectileImpact::Hit;
                }
            } else { // an enemy shot: the first player in the way
                for (size_t id = 0; id < clients_.size(); ++id) {
                    Client& c = clients_[id];
                    if (!c.active || !c.life.vulnerable(now)) continue;
                    if (std::hypot(at.x - c.state.feet.x, at.z - c.state.feet.z) > kPlayerRadius + kProjectileRadius ||
                        at.y < c.state.feet.y || at.y > c.state.feet.y + 1.9f)
                        continue;
                    wakeUp(c);
                    const int armor = equipmentStats(c.inventory.equipment()).armor;
                    const VitalRules& vitals = vitalsOf(c);
                    if (applyHit(c.life, damageAfterArmor(p.damage, armor, vitals), kMonsterAttacker, now,
                                 vitals.respawnSeconds)) {
                        firePlayerDefeated(id);
                    }
                    impact = ProjectileImpact::Hit;
                    break;
                }
            }
        }
        p.left -= path;
        if (impact != ProjectileImpact::None || p.left <= 0.001f) {
            fireLogic(LogicEvent::ProjectileLanded, {(double)p.player, (double)p.name, p.position.x, p.position.z});
            noteShot(p); // (gone in the tick it was shot: its shot is still shown)
            endNotes_.push_back({{p.id, p.position, impact}});
            p.left = -1; // gone
        }
    }
    std::erase_if(projectiles_, [](const Projectile& p) { return p.left < 0; });
}

void Server::noteShot(Projectile& p) {
    if (p.noted) return;
    p.noted = true;
    const uint8_t shooter = p.player >= 0 && p.player < (int)clients_.size() ? (uint8_t)p.player : kNoShooter;
    shotNotes_.push_back({{p.id, shooter, p.look, p.origin, p.velocity}});
}

void Server::sendProjectiles() {
    ProjectilesMsg msg;
    for (Projectile& p : projectiles_) {
        msg.projectiles.push_back({p.id, p.position, p.velocity, p.look});
        noteShot(p);
    }
    projectilesShown_ = !projectiles_.empty();
    // The newest shots and ends (more at once than fit: the oldest go - a flash less)
    auto take = [](auto& notes, auto& out, auto field) {
        if (notes.size() > (size_t)kMaxShotNotes) notes.erase(notes.begin(), notes.end() - kMaxShotNotes);
        for (auto& note : notes) {
            out.push_back(note.*field);
            ++note.sends;
        }
        std::erase_if(notes, [](const auto& note) { return note.sends >= kNoteSends; });
    };
    take(shotNotes_, msg.shots, &ShotNote::shot);
    take(endNotes_, msg.ends, &EndNote::end);
    sendToAll(msg);
}

// ---------------------------------------------------------------------------------------------------------------------
// Enemies
// ---------------------------------------------------------------------------------------------------------------------
Server::Monster* Server::monsterById(double id) {
    for (Monster& m : monsters_)
        if (m.id == (uint16_t)id && id >= 1) return &m;
    return nullptr;
}

bool Server::damageMonster(Monster& m, int damage, int player, double now) {
    if (!m.life.alive() || damage <= 0) return false;
    m.life.health = std::max(0, m.life.health - damage);
    if (player >= 0) m.life.lastAttacker = (uint8_t)player;
    m.life.lastHurtAt = now; // guards notice and keep chasing their attacker afterwards (rules/Match.h)
    if (m.life.alive()) {
        fireEnemyLogic(LogicEvent::EnemyHit, m, {(double)m.id, (double)player, (double)m.kind, (double)m.life.health});
        return false;
    }
    defeatMonster(m, now);
    // Reward and everything else is handled by the graph (event "Enemy was defeated")
    fireEnemyLogic(LogicEvent::EnemyDefeated, m, {(double)m.id, (double)player, (double)m.kind});
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Players: values, HUD, sounds
// ---------------------------------------------------------------------------------------------------------------------
double* Server::playerValue(Client& c, const std::string& name, bool create) {
    for (auto& [key, value] : c.values)
        if (key == name) return &value;
    if (!create || name.empty() || c.values.size() >= 24) return nullptr;
    c.values.emplace_back(name.substr(0, kMaxScreenNameBytes), 0.0);
    return &c.values.back().second;
}

static_assert(kMaxScreenListEntries >= kMaxListEntries); // a client can take a whole list of the rules
constexpr double kScreenFullSeconds = 2.0; // all values go out this often

// Notes since when every variable shown "for a screen rune" has its value (once per tick of the match at most)
void Server::noteShownValues(double now) {
    size_t n = 0;
    for (const LogicVm& vm : logics_)
        for (const LogicProgram::Variable& v : vm.program().variables) {
            if (v.show != LogicVariable::Show::Screen) continue;
            if (n == shown_.size()) shown_.emplace_back();
            ShownVariable& shown = shown_[n++];
            bool same = shown.name == v.name && shown.entries.size() == v.size;
            if (!same) shown.name = v.name, shown.entries.resize(v.size);
            for (int e = 0; e < v.size; ++e) {
                const float value = (float)vm.value(v, e);
                if (same && shown.entries[(size_t)e] == value) continue;
                shown.entries[(size_t)e] = value;
                same = false;
            }
            if (!same) shown.changedAt = shownChangedAt_ = now;
        }
    shown_.resize(n);
}

// quick: one in between, with what changed since the last one or two (the regular ones repeat it, should it get lost)
void Server::sendScreenValues(Client& c, double now, bool quick) {
    if (quick) {
        // (a rune can have changed what it shows nobody)
        c.screenQuickAt = now;
        if (c.screenUpdates < 20 || shownChangedAt_ <= std::max(c.screenSentAt, c.screenShownAt)) return;
    } else {
        c.screenDirty = false;
        c.screenSentAt = now;
    }
    c.screenShownAt = now;
    // All of it now and then, and at first (a client that is still loading takes none); otherwise what changed lately
    const bool full = !quick && (now - c.screenFullAt >= kScreenFullSeconds || c.screenUpdates < 20);
    if (full) c.screenFullAt = now;
    ++c.screenUpdates;
    // The values of the player, then what the rules show: single values by name, a list as a block. As many packets as
    // that takes, up to kMaxScreenParts - what is more than that is left out and the players are told once
    std::vector<ScreenMsg> parts(1);
    int room = kMaxScreenBytes;
    size_t values = 0, lists = 0;
    bool all = true;
    auto makeRoom = [&](int bytes) { // false = there is none
        if (bytes <= room) return true;
        if (parts.size() >= (size_t)kMaxScreenParts) return all = false;
        parts.emplace_back();
        room = kMaxScreenBytes;
        return true;
    };
    auto addValue = [&](const std::string& name, double value) {
        const ScreenMsg::Value entry{name.substr(0, kMaxScreenNameBytes), (float)value};
        if (++values > (size_t)kMaxScreenValues) return all = false, void();
        if (!makeRoom(ScreenMsg::bytesOf(entry))) return;
        room -= ScreenMsg::bytesOf(entry);
        parts.back().values.push_back(entry);
    };
    for (const auto& [name, value] : c.values) addValue(name, value);
    for (const ShownVariable& shown : shown_) {
        if (shown.entries.size() > 1 && ++lists > (size_t)kMaxScreenLists) {
            all = false;
            break;
        }
        if (!full && now - shown.changedAt > (quick ? 2 * kScreenQuickSeconds : kScreenRepeatSeconds)) continue;
        if (shown.entries.size() == 1) {
            addValue(shown.name, shown.entries[0]);
            continue;
        }
        const std::string name = shown.name.substr(0, kMaxScreenNameBytes);
        const ScreenMsg::List whole{.name = name, .entries = shown.entries};
        const int head = ScreenMsg::List::headBytes(name), each = whole.entryBytes();
        // (a list that does not fit into the rest of this packet begins the next one; a longer one is split)
        if (whole.bytes() > room && room < kMaxScreenBytes && !makeRoom(kMaxScreenBytes)) continue;
        for (size_t first = 0; first < shown.entries.size();) {
            if (!makeRoom(head + each)) break;
            const size_t count = std::min(shown.entries.size() - first, (size_t)((room - head) / each));
            ScreenMsg::List piece{.name = name, .first = (uint16_t)first, .size = (uint16_t)shown.entries.size()};
            piece.entries.assign(shown.entries.begin() + (ptrdiff_t)first, shown.entries.begin() + (ptrdiff_t)(first + count));
            room -= head + (int)count * each; // (its own entries may need fewer bytes)
            parts.back().lists.push_back(std::move(piece));
            first += count;
        }
    }
    static const char* const kTooMuch = trKey("The rules show more values for the screen rune than can be sent.");
    if (!all && std::ranges::find(projectProblems_, kTooMuch) == projectProblems_.end()) {
        projectProblems_.push_back(kTooMuch);
        serverLog("ERROR: the rules show more values \"for a screen rune\" than fit into {} packets of {} bytes, {} values and "
                  "{} lists - some are missing", kMaxScreenParts, kMaxScreenBytes, kMaxScreenValues, kMaxScreenLists);
    }
    // (nothing to say - only that there is nothing any more, if there was something)
    if (parts.size() == 1 && parts[0].values.empty() && parts[0].lists.empty() && (!full || c.screenUpdate == 0)) return;
    if (++c.screenUpdate == 0) c.screenUpdate = 1; // (0 = without a number: the preview of the editor)
    for (size_t i = 0; i < parts.size(); ++i) {
        parts[i].update = c.screenUpdate;
        parts[i].part = (uint8_t)i;
        parts[i].parts = (uint8_t)parts.size();
        parts[i].full = full;
        send(c, parts[i]);
    }
}

void Server::sendSound(Client& c, std::string_view name, float loudness, const Vec3* at) {
    if (c.bot || c.signals.size() >= 32) return;
    SignalMsg::Signal signal{.id = c.nextSignal++, .name = std::string(name.substr(0, kMaxSignalNameBytes)),
                             .number = std::clamp(loudness, 0.0f, 2.0f),
                             .kind = at ? SignalMsg::Kind::SoundAt : SignalMsg::Kind::Sound};
    if (at) signal.at = *at;
    c.signals.push_back({signal, 5});
}

// ---------------------------------------------------------------------------------------------------------------------
// The nodes
// ---------------------------------------------------------------------------------------------------------------------
void Server::logicCallMore(LogicFn fn, const double* in, double* out, std::span<const std::string> texts) {
    const double now = logicNow_;
    auto player = [&](double id) -> Client* {
        const int i = (int)id;
        return id >= 0 && (size_t)i < clients_.size() && clients_[(size_t)i].active
                   ? &clients_[(size_t)i] : nullptr;
    };
    auto text = [&](double index) -> const std::string& {
        static const std::string empty;
        return index >= 0 && (size_t)index < texts.size() ? texts[(size_t)index] : empty;
    };
    auto finite = [](double value, double low, double high) {
        return std::isfinite(value) ? (float)std::clamp(value, low, high) : 0.0f;
    };
    auto object = [&](double name) { // live object of this name (or of the running rune) with its motion
        const int index = objectByText(name);
        if (index < 0) serverLog("Logic: there is no live object \"{}\" on the map", text(name));
        return index;
    };

    switch (fn) {
    // --- World ---
    case LogicFn::MatchTime: out[0] = now; break;
    case LogicFn::TimeOfDay:
        out[0] = clock_.hours();
        out[1] = clock_.isNight() ? 1 : 0;
        break;
    case LogicFn::SetTimeOfDay:
        clock_ = clockAtHours(finite(std::fmod(std::fmod(in[0], 24.0) + 24.0, 24.0), 0.0, 24.0), clock_.moonPhase, clock_);
        break;
    case LogicFn::StopClock: clock_.stopped = in[0] != 0; break;
    case LogicFn::SetClouds: clock_.clouds = in[0] < 0 ? -1.0f : finite(in[0], 0.0, 1.0); break;
    case LogicFn::SetRain: clock_.rain = in[0] < 0 ? -1.0f : finite(in[0], 0.0, 1.0); break;
    case LogicFn::SetMist: clock_.mist = in[0] < 0 ? -1.0f : finite(in[0], 0.0, 1.0); break;
    case LogicFn::SetWind: clock_.wind = in[0] < 0 ? -1.0f : finite(in[0], 0.0, 1.0); break;
    case LogicFn::PlaySound:
        if (Client* c = player(in[0])) sendSound(*c, text(in[1]), finite(in[2], 0.0, 2.0), nullptr);
        break;
    case LogicFn::PlaySoundAt: {
        const float x = finite(in[0], -1e5, 1e5), z = finite(in[1], -1e5, 1e5);
        const Vec3 at{x, world_.terrain().heightAt(x, z) + 1.0f, z};
        for (Client& c : clients_)
            if (c.active) sendSound(c, text(in[2]), finite(in[3], 0.0, 2.0), &at);
        break;
    }

    // --- Players ---
    case LogicFn::InputLetter: {
        const std::string_view letters = currentEvent_ ? std::string_view(currentEvent_->letters) : std::string_view{};
        out[0] = in[0] >= 1 && in[0] <= (double)letters.size() ? (unsigned char)letters[(size_t)in[0] - 1] : 0;
        break;
    }
    case LogicFn::PlayerValue:
        out[0] = 0;
        if (Client* c = player(in[0]))
            if (const double* value = playerValue(*c, text(in[1]), false)) out[0] = *value;
        break;
    case LogicFn::PlayerNumber:
        if (const Client* c = player(in[0])) out[0] = (double)(c - clients_.data());
        else out[0] = -1;
        break;
    case LogicFn::SetTeam:
        if (Client* c = player(in[0]); c && std::isfinite(in[1])) {
            const int team = (int)std::clamp(std::lround(in[1]), -1L, 999L);
            const bool changed = team != c->team;
            c->team = team;
            // Set as it joins ("Player joined"): its place at the start was chosen without the team - far from the
            // others of its new team's opponents it starts instead
            if (changed && project_.spawnFar && c->life.alive() && logicNow_ - c->joinedAt < 1.0 && !project_.hasFactions())
                c->state = startSpawn(c);
        }
        break;
    case LogicFn::SetPlayerValue:
    case LogicFn::ChangePlayerValue:
        out[0] = 0;
        if (Client* c = player(in[0]))
            if (double* value = playerValue(*c, text(in[1]), true)) {
                const double next = fn == LogicFn::SetPlayerValue ? in[2] : *value + in[2];
                if (std::isfinite(next) && next != *value) {
                    *value = next;
                    c->screenDirty = true;
                }
                out[0] = *value;
            }
        break;
    case LogicFn::PlayerPosition:
        if (const Client* c = player(in[0])) {
            const Vec3 feet = c->state.feet, eyes = feet + Vec3{0, raceDef(c->race).eyeHeight, 0};
            out[0] = feet.x, out[1] = feet.y, out[2] = feet.z;
            out[3] = eyes.x, out[4] = eyes.y, out[5] = eyes.z;
        }
        break;
    case LogicFn::PlayerView:
        if (const Client* c = player(in[0])) {
            out[0] = c->state.yaw * kDegrees;
            out[1] = c->state.pitch * kDegrees;
        }
        break;
    case LogicFn::TeleportPlayer:
        if (Client* c = player(in[0])) {
            const float limit = World::kPlayerLimit;
            c->state.feet = {finite(in[1], -limit, limit), finite(in[2], -500.0, 9000.0), finite(in[3], -limit, limit)};
            c->state.velForward = c->state.velRight = c->state.velY = 0;
            c->state.onGround = false; // falls onto what is below (or stands on it in the next step)
            c->state.lying = false;
            ++c->life.lives; // the client jumps instead of gliding
        }
        break;
    case LogicFn::PushPlayer:
        if (Client* c = player(in[0]); c && c->life.alive()) {
            c->state.velForward = finite(c->state.velForward + in[1], -60.0, 60.0);
            c->state.velRight = finite(c->state.velRight + in[2], -60.0, 60.0);
            if (in[3] != 0) {
                c->state.velY = finite(c->state.velY + in[3], -60.0, 60.0);
                if (c->state.velY > 0) c->state.onGround = false;
                c->state.sideFlags &= (uint8_t)~kSideRising; // (side view: releasing the jump key does not cut it)
            }
        }
        break;
    case LogicFn::ItemCount:
        out[0] = 0;
        if (const Client* c = player(in[0]); c && findItem((ItemId)in[1])) out[0] = countItem(c->inventory, (ItemId)in[1]);
        break;
    case LogicFn::HoldsItem:
        out[0] = 0;
        if (const Client* c = player(in[0]); c && findItem((ItemId)in[1]))
            out[0] = c->inventory.slots[kSlotTool] == (ItemId)in[1] ? 1 : 0;
        break;
    case LogicFn::TakeItem:
        out[0] = 0;
        if (Client* c = player(in[0]); c && findItem((ItemId)in[1]) && in[2] >= 1) {
            if (removeItems(c->inventory, (ItemId)in[1], (int)std::min(in[2], 9999.0))) {
                out[0] = 1;
                ++c->inventoryRevision;
                ++c->inventoryGrants;
                c->inventoryDirty = true;
            }
        }
        break;
    case LogicFn::ShootProjectile:
        if (Client* c = player(in[0]); c && c->life.alive()) {
            c->lastNoiseAt = logicNow_; // (computer players near it hear the shot)
            const size_t before = projectiles_.size();
            const float sy = std::sin(c->state.yaw), cy = std::cos(c->state.yaw), sp = std::sin(c->state.pitch), cp = std::cos(c->state.pitch);
            Vec3 direction{sy * cp, sp, -cy * cp};
            // Spread: by chance anywhere in a cone around the view (in[6]: its half angle in degrees), every
            // direction of the cone as likely as the next
            const float spread = (float)finite(in[6], 0.0, 45.0) * 3.14159265f / 180.0f;
            float turn = 0; // radians: what a vehicle's shot is off (it stays on the ground)
            if (spread > 0) {
                const float off = spread * std::sqrt(rng_.uniform()), around = rng_.uniform() * 6.2831853f;
                const Vec3 right{cy, 0, sy}, up{-sy * sp, cp, cy * sp};
                direction = direction * std::cos(off) + (right * std::cos(around) + up * std::sin(around)) * std::sin(off);
                turn = off * std::cos(around);
            }
            if (const DriveRules* driving = styles_.character(c->character).driveRules()) {
                // From a vehicle: out of its front, along the ground (it has no eyes and does not look up or down)
                const DriveRules drive = vehicleRules(*driving, c->state.figure);
                const Vec3 ahead{std::sin(c->state.yaw + turn), 0, -std::cos(c->state.yaw + turn)};
                const float nose = std::max(drive.bodyLength * 0.5f, drive.bodyRadius); // m from its middle
                shoot(c->state.feet + Vec3{0, kVehicleShotHeight, 0} + ahead * (nose + 0.6f), ahead,
                      finite(in[2], 1.0, kMaxProjectileSpeed), (int)finite(in[3], 0.0, 100000.0), finite(in[4], 1.0, 300.0), (int)in[0], (int)in[1]);
                if (projectiles_.size() > before) projectiles_.back().grounded = true;
            } else {
                const Vec3 eyes = c->state.feet + Vec3{0, raceDef(c->race).eyeHeight - 0.15f, 0};
                shoot(eyes + direction * 0.6f, direction, finite(in[2], 1.0, kMaxProjectileSpeed), (int)finite(in[3], 0.0, 100000.0),
                      finite(in[4], 1.0, 300.0), (int)in[0], (int)in[1]);
                // Collision simulation starts clear of the shooter. The visual ray must still include
                // the stretch from their eyes to the muzzle, e.g. when standing against a wall.
                if (projectiles_.size() > before) projectiles_.back().origin = eyes;
            }
            if (projectiles_.size() > before)
                projectiles_.back().look = (ProjectileLook)(int)finite(in[5], 0.0, (double)ProjectileLook::Count - 1);
        }
        break;
    case LogicFn::TakePower:
        if (Client* c = player(in[0]); c && in[1] >= 1) takePower(*c, (int)in[1]);
        break;
    case LogicFn::HasPower:
        out[0] = 0;
        if (const Client* c = player(in[0]); c && in[1] >= 1 && in[1] <= kPowerCount)
            out[0] = (c->state.powers >> ((int)in[1] - 1)) & 1;
        break;
    case LogicFn::SetBots: setBots((int)finite(in[0], 0.0, (double)kMaxBots), text(in[1]), now, finite(in[2], 0.3, 1.5)); break;
    case LogicFn::BotCount: out[0] = botCount(); break;
    case LogicFn::HasChosen:
        out[0] = 0;
        if (const Client* c = player(in[0])) out[0] = hasChosen(*c) ? 1 : 0;
        break;
    case LogicFn::AllChosen: {
        int waiting = 0;
        for (const Client& c : clients_)
            if (c.active && !hasChosen(c)) ++waiting;
        out[0] = waiting == 0 ? 1 : 0;
        out[1] = waiting;
        break;
    }
    case LogicFn::BotBehavior: // player, sight, hearing, memory, distance from, to, aim spread (degrees)
        if (Client* c = player(in[0]); c && c->bot) {
            auto value = [&](int i, double low, double high) { return std::isfinite(in[i]) ? std::clamp(in[i], low, high) : low; };
            NpcTraits& t = c->traits;
            t.sight = (float)value(1, 0, 1000);
            t.hearShot = (float)value(2, 0, 1000);
            t.memory = value(3, 0, 600);
            t.keepFrom = (float)value(4, 0.05, 1);
            t.keepTo = (float)value(5, 0.05, 1);
            t.aimSpread = (float)(value(6, 0, 45) * kPi / 180.0);
            newBotLife(*c);
        }
        break;
    case LogicFn::IsBot:
        out[0] = 0;
        if (const Client* c = player(in[0])) out[0] = c->bot ? 1 : 0;
        break;
    case LogicFn::PlayerRank: { // 1 + how many players have a higher value (the same value: the lower number first)
        out[0] = 0, out[1] = 0;
        Client* self = player(in[0]);
        const std::string& name = text(in[1]);
        const double* own = self ? playerValue(*self, name, false) : nullptr;
        const double  mine = own ? *own : 0.0;
        int ahead = 0, all = 0;
        for (Client& c : clients_) {
            if (!c.active) continue;
            ++all;
            if (!self || &c == self) continue;
            const double* value = playerValue(c, name, false);
            const double  theirs = value ? *value : 0.0;
            if (theirs > mine || (theirs == mine && &c < self)) ++ahead;
        }
        out[0] = self ? ahead + 1 : 0;
        out[1] = all;
        break;
    }
    case LogicFn::RoadProgress:
        out[0] = out[1] = out[2] = 0;
        if (const Client* c = player(in[0])) {
            RoadSpot spot;
            if (roadUnder(roads_, c->state.feet, spot)) {
                out[1] = spot.along();
                out[0] = spot.piece->roadLength > 0 ? std::clamp(spot.along() / spot.piece->roadLength, 0.0f, 1.0f) : 0.0f;
                out[2] = spot.dist;
            }
        }
        break;
    case LogicFn::PlayerOnGround:
        if (const Client* c = player(in[0])) out[0] = c->state.onGround ? 1 : 0;
        break;
    case LogicFn::PlayerSpeed:
        out[0] = out[1] = 0;
        if (const Client* c = player(in[0])) out[0] = c->state.velForward, out[1] = c->state.velRight;
        break;
    case LogicFn::NearestPlayer: {
        out[0] = -1, out[1] = 0;
        float best = finite(in[2], 0.0, 1e5);
        for (size_t i = 0; i < clients_.size(); ++i) {
            const Client& c = clients_[i];
            if (!c.active || !c.life.alive()) continue;
            const float d = (float)std::hypot(c.state.feet.x - in[0], c.state.feet.z - in[1]);
            if (d <= best) best = d, out[0] = (double)i, out[1] = 1;
        }
        break;
    }

    // --- Enemies ---
    case LogicFn::HurtEnemy:
        if (Monster* m = monsterById(in[0])) damageMonster(*m, (int)finite(in[1], 0.0, 100000.0), -1, now);
        break;
    case LogicFn::HurtEnemiesAround: {
        out[0] = 0;
        const float radius = finite(in[2], 0.0, 500.0);
        for (Monster& m : monsters_) {
            if (!m.life.alive() || std::hypot(m.state.feet.x - in[0], m.state.feet.z - in[1]) > radius + defOf(m).radius) continue;
            damageMonster(m, (int)finite(in[3], 0.0, 100000.0), -1, now);
            out[0] += 1;
        }
        break;
    }
    case LogicFn::EnemyHealth:
        out[0] = out[1] = 0;
        if (const Monster* m = monsterById(in[0])) {
            out[0] = std::max(0, m->life.health);
            out[1] = std::clamp((double)m->life.health / (double)std::max(m->maxHealth, 1), 0.0, 1.0);
        }
        break;
    case LogicFn::NearestEnemy: {
        out[0] = -1, out[1] = 0;
        float best = finite(in[2], 0.0, 1e5);
        for (const Monster& m : monsters_) {
            if (!m.life.alive()) continue;
            const float d = (float)std::hypot(m.state.feet.x - in[0], m.state.feet.z - in[1]);
            if (d <= best) best = d, out[0] = m.id, out[1] = 1;
        }
        break;
    }
    case LogicFn::RemoveEnemy:
        if (Monster* m = monsterById(in[0])) {
            m->life.health = 0;
            m->removeAt = now; // gone with the next tick of the enemies (no reward, no event)
            matchDirty_ = true;
        }
        break;
    case LogicFn::EnemyGoTo:
    case LogicFn::EnemyFlee:
        if (Monster* m = monsterById(in[0])) {
            m->order = fn == LogicFn::EnemyGoTo ? Monster::Order::GoTo : Monster::Order::Flee;
            m->orderPlace = {finite(in[1], -1e5, 1e5), 0, finite(in[2], -1e5, 1e5)};
            m->orderDistance = fn == LogicFn::EnemyFlee ? finite(in[3], 1.0, 500.0) : 0.0f;
            m->orderDone = false;
        }
        break;
    case LogicFn::EnemyPursue:
        if (Monster* m = monsterById(in[0]); m && player(in[1])) {
            m->order = Monster::Order::Pursue;
            m->orderPlayer = (int)in[1];
        }
        break;
    case LogicFn::EnemyAttackStructure:
        if (Monster* m = monsterById(in[0])) {
            if (const Structure* s = structureByText(in[1])) { // (no such structure: the order it has stays)
                m->order = Monster::Order::Attack;
                m->orderStructure = s->id;
                m->progressRef = 1e9f;
                m->stuckFor = 0;
            }
        }
        break;
    case LogicFn::EnemyHold:
    case LogicFn::EnemyAsUsual:
        if (Monster* m = monsterById(in[0])) {
            m->order = fn == LogicFn::EnemyHold ? Monster::Order::Hold : Monster::Order::None;
            // (as usual: it guards the place it stands at now – a guard of the map its spot)
            if (fn == LogicFn::EnemyAsUsual && !m->guard) m->home = m->state.feet, m->homeYaw = m->state.yaw;
            m->orderPlace = m->state.feet;
            m->progressRef = 1e9f;
            m->stuckFor = 0;
        }
        break;
    case LogicFn::EnemyShoot:
        if (const Monster* m = monsterById(in[0]); m && m->life.alive())
            if (const Client* c = player(in[1]); c && c->life.alive()) {
                const Vec3 from = m->state.feet + Vec3{0, defOf(*m).height * 0.7f, 0};
                const Vec3 to = c->state.feet + Vec3{0, 1.1f, 0};
                const Vec3 direction = to - from;
                shoot(from + direction * (0.7f / std::max(length(direction), 0.7f)), direction, finite(in[3], 1.0, kMaxProjectileSpeed),
                      (int)finite(in[4], 0.0, 100000.0), length(direction) + 6.0f, -1, (int)in[2]);
            }
        break;
    case LogicFn::EnemySetSpeed:
        if (Monster* m = monsterById(in[0])) m->speedFactor = finite(in[1], 0.0, 5.0);
        break;
    case LogicFn::EnemySetStrength:
        if (Monster* m = monsterById(in[0])) { // factors on what its template says; full health
            const WaveValues base = templateWave((int)m->kind);
            const double damage = finite(in[2], 0.0, 100.0), health = finite(in[1], 0.01, 100.0);
            m->maxHealth = (int)std::clamp(std::round(base.health * health), 1.0, 60000.0);
            m->life.health = m->maxHealth;
            m->damage = (int)std::min(std::round(base.damage * damage), 10000.0);
            m->structureDamage = (int)std::min(std::round(base.structureDamage * damage), 1000.0);
        }
        break;
    case LogicFn::EnemyRemember:
        if (Monster* m = monsterById(in[0])) {
            Monster::Memory* slot = nullptr;
            for (Monster::Memory& mem : m->memory)
                if (mem.name == (int)in[1] || (!slot && mem.name < 0)) {
                    slot = &mem;
                    if (mem.name == (int)in[1]) break;
                }
            if (slot) *slot = {(int)in[1], std::isfinite(in[2]) ? in[2] : 0.0};
        }
        break;
    case LogicFn::EnemyRemembered:
        out[0] = 0;
        if (const Monster* m = monsterById(in[0]))
            for (const Monster::Memory& mem : m->memory)
                if (mem.name == (int)in[1]) out[0] = mem.value;
        break;

    // --- Objects ---
    case LogicFn::ObjectMove:
        if (const int index = object(in[0]); index >= 0) {
            ObjectMotion& m = motions_[(size_t)index];
            m.from = live_.objects()[(size_t)index].offset;
            m.to = {finite(in[1], -4000.0, 4000.0), finite(in[2], -4000.0, 4000.0), finite(in[3], -4000.0, 4000.0)};
            m.start = now;
            m.end = now + std::max((double)finite(in[4], 0.0, 3600.0), 1e-4); // (0 s: there in the next tick)
        }
        break;
    case LogicFn::ObjectTurn:
        if (const int index = object(in[0]); index >= 0) {
            ObjectMotion& m = motions_[(size_t)index];
            m.turnFrom = live_.objects()[(size_t)index].turn;
            m.turnTo = finite(in[1], -36000.0, 36000.0);
            m.turnStart = now;
            m.turnEnd = now + std::max((double)finite(in[2], 0.0, 3600.0), 1e-4);
        }
        break;
    case LogicFn::ObjectShow:
        if (const int index = object(in[0]); index >= 0) {
            LiveObject& o = live_.objects()[(size_t)index];
            if (live_.set(*scene_, index, o.offset, o.turn, in[1] == 0, o.model)) objectsChanged();
        }
        break;
    case LogicFn::ObjectModel:
        if (const int index = object(in[0]); index >= 0) {
            LiveObject& o = live_.objects()[(size_t)index];
            const size_t text = (size_t)std::max(0.0, in[1]);
            const std::string file = text < logicTexts_.size() ? logicTexts_[text] : std::string();
            if (live_.set(*scene_, index, o.offset, o.turn, o.hidden, modelNumber(file))) objectsChanged();
        }
        break;
    case LogicFn::ObjectPosition:
        out[0] = out[1] = out[2] = out[3] = out[4] = 0;
        if (const int index = objectByText(in[0]); index >= 0) {
            const LiveObject& o = live_.objects()[(size_t)index];
            const WorldPlacement p = scene_->placement(scene_->entities[o.at], world_.terrain());
            out[0] = p.position.x, out[1] = p.position.y, out[2] = p.position.z;
            out[3] = motions_[(size_t)index].end > 0 || motions_[(size_t)index].turnEnd > 0 ? 1 : 0;
            out[4] = live_.hiddenNow(index) ? 0 : 1;
        }
        break;
    default: break; // nodes of the camera, character and screen runes: the compiler refuses those in the rules
    }
}
