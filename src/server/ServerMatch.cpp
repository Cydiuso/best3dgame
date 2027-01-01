// Building blocks of a match on the server (rules in rules/Match.h): enemies from their spawn points with AI and
// combat against players and the structures they are sent to attack or find in their way (rules/Structure.h,
// ServerStructures.cpp), gathering spots and recipes of the templates of the project. Part of the class Server
// (Server.h).
// The flow of the match (phases, rounds, waves, reward, victory and defeat) is determined by the project's graph
// (ServerLogic.cpp): here only the events are reported (fireLogic).
#include "server/Server.h"

#include <algorithm>
#include <cmath>

#include "server/ServerLog.h"

namespace {
constexpr int   kMatchInterval = 30;  // ticks between two MatchMsg without a change (2/s)
constexpr float kHitTolerance = 1.5f;   // m more reach than at the client (as with attacks on players)
} // namespace

// The spawn point farthest from the opponents of who (Project::spawnFar): for every point the distance to the
// nearest one counts - a living player of another team (without who: every player) or a
// living enemy. Among the points about as far as the best one (85 %) by chance, so the start is not always the same;
// without any opponent all are equal. Spawn points x opponents: a few dozen times 16 + the enemies, only at a start
size_t Server::farSpawn(const std::vector<MapPlaces::Spawn>& spawns, const Client* who) {
    std::vector<Vec3> opponents;
    for (const Client& o : clients_)
        if (o.active && &o != who && o.life.alive() &&
            (!who || mayHurt(*who, o)))
            opponents.push_back(o.state.feet);
    for (const Monster& m : monsters_)
        if (m.life.alive()) opponents.push_back(m.state.feet);
    std::vector<float> nearest(spawns.size(), 1e9f);
    float best = 0;
    for (size_t i = 0; i < spawns.size(); ++i) {
        const Vec3 at{spawns[i].x, spawns[i].y, spawns[i].z};
        for (const Vec3& o : opponents) nearest[i] = std::min(nearest[i], length(o - at));
        best = std::max(best, nearest[i]);
    }
    std::vector<size_t> far;
    for (size_t i = 0; i < spawns.size(); ++i)
        if (nearest[i] >= best * 0.85f) far.push_back(i);
    return far[std::min((size_t)(rng_.uniform() * (float)far.size()), far.size() - 1)];
}

PlayerState Server::startSpawn(const Client* who) {
    // Map with spawn points: at one of them (random, somewhat spread), view as placed
    if (const std::vector<MapPlaces::Spawn>& spawns = world_.places().spawns; !spawns.empty()) {
        // A vehicle: every one at a spawn point of its own, exactly as placed – the spawn points are the start grid,
        // in the order of the players
        if (who && styles_.character(who->character).driveRules()) {
            size_t place = 0;
            for (const Client* c = clients_.data(); c < who; ++c) place += c->active ? 1 : 0;
            const MapPlaces::Spawn& s = spawns[place % spawns.size()];
            PlayerState state = spawnPlayerState(world_, s.x, s.z, s.yaw);
            state.feet.y = std::max(state.feet.y, s.y); // (a spawn point on a floor of the map: on it, not below)
            return state;
        }
        const MapPlaces::Spawn& s = spawns[project_.spawnFar ? farSpawn(spawns, who)
                                                             : std::min((size_t)(rng_.uniform() * (float)spawns.size()), spawns.size() - 1)];
        if (const SideRules* side = who ? sideOf(*who) : sideRules()) { // side view: there, on the block below, view right
            PlayerState state = spawnPlayerState(world_, s.x, side->laneZ, kPi * 0.5f);
            state.feet.y = sideStandHeight(s.x, s.y + 1.0f, side);
            return state;
        }
        const float around = rng_.range(0.0f, 2.0f * kPi), away = rng_.range(0.0f, 1.2f);
        Vec3 p{s.x + std::sin(around) * away, 0, s.z + std::cos(around) * away};
        world_.resolveCollision(p, 0.5f);
        clampToArea(world_.settings(), p.x, p.z);
        PlayerState state = spawnPlayerState(world_, p.x, p.z, s.yaw);
        // A spawn point on a floor of the map (a hall above the ground, a gallery): the figure starts on it, not on the
        // ground below - it lands on the floor from the height of the point
        state.feet.y = std::max(state.feet.y, s.y);
        return state;
    }
    const float angle = rng_.range(0.0f, 2.0f * kPi), radius = rng_.range(3.0f, 5.0f);
    Vec3 p{start_.x + std::sin(angle) * radius, 0, start_.z - std::cos(angle) * radius};
    world_.resolveCollision(p, 0.5f);
    clampToArea(world_.settings(), p.x, p.z);
    return spawnPlayerState(world_, p.x, p.z, angle); // view away from the start place, out into the area
}

void Server::handleGather(Client& client, int node, bool mine, double now) {
    if (node < 0 || (size_t)node >= resources_.size() || client.life.health <= 0) return;
    const ResourceNode& n = resources_[(size_t)node];
    const GatherDef& def = gatherDef(gatherDefs_, n.kind);
    if (n.mined != mine) return;
    const ItemId tool = client.inventory.slots[kSlotTool];
    if (mine && minePower(tool) == 0) return;
    const float dist = std::hypot(n.pos.x - client.state.feet.x, n.pos.z - client.state.feet.z) -
                       (mine ? n.size * 0.6f : 0.0f);
    if (dist > kGatherReach + 1.0f) return; // some slack (delay)
    if (mine) {
        if (client.swingCredit < 1.0f) return;
        client.swingCredit -= 1.0f;
        ++client.chops; // animation for the others
    }
    const bool there = resourceField_.available(node, now);
    const int amount = resourceField_.harvest(n, def, node, mine ? minePower(tool) : 1, now);
    if (!there) return;
    resourcesDirty_ = true;
    const int added = addItem(client.inventory, def.item, amount);
    if (added > 0) {
        ++client.inventoryRevision;
        ++client.inventoryGrants;
    }
}

void Server::handleCraft(Client& client, int index) {
    if (index < 0 || (size_t)index >= recipes_.size() || client.life.health <= 0) return;
    const Recipe& recipe = recipes_[(size_t)index];
    if (!findItem(recipe.result)) return; // (its result is no item of the project)
    if (!recipe.station.empty() && !nearStation(structureViews(), structureDefs_, client.state.feet, recipe.station)) return;
    if (!craft(client.inventory, recipe)) return;
    ++client.inventoryRevision;
    ++client.inventoryGrants;
    serverLog("{} crafted {}", client.name, findItem(recipe.result)->name);
}

void Server::sendResources(double now) {
    resourcesDirty_ = false;
    std::vector<uint16_t> taken;
    std::vector<ResourceField::Damage> damaged;
    resourceField_.export_(now, taken, damaged);
    // Split into ranges that each fit into one packet (as with the felled plants)
    const uint16_t count = (uint16_t)resources_.size();
    size_t t = 0, d = 0;
    uint16_t first = 0;
    while (true) {
        ResourcesMsg msg{.revision = resourceField_.revision(), .nodeCount = count, .first = first, .end = count};
        while (t < taken.size() && msg.taken.size() < (size_t)kResourcesTakenPerMsg) msg.taken.push_back(taken[t++]);
        while (d < damaged.size() && msg.damaged.size() < (size_t)kResourcesDamagedPerMsg) msg.damaged.push_back(damaged[d++]);
        // What no longer fits belongs in the next message: end the range before the first open spot
        uint16_t end = count;
        if (t < taken.size()) end = std::min(end, taken[t]);
        if (d < damaged.size()) end = std::min(end, damaged[d].node);
        while (!msg.taken.empty() && msg.taken.back() >= end) {
            msg.taken.pop_back();
            --t;
        }
        while (!msg.damaged.empty() && msg.damaged.back().node >= end) {
            msg.damaged.pop_back();
            --d;
        }
        msg.end = end;
        sendToAll(msg);
        if (end >= count) break;
        first = end;
    }
}

void Server::loadMatch() {
    SlowPart part("server: loading the project");
    loadProject();
    part.next("server: the map and what stands on it");
    // Blocks and pickups of the map (fixed; the clients read the same from the scene)
    blockBoxes_ = scene_ ? scene_->solidBoxes(world_.terrain()) : std::vector<BoxCollider>{}; // (and fixed crates)
    ground_ = scene_ ? scene_->ground : PixelGround{};
    groundChanged_.clear();
    groundSave_ = false;
    present_.reset();
    moments_ = {};
    groundsInMemory_ = {};
    groundKept_ = {};
    groundAnchors_.clear();
    ++groundState_; // (whatever a player still has of it is of another match)
    if (!ground_.empty()) {
        const int dug = store_.loadGround(ground_); // (what was dug away in this match)
        serverLog("Map: a ground of pixels, {} x {} ({} x {} m){}", ground_.width(), ground_.height(),
                  (float)ground_.width() * ground_.pixelSize(), (float)ground_.height() * ground_.pixelSize(),
                  dug > 0 ? std::format(", {} chunks dug into", dug) : "");
    }
    loadObjects(); // shapes that stand and the live objects the logic moves (ServerRunes.cpp)
    if (!shapes_.empty()) serverLog("Map: {} shape parts with collision", shapes_.size());
    pickups_ = scene_ ? scene_->pickups(world_.terrain()) : std::vector<ScenePickup>{};
    pickupBackAt_.assign(pickups_.size(), 0.0);
    volumes_ = scene_ ? scene_->volumes(world_.terrain()) : std::vector<SceneVolume>{};
    if (!volumes_.empty()) serverLog("Map: {} volumes for the logic", volumes_.size());
    if (!blockBoxes_.empty() || !pickups_.empty())
        serverLog("Map: {} blocks, {} pickups{}", blockBoxes_.size(), pickups_.size(),
                  sideRules() ? " - play style side view" : "");
    // Gathering spots: what the templates of the project say (the clients compute the same: Game::loadResources)
    resources_ = generateResources(world_, gatherDefs_, scene_ ? scene_->resources(world_.terrain()) : std::vector<PlacedGather>{});
    resourceField_.reset(resources_.size());
    const double now = simulationSeconds();
    for (const ResourceField::Taken& t : store_.loadResources(resources_.size())) resourceField_.restore(t.node, t.regrowIn, now);
    if (!resources_.empty()) serverLog("Match: {} gathering spots", resources_.size());
    const MatchRecord record = store_.loadMatch();
    match_ = MatchState{};
    start_ = record.hasStart ? Vec3{record.startX, 0, record.startZ} : defaultStart(world_);
    // Structures: what the save state has (the templates by their names); a new world: those of the map, the rules
    // place the others ("New match begins")
    structures_.clear();
    flows_.clear();
    for (const MatchRecord::Structure& saved : record.structures) {
        const int kind = project_.templateIndex(saved.templateName);
        if (kind < 0 || !structureDefs_[(size_t)kind].structure) {
            serverLog("Match: the saved structure \"{}\" is left out - the project has no structure template \"{}\"",
                      saved.name, saved.templateName);
            continue;
        }
        if (structures_.size() >= (size_t)kMaxStructures) break;
        const StructureDef& def = structureDefs_[(size_t)kind];
        StructureView spot;
        spot.kind = (uint8_t)kind;
        setStructureSpot(spot, def, saved.x, saved.z, saved.yaw, world_.terrain());
        if (!def.inGrid()) spot.position.y = saved.y;
        Structure& s = addStructure(spot, saved.name);
        if (def.health > 0) s.health = (uint16_t)std::clamp(saved.health, 1, def.health);
        s.entity = saved.entity;
        s.built = saved.built;
        s.ownerKey = saved.owner;
    }
    if (!record.exists) placeMapStructures();
    structuresChanged();
    // Guards: enemies the map puts at fixed spots – all except the ones already defeated
    mapGuards_ = scene_ ? scene_->enemies(world_.terrain()) : std::vector<PlacedEnemy>{};
    if (mapGuards_.size() > (size_t)kMaxGuards) {
        serverLog("Match: the map places {} enemies - the first {} apply", mapGuards_.size(), kMaxGuards);
        mapGuards_.resize((size_t)kMaxGuards);
    }
    for (const PlacedEnemy& e : mapGuards_) // report once (placing happens with every new match)
        if (!e.templateName.empty() && project_.templateIndex(e.templateName) < 0)
            serverLog("Map: enemy #{} names the template \"{}\", which does not exist in the project - \"{}\" applies",
                      e.entity, e.templateName, monsterDefs_.front().name);
    guardsDefeated_ = std::set<uint32_t>(record.guardsDefeated.begin(), record.guardsDefeated.end());
    placeGuards();
    part.next("server: the first rules of the match");
    if (!record.exists) {
        // New world: the match is in its first phase; the rule "New match begins" sets start values (and may choose
        // another phase)
        kept_ = WorldStore::loadKept(store_.project());
        resetVariables();
        kept_ = keptValues(); // (with those the file does not have: only what changes from here on is written)
        enterPhase(0, -1.0f, false);
        fireLogic(LogicEvent::MatchStart);
        runLogic(now);
    } else {
        // (the objects of the map are not saved: they stand as built, and their runes begin anew)
        for (size_t v = 0; v < logics_.size(); ++v)
            if (logicScopes_[v].object >= 0) {
                fireLogic(LogicEvent::MatchStart);
                logicQueue_.back().only = (int)v;
            }
        // Saved match: variables and the phase in which it continues (without "Phase beginnt")
        const WorldStore::KeptValues lastKept = WorldStore::loadKept(store_.project());
        const std::vector<ModePhase>& phases = project_.mode.phases;
        for (size_t index = 0; index < logics_.size(); ++index) { // every rune of the match: variables by name
            LogicVm& vm = logics_[index];
            if (logicScopes_[index].object >= 0) continue;
            for (const auto& [name, value] : record.variables) // (an entry of a list as NAME[INDEX])
                if (const auto [v, entry] = vm.program().value(name); v && v->saved) vm.setValue(*v, value, entry);
            for (const auto& [name, value] : lastKept) // (kept, but not in the save of the match)
                if (const auto [v, entry] = vm.program().value(name); v && v->kept && !v->saved) vm.setValue(*v, value, entry);
        }
        loadMoments();
        // (an older match brings older looks: only what is changed from here on is kept for new worlds)
        kept_ = keptValues();
        auto named = std::ranges::find_if(phases, [&](const ModePhase& p) { return p.name == record.phaseName; });
        if (named == phases.end()) named = std::ranges::find_if(phases, [&](const ModePhase& p) { return p.kind == record.phase; });
        const int phase = named == phases.end() ? 0 : (int)(named - phases.begin());
        const float seconds = record.phaseSeconds != MatchRecord::kSecondsUnknown ? record.phaseSeconds
                              : record.phase == PhaseKind::Prepare             ? 180.0f // (an older save state
                                                                                   // does not say: three minutes)
                                                                                   : -1.0f;
        enterPhase(phase, seconds, false);
    }
    matchDirty_ = true;
    serverLog("Match: {}, start at ({:.0f}, {:.0f}), {} structures", project_.mode.phases[(size_t)phaseIndex_].name,
              start_.x, start_.z, structures_.size());
    size_t built = 0;
    for (const Structure& s : structures_) {
        if (s.name.empty()) { // (what players built: only how many)
            ++built;
            continue;
        }
        serverLog("Structure \"{}\" ({}) at ({:.0f}, {:.0f}) with {} of {} health", s.name, defOf(s).name, s.position.x,
                  s.position.z, s.health, s.maxHealth);
    }
    if (built > 0) serverLog("Match: {} structures built by players", built);
}

// The variables as the rules declare them, those they keep for the next worlds as they were last
void Server::resetVariables() {
    for (size_t index = 0; index < logics_.size(); ++index) {
        LogicVm& vm = logics_[index];
        vm.resetVariables();
        if (logicScopes_[index].object >= 0) continue;
        for (const auto& [name, value] : kept_)
            if (const auto [v, entry] = vm.program().value(name); v && v->kept) vm.setValue(*v, value, entry);
    }
}

// What the rules keep for the next worlds of the project (LogicVariable::kept) as it is now, by name
WorldStore::KeptValues Server::keptValues() {
    WorldStore::KeptValues values;
    for (size_t index = 0; index < logics_.size(); ++index)
        if (logicScopes_[index].object < 0)
            forEachStored(index, [&](const LogicProgram::Variable& v, std::string name, double value) {
                if (v.kept) values.emplace_back(std::move(name), value);
            });
    std::ranges::sort(values);
    return values;
}

// ... written when it has changed: only what this match changed goes into the file, the rest of it stays as another
// world of the project may have left it since
void Server::keepVariables() {
    if (!config_.tryScene.empty()) return; // (a level that is only tried in the editor earns nothing)
    WorldStore::KeptValues values = keptValues();
    if (values == kept_) return;
    const std::map<std::string, double> before(kept_.begin(), kept_.end());
    const WorldStore::KeptValues stored = WorldStore::loadKept(store_.project());
    std::map<std::string, double> file(stored.begin(), stored.end());
    for (const auto& [name, value] : values)
        if (const auto it = before.find(name); it == before.end() || it->second != value) file[name] = value;
    kept_ = std::move(values);
    std::string error;
    if (!WorldStore::saveKept(store_.project(), {file.begin(), file.end()}, error)) serverLog("ERROR saving what the rules keep: {}", error);
}

void Server::saveMatch() {
    keepVariables();
    const ModePhase& resume = project_.mode.phases[(size_t)resumePhase_];
    MatchRecord record{
        .phase = resume.kind,
        .phaseName = resume.name,
        .phaseSeconds = resumeSeconds_,
        .hasStart = true,
        .startX = start_.x,
        .startZ = start_.z,
    };
    for (const Structure& s : structures_)
        record.structures.push_back({.templateName = defOf(s).name, .name = s.name, .x = s.position.x, .y = s.position.y,
                                     .z = s.position.z, .yaw = s.yaw, .health = s.health, .entity = s.entity,
                                     .owner = s.ownerKey, .built = s.built});
    for (size_t index = 0; index < logics_.size(); ++index) {
        if (logicScopes_[index].object >= 0) continue; // (runes of objects begin anew with the map)
        forEachStored(index, [&](const LogicProgram::Variable& v, std::string name, double value) {
            if (v.saved) record.variables.emplace_back(std::move(name), value);
        });
    }
    record.guardsDefeated.assign(guardsDefeated_.begin(), guardsDefeated_.end());
    std::string error;
    if (!store_.saveMatch(record, error)) serverLog("ERROR saving the match: {}", error);
    if (!store_.saveResources(resourceField_.takenNodes(simulationSeconds()), resources_.size(), error))
        serverLog("ERROR saving the gathering spots: {}", error);
    if (groundSave_) {
        groundSave_ = false;
        if (!store_.saveGround(present_ ? present_->ground : ground_, error)) serverLog("ERROR saving the ground: {}", error);
    }
    saveMoments();
}

// ---------------------------------------------------------------------------------------------------------------------
// Moments of the match (nodes "Keep this moment", "Show a kept moment", "Back to the present")
// ---------------------------------------------------------------------------------------------------------------------
Server::Moment Server::momentNow(bool withKept) const {
    Moment m{.ground = ground_, .random = rng_}; // (the copy shares the pixels of the map, only what was dug is its own)
    for (const LogicVm& vm : logics_) m.values.push_back(vm.storedValues(withKept));
    return m;
}

void Server::returnTo(const Moment& moment, bool withKept) {
    if (!ground_.empty()) {
        fitGround(moment.ground.height());
        if (ground_.bringBack(moment.ground, &groundChanged_) > 0) groundSave_ = true;
    }
    for (size_t i = 0; i < logics_.size() && i < moment.values.size(); ++i) logics_[i].setStoredValues(moment.values[i], withKept);
    rng_ = moment.random;
}

std::string Server::saveCopy(std::string& error) {
    const double now = simulationSeconds();
    saveAll(now);
    saveFelled(now);
    saveClock();
    saveMatch();
    std::filesystem::path dir = store_.dir();
    std::string base = pathToUtf8(dir.filename()); // ("Name 3" is the third of "Name")
    if (const size_t end = base.find_last_not_of("0123456789"); end != std::string::npos && end > 0 && end + 1 < base.size() && base[end] == ' ')
        base.resize(end);
    const std::string name = WorldStore::freeName(dir.parent_path(), base);
    if (!WorldStore::copyWorld(dir, dir.parent_path() / pathFromUtf8(name), true, error)) {
        serverLog("ERROR keeping a copy of the world: {}", plainText(error));
        return {};
    }
    serverLog("Kept a copy of the world: {}", name);
    return name;
}

void Server::keepMoment(int place) {
    if (place >= 1 && place <= kMoments) moments_[(size_t)place - 1] = momentNow(false);
}

bool Server::showMoment(int place) {
    if (place < 1 || place > kMoments || !moments_[(size_t)place - 1]) return false;
    if (!present_) present_ = momentNow(true); // (from one moment to another: the present is still the same)
    returnTo(*moments_[(size_t)place - 1], false);
    return true;
}

bool Server::leaveMoment() {
    if (!present_) return false;
    const Moment now = std::move(*present_);
    present_.reset();
    returnTo(now, true);
    return true;
}

void Server::forgetMoments() {
    leaveMoment();
    for (auto& moment : moments_) moment.reset();
}

namespace {
// None if there is no such place
std::optional<int> groundPlace(double place) {
    if (!(place > -kGroundsInMemory && place <= kKeptGrounds) || place != std::floor(place)) return std::nullopt;
    return (int)place;
}
} // namespace

bool Server::keepGround(double at) {
    const auto found = groundPlace(at);
    if (!found || ground_.empty()) return false;
    const int place = *found;
    if (place <= 0) return groundsInMemory_[(size_t)-place] = ground_, true;
    if (store_.project().empty()) return false;
    std::string error;
    const bool kept = WorldStore::saveKeptGround(store_.project(), place, ground_, error);
    if (kept) groundKept_[(size_t)place - 1] = true;
    else serverLog("ERROR keeping the ground {}: {}", place, error);
    return kept;
}

bool Server::showGround(double at) {
    const auto found = groundPlace(at);
    if (!found || ground_.empty()) return false;
    const int place = *found;
    if (place <= 0 && !groundsInMemory_[(size_t)-place]) return false;
    PixelGround kept = place <= 0 ? *groundsInMemory_[(size_t)-place] : scene_->ground;
    if (place > 0) {
        if (store_.project().empty()) return false;
        const std::string why = WorldStore::loadKeptGround(store_.project(), place, kept);
        groundKept_[(size_t)place - 1] = why.empty();
        if (!why.empty()) {
            serverLog("The kept ground {} is not shown: {}", place, why);
            return false;
        }
    }
    fitGround(kept.height());
    const bool pictures = kept.prints() != ground_.prints();
    if (ground_.bringBack(kept, &groundChanged_) > 0 || pictures) groundSave_ = true;
    return true;
}

bool Server::fitGround(int height) {
    if (ground_.empty() || height == ground_.height()) return false;
    ground_.setHeight(height);
    ++groundState_;
    groundChanged_.clear(); // (they had other numbers, and nothing of them is left)
    groundSave_ = true;
    return true;
}

void Server::resetGround(double metres) {
    if (ground_.empty()) return;
    const double most = PixelGround::kMaxHeight * (double)ground_.pixelSize();
    const int height = metres > 0 ? (int)std::lround(std::min(metres, most) * ground_.pixelsPerMeter()) : ground_.mapHeight();
    if (fitGround(std::max(height, 1)) || !ground_.carved()) return;
    ground_.uncarveAll(&groundChanged_);
    groundSave_ = true;
}

void Server::forgetGround(double at) {
    const auto found = groundPlace(at);
    if (!found) return;
    const int place = *found;
    if (place <= 0) groundsInMemory_[(size_t)-place].reset();
    if (place <= 0 || store_.project().empty()) return;
    WorldStore::removeKeptGround(store_.project(), place);
    groundKept_[(size_t)place - 1] = false;
}

bool Server::hasGround(double at) {
    const auto found = groundPlace(at);
    if (!found) return false;
    const int place = *found;
    if (place <= 0) return groundsInMemory_[(size_t)-place].has_value();
    if (ground_.empty() || store_.project().empty()) return false;
    std::optional<bool>& known = groundKept_[(size_t)place - 1];
    if (!known) { // (the rules may ask for all of them in every tick: the file is read once)
        PixelGround map = scene_->ground;
        known = WorldStore::loadKeptGround(store_.project(), place, map).empty();
    }
    return *known;
}

int Server::removePicture(double x, double y) {
    if (!std::isfinite(x) || !std::isfinite(y)) return 0;
    const int frame = ground_.removePrint((float)x, (float)y, &groundChanged_);
    if (frame > 0) groundSave_ = true;
    return frame;
}

void Server::forEachStored(size_t program,
                           const std::function<void(const LogicProgram::Variable&, std::string, double)>& fn) const {
    size_t at = 0; // (in the present that waits: the saved and kept ones in the same order)
    const std::vector<double>* waiting = present_ && program < present_->values.size() ? &present_->values[program] : nullptr;
    logics_[program].forEachValue([&](const LogicProgram::Variable& v, int, std::string name, double value) {
        if (!v.saved && !v.kept) return;
        fn(v, std::move(name), waiting && at < waiting->size() ? (*waiting)[at] : value);
        ++at;
    });
}

// Of a saved match, after its variables have their values: what a moment does not say (rules that have changed) stays so
void Server::loadMoments() {
    present_.reset();
    for (int place = 1; place <= kMoments; ++place) {
        std::optional<Moment>& to = moments_[(size_t)place - 1];
        to.reset();
        WorldStore::SavedMoment saved{.ground = scene_ ? scene_->ground : PixelGround{}};
        if (!store_.loadMoment(place, saved)) continue;
        to = Moment{.ground = std::move(saved.ground), .random = Random(saved.random), .written = true};
        for (const LogicVm& vm : logics_) {
            LogicVm then = vm;
            for (const auto& [name, value] : saved.variables)
                if (const auto [v, entry] = then.program().value(name); v && v->saved) then.setValue(*v, value, entry);
            to->values.push_back(then.storedValues(false));
        }
    }
}

// Only those that are new since the last time
void Server::saveMoments() {
    std::string error;
    for (int place = 1; place <= kMoments; ++place) {
        std::optional<Moment>& moment = moments_[(size_t)place - 1];
        if (!moment) {
            store_.removeMoment(place);
            continue;
        }
        if (std::exchange(moment->written, true)) continue;
        WorldStore::SavedMoment saved{.random = moment->random.state(), .ground = moment->ground};
        for (size_t i = 0; i < logics_.size() && i < moment->values.size(); ++i) {
            if (logicScopes_[i].object >= 0) continue;
            size_t at = 0;
            logics_[i].forEachValue([&](const LogicProgram::Variable& v, int, std::string name, double) {
                if (v.saved) saved.variables.emplace_back(std::move(name), moment->values[i][at++]);
            });
        }
        if (!store_.saveMoment(place, saved, error)) serverLog("ERROR saving a moment of the match: {}", error);
    }
}

void Server::resetMatch(double now) {
    // Everything back to the start; the project's rule "Neue Partie beginnt" sets start values and the first phase
    forgetMoments();
    monsters_.clear();
    guardsDefeated_.clear(); // all guards of the map stand again
    placeGuards();
    resetGround(0); // the ground of pixels as the map has it
    pickupBackAt_.assign(pickups_.size(), 0.0); // all pickups lie there again
    match_.pickupsTaken = 0;
    waves_.clear();
    wavesStarted_ = 0;
    placedSpawn_.reset();
    match_.spawnX = match_.spawnZ = 0;
    match_.camp = false;
    waveActive_ = false;
    match_.enemiesLeft = 0;
    timers_.clear();
    logicQueue_.clear();
    projectiles_.clear();
    start_ = defaultStart(world_);
    // Those of the map stand again and the rules place theirs ("New match begins"); what players built stays
    placeMapStructures();
    for (size_t i = 0; i < live_.objects().size(); ++i) { // the objects of the map stand as built again
        motions_[i] = {};
        live_.objects()[i].velocity = {};
        live_.set(*scene_, (int)i, {}, 0, false, 0);
    }
    if (!live_.empty()) objectsChanged();
    for (Client& c : clients_) {
        c.values.clear();
        c.screenDirty = true;
        c.screenFullAt = -100; // (all values go out: those of the old match are gone)
    }
    keepVariables(); // (the new match begins with them again)
    resetVariables();
    enterPhase(0, -1.0f, false); // the first phase, unless the rule below chooses another
    fireLogic(LogicEvent::MatchStart);
    runLogic(now);
    matchDirty_ = true;
    saveMatch();
    serverLog("Match: new match");
}

void Server::handleDebugMatch(Client& client, int what, double now) {
    // (Only what any match has: phases, enemies, the pouch, health. What one kind of game wants to try - walls around
    // a structure, enemies near it - is the server API: "structure place", "spawn", "order" - from a test with
    // --server "..." or over UDP)
    if (what == 1) { // next phase immediately
        serverLog("{} ends the phase ({})", client.name, project_.mode.phases[(size_t)phaseIndex_].name);
        skipPhase(now);
    } else if (what == 2 && match_.phase == PhaseKind::Attack) { // defeat all enemies
        serverLog("{} defeats all enemies (debug)", client.name);
        for (Monster& m : monsters_) // those of the wave; guards of the map stay
            if (m.life.alive() && !m.guard) defeatMonster(m, now);
        waves_.clear();
    } else if (what == 3) {
        serverLog("{} restarts the match (debug)", client.name);
        resetMatch(now);
    } else if (what == 4) { // resources for trying things out
        for (ItemId item : items().pouch) addItem(client.inventory, item, 50); // (of every resource of the project)
        ++client.inventoryRevision;
        ++client.inventoryGrants;
        serverLog("{} gets resources (debug)", client.name);
    } else if (what == 7 && client.life.alive()) { // halve own health (test healing, e.g. in bed)
        client.life.health = std::max(1, client.life.health / 2);
        client.life.lastHurtAt = now;
        client.life.regen = 0;
        serverLog("{} has only {} health left (debug)", client.name, client.life.health);
    }
}

void Server::spawnMonster(const Wave& wave, double now) {
    const float angle = rng_.range(0.0f, 2.0f * kPi), radius = rng_.range(0.0f, 7.0f);
    spawnMonsterAt(wave.x + std::sin(angle) * radius, wave.z - std::cos(angle) * radius, wave.values, now);
}

void Server::spawnMonsterAt(float x, float z, const WaveValues& values, double now) {
    Vec3 p{x, 0, z};
    world_.resolveCollision(p, 0.6f);
    Monster m;
    m.id = nextMonsterId_++;
    if (nextMonsterId_ == 0) nextMonsterId_ = 1;
    m.kind = (MonsterKind)values.kind;
    const float toStart = std::atan2(start_.x - p.x, -(start_.z - p.z)); // (it looks to where the match is)
    m.state = spawnPlayerState(world_, p.x, p.z, toStart);
    m.maxHealth = values.health;
    m.life.health = values.health;
    m.damage = values.damage;
    m.structureDamage = values.structureDamage;
    m.speed = values.speed;
    m.brain.lastFeet = m.state.feet;
    m.thinkIn = rng_.range(0.0f, 0.5f); // not all in the same tick
    m.home = m.state.feet; // (the place it guards until it gets an order, updateMonsters)
    m.homeYaw = m.state.yaw;
    monsters_.push_back(m);
    fireEnemyLogic(LogicEvent::EnemySpawned, m, {(double)m.id, (double)m.kind, 0.0});
    (void)now;
}

void Server::placeGuards() {
    std::erase_if(monsters_, [](const Monster& m) { return m.guard; });
    int placed = 0;
    for (const PlacedEnemy& e : mapGuards_) {
        if (guardsDefeated_.contains(e.entity)) continue;
        // Template with its name; without a name or unknown (loadMatch reports it): the first
        const WaveValues values = templateWave(std::max(0, project_.templateIndex(e.templateName)));
        Vec3 p{e.position.x, 0, e.position.z};
        world_.resolveCollision(p, 0.6f);
        Monster m;
        m.id = nextMonsterId_++;
        if (nextMonsterId_ == 0) nextMonsterId_ = 1;
        m.kind = (MonsterKind)values.kind;
        m.state = spawnPlayerState(world_, p.x, p.z, e.yaw);
        if (const SideRules* side = sideRules()) { // side view: in the play plane, on the block below its spot
            m.state.feet.z = side->laneZ;
            m.state.feet.y = sideStandHeight(p.x, e.position.y + 1.0f);
        }
        // (health and damage of its template: rules that want stronger guards – by a setting of the world, say –
        // do it in "Enemy appears" with "Set strength of the enemy")
        m.maxHealth = std::max(1, values.health);
        m.life.health = m.maxHealth;
        m.damage = values.damage;
        m.structureDamage = values.structureDamage;
        m.speed = values.speed;
        m.brain.lastFeet = m.state.feet;
        m.guard = true;
        m.entity = e.entity;
        m.home = m.state.feet;
        m.homeYaw = e.yaw;
        m.thinkIn = rng_.range(0.0f, 0.5f);
        monsters_.push_back(m);
        fireEnemyLogic(LogicEvent::EnemySpawned, m, {(double)m.id, (double)m.kind, 1.0});
        ++placed;
    }
    if (!mapGuards_.empty())
        serverLog("Match: {} guards placed from the map ({} defeated)", placed, mapGuards_.size() - (size_t)placed);
}

// Guard at its spot and nobody nearby: nothing to simulate (no movement, no collision) – it turns to its view direction
// and recovers. So guards far from the players only cost the distance check
void Server::restGuard(Monster& m) {
    const float turn = std::remainder(m.homeYaw - m.state.yaw, 2.0f * kPi), step = 3.0f * kTickDt;
    m.state.yaw = std::remainder(m.state.yaw + std::clamp(turn, -step, step), 2.0f * kPi);
    m.state.velForward = m.state.velRight = 0;
    // it glides exactly onto its spot for the last centimeters (otherwise it would stand a bit off after every fight)
    m.state.feet.x += (m.home.x - m.state.feet.x) * std::min(1.0f, 2.0f * kTickDt);
    m.state.feet.z += (m.home.z - m.state.feet.z) * std::min(1.0f, 2.0f * kTickDt);
    m.state.feet.y = world_.terrain().heightAt(m.state.feet.x, m.state.feet.z);
    m.moving = false;
    m.stuckFor = 0;
    m.progressRef = 1e9f;
    m.brain.lastFeet = m.state.feet;
    m.brain.swingCooldown = std::max(0.0f, m.brain.swingCooldown - kTickDt);
    if (m.life.health >= m.maxHealth) return;
    m.life.regen += kGuardRegenPerSecond * (float)m.maxHealth * kTickDt;
    const int whole = (int)m.life.regen;
    m.life.regen -= (float)whole;
    m.life.health = std::min(m.maxHealth, m.life.health + whole);
}

float Server::sideStandHeight(float x, float maxY, const SideRules* side) const {
    if (!side) side = sideRules();
    return standHeight(boxes_, world_.terrain(), x, side ? side->laneZ : 0.0f, maxY, &ground_);
}

// Side view: patrol. The enemy walks in its direction, turns around when the ground in front of it ends or something is
// in the way, and falls like a player (the same movement, simulatePlayer). Whoever falls into the abyss is gone
void Server::updateSideMonster(Monster& m, double now) {
    const SideRules& side = *sideRules();
    const MonsterDef& def = defOf(m);
    if (!m.life.alive()) { // defeated by a blow: it still slides back from it while it runs out flat
        PlayerCommand command;
        command.sequence = ++m.brain.sequence;
        simulatePlayer(m.state, command, world_, Race::None,
                       {.boxes = boxes_, .ground = &ground_, .throughDoors = false, .roamFree = true, .speedFactor = m.speed,
                        .side = &side});
        return;
    }
    if (m.state.feet.y < side.abyss) {
        defeatMonster(m, now);
        m.removeAt = now;
        return;
    }
    if (m.turnWait > 0) --m.turnWait;
    auto turn = [&] {
        if (m.turnWait > 0) return;
        m.patrolDir = -m.patrolDir;
        m.turnWait = 12;
    };
    if (m.state.onGround) { // edge ahead: no ground at foot height a bit in front of it
        // (on a ground of pixels only a real drop: its slopes fall more than 0.6 m within the look ahead, and a slime on
        // a peak would find an "edge" on both sides and turn there for ever)
        const float ahead = m.state.feet.x + m.patrolDir * (def.radius + 0.4f), drop = ground_.empty() ? 0.6f : 1.5f;
        if (sideStandHeight(ahead, m.state.feet.y + 0.3f) < m.state.feet.y - drop) turn();
        // A crate at rest just in front (a map in 2D: crateTops_, its top 0.1 m thick, the crate 0.8 m high): turn as
        // at a wall, before the body touches it - a patrol does not shove the crates of the level into the pits
        const float front = m.state.feet.x + m.patrolDir * (def.radius + 0.2f);
        for (const BoxCollider& crate : crateTops_)
            if (front >= crate.minX && front <= crate.maxX && crate.top > m.state.feet.y + 0.3f &&
                crate.top - 0.8f < m.state.feet.y + def.height)
                turn();
    }
    // A blow (template "Strikes in 2D"): it stands still while it winds up (the clients see it from the counter of
    // blows), the hit lands after kMonsterStrikeAt - who steps back or jumps over it meanwhile is missed
    m.brain.swingCooldown = std::max(0.0f, m.brain.swingCooldown - kTickDt);
    if (m.strikeIn >= 0) {
        m.strikeIn -= kTickDt;
        if (m.strikeIn < 0) sideStrikeLand(m, now);
    } else if (def.strikesSide && m.brain.swingCooldown <= 0 && m.state.onGround && sideStrikeStart(m)) {
        m.strikeIn = kMonsterStrikeAt;
        m.brain.swingCooldown = def.swingSeconds;
        m.missed = false;
        ++m.swings;
        // (turned to the one it strikes: the speed it has keeps its direction on the ground - velForward counts in the
        // view direction)
        const float before = m.state.yaw >= 0 ? 1.0f : -1.0f;
        m.state.velForward *= before * m.patrolDir;
        m.state.yaw = m.strikeYaw;
    }
    const bool striking = m.strikeIn >= 0;
    // (pushed back by a blow: no keys, the movement brakes the push; it does not turn at an edge meanwhile - a blow
    // may push it into a pit)
    const bool pushed = now < m.pushedUntil;
    PlayerCommand command;
    command.sequence = ++m.brain.sequence;
    command.buttons = pushed || striking ? 0 : m.patrolDir > 0 ? kButtonRight : kButtonLeft;
    simulatePlayer(m.state, command, world_, Race::None,
                   {.boxes = boxes_, .ground = &ground_, .throughDoors = false, .roamFree = true, .speedFactor = m.speed,
                    .side = &side});
    if (!pushed && !striking && m.state.onGround && std::abs(m.state.velForward) < 0.05f) turn(); // wall: stopped it
    m.moving = std::abs(m.state.velForward) > 0.2f;
}

// Is a player in front of it within reach, at the height of its body? Then it turns to that one and fixes the
// direction of the blow (patrolDir, strikeYaw: +pi/2 to the right, -pi/2 to the left in the side view)
bool Server::sideStrikeStart(Monster& m) const {
    const MonsterDef& def = defOf(m);
    const Vec3& mf = m.state.feet;
    for (size_t id = 0; id < clients_.size(); ++id) {
        const Client& c = clients_[id];
        const SideRules* side = sideOf(c);
        if (!c.active || !c.life.alive() || !side) continue;
        const float dx = c.state.feet.x - mf.x;
        const float tall = sideBodyHeight(c.state, *side);
        if (std::abs(dx) > def.reach || c.state.feet.y > mf.y + def.height || c.state.feet.y + tall < mf.y ||
            sideBlowBlocked(m, c, tall))
            continue;
        m.patrolDir = dx >= 0 ? 1.0f : -1.0f;
        m.strikeYaw = m.patrolDir * kPi * 0.5f;
        m.strikePlayer = (int)id;
        return true;
    }
    return false;
}

// End of the wind-up: every player still in front within reach (not behind it) and at the height of its body is hit;
// one that jumped over it or stepped back is missed
void Server::sideStrikeLand(Monster& m, double now) {
    m.strikeIn = -1;
    m.missed = true;
    const MonsterDef& def = defOf(m);
    const Vec3& mf = m.state.feet;
    for (size_t id = 0; id < clients_.size(); ++id) {
        Client& c = clients_[id];
        const SideRules* side = sideOf(c);
        if (!c.active || !c.life.alive() || !side) continue;
        const float ahead = (c.state.feet.x - mf.x) * m.patrolDir; // m in the direction of the blow
        const float tall = sideBodyHeight(c.state, *side);
        if (ahead < -kPlayerRadius || ahead > def.reach + 0.3f || c.state.feet.y > mf.y + def.height ||
            c.state.feet.y + tall < mf.y || sideBlowBlocked(m, c, tall))
            continue;
        m.missed = false;
        if (c.life.vulnerable(now)) sideHitPlayer(c, id, m, now);
    }
}

// Does something solid stand between the enemy and the player - a block, a fixed crate, a wall of the ground of pixels -
// in the middle of the height both bodies share? Then its blow neither starts nor lands (not through walls). Walked in
// steps of a picture pixel (0.125 m) along the few metres of its reach
bool Server::sideBlowBlocked(const Monster& m, const Client& c, float tall) const {
    const MonsterDef& def = defOf(m);
    const Vec3& mf = m.state.feet;
    const float low = std::max(mf.y, c.state.feet.y), high = std::min(mf.y + def.height, c.state.feet.y + tall);
    const float y = (low + high) * 0.5f, laneZ = sideRules() ? sideRules()->laneZ : 0.0f;
    const float from = std::min(mf.x, c.state.feet.x), to = std::max(mf.x, c.state.feet.x);
    for (float x = from; x <= to; x += 0.125f) {
        if (!ground_.empty() && ground_.solidAt(x, y)) return true;
        for (const BoxCollider& box : boxes_)
            if (!box.door && x >= box.minX && x <= box.maxX && laneZ >= box.minZ && laneZ <= box.maxZ && y >= box.bottom &&
                y <= box.top)
                return true;
    }
    return false;
}

// An enemy hurts a player in the side view (a touch or its blow): thrown back away from it, then briefly protected
void Server::sideHitPlayer(Client& c, size_t id, const Monster& m, double now) {
    const MonsterDef& def = defOf(m);
    const float facing = c.state.yaw >= 0 ? 1.0f : -1.0f;
    const float away = c.state.feet.x >= m.state.feet.x ? 1.0f : -1.0f;
    c.state.velForward = away * 6.0f * facing; // knockback away from the enemy (velForward counts in the view direction)
    c.state.velY = 7.0f;
    c.state.onGround = false;
    c.state.sideFlags &= (uint8_t)~kSideRising;
    if (applyHit(c.life, m.damage, kMonsterAttacker, now, vitalsOf(c).respawnSeconds)) {
        serverLog("{} was defeated by a {}", c.name, def.name);
        firePlayerDefeated(id);
    } else {
        c.life.protectedUntil = now + (sideOf(c) ? sideOf(c)->touchProtect : SideRules{}.touchProtect);
    }
}

// Side view, per tick: what the players touch. The rules themselves (what happens after falling, goal or pickup) are in
// the project's graph – here only the events are reported
// A player is in a volume when the middle of the body is (0.9 m above the feet) – not already with a foot or the head
bool Server::inVolume(const Client& c, const SceneVolume& v) const {
    return v.contains(c.state.feet + Vec3{0, 0.9f, 0});
}

// Damage to a player by the rules (a node, the server API); by: the player who caused it (a shot - the one hit sees
// where it came from, and a defeat counts for them), nullptr = nobody
void Server::hurtPlayer(Client& c, double damage, const Client* by, double now) {
    if (!c.life.alive() || !(damage > 0)) return;
    const uint8_t attacker = by && by != &c ? (uint8_t)(by - clients_.data()) : kNoAttacker;
    if (applyHit(c.life, (int)std::min(damage, 100000.0), attacker, now, vitalsOf(c).respawnSeconds)) {
        firePlayerDefeated((size_t)(&c - clients_.data()));
    }
}

void Server::firePlayerDefeated(size_t id) {
    const uint8_t by = id < clients_.size() ? clients_[id].life.lastAttacker : kNoAttacker;
    const bool player = by < clients_.size() && by != id && clients_[by].active;
    fireLogic(LogicEvent::PlayerDefeated, {(double)id, player ? (double)by : -1.0, player ? 1.0 : 0.0});
}

// A map without a ground: whoever falls below it has fallen off (once per life) and is defeated - there is nothing
// down there to stand on. What follows (back after a while, a point less) is up to the rules: "Player fell off",
// "Player was defeated"
void Server::updateFalls(double now) {
    for (size_t id = 0; id < clients_.size(); ++id) {
        Client& c = clients_[id];
        if (!c.active || !c.life.alive() || c.state.feet.y >= fallDepth_) continue;
        fireLogic(LogicEvent::PlayerFell, {(double)id});
        c.life.protectedUntil = 0; // (no attack: the protection after a revival does not hold it off)
        if (applyHit(c.life, 100000, kNoAttacker, now, vitalsOf(c).respawnSeconds)) {
            firePlayerDefeated(id);
            serverLog("{} has fallen off the map", c.name);
        }
    }
}

// Volumes of the map: reports to the logic who walked in or out since the last tick. A few box tests per player –
// what follows from it (hurt, defeat, put back, count) is up to the graph of the project
void Server::updateVolumes() {
    // The logic knows a volume by the number of its name among the texts of the program; a name no node mentions
    // only matches rules for "any volume" (-2 equals no text)
    auto textOf = [&](const SceneVolume& v) {
        const std::vector<std::string>& texts = logicTexts_;
        const auto it = std::find(texts.begin(), texts.end(), v.name);
        return it == texts.end() ? -2.0 : (double)(it - texts.begin());
    };
    for (size_t id = 0; id < clients_.size(); ++id) {
        Client& c = clients_[id];
        if (!c.active) continue;
        if (!c.life.alive()) { // defeated: in no volume; walking in again after the return counts anew
            c.inVolumes = 0;
            continue;
        }
        uint64_t inside = 0;
        for (size_t v = 0; v < volumes_.size(); ++v)
            if (inVolume(c, volumes_[v])) inside |= 1ull << v;
        const uint64_t entered = inside & ~c.inVolumes, left = c.inVolumes & ~inside;
        c.inVolumes = inside;
        for (size_t v = 0; v < volumes_.size() && (entered | left) != 0; ++v) {
            if (entered & (1ull << v)) fireLogic(LogicEvent::VolumeEntered, {(double)id, textOf(volumes_[v])});
            if (left & (1ull << v)) fireLogic(LogicEvent::VolumeLeft, {(double)id, textOf(volumes_[v])});
        }
    }
}

// Pickups of the map (scene/Scene.h ScenePickup), for every kind of movement: whoever touches one takes it – it is
// gone for a while – and the rules hear "Player picks something up" with its kind. What it gives is up to them
void Server::updatePickups(double now) {
    for (size_t i = 0; i < pickups_.size(); ++i) // pickup comes back
        if (pickupBackAt_[i] != 0 && now >= pickupBackAt_[i]) {
            pickupBackAt_[i] = 0;
            match_.pickupsTaken &= ~(1u << i);
            matchDirty_ = true;
        }
    for (size_t id = 0; id < clients_.size(); ++id) {
        const Client& c = clients_[id];
        if (!c.active || !c.life.alive()) continue;
        const CharacterStyle& style = styles_.character(c.character);
        const DriveRules* driving = style.driveRules();
        const DriveRules  vehicle = driving ? vehicleRules(*driving, c.state.figure) : DriveRules{};
        const DriveRules* drive = driving ? &vehicle : nullptr;
        const bool  side = style.movement == Movement::Side; // (in its plane: only along it counts)
        const Vec3& feet = c.state.feet;
        const SideRules* own = side ? sideOf(c) : nullptr;
        const float tall = own ? sideBodyHeight(c.state, *own) : kFigureHeight; // m (lower while it crouches)
        const VehicleOutline body = drive ? vehicleOutline(feet, c.state.yaw, drive->bodyRadius, drive->bodyLength) : VehicleOutline{};
        for (size_t p = 0; p < pickups_.size(); ++p) {
            const Vec3& at = pickups_[p].position;
            if (pickupBackAt_[p] != 0 || feet.y > at.y + 2.0f || feet.y + tall < at.y) continue;
            const float dx = feet.x - at.x, dz = side ? 0.0f : feet.z - at.z;
            // (a vehicle takes it with any part of its body)
            if (drive ? outlineDistance(body, at.x, at.z) > kPickupReach : dx * dx + dz * dz > kPickupReach * kPickupReach) continue;
            pickupBackAt_[p] = now + std::max(pickups_[p].kind == 1 ? style.vitals.boxSeconds : style.vitals.springSeconds, kTickDt);
            match_.pickupsTaken |= 1u << p;
            matchDirty_ = true;
            fireLogic(LogicEvent::PickedUp, {(double)id, (double)pickups_[p].kind});
        }
    }
}

// Powers (PlayerState::powers, rules/SideScroller.h): each one runs out on its own
void Server::givePower(Client& c, int power, double seconds, double now) {
    if (power < 1 || power > kPowerCount) return;
    c.state.powers |= (uint8_t)(1u << (power - 1));
    c.powerUntil[power - 1] = seconds > 0 ? now + seconds : 0.0;
}

void Server::takePower(Client& c, int power) {
    for (int i = 0; i < kPowerCount; ++i) {
        if (power != 0 && power != i + 1) continue;
        c.state.powers &= (uint8_t)~(1u << i);
        c.powerUntil[i] = 0;
    }
    if (power == 0) c.state.powers = 0;
}

void Server::updatePowers(double now) {
    for (Client& c : clients_) {
        if (!c.active || c.state.powers == 0) continue;
        for (int i = 0; i < kPowerCount; ++i)
            if (c.powerUntil[i] > 0 && now >= c.powerUntil[i]) takePower(c, i + 1);
    }
}

// Runs while any character of the match plays jump and run; each player by their own character
void Server::updateSideGame(double now) {
    for (size_t id = 0; id < clients_.size(); ++id) {
        Client& c = clients_[id];
        if (!c.active) continue;
        const SideRules* own = sideOf(c);
        if (!c.life.alive() || !own) { // (a new life may fall again: back below the abyss, it is told once more)
            c.fell = false;
            continue;
        }
        const SideRules& side = *own;
        const Vec3& feet = c.state.feet;
        // Fall: report once, only again after leaving (the goal of a level is a volume of its map)
        const bool fell = feet.y < side.abyss;
        if (fell && !c.fell) fireLogic(LogicEvent::PlayerFell, {(double)id});
        c.fell = fell;
        // (where the feet were at the last check: up to a step of a fall above - a teleport is no fall)
        const float before = std::clamp(c.sideFeetY, feet.y, feet.y + 2.0f);
        c.sideFeetY = feet.y;
        // Touching enemies: from above you defeat them and bounce off, otherwise they hit
        const float tall = sideBodyHeight(c.state, side); // m (lower while it crouches: it ducks under what is above)
        for (Monster& m : monsters_) {
            if (!m.life.alive()) continue;
            const MonsterDef& def = defOf(m);
            const Vec3& mf = m.state.feet;
            if (std::abs(feet.x - mf.x) > kPlayerRadius + def.radius || feet.y > mf.y + def.height || feet.y + tall < mf.y)
                continue;
            // (from above: falling - or it came down since the last check and has just landed -, and the feet were
            // above its lower half at the last check: a fast fall that crossed its top between two checks counts too)
            const bool falling = c.state.velY < -0.5f || before > feet.y + 0.05f;
            if (side.stomp > 0 && falling && std::max(feet.y, before) > mf.y + def.height * 0.45f) {
                defeatMonster(m, now);
                c.state.velY = side.jumpSpeed() * side.stompBounce; // key held: high up, otherwise sideStep cuts it
                c.state.onGround = false;
                c.state.sideFlags = (uint8_t)((c.state.sideFlags | kSideRising) & ~kSideAirJumped);
                serverLog("{} jumped on a {}", c.name, def.name);
                fireEnemyLogic(LogicEvent::EnemyDefeated, m, {(double)m.id, (double)id, (double)m.kind});
            } else if (c.life.vulnerable(now)) {
                sideHitPlayer(c, id, m, now);
                break;
            }
        }
    }
}

void Server::defeatMonster(Monster& m, double now) {
    m.life.health = 0;
    m.removeAt = now + kCorpseSeconds;
    if (!m.guard) return;
    guardsDefeated_.insert(m.entity); // stays defeated until a new match starts (or the logic places them again)
    matchSave_ = true;
}

int Server::waveMonsters() const {
    return (int)std::ranges::count_if(monsters_, [](const Monster& m) { return m.life.alive() && !m.guard; });
}

int Server::guardCount() const {
    return (int)std::ranges::count_if(monsters_, [](const Monster& m) { return m.life.alive() && m.guard; });
}

void Server::handleHitMonster(Client& client, int id, double now) {
    if (client.life.health <= 0 || match_.phase == PhaseKind::Won || match_.phase == PhaseKind::Lost) return;
    auto it = std::ranges::find_if(monsters_, [&](const Monster& m) { return m.id == id; });
    if (it == monsters_.end() || !it->life.alive()) return;
    Monster& m = *it;
    if (!inAttackRange(client.state.feet, m.state.feet, kHitTolerance + defOf(m).radius, vitalsOf(client).blowReach)) return;
    if (attackBlocked(boxes_, client.state.feet, m.state.feet)) return; // not through walls
    if (client.swingCredit < 1.0f) return;
    client.swingCredit -= 1.0f;
    ++client.chops; // animation for the others
    const int damage = attackDamage(client.inventory.equipment(), vitalsOf(client)); // (no armor: 0)
    if (damage <= 0) return; // nothing in the hand, and this character has no blow without a weapon
    m.knock = knockbackFrom(client.state.feet, m.state.feet, vitalsOf(client).knockback);
    // Reward and everything else is handled by the graph (events "Enemy is hit", "Enemy was defeated")
    if (damageMonster(m, damage, (int)(&client - clients_.data()), now)) serverLog("{} defeated a {}", client.name, defOf(m).name);
    runLogic(now);
}

// Side view: a blow ahead (key "attack"; SideRules::attackDamage of the player's character). It hits every enemy in
// front of the figure within reach whose body overlaps its own in height - not while it crouches. The others see the
// blow by the counter of blows (chops)
void Server::handleSideSwing(Client& client, double now) {
    const SideRules* side = sideOf(client);
    const bool crouched = (client.state.sideFlags & kSideCrouched) != 0;
    if (!side || !side->canStrike(crouched, !ground_.empty()) || !client.life.alive()) return;
    if (match_.phase == PhaseKind::Won || match_.phase == PhaseKind::Lost) return;
    if (now < client.sideSwingReady) return;
    client.sideSwingReady = now + side->attackSeconds - 0.05; // (a little slack: the client's clock runs a bit apart)
    ++client.chops; // animation for the others
    const int   id = (int)(&client - clients_.data());
    const Vec3& feet = client.state.feet;
    const float facing = client.state.yaw >= 0 ? 1.0f : -1.0f, tall = sideBodyHeight(client.state, *side);
    // Digging into a ground of pixels: standing a passage ahead the figure walks through at once, crouching a shaft
    // below the feet (SideRules::digStroke; stone of 2 hits is only cracked by the first blow)
    if (side->attackDig > 0 && !ground_.empty()) {
        const SideRules::DigStroke d = side->digStroke(feet, facing, tall, crouched);
        digGround(d.x0, d.y0, d.x1, d.y1, std::min(d.radius, 8.0f));
    }
    if (crouched || side->attackDamage <= 0) return; // (a blow that only digs, or one below the feet: no enemy)
    for (Monster& m : monsters_) {
        if (!m.life.alive()) continue;
        const MonsterDef& def = defOf(m);
        const Vec3& mf = m.state.feet;
        const float ahead = (mf.x - feet.x) * facing; // m in front of the figure (a little behind it counts too)
        if (ahead < -def.radius * 0.5f || ahead > side->attackReach + def.radius) continue;
        if (mf.y > feet.y + tall || mf.y + def.height < feet.y) continue;
        if (damageMonster(m, (int)std::lround(side->attackDamage), id, now))
            serverLog("{} defeated a {}", client.name, def.name);
        if (side->attackPush > 0) { // (also the one it defeated: the hit reads as one)
            // Pushed away from the figure: the speed the braking of the movement (groundBrake, the enemies' rules)
            // stops after attackPush m - fast at first, then slower (pixel-attacks: a push strong at first, fading).
            // velForward counts in its own view direction
            const float brake = sideRules() ? sideRules()->groundBrake : side->groundBrake;
            const float speed = std::sqrt(2.0f * brake * side->attackPush);
            m.state.velForward = speed * facing * (m.state.yaw >= 0 ? 1.0f : -1.0f);
            m.pushedUntil = now + 0.3; // (as long as its state "hurt" of the built-in slime)
        }
    }
    runLogic(now);
}

int Server::carveGround(float x, float y, float radius) {
    // Scripted blasts can span the whole map. Keep the smaller limit for melee strokes.
    const float span = std::hypot(ground_.right() - ground_.left, ground_.top() - ground_.bottom);
    return digGround(x, y, x, y, std::min(radius, std::max(8.0f, span)));
}

PixelGround::Loosened Server::loosenGround(float depth, float area) {
    const PixelGround::Loosened out = ground_.loosen(depth, area, groundAnchors_, &groundChanged_);
    groundAnchors_.clear();
    if (out.pieces > 0 || out.pixels > 0) groundSave_ = true;
    return out;
}

PixelGround::Moved Server::moveGroundPiece(double piece, double dx, double dy) {
    if (!(piece >= 1 && piece <= PixelGround::kMaxPieces)) return {};
    const PixelGround::Moved moved = ground_.movePiece((int)piece, (float)dx, (float)dy);
    if (moved.x != 0 || moved.y != 0) groundSave_ = true;
    return moved;
}

bool Server::endGroundPiece(double piece, bool keep) {
    if (!(piece >= 1 && piece <= PixelGround::kMaxPieces) || !ground_.endPiece((int)piece, keep, &groundChanged_)) return false;
    return groundSave_ = true;
}

int Server::digGround(float x0, float y0, float x1, float y1, float radius) {
    const PixelGround::Dug dug = ground_.dig(x0, y0, x1, y1, radius, &groundChanged_);
    if (dug.gone > 0 || dug.cracked > 0) groundSave_ = true;
    return dug.gone;
}

// What was dug goes to all players at the end of the tick it happened in (only the chunks that changed: 64 x 64
// pixels, the rows of each that have a hole); every 2 s the revisions of all chunks, so a client that missed a packet
// or joined later asks for what it lacks (GroundRequestMsg) - about 0.6 KB per s and player for a map of 1024 chunks
void Server::sendGround() {
    if (ground_.empty()) return;
    for (const GroundPiecesMsg& m : pieceSender_.update(ground_, groundState_, tick_)) sendToAll(m); // (first: the chunks wait for them)
    if (!groundChanged_.empty()) {
        sendGroundChunks(groundChanged_, nullptr);
        groundChanged_.clear();
        if (!groundCheckAt_) groundCheckAt_ = tick_ + kTickRate / 4; // (a lost chunk is not missing for long)
    }
    const bool check = groundCheckAt_ && (int32_t)(tick_ - groundCheckAt_) >= 0;
    if (check) groundCheckAt_ = 0;
    if (check || tick_ % (2 * kTickRate) == 41 || sentPrints_ != ground_.prints() || sentGroundState_ != groundState_) {
        sentPrints_ = ground_.prints();
        sentGroundState_ = groundState_;
        sendGroundRevisions(nullptr);
    }
}

void Server::sendGroundRevisions(const Client* to) {
    GroundMsg msg;
    GroundPieceSender::note(ground_, msg);
    msg.prints = ground_.prints();
    msg.count = (uint16_t)ground_.chunkCount();
    msg.height = (uint16_t)ground_.height();
    msg.state = groundState_;
    msg.skinned = ground_.skinned();
    const int count = ground_.chunkCount() * (msg.skinned ? 2 : 1);
    for (int first = 0; first < count; first += kGroundRevisionsPerMsg) {
        msg.first = (uint16_t)first;
        msg.revisions.clear();
        for (int c = first; c < std::min(count, first + kGroundRevisionsPerMsg); ++c)
            msg.revisions.push_back(ground_.revision(c));
        if (to) send(*to, msg);
        else sendToAll(msg);
    }
}

void Server::sendGroundChunks(std::span<const int> chunks, const Client* to) {
    GroundMsg msg;
    GroundPieceSender::note(ground_, msg);
    msg.count = (uint16_t)ground_.chunkCount();
    msg.height = (uint16_t)ground_.height();
    msg.state = groundState_;
    msg.skinned = ground_.skinned();
    size_t bytes = 0;
    auto flush = [&] {
        if (msg.chunks.empty()) return;
        if (to) send(*to, msg);
        else sendToAll(msg);
        msg.chunks.clear();
        bytes = 0;
    };
    for (int index : chunks) {
        if (index < 0 || index >= 2 * ground_.chunkCount()) continue;
        GroundMsg::Chunk c{.index = (uint16_t)index, .revision = ground_.revision(index)};
        if (index >= ground_.chunkCount()) c.skins = ground_.packSkins(index - ground_.chunkCount());
        else {
            const std::span<const uint64_t> bits = ground_.chunkBits(index), cracks = ground_.chunkCracks(index);
            std::copy(bits.begin(), bits.end(), c.rows.begin());
            std::copy(cracks.begin(), cracks.end(), c.cracks.begin());
        }
        const size_t size = groundChunkBytes(c, msg.count);
        if (bytes + size > (size_t)kGroundChunkBytes) flush();
        msg.chunks.push_back(std::move(c));
        bytes += size;
    }
    flush();
}

bool Server::nearBox(const Vec3& p, float distance) const {
    for (const BoxCollider& box : boxes_) {
        const float cx = std::clamp(p.x, box.minX, box.maxX), cz = std::clamp(p.z, box.minZ, box.maxZ);
        if (std::hypot(p.x - cx, p.z - cz) < distance) return true;
    }
    return false;
}

// On open terrain: vary the direction to the next cell a bit so the group walks wide instead of in single file.
// Neighbors closer than kSpreadRadius push away (the closer, the stronger, as in swarms), plus everyone slowly sways a
// few degrees back and forth (own rhythm from the ID – stays bounded, does not drift)
Vec3 Server::spreadOut(const Monster& m, const Vec3& next, double now) const {
    constexpr float kSpreadRadius = 3.5f; // m
    Vec3 dir{next.x - m.state.feet.x, 0, next.z - m.state.feet.z};
    const float len = length(dir);
    if (len < 1e-3f) return next;
    dir = dir * (1.0f / len);
    Vec3 away{};
    for (const Monster& o : monsters_) {
        if (&o == &m || !o.life.alive()) continue;
        const Vec3 d{m.state.feet.x - o.state.feet.x, 0, m.state.feet.z - o.state.feet.z};
        const float dist = length(d);
        if (dist >= kSpreadRadius) continue;
        // exactly on top of each other: aside by the ID
        const Vec3 unit = dist > 1e-3f ? d * (1.0f / dist) : Vec3{m.id < o.id ? 1.0f : -1.0f, 0, 0};
        away = away + unit * (1.0f - dist / kSpreadRadius);
    }
    const Vec3 side{-dir.z, 0, dir.x};
    const float sway = 0.25f * std::sin((float)now * 0.35f + (float)m.id * 1.7f);
    Vec3 want = dir + away * 1.2f + side * sway;
    // never back: at most across the path (otherwise the rear ones jam)
    const float ahead = want.x * dir.x + want.z * dir.z;
    if (ahead < 0.2f) want = want + dir * (0.2f - ahead);
    const float wl = length(want);
    return m.state.feet + want * (3.0f / std::max(wl, 1e-3f));
}

void Server::updateMonsters(double now) {
    // Reinforcements of the waves
    int alive = (int)std::ranges::count_if(monsters_, [](const Monster& m) { return m.life.alive(); });
    for (Wave& wave : waves_) {
        if (now < wave.nextAt || alive >= kMaxMonsters) continue;
        spawnMonster(wave, now);
        --wave.toSpawn;
        wave.nextAt = now + wave.values.interval;
        ++alive;
    }
    std::erase_if(waves_, [](const Wave& w) { return w.toSpawn <= 0; });

    std::vector<Vec3> others, crowd;
    int busy = 0; // enemies that do something in this tick (all except resting guards)
    for (Monster& m : monsters_) {
        if (!m.life.alive() && !(sideRules() && now < m.pushedUntil)) continue; // (side view: the blow's push ends)
        if (sideRules()) { // side view: all patrol
            updateSideMonster(m, now);
            ++busy;
            continue;
        }
        const MonsterDef& def = defOf(m);
        // An order of the logic (ServerRunes.cpp) replaces the usual behavior. Without one every enemy guards the
        // place it appeared at (m.home; a guard of the map: its spot). The order to attack a structure ends when the
        // structure is gone – from then on it guards where it stands
        const Structure* goal = m.order == Monster::Order::Attack ? structureById(m.orderStructure) : nullptr;
        if (m.order == Monster::Order::Attack && !goal) {
            m.order = Monster::Order::None;
            if (!m.guard) m.home = m.state.feet, m.homeYaw = m.state.yaw;
        }
        const Monster::Order order = m.order;
        const bool guard = order == Monster::Order::None;
        const bool placeOrder = order == Monster::Order::GoTo || order == Monster::Order::Hold || order == Monster::Order::Flee;
        // Targets: players nearby (a threat), otherwise the structure of its order. Guards: only whoever stays within
        // the radius of their spot; whoever just hit them is noticed and chased twice as far
        const float keen = guard && now - m.life.lastHurtAt < 5.0 ? 2.0f : 1.0f;
        std::vector<NpcTarget> enemies;
        for (size_t i = 0; i < clients_.size(); ++i) {
            const Client& c = clients_[i];
            if (!c.active || !c.life.vulnerable(now)) continue;
            if (length(Vec3{c.state.feet.x - m.state.feet.x, 0, c.state.feet.z - m.state.feet.z}) >= def.aggroRange * keen)
                continue;
            if (guard && std::hypot(c.state.feet.x - m.home.x, c.state.feet.z - m.home.z) > kGuardLeash * keen) continue;
            enemies.push_back({(uint8_t)i, c.state.feet});
        }
        // What the behavior of the project hears: who it notices, and a regular moment to decide
        if (const bool sees = !enemies.empty(); sees != m.sees) {
            m.sees = sees;
            if (sees) fireEnemyLogic(LogicEvent::EnemySeesPlayer, m, {(double)m.id, (double)enemies.front().id, (double)m.kind});
            else fireEnemyLogic(LogicEvent::EnemyLosesPlayer, m, {(double)m.id, (double)m.kind});
        }
        if (wantsThink_ && (m.thinkIn -= kTickDt) <= 0) {
            m.thinkIn = 0.5f;
            fireEnemyLogic(LogicEvent::EnemyThinks, m, {(double)m.id, (double)m.kind});
        }
        // The order decides whom it fights: its prey however far away; on the way to a place only who is within reach
        if (order == Monster::Order::Pursue) {
            const Client* prey = m.orderPlayer >= 0 && (size_t)m.orderPlayer < clients_.size() ? &clients_[(size_t)m.orderPlayer] : nullptr;
            enemies.clear();
            if (!prey || !prey->active || !prey->life.alive()) m.order = Monster::Order::None; // gone: as usual again
            else if (prey->life.vulnerable(now)) enemies.push_back({(uint8_t)m.orderPlayer, prey->state.feet});
        } else if (order == Monster::Order::Flee) {
            enemies.clear();
        } else if (placeOrder) {
            std::erase_if(enemies, [&](const NpcTarget& e) {
                return std::hypot(e.feet.x - m.state.feet.x, e.feet.z - m.state.feet.z) > def.reach + 1.0f;
            });
        }
        const float toHome = guard ? std::hypot(m.home.x - m.state.feet.x, m.home.z - m.state.feet.z) : 0.0f;
        if (guard && enemies.empty() && m.strikeIn < 0 && toHome < 0.6f && length(m.knock) < 0.1f) {
            restGuard(m);
            continue;
        }
        ++busy;
        // Without players nearby: follow the flow field (around the buildings or through the weakest spot). A
        // structure that blocks the next step is attacked; likewise by whoever is stuck too long
        NpcAction action;
        uint16_t pieceTarget = 0;
        const Vec3 target = goal ? goal->position : m.state.feet; // (the structure it attacks)
        const float toTarget = length(Vec3{target.x - m.state.feet.x, 0, target.z - m.state.feet.z});
        const bool atTarget = goal && toTarget <= defOf(*goal).radius + def.reach + 0.9f;
        const FlowField* flow = goal ? &flowTo(*goal) : nullptr;
        uint16_t blocker = 0;
        if (placeOrder && enemies.empty()) {
            // To the place of the order (fleeing: away from it), then stay there
            Vec3 target = m.orderPlace;
            bool there = false;
            if (order == Monster::Order::Flee) {
                Vec3 away{m.state.feet.x - m.orderPlace.x, 0, m.state.feet.z - m.orderPlace.z};
                const float distance = length(away);
                there = distance >= m.orderDistance;
                if (distance < 0.01f) away = {1, 0, 0};
                target = m.state.feet + away * (8.0f / std::max(distance, 0.01f));
            } else {
                there = std::hypot(target.x - m.state.feet.x, target.z - m.state.feet.z) < 0.7f;
            }
            if (there) {
                action = thinkNpc(m.brain, m.state, m.state.feet, {}, def.swingSeconds, false); // stands
                if (!m.orderDone && order != Monster::Order::Hold) {
                    m.orderDone = true;
                    fireEnemyLogic(LogicEvent::EnemyArrived, m, {(double)m.id, (double)m.kind});
                }
            } else {
                float unused = 0;
                action = steerNpc(m.brain, m.state, target, unused);
            }
            m.stuckFor = 0; // (an order to a place does not tear down buildings in the way)
            m.progressRef = 1e9f;
        } else if (!enemies.empty() || atTarget) {
            action = thinkNpc(m.brain, m.state, target, enemies, def.swingSeconds, false);
        } else if (guard) { // nobody left: straight back to their spot
            float unused = 0;
            action = steerNpc(m.brain, m.state, m.home, unused);
        } else if (!flow) { // (pursuing someone who cannot be hit right now, and nowhere to march to: wait)
            action = thinkNpc(m.brain, m.state, m.state.feet, {}, def.swingSeconds, false);
        } else {
            Vec3 next;
            flow->steer(m.state.feet, next, blocker);
            if (blocker == 0 && !nearBox(m.state.feet, 3.0f)) next = spreadOut(m, next, now);
            float unused = 0; // being stuck counts the same for all enemies below
            action = steerNpc(m.brain, m.state, next, unused);
        }
        // Structure in the way (or stuck – also when chasing a player: the next one within reach) and close enough:
        // stop, strike
        if (blocker != 0 || m.stuckFor > 4.0f)
            for (const BoxCollider& box : boxes_) {
                if (box.structure == 0 || (box.structure != blocker && m.stuckFor <= 4.0f)) continue;
                const float cx = std::clamp(m.state.feet.x, box.minX, box.maxX);
                const float cz = std::clamp(m.state.feet.z, box.minZ, box.maxZ);
                if (std::hypot(m.state.feet.x - cx, m.state.feet.z - cz) > def.reach - 0.3f) continue;
                pieceTarget = box.structure;
                action.command.buttons &= (uint8_t)~kButtonForward;
                action.attackTarget = -1;
                action.command.yaw = std::atan2(cx - m.state.feet.x, -(cz - m.state.feet.z));
                break;
            }
        action.command.buttons &= (uint8_t)~kButtonSprint; // these only walk (you can run away from them)
        if (m.strikeIn >= 0) { // stop during the blow, the direction is fixed (so you can dodge)
            action.command.buttons = 0;
            action.command.yaw = m.strikeYaw;
            action.attackTarget = -1;
            pieceTarget = 0;
        }

        // Other figures as obstacles: players as between players, the other enemies with their wide body (otherwise the
        // models stand inside each other); enemies may come in from outside
        others.clear();
        crowd.clear();
        for (const Client& c : clients_)
            if (c.active && c.life.alive()) others.push_back(c.state.feet);
        for (const Monster& o : monsters_)
            if (&o != &m && o.life.alive()) crowd.push_back(o.state.feet);
        applyKnockback(m.state.feet, m.knock, kTickDt);
        const Vec3 before = m.state.feet;
        simulatePlayer(m.state, action.command, world_, Race::None,
                       {.players = others, .crowd = crowd, .crowdDistance = 2.0f * def.radius + kMonsterGap,
                        .logs = logs_, .boxes = boxes_, .felled = felling_.felledFlags(), .throughDoors = false, .roamFree = true,
                        .speedFactor = m.speed * m.speedFactor});
        const float moved = length(Vec3{m.state.feet.x - before.x, 0, m.state.feet.z - before.z});
        m.moving = moved > 0.3f * kTickDt;
        // Progress towards the target: for a player the distance, otherwise the path cost in the flow field (detours
        // around buildings count as progress). If that does not drop by at least 0.5 for 4 s, it is stuck (sliding
        // along a wall thus does not count) – then it attacks the next building piece above
        float progress = guard || !flow ? 1e9f : flow->cost(m.state.feet);
        if (!enemies.empty() || progress >= 1e8f) {
            progress = 1e9f;
            for (const NpcTarget& e : enemies)
                progress = std::min(progress, length(Vec3{e.feet.x - m.state.feet.x, 0, e.feet.z - m.state.feet.z}));
            if (enemies.empty()) progress = guard ? toHome : toTarget;
        }
        if (placeOrder) {
            m.stuckFor = 0;
        } else if (atTarget || progress < m.progressRef - 0.5f) {
            m.progressRef = progress;
            if (pieceTarget == 0) m.stuckFor = 0;
        } else {
            m.stuckFor += kTickDt;
        }
        if (progress > m.progressRef) m.progressRef = std::max(m.progressRef, progress - 0.5f); // target changed

        // Start the blow: wind up (the clients show it via swings), the hit only lands after kMonsterStrikeAt
        auto beginStrike = [&](int player, uint16_t piece, uint16_t structure) {
            m.strikeIn = kMonsterStrikeAt;
            m.strikeYaw = action.command.yaw;
            m.strikePlayer = player;
            m.strikeBlocker = piece;
            m.strikeStructure = structure;
            m.missed = false;
            m.brain.swingCooldown = def.swingSeconds;
            ++m.swings;
        };
        if (m.strikeIn >= 0) {
            m.strikeIn -= kTickDt;
            if (m.strikeIn < 0) finishStrike(m, now);
        } else if (action.attackTarget >= 0) {
            beginStrike(action.attackTarget, 0, 0);
        } else if (pieceTarget != 0 && m.brain.swingCooldown <= 0) {
            beginStrike(-1, pieceTarget, 0);
        } else if (enemies.empty() && atTarget && goal->maxHealth > 0 && m.brain.swingCooldown <= 0) {
            beginStrike(-1, 0, goal->id); // (one that cannot be hurt: they only gather at it)
        }
    }
    // Defeated ones disappear after the death animation
    std::erase_if(monsters_, [&](const Monster& m) { return !m.life.alive() && now >= m.removeAt; });
    // If all rest (only guards at their spot, nobody lies defeated), a rare state update is enough for the clients
    monstersQuiet_ = busy == 0 && std::ranges::all_of(monsters_, [](const Monster& m) { return m.life.alive(); });
    const int left = waveMonsters() + enemiesToCome(); // guards do not count towards the wave
    if (left != match_.enemiesLeft) {
        match_.enemiesLeft = (uint8_t)std::min(left, 255);
        matchDirty_ = true;
    }
}

// End of the wind-up: the hand is in front. A player is only hit if they still stand within reach and in the direction
// of the blow (stepping back or jumping aside dodges); structures do not move
void Server::finishStrike(Monster& m, double now) {
    m.strikeIn = -1;
    const MonsterDef& def = defOf(m);
    if (m.strikePlayer >= 0) {
        m.missed = true; // until a hit is certain
        Client& target = clients_[(size_t)m.strikePlayer];
        const Vec3 d{target.state.feet.x - m.state.feet.x, 0, target.state.feet.z - m.state.feet.z};
        const float off = std::abs(std::remainder(std::atan2(d.x, -d.z) - m.strikeYaw, 2.0f * kPi));
        const bool aimed = length(d) < 0.5f || off <= kAttackAim;
        if (target.active && target.life.vulnerable(now) && aimed &&
            inAttackRange(m.state.feet, target.state.feet, 0.3f) &&
            !attackBlocked(boxes_, m.state.feet, target.state.feet)) { // not through walls
            m.missed = false;
            const int armor = equipmentStats(target.inventory.equipment()).armor;
            wakeUp(target); // a hit wakes up
            const VitalRules& vitals = vitalsOf(target);
            if (applyHit(target.life, damageAfterArmor(m.damage, armor, vitals), kMonsterAttacker, now,
                         vitals.respawnSeconds)) {
                serverLog("{} was defeated by a {}", target.name, def.name);
                firePlayerDefeated((size_t)m.strikePlayer);
            }
        }
    } else if (m.strikeBlocker != 0) {
        // A structure in its way (wood and stone hold out more than players: one and a half times the damage per blow)
        Structure* s = structureById(m.strikeBlocker);
        if (!s || s->maxHealth == 0 || hitStructure(*s, m.damage + m.damage / 2, m.id)) m.stuckFor = 0;
    } else if (Structure* s = m.strikeStructure != 0 ? structureById(m.strikeStructure) : nullptr) {
        hitStructure(*s, m.structureDamage, m.id);
    }
}

void Server::updateMatch(double now) {
    if (activeCount() == 0) return; // nobody there: the match rests (enemies do not attack while nobody plays)
    // Nothing decides by itself here: the building blocks report what happened, the project's rules follow from it
    // (ServerLogic.cpp). Per tick this costs a few comparisons, logic only runs on an event.
    if (match_.secondsLeft > 0) match_.secondsLeft = std::max(0.0f, match_.secondsLeft - kTickDt);
    if (match_.secondsLeft == 0 && !timeUpFired_) {
        timeUpFired_ = true;
        fireLogic(LogicEvent::PhaseTimeUp, {(double)phaseIndex_});
    }
    if (!timers_.empty()) updateLogicTimers(now);
    if (const bool night = clock_.isNight(); night != wasNight_) {
        wasNight_ = night;
        fireLogic(night ? LogicEvent::NightBegins : LogicEvent::DayBegins);
    }
    runLogic(now);
    updateObjects(now); // what the logic moves: before the players walk in this tick
    if (!projectiles_.empty()) updateProjectiles(now);
    // Enemies of a wave and ones summoned by the AI (chat "/ki") run in every phase
    if (!monsters_.empty() || !waves_.empty()) updateMonsters(now);
    if (botCount() > 0) updateBots(now); // computer players: their step of this tick
    updatePowers(now);
    if (!pickups_.empty()) updatePickups(now);
    if (styles_.anySide()) updateSideGame(now);
    if (!volumes_.empty()) updateVolumes();
    if (fallDepth_ > -1e8f) updateFalls(now);
    if (waveActive_ && waves_.empty() && match_.enemiesLeft == 0) {
        waveActive_ = false;
        fireLogic(LogicEvent::WaveDefeated);
    }
    runLogic(now);
    if (tick_ % kTickRate == 0 && resourceField_.update(now)) resourcesDirty_ = true; // regrowth
    // (no gathering spots, no structure ever: nothing to send - a game of screens has neither; once there was a
    // structure the list goes on being sent, also empty, so a client that missed its end learns it)
    if (!resources_.empty() && (resourcesDirty_ || tick_ % kTickRate == kTickRate / 3)) sendResources(now);
    if (matchDirty_ || tick_ % kMatchInterval == 0) sendMatch();
    if (!structures_.empty()) structuresEver_ = true;
    if (structuresEver_ && (structuresDirty_ || tick_ % (2 * kTickRate) == kTickRate / 4)) sendStructures();
    // Live objects: 20/s while one moves, at once after a change that is none (hidden), otherwise every second
    if (!live_.empty() && ((objectsDirty_ && (!objectsMoving_ || tick_ % 3 == 0)) || tick_ % kTickRate == 11)) sendObjects();
    if (tick_ % kSnapshotInterval == 0 && (!projectiles_.empty() || projectilesShown_ || !shotNotes_.empty() || !endNotes_.empty()))
        sendProjectiles();
    bool noted = false;
    // Values for the screen rune: what changed lately ten times per second and all every 2 s. In between a change goes out
    // at once, up to 30/s and without the rest: what the rules move by the keys of a player follows them closely
    for (Client& c : clients_) {
        const bool due = c.screenDirty || now - shownChangedAt_ < kScreenRepeatSeconds;
        const double since = now - c.screenSentAt;
        const bool regular = (due && since >= 0.1) || since >= 2.0;
        const bool quick = !regular && c.screenDirty && now - std::max(c.screenSentAt, c.screenQuickAt) >= kScreenQuickSeconds;
        if (!c.connected() || !(regular || quick)) continue;
        if (!std::exchange(noted, true)) noteShownValues(now);
        sendScreenValues(c, now, quick);
    }
    // Enemies 20 times per s; if only resting guards stand around, twice per s (30 guards would otherwise be ~8 KB/s
    // per player)
    const int monsterInterval = monstersQuiet_ && !monsters_.empty() ? kTickRate / 2 : kMonsterInterval;
    if (tick_ % monsterInterval == 0 && (!monsters_.empty() || monstersShown_)) sendMonsters();
}

void Server::sendMatch() {
    matchDirty_ = false;
    sendToAll(MatchMsg{match_});
}

void Server::sendMonsters() {
    MonstersMsg msg{.serverTick = tick_};
    for (const Monster& m : monsters_) {
        if (msg.monsters.size() >= (size_t)kMonstersPerMsg) break;
        msg.monsters.push_back({.id = m.id,
                                .kind = m.kind,
                                .feet = m.state.feet,
                                .yaw = m.state.yaw,
                                .health = (uint16_t)std::max(0, m.life.health),
                                .maxHealth = (uint16_t)std::max(1, m.maxHealth),
                                .swings = m.swings,
                                .moving = m.moving,
                                .missed = m.missed});
    }
    monstersShown_ = !msg.monsters.empty();
    sendToAll(msg);
}
