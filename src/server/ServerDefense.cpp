// Building blocks of the defense game mode on the server (docs/CONCEPT.md, rules in rules/Defense.h): voting, enemies
// from the enemy village with AI and combat against players and nexus, beds, building, gathering. Part of the class
// Server (Server.h).
// The flow of the match (phases, rounds, waves, reward, victory and defeat) is determined by the project's graph
// (ServerLogic.cpp): here only the events are reported (fireLogic).
#include "server/Server.h"

#include <algorithm>
#include <cmath>

#include "server/ServerLog.h"

namespace {
constexpr int   kDefenseInterval = 30;  // ticks between two DefenseMsg without a change (2/s)
constexpr float kHitTolerance = 1.5f;   // m more reach than at the client (as with attacks on players)
} // namespace

PlayerState Server::nexusSpawn(const Client* who) {
    // Map with spawn points: at one of them (random, somewhat spread), view as placed
    if (const std::vector<MapPlaces::Spawn>& spawns = world_.places().spawns; !spawns.empty()) {
        // A vehicle: every one at a spawn point of its own, exactly as placed – the spawn points are the start grid,
        // in the order of the players
        if (who && styles_.character(who->character).driveRules()) {
            size_t place = 0;
            for (const Client* c = clients_.data(); c < who; ++c) place += c->active ? 1 : 0;
            const MapPlaces::Spawn& s = spawns[place % spawns.size()];
            return spawnPlayerState(world_, s.x, s.z, s.yaw);
        }
        const MapPlaces::Spawn& s = spawns[std::min((size_t)(rng_.uniform() * (float)spawns.size()), spawns.size() - 1)];
        if (const SideRules* side = who ? sideOf(*who) : sideRules()) { // side view: there, on the block below, view right
            PlayerState state = spawnPlayerState(world_, s.x, side->laneZ, kPi * 0.5f);
            state.feet.y = sideStandHeight(s.x, s.y + 1.0f, side);
            return state;
        }
        const float around = rng_.range(0.0f, 2.0f * kPi), away = rng_.range(0.0f, 1.2f);
        Vec3 p{s.x + std::sin(around) * away, 0, s.z + std::cos(around) * away};
        world_.resolveCollision(p, 0.5f);
        clampToArea(world_.settings(), p.x, p.z);
        return spawnPlayerState(world_, p.x, p.z, s.yaw);
    }
    const float angle = rng_.range(0.0f, 2.0f * kPi), radius = rng_.range(3.0f, 5.0f);
    Vec3 p{defense_.nexusX + std::sin(angle) * radius, 0, defense_.nexusZ - std::cos(angle) * radius};
    world_.resolveCollision(p, 0.5f);
    clampToArea(world_.settings(), p.x, p.z);
    return spawnPlayerState(world_, p.x, p.z, angle); // view away from the nexus, out into the area
}

PlayerState Server::bedSpawn(const Client& client) {
    const auto it = beds_.find(client.key);
    if (it == beds_.end()) return nexusSpawn(&client);
    // Next to the bed (the head end points in the bed's view direction), view like the bed; outside its collision
    const Bed& bed = it->second;
    const float side = kBedHalfWidth + 0.5f;
    Vec3 p{bed.x + std::cos(bed.yaw) * side, 0, bed.z + std::sin(bed.yaw) * side};
    world_.resolveCollision(p, 0.5f);
    clampToArea(world_.settings(), p.x, p.z);
    return spawnPlayerState(world_, p.x, p.z, bed.yaw);
}

std::vector<BedView> Server::bedViews() const {
    std::vector<BedView> views;
    for (const auto& [key, bed] : beds_) {
        BedView v{.owner = 255, .x = bed.x, .z = bed.z, .yaw = bed.yaw};
        for (size_t i = 0; i < clients_.size(); ++i)
            if (clients_[i].connected() && clients_[i].key == key) v.owner = (uint8_t)i;
        views.push_back(v);
    }
    return views;
}

void Server::handlePlaceBed(Client& client, float x, float z, float yaw) {
    if (!has(kFeatureBeds)) return;
    if (defense_.phase == DefensePhase::Won || defense_.phase == DefensePhase::Lost || client.life.health <= 0) return;
    // Only nearby (where you stand right now), not anywhere on the map
    if (std::hypot(x - client.state.feet.x, z - client.state.feet.z) > kBedDistance + 2.0f) return;
    const uint8_t self = (uint8_t)(&client - clients_.data());
    const std::string problem = bedSpotProblem(world_, x, z, nexusRuleX(), nexusRuleZ(), bedViews(), self);
    if (!problem.empty()) return;
    if (!beds_.contains(client.key) && beds_.size() >= (size_t)kMaxBeds) return;
    const bool moved = beds_.contains(client.key);
    wakeUp(client); // if you are lying in it right now, you get up first
    beds_[client.key] = {x, z, yaw};
    bedsChanged();
    defenseDirty_ = true;
    saveDefense();
    serverLog("{} {} a bed at ({:.0f}, {:.0f})", client.name, moved ? "moved" : "set up", x, z);
}

void Server::handleLieDown(Client& client) {
    if (!has(kFeatureBeds) || !client.life.alive() || client.state.lying) return;
    const auto it = beds_.find(client.key);
    if (it == beds_.end()) return;
    const BedView bed{.x = it->second.x, .z = it->second.z, .yaw = bedYawStep(it->second.yaw)};
    // Some slack (delay): the client checks kBedReach exactly
    if (std::hypot(bed.x - client.state.feet.x, bed.z - client.state.feet.z) > kBedReach + 1.0f) return;
    client.state = restingState(world_, bed, client.state);
}

void Server::bedsChanged() {
    bedBoxes_.clear();
    for (const auto& [key, bed] : beds_)
        appendBedColliders(world_, {.x = bed.x, .z = bed.z, .yaw = bedYawStep(bed.yaw)}, bedBoxes_);
}

void Server::wakeUp(Client& client) {
    if (!client.state.lying) return;
    // Out to the right side; only the beds count for this (not obstaclesFor: its buffer may be in use)
    standUpFromBed(client.state, client.state.yaw + kPi * 0.5f, world_, {.furniture = bedBoxes_});
}

void Server::handleMoveNexus(Client& client, float x, float z) {
    if (!has(kFeatureNexus) || !nexusAllowed_ || nexusMoved_ || client.life.health <= 0) return; // the logic allows it (node "Nexus movable")
    if (std::hypot(x - client.state.feet.x, z - client.state.feet.z) > 8.0f) return;
    if (!nexusSpotProblem(world_, x, z, bedViews()).empty()) return;
    defense_.nexusX = x;
    defense_.nexusZ = z;
    nexusMoved_ = true;
    rebuildFlow();
    defense_.nexusMovable = false;
    ++defense_.changes; // message to everyone
    defenseDirty_ = true;
    saveDefense();
    serverLog("{} moved the nexus to ({:.0f}, {:.0f})", client.name, x, z);
}

void Server::handleGather(Client& client, int node, bool mine, double now) {
    if (!has(kFeatureGathering)) return;
    if (node < 0 || (size_t)node >= resources_.size() || client.life.health <= 0) return;
    const ResourceNode& n = resources_[(size_t)node];
    if (needsPickaxe(n.kind) != mine) return;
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
    const int amount = resourceField_.harvest(n, node, mine ? minePower(tool) : 1, now);
    if (amount <= 0) return;
    resourcesDirty_ = true;
    const int added = addItem(client.inventory, resourceItem(n.kind), amount);
    if (added > 0) {
        ++client.inventoryRevision;
        ++client.inventoryGrants;
    }
}

bool Server::nearWorkbench(const Client& client) const {
    for (const Piece& p : pieces_)
        if (p.kind == PieceKind::Workbench) {
            const Vec3 c = pieceCenter(p, world_.terrain());
            if (std::hypot(c.x - client.state.feet.x, c.z - client.state.feet.z) <= kWorkbenchReach) return true;
        }
    return false;
}

void Server::buildingsChanged() {
    mergeBoxes();
    ++buildingsRevision_;
    buildingsDirty_ = true;
    rebuildFlow();
    std::string error;
    if (!store_.saveBuildings(pieces_, error)) serverLog("ERROR saving the building pieces: {}", error);
    buildingsSave_ = false;
}

void Server::rebuildFlow() {
    if (!has(kFeatureNexus)) return; // the field leads to the nexus: without one nobody asks it (updateMonsters)
    const double start = nowSeconds();
    const Vec3 nexus{defense_.nexusX, world_.terrain().heightAt(defense_.nexusX, defense_.nexusZ), defense_.nexusZ};
    flow_.build(world_, pieces_, nexus);
    const double ms = (nowSeconds() - start) * 1000.0;
    if (ms > 5.0) serverLog("Pathfinding: {} cells in {:.1f} ms", flow_.cellCount(), ms);
}

bool Server::hitPiece(uint16_t id, int damage) {
    auto it = std::ranges::find_if(pieces_, [&](const Piece& p) { return p.id == id; });
    if (it == pieces_.end() || pieceDef(it->kind).maxHealth == 0) return false;
    it->health = (uint16_t)std::max(0, (int)it->health - damage);
    if (it->health > 0) { // only the durability: send, save later (collision and paths stay)
        ++buildingsRevision_;
        buildingsDirty_ = true;
        buildingsSave_ = true;
        return false;
    }
    serverLog("The forest creatures destroyed a building piece ({})", pieceDef(it->kind).name);
    pieces_.erase(it);
    buildingsChanged();
    return true;
}

void Server::handleBuild(Client& client, PieceKind kind, int i, int j, int dir) {
    if (!has(kFeatureBuilding)) return;
    if (client.life.health <= 0 || defense_.phase == DefensePhase::Won || defense_.phase == DefensePhase::Lost) return;
    Piece piece;
    piece.kind = kind;
    piece.i = (int16_t)i;
    piece.j = (int16_t)j;
    piece.dir = (uint8_t)(dir & 3);
    piece.health = (uint16_t)pieceDef(kind).maxHealth;
    const Vec3 c = pieceCenter(piece, world_.terrain());
    if (std::hypot(c.x - client.state.feet.x, c.z - client.state.feet.z) > kBuildReach + 1.5f) return;
    std::vector<Vec3> people;
    for (const Client& o : clients_)
        if (o.active && o.life.alive()) people.push_back(o.state.feet);
    for (const Monster& m : monsters_)
        if (m.life.alive()) people.push_back(m.state.feet);
    if (!placementProblem(world_, pieces_, piece, nexusRuleX(), nexusRuleZ(), people).empty()) return;
    // Cost from the bag (all or nothing)
    Inventory paid = client.inventory;
    for (const Ingredient& in : pieceDef(kind).cost)
        if (in.item != 0 && !removeItems(paid, in.item, in.count)) return;
    client.inventory = paid;
    ++client.inventoryRevision;
    ++client.inventoryGrants;
    piece.id = nextPieceId_++;
    if (nextPieceId_ == 0) nextPieceId_ = 1;
    pieces_.push_back(piece);
    buildingsChanged();
}

void Server::handleRemovePiece(Client& client, int id) {
    if (!has(kFeatureBuilding)) return;
    if (client.life.health <= 0 || defense_.phase == DefensePhase::Attack) return; // no tearing down during the attack
    auto it = std::ranges::find_if(pieces_, [&](const Piece& p) { return p.id == id; });
    if (it == pieces_.end()) return;
    const Vec3 c = pieceCenter(*it, world_.terrain());
    if (std::hypot(c.x - client.state.feet.x, c.z - client.state.feet.z) > kBuildReach + 1.5f) return;
    // Half of the cost back (rounded down)
    for (const Ingredient& in : pieceDef(it->kind).cost)
        if (in.item != 0 && addItem(client.inventory, in.item, in.count / 2) > 0) {
            ++client.inventoryRevision;
            ++client.inventoryGrants;
        }
    pieces_.erase(it);
    buildingsChanged();
}

void Server::sendBuildings() {
    buildingsDirty_ = false;
    const size_t parts = std::max<size_t>(1, (pieces_.size() + kPiecesPerMsg - 1) / kPiecesPerMsg);
    for (size_t part = 0; part < parts; ++part) {
        BuildingsMsg msg{.revision = buildingsRevision_, .part = (uint8_t)part, .parts = (uint8_t)parts};
        for (size_t i = part * kPiecesPerMsg; i < std::min(pieces_.size(), (part + 1) * kPiecesPerMsg); ++i)
            msg.pieces.push_back(pieces_[i]);
        sendToAll(msg);
    }
}

void Server::handleCraft(Client& client, int index) {
    const auto list = recipes();
    if (!has(kFeatureCrafting) || index < 0 || (size_t)index >= list.size() || client.life.health <= 0) return;
    const Recipe& recipe = list[(size_t)index];
    if (recipe.workbench && !nearWorkbench(client)) return;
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
    // Split into ranges that each fit into one packet (as with the forest)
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

void Server::loadDefense() {
    loadProject();
    // Blocks and pickups of the map (fixed; the clients read the same from the scene)
    blockBoxes_ = scene_ ? scene_->blocks(world_.terrain(), true) : std::vector<BoxCollider>{};
    loadObjects(); // shapes that stand and the live objects the logic moves (ServerRunes.cpp)
    if (!shapes_.empty()) serverLog("Map: {} shape parts with collision", shapes_.size());
    pickups_ = scene_ ? scene_->pickups(world_.terrain()) : std::vector<ScenePickup>{};
    pickupBackAt_.assign(pickups_.size(), 0.0);
    volumes_ = scene_ ? scene_->volumes(world_.terrain()) : std::vector<SceneVolume>{};
    if (!volumes_.empty()) serverLog("Map: {} volumes for the logic", volumes_.size());
    if (!blockBoxes_.empty() || !pickups_.empty())
        serverLog("Map: {} blocks, {} pickups{}", blockBoxes_.size(), pickups_.size(),
                  sideRules() ? " - play style side view" : "");
    // Gathering spots only where the project has gathering (the clients decide the same way: Game::loadResources)
    resources_.clear();
    if (has(kFeatureGathering))
        resources_ = generateResources(world_, scene_ ? scene_->resources(world_.terrain()) : std::vector<ResourceNode>{});
    resourceField_.reset(resources_.size());
    const double now = nowSeconds();
    for (const ResourceField::Taken& t : store_.loadResources(resources_.size())) resourceField_.restore(t.node, t.regrowIn, now);
    if (has(kFeatureGathering)) serverLog("Match: {} gathering spots", resources_.size());
    pieces_ = store_.loadBuildings();
    const DefenseRecord record = store_.loadDefense();
    if (scene_ && !record.exists && pieces_.empty()) { // new world: what the map prescribes in building pieces
        pieces_ = scene_->pieces(world_.terrain());
        if (pieces_.size() > (size_t)kMaxPieces) pieces_.resize((size_t)kMaxPieces);
        for (size_t i = 0; i < pieces_.size(); ++i) pieces_[i].id = (uint16_t)(i + 1);
        buildingsSave_ = !pieces_.empty();
        if (!pieces_.empty()) serverLog("Defense: {} building pieces from the map", pieces_.size());
    }
    nextPieceId_ = (uint16_t)(pieces_.size() + 1);
    beds_.clear();
    if (has(kFeatureBeds))
        for (const DefenseRecord::Bed& b : record.beds) beds_[b.key] = {b.x, b.z, b.yaw};
    bedsChanged();
    defense_ = DefenseState{};
    defense_.nexusMovable = has(kFeatureNexus);
    const Vec3 nexus = record.hasNexus ? Vec3{record.nexusX, 0, record.nexusZ} : defaultNexus(world_);
    defense_.nexusX = nexus.x;
    defense_.nexusZ = nexus.z;
    nexusMoved_ = record.nexusMoved;
    buildingsChanged(); // needs the nexus (pathfinding)
    if (!pieces_.empty() && !buildingsSave_) serverLog("Defense: {} building pieces loaded", pieces_.size());
    // Guards: enemies the map puts at fixed spots – all except the ones already defeated
    mapGuards_ = scene_ ? scene_->enemies(world_.terrain()) : std::vector<PlacedEnemy>{};
    if (mapGuards_.size() > (size_t)kMaxGuards) {
        serverLog("Defense: the map places {} enemies - the first {} apply", mapGuards_.size(), kMaxGuards);
        mapGuards_.resize((size_t)kMaxGuards);
    }
    for (const PlacedEnemy& e : mapGuards_) // report once (placing happens with every new match)
        if (!e.templateName.empty() && project_.templateIndex(e.templateName) < 0)
            serverLog("Map: enemy #{} names the template \"{}\", which does not exist in the project - \"{}\" applies",
                      e.entity, e.templateName, monsterDefs_.front().name);
    guardsDefeated_ = std::set<uint32_t>(record.guardsDefeated.begin(), record.guardsDefeated.end());
    placeGuards();
    if (!record.exists) {
        // New world: the match is in its first phase; the rule "New match begins" sets start values (and may choose
        // another phase)
        for (LogicVm& vm : logics_) vm.resetVariables();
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
        // Saved match: variables, nexus and the phase in which it continues (without "Phase beginnt")
        const std::vector<ModePhase>& phases = project_.mode.phases;
        for (size_t index = 0; index < logics_.size(); ++index) { // every rune of the match: variables by name
            LogicVm& vm = logics_[index];
            if (logicScopes_[index].object >= 0) continue;
            for (const LogicProgram::Variable& v : vm.program().variables) {
                const auto it = std::ranges::find_if(record.variables, [&](const auto& saved) { return saved.first == v.name; });
                if (it != record.variables.end()) {
                    if (v.saved) vm.setValue(v, it->second);
                } else if (v.show == LogicVariable::Show::Round) { // save state from earlier: only the display was in it
                    vm.setValue(v, record.round);
                } else if (v.show == LogicVariable::Show::Rounds) {
                    vm.setValue(v, record.rounds > 0 ? record.rounds : roundCount(world_.settings()));
                }
            }
        }
        defense_.nexusHealth = (uint16_t)std::clamp(record.nexusHealth, 0, kNexusHealth);
        nexusAllowed_ = record.nexusAllowed >= 0 ? record.nexusAllowed != 0 : record.phase == DefensePhase::Setup;
        nexusAllowed_ = nexusAllowed_ && has(kFeatureNexus);
        defense_.nexusMovable = nexusAllowed_ && !nexusMoved_;
        auto named = std::ranges::find_if(phases, [&](const ModePhase& p) { return p.name == record.phaseName; });
        if (named == phases.end()) named = std::ranges::find_if(phases, [&](const ModePhase& p) { return p.kind == record.phase; });
        const int phase = named == phases.end() ? 0 : (int)(named - phases.begin());
        const float seconds = record.phaseSeconds != DefenseRecord::kSecondsUnknown ? record.phaseSeconds
                              : record.phase == DefensePhase::Prepare             ? prepareSeconds(world_.settings())
                                                                                   : -1.0f;
        enterPhase(phase, seconds, false);
        syncShownVariables();
    }
    defenseDirty_ = true;
    if (has(kFeatureNexus))
        serverLog("Match: {}, round {} of {}, nexus at ({:.0f}, {:.0f}) with {} health",
                  project_.mode.phases[(size_t)phaseIndex_].name, defense_.round, defense_.rounds, defense_.nexusX,
                  defense_.nexusZ, defense_.nexusHealth);
    else
        serverLog("Match: {}, start at ({:.0f}, {:.0f})", project_.mode.phases[(size_t)phaseIndex_].name, defense_.nexusX,
                  defense_.nexusZ);
}

void Server::saveDefense() {
    const ModePhase& resume = project_.mode.phases[(size_t)resumePhase_];
    DefenseRecord record{
        .phase = resume.kind,
        .phaseName = resume.name,
        .phaseSeconds = resumeSeconds_,
        .round = defense_.round,
        .rounds = defense_.rounds,
        .nexusAllowed = nexusAllowed_ ? 1 : 0,
        .nexusHealth = defense_.nexusHealth,
        .hasNexus = true,
        .nexusX = defense_.nexusX,
        .nexusZ = defense_.nexusZ,
        .nexusMoved = nexusMoved_,
    };
    for (size_t index = 0; index < logics_.size(); ++index) {
        if (logicScopes_[index].object >= 0) continue; // (runes of objects begin anew with the map)
        for (const LogicProgram::Variable& v : logics_[index].program().variables)
            if (v.saved) record.variables.emplace_back(v.name, logics_[index].value(v));
    }
    for (const auto& [key, bed] : beds_) record.beds.push_back({key, bed.x, bed.z, bed.yaw});
    record.guardsDefeated.assign(guardsDefeated_.begin(), guardsDefeated_.end());
    std::string error;
    if (!store_.saveDefense(record, error)) serverLog("ERROR saving the defense: {}", error);
    if (!store_.saveResources(resourceField_.takenNodes(nowSeconds()), resources_.size(), error))
        serverLog("ERROR saving the gathering spots: {}", error);
    if (buildingsSave_ && store_.saveBuildings(pieces_, error)) buildingsSave_ = false;
}

void Server::resetDefense(double now) {
    // Everything back to the start; the project's rule "Neue Partie beginnt" sets start values and the first phase
    monsters_.clear();
    guardsDefeated_.clear(); // all guards of the map stand again
    placeGuards();
    pickupBackAt_.assign(pickups_.size(), 0.0); // all pickups lie there again
    defense_.pickupsTaken = 0;
    monstersToSpawn_ = 0;
    waveActive_ = false;
    defense_.enemiesLeft = 0;
    timers_.clear();
    logicQueue_.clear();
    projectiles_.clear();
    for (size_t i = 0; i < live_.objects().size(); ++i) { // the objects of the map stand as built again
        motions_[i] = {};
        live_.objects()[i].velocity = {};
        live_.set(*scene_, (int)i, {}, 0, false);
    }
    if (!live_.empty()) objectsChanged();
    for (Client& c : clients_) {
        c.values.clear();
        c.hudDirty = true;
    }
    for (LogicVm& vm : logics_) vm.resetVariables();
    enterPhase(0, -1.0f, false); // the first phase, unless the rule below chooses another
    fireLogic(LogicEvent::MatchStart);
    runLogic(now);
    defenseDirty_ = true;
    saveDefense();
    serverLog("Match: new match{}", has(kFeatureRounds) ? std::format(", {} rounds", defense_.rounds) : std::string());
}

int Server::readyCount() const {
    return (int)std::ranges::count_if(clients_, [](const Client& c) { return c.connected() && c.ready; });
}

void Server::handleVote(Client& client, bool ready) {
    if (!has(kFeatureVote)) return;
    if (defense_.phase != DefensePhase::Setup && defense_.phase != DefensePhase::Prepare) return;
    if (client.ready == ready) return;
    // With beds: set one up first (the client shows the hint)
    if (ready && has(kFeatureBeds) && !beds_.contains(client.key)) return;
    client.ready = ready;
    defenseDirty_ = true;
    serverLog("{} is {} ({} of {})", client.name, ready ? "ready" : "no longer ready", readyCount(), activeCount());
}

void Server::handleDebugDefense(Client& client, int what, double now) {
    if (what == 1) { // next phase immediately
        serverLog("{} ends the phase ({})", client.name, project_.mode.phases[(size_t)phaseIndex_].name);
        skipPhase(now);
    } else if (what == 2 && defense_.phase == DefensePhase::Attack) { // defeat all enemies
        serverLog("{} defeats all enemies (debug)", client.name);
        for (Monster& m : monsters_) // those of the wave; guards of the map stay
            if (m.life.alive() && !m.guard) defeatMonster(m, now);
        monstersToSpawn_ = 0;
    } else if (what == 3) {
        serverLog("{} restarts the match (debug)", client.name);
        resetDefense(now);
    } else if (what == 5) { // wall in the nexus with wooden walls (test pathfinding)
        const int ci = (int)std::floor(defense_.nexusX / kGridSize), cj = (int)std::floor(defense_.nexusZ / kGridSize);
        constexpr int r = 3;
        auto wall = [&](int i, int j, int dir) {
            Piece p{.id = nextPieceId_++, .kind = PieceKind::WoodWall, .i = (int16_t)i, .j = (int16_t)j,
                    .dir = (uint8_t)dir, .health = (uint16_t)pieceDef(PieceKind::WoodWall).maxHealth};
            if (std::ranges::none_of(pieces_, [&](const Piece& o) { return sameSlot(o, p); })) pieces_.push_back(p);
        };
        for (int k = -r; k < r; ++k) {
            wall(ci + k, cj - r, 0);
            wall(ci + k, cj + r, 0);
            wall(ci - r, cj + k, 1);
            wall(ci + r, cj + k, 1);
        }
        buildingsChanged();
        serverLog("{} walls in the nexus (debug, {} building pieces)", client.name, pieces_.size());
    } else if (what == 6 && defense_.phase == DefensePhase::Attack) { // bring enemies close (tests)
        const float a = rng_.range(0.0f, 2.0f * kPi);
        defense_.villageX = defense_.nexusX + std::sin(a) * 40.0f;
        defense_.villageZ = defense_.nexusZ - std::cos(a) * 40.0f;
        for (Monster& m : monsters_)
            if (!m.guard) m.state = spawnPlayerState(world_, defense_.villageX, defense_.villageZ, m.state.yaw);
        defenseDirty_ = true;
        serverLog("{} brings the enemies closer (debug)", client.name);
    } else if (what == 8 && defense_.phase == DefensePhase::Attack) { // ten enemies immediately, 40 m in front of the nexus (tests)
        const float a = rng_.range(0.0f, 2.0f * kPi);
        defense_.villageX = defense_.nexusX + std::sin(a) * 40.0f;
        defense_.villageZ = defense_.nexusZ - std::cos(a) * 40.0f;
        for (int i = 0; i < 10 && (int)monsters_.size() < kMaxMonsters; ++i) spawnMonster(now);
        defense_.enemiesLeft = (uint8_t)std::min(255, (int)defense_.enemiesLeft + 10);
        defenseDirty_ = true;
        serverLog("{} summons ten enemies (debug)", client.name);
    } else if (what == 4) { // resources for trying things out
        for (ItemId item : {kItemWood, kItemStone, kItemIronOre, kItemGold}) addItem(client.inventory, item, 50);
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

void Server::spawnMonster(double now) {
    const float angle = rng_.range(0.0f, 2.0f * kPi), radius = rng_.range(0.0f, 7.0f);
    spawnMonsterAt(defense_.villageX + std::sin(angle) * radius, defense_.villageZ - std::cos(angle) * radius, now);
}

void Server::spawnMonsterAt(float x, float z, double now) {
    Vec3 p{x, 0, z};
    world_.resolveCollision(p, 0.6f);
    Monster m;
    m.id = nextMonsterId_++;
    if (nextMonsterId_ == 0) nextMonsterId_ = 1;
    m.kind = (MonsterKind)wave_.kind;
    const float toNexus = std::atan2(defense_.nexusX - p.x, -(defense_.nexusZ - p.z));
    m.state = spawnPlayerState(world_, p.x, p.z, toNexus);
    m.maxHealth = wave_.health;
    m.life.health = wave_.health;
    m.damage = wave_.damage;
    m.nexusDamage = wave_.nexusDamage;
    m.speed = wave_.speed;
    m.brain.lastFeet = m.state.feet;
    m.thinkIn = rng_.range(0.0f, 0.5f); // not all in the same tick
    m.home = m.state.feet; // (a match without a nexus: this is the place it guards, updateMonsters)
    m.homeYaw = m.state.yaw;
    monsters_.push_back(m);
    fireEnemyLogic(LogicEvent::EnemySpawned, m, {(double)m.id, (double)m.kind});
    (void)now;
}

void Server::placeGuards() {
    std::erase_if(monsters_, [](const Monster& m) { return m.guard; });
    const float hard = difficultyFactor(world_.settings()); // as with the waves: health and damage by difficulty
    int placed = 0;
    for (const PlacedEnemy& e : mapGuards_) {
        if (guardsDefeated_.contains(e.entity)) continue;
        // Template with its name; without a name or unknown (loadDefense reports it): the first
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
        m.maxHealth = std::max(1, (int)std::lround((float)values.health * hard));
        m.life.health = m.maxHealth;
        m.damage = (int)std::lround((float)values.damage * hard);
        m.nexusDamage = values.nexusDamage;
        m.speed = values.speed;
        m.brain.lastFeet = m.state.feet;
        m.guard = true;
        m.entity = e.entity;
        m.home = m.state.feet;
        m.homeYaw = e.yaw;
        m.thinkIn = rng_.range(0.0f, 0.5f);
        monsters_.push_back(m);
        fireEnemyLogic(LogicEvent::EnemySpawned, m, {(double)m.id, (double)m.kind});
        ++placed;
    }
    if (!mapGuards_.empty())
        serverLog("Defense: {} guards placed from the map ({} defeated)", placed, mapGuards_.size() - (size_t)placed);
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
    return standHeight(boxes_, world_.terrain(), x, side ? side->laneZ : 0.0f, maxY);
}

// Side view: patrol. The enemy walks in its direction, turns around when the ground in front of it ends or something is
// in the way, and falls like a player (the same movement, simulatePlayer). Whoever falls into the abyss is gone
void Server::updateSideMonster(Monster& m, double now) {
    const SideRules& side = *sideRules();
    const MonsterDef& def = defOf(m);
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
        const float ahead = m.state.feet.x + m.patrolDir * (def.radius + 0.4f);
        if (sideStandHeight(ahead, m.state.feet.y + 0.3f) < m.state.feet.y - 0.6f) turn();
    }
    PlayerCommand command;
    command.sequence = ++m.brain.sequence;
    command.buttons = m.patrolDir > 0 ? kButtonRight : kButtonLeft;
    simulatePlayer(m.state, command, world_, Race::Human,
                   {.boxes = boxes_, .throughDoors = false, .roamFree = true, .speedFactor = m.speed, .side = &side});
    if (m.state.onGround && std::abs(m.state.velForward) < 0.05f) turn(); // wall: the movement stopped it
    m.moving = std::abs(m.state.velForward) > 0.2f;
}

// Side view, per tick: what the players touch. The rules themselves (what happens after falling, goal or pickup) are in
// the project's graph – here only the events are reported
// A player is in a volume when the middle of the body is (0.9 m above the feet) – not already with a foot or the head
bool Server::inVolume(const Client& c, const SceneVolume& v) const {
    return v.contains(c.state.feet + Vec3{0, 0.9f, 0});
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
        if (!c.active || c.npc) continue;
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
            defense_.pickupsTaken &= ~(1u << i);
            defenseDirty_ = true;
        }
    for (size_t id = 0; id < clients_.size(); ++id) {
        const Client& c = clients_[id];
        if (!c.active || c.npc || !c.life.alive()) continue;
        const CharacterStyle& style = styles_.character(c.character);
        const DriveRules* driving = style.driveRules();
        const DriveRules  vehicle = driving ? vehicleRules(*driving, c.state.figure) : DriveRules{};
        const DriveRules* drive = driving ? &vehicle : nullptr;
        const bool  side = style.movement == Movement::Side; // (in its plane: only along it counts)
        const Vec3& feet = c.state.feet;
        const VehicleOutline body = drive ? vehicleOutline(feet, c.state.yaw, drive->bodyRadius, drive->bodyLength) : VehicleOutline{};
        for (size_t p = 0; p < pickups_.size(); ++p) {
            const Vec3& at = pickups_[p].position;
            if (pickupBackAt_[p] != 0 || feet.y > at.y + 2.0f || feet.y + 1.8f < at.y) continue;
            const float dx = feet.x - at.x, dz = side ? 0.0f : feet.z - at.z;
            // (a vehicle takes it with any part of its body)
            if (drive ? outlineDistance(body, at.x, at.z) > kPickupReach : dx * dx + dz * dz > kPickupReach * kPickupReach) continue;
            pickupBackAt_[p] = now + (pickups_[p].kind == 1 ? kPickupBoxSeconds : kPickupSeconds);
            defense_.pickupsTaken |= 1u << p;
            defenseDirty_ = true;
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
    const float goalY = sideStandHeight(defense_.nexusX, world_.places().nexus ? world_.places().nexus->y + 1.0f : 1e9f);
    for (size_t id = 0; id < clients_.size(); ++id) {
        Client& c = clients_[id];
        if (!c.active || c.npc) continue;
        const SideRules* own = sideOf(c);
        if (!c.life.alive() || !own) continue;
        const SideRules& side = *own;
        const Vec3& feet = c.state.feet;
        // Fall and goal: report once, only again after leaving
        const bool fell = feet.y < side.abyss;
        if (fell && !c.fell) fireLogic(LogicEvent::PlayerFell, {(double)id});
        c.fell = fell;
        const bool atGoal = has(kFeatureNexus) && std::abs(feet.x - defense_.nexusX) < kGoalReach &&
                            std::abs(feet.y - goalY) < 3.0f;
        if (atGoal && !c.atGoal) fireLogic(LogicEvent::GoalReached, {(double)id});
        c.atGoal = atGoal;
        // Touching enemies: from above you defeat them and bounce off, otherwise they hit
        const float facing = c.state.yaw >= 0 ? 1.0f : -1.0f;
        for (Monster& m : monsters_) {
            if (!m.life.alive()) continue;
            const MonsterDef& def = defOf(m);
            const Vec3& mf = m.state.feet;
            if (std::abs(feet.x - mf.x) > kPlayerRadius + def.radius || feet.y > mf.y + def.height || feet.y + 1.8f < mf.y)
                continue;
            if (c.state.velY < -0.5f && feet.y > mf.y + def.height * 0.45f) {
                defeatMonster(m, now);
                c.state.velY = side.jumpSpeed() * kStompBounce; // key held: high up, otherwise sideStep cuts it
                c.state.onGround = false;
                c.state.sideFlags = (uint8_t)((c.state.sideFlags | kSideRising) & ~kSideAirJumped);
                serverLog("{} jumped on a {}", c.name, def.name);
                fireEnemyLogic(LogicEvent::EnemyDefeated, m, {(double)m.id, (double)id, (double)m.kind});
            } else if (c.life.vulnerable(now)) {
                const float away = feet.x >= mf.x ? 1.0f : -1.0f;
                c.state.velForward = away * 6.0f * facing; // knockback away from the enemy (velForward counts in the view direction)
                c.state.velY = 7.0f;
                c.state.onGround = false;
                c.state.sideFlags &= (uint8_t)~kSideRising;
                if (applyHit(c.life, m.damage, kMonsterAttacker, now)) {
                    c.life.respawnAt = now + kDefenseRespawnSeconds;
                    serverLog("{} was defeated by a {}", c.name, def.name);
                    fireLogic(LogicEvent::PlayerDefeated, {(double)id});
                } else {
                    c.life.protectedUntil = now + kTouchProtectSeconds;
                }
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
    defenseSave_ = true;
}

int Server::waveMonsters() const {
    return (int)std::ranges::count_if(monsters_, [](const Monster& m) { return m.life.alive() && !m.guard; });
}

int Server::guardCount() const {
    return (int)std::ranges::count_if(monsters_, [](const Monster& m) { return m.life.alive() && m.guard; });
}

void Server::handleHitMonster(Client& client, int id, double now) {
    if (client.life.health <= 0 || defense_.phase == DefensePhase::Won || defense_.phase == DefensePhase::Lost) return;
    auto it = std::ranges::find_if(monsters_, [&](const Monster& m) { return m.id == id; });
    if (it == monsters_.end() || !it->life.alive()) return;
    Monster& m = *it;
    if (!inAttackRange(client.state.feet, m.state.feet, kHitTolerance + defOf(m).radius)) return;
    if (attackBlocked(boxes_, client.state.feet, m.state.feet)) return; // not through walls
    if (client.swingCredit < 1.0f) return;
    client.swingCredit -= 1.0f;
    ++client.chops; // animation for the others
    const int damage = damageAfterArmor(attackDamage(client.inventory.equipment()), 0);
    m.knock = knockbackFrom(client.state.feet, m.state.feet);
    // Reward and everything else is handled by the graph (events "Enemy is hit", "Enemy was defeated")
    if (damageMonster(m, damage, (int)(&client - clients_.data()), now)) serverLog("{} defeated a {}", client.name, defOf(m).name);
    runLogic(now);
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
    // Reinforcements from the village
    const int alive = (int)std::ranges::count_if(monsters_, [](const Monster& m) { return m.life.alive(); });
    if (monstersToSpawn_ > 0 && now >= nextSpawnAt_ && alive < kMaxMonsters) {
        spawnMonster(now);
        --monstersToSpawn_;
        nextSpawnAt_ = now + wave_.interval;
    }

    const bool nexusThere = has(kFeatureNexus);
    const Vec3 nexus{defense_.nexusX, world_.terrain().heightAt(defense_.nexusX, defense_.nexusZ), defense_.nexusZ};
    std::vector<Vec3> others, crowd;
    int busy = 0; // enemies that do something in this tick (all except resting guards)
    for (Monster& m : monsters_) {
        if (!m.life.alive()) continue;
        if (sideRules()) { // side view: all patrol
            updateSideMonster(m, now);
            ++busy;
            continue;
        }
        const MonsterDef& def = defOf(m);
        // An order of the logic (ServerRunes.cpp) replaces the usual behavior; a guard with an order is no guard.
        // A match without a nexus has nothing to march to: there every enemy guards the place it appeared at (m.home)
        // until an order says otherwise
        Monster::Order order = m.order;
        if (!nexusThere && order == Monster::Order::ToNexus) order = Monster::Order::None;
        const bool guard = (m.guard || !nexusThere) && order == Monster::Order::None;
        const bool placeOrder = order == Monster::Order::GoTo || order == Monster::Order::Hold || order == Monster::Order::Flee;
        // Targets: players nearby (a threat), otherwise the nexus. Guards: only whoever stays within the radius of
        // their spot; whoever just hit them is noticed and chased twice as far
        const float keen = guard && now - m.life.lastHurtAt < 5.0 ? 2.0f : 1.0f;
        std::vector<NpcTarget> enemies;
        for (size_t i = 0; i < clients_.size(); ++i) {
            const Client& c = clients_[i];
            if (!c.active || c.npc || !c.life.vulnerable(now)) continue;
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
        // Without players nearby: follow the flow field (around the buildings or through the weakest spot). A building
        // piece that blocks the next step is attacked; likewise by whoever is stuck too long
        NpcAction action;
        uint16_t pieceTarget = 0;
        const float toNexus = length(Vec3{nexus.x - m.state.feet.x, 0, nexus.z - m.state.feet.z});
        const bool atNexus = nexusThere && !guard && !placeOrder && order != Monster::Order::Pursue &&
                             toNexus <= kNexusRadius + def.reach + 0.9f;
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
        } else if (!enemies.empty() || atNexus) {
            action = thinkNpc(m.brain, m.state, nexus, enemies, def.swingSeconds, false);
        } else if (guard) { // nobody left: straight back to their spot (the flow field leads to the nexus)
            float unused = 0;
            action = steerNpc(m.brain, m.state, m.home, unused);
        } else if (!nexusThere) { // (pursuing someone who cannot be hit right now, and nowhere to march to: wait)
            action = thinkNpc(m.brain, m.state, m.state.feet, {}, def.swingSeconds, false);
        } else {
            Vec3 next;
            flow_.steer(m.state.feet, next, blocker);
            if (blocker == 0 && !nearBox(m.state.feet, 3.0f)) next = spreadOut(m, next, now);
            float unused = 0; // being stuck counts the same for all enemies below
            action = steerNpc(m.brain, m.state, next, unused);
        }
        // Building piece in the way (or stuck – also when chasing a player: the next one within reach) and close
        // enough: stop, strike
        if (blocker != 0 || m.stuckFor > 4.0f)
            for (const BoxCollider& box : boxes_) {
                if (box.piece != blocker && m.stuckFor <= 4.0f) continue;
                const float cx = std::clamp(m.state.feet.x, box.minX, box.maxX);
                const float cz = std::clamp(m.state.feet.z, box.minZ, box.maxZ);
                if (std::hypot(m.state.feet.x - cx, m.state.feet.z - cz) > def.reach - 0.3f) continue;
                pieceTarget = box.piece;
                action.command.buttons &= (uint8_t)~kButtonForward;
                action.attackTarget = -1;
                action.command.yaw = std::atan2(cx - m.state.feet.x, -(cz - m.state.feet.z));
                break;
            }
        action.command.buttons &= (uint8_t)~kButtonSprint; // forest creatures only walk (you can run away from them)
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
        simulatePlayer(m.state, action.command, world_, Race::Human,
                       {.players = others, .crowd = crowd, .crowdDistance = 2.0f * def.radius + kMonsterGap,
                        .logs = logs_, .boxes = boxes_, .felled = forest_.felledFlags(), .throughDoors = false, .roamFree = true,
                        .speedFactor = m.speed * m.speedFactor});
        const float moved = length(Vec3{m.state.feet.x - before.x, 0, m.state.feet.z - before.z});
        m.moving = moved > 0.3f * kTickDt;
        // Progress towards the target: for a player the distance, otherwise the path cost in the flow field (detours
        // around buildings count as progress). If that does not drop by at least 0.5 for 4 s, it is stuck (sliding
        // along a wall thus does not count) – then it attacks the next building piece above
        float progress = guard || !nexusThere ? 1e9f : flow_.cost(m.state.feet);
        if (!enemies.empty() || progress >= 1e8f) {
            progress = 1e9f;
            for (const NpcTarget& e : enemies)
                progress = std::min(progress, length(Vec3{e.feet.x - m.state.feet.x, 0, e.feet.z - m.state.feet.z}));
            if (enemies.empty()) progress = guard ? toHome : toNexus;
        }
        if (placeOrder) {
            m.stuckFor = 0;
        } else if (atNexus || progress < m.progressRef - 0.5f) {
            m.progressRef = progress;
            if (pieceTarget == 0) m.stuckFor = 0;
        } else {
            m.stuckFor += kTickDt;
        }
        if (progress > m.progressRef) m.progressRef = std::max(m.progressRef, progress - 0.5f); // target changed

        // Start the blow: wind up (the clients show it via swings), the hit only lands after kMonsterStrikeAt
        auto beginStrike = [&](int player, uint16_t piece, bool nexusTarget) {
            m.strikeIn = kMonsterStrikeAt;
            m.strikeYaw = action.command.yaw;
            m.strikePlayer = player;
            m.strikePiece = piece;
            m.strikeNexus = nexusTarget;
            m.missed = false;
            m.brain.swingCooldown = def.swingSeconds;
            ++m.swings;
        };
        if (m.strikeIn >= 0) {
            m.strikeIn -= kTickDt;
            if (m.strikeIn < 0) finishStrike(m, now);
        } else if (action.attackTarget >= 0) {
            beginStrike(action.attackTarget, 0, false);
        } else if (pieceTarget != 0 && m.brain.swingCooldown <= 0) {
            beginStrike(-1, pieceTarget, false);
        } else if (enemies.empty() && atNexus && m.brain.swingCooldown <= 0) {
            beginStrike(-1, 0, true);
        }
    }
    // Defeated ones disappear after the death animation
    std::erase_if(monsters_, [&](const Monster& m) { return !m.life.alive() && now >= m.removeAt; });
    // If all rest (only guards at their spot, nobody lies defeated), a rare state update is enough for the clients
    monstersQuiet_ = busy == 0 && std::ranges::all_of(monsters_, [](const Monster& m) { return m.life.alive(); });
    const int left = waveMonsters() + monstersToSpawn_; // guards do not count towards the wave
    if (left != defense_.enemiesLeft) {
        defense_.enemiesLeft = (uint8_t)std::min(left, 255);
        defenseDirty_ = true;
    }
}

// End of the wind-up: the hand is in front. A player is only hit if they still stand within reach and in the direction
// of the blow (stepping back or jumping aside dodges); building pieces and nexus do not move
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
            if (applyHit(target.life, damageAfterArmor(m.damage, armor), kMonsterAttacker, now)) {
                target.life.respawnAt = now + kDefenseRespawnSeconds;
                serverLog("{} was defeated by a {}", target.name, def.name);
                fireLogic(LogicEvent::PlayerDefeated, {(double)m.strikePlayer});
            }
        }
    } else if (m.strikePiece != 0) {
        // Building piece (wood and stone hold out more than players: one and a half times the damage per blow)
        if (hitPiece(m.strikePiece, m.damage + m.damage / 2)) m.stuckFor = 0;
    } else if (m.strikeNexus && defense_.nexusHealth > 0) {
        // What follows from it (defeat) is handled by the graph – only after the loop over the enemies (runLogic)
        defense_.nexusHealth = (uint16_t)std::max(0, (int)defense_.nexusHealth - m.nexusDamage);
        defenseDirty_ = true;
        fireLogic(LogicEvent::NexusHit, {(double)defense_.nexusHealth});
        if (defense_.nexusHealth == 0) fireLogic(LogicEvent::NexusDestroyed);
    }
}

void Server::updateDefense(double now) {
    if (activeCount() == 0) return; // nobody there: the match rests (enemies do not attack an empty nexus)
    defense_.voters = (uint8_t)activeCount();
    defense_.ready = (uint8_t)readyCount();
    // Nothing decides by itself here anymore: the building blocks report what happened, the project's rules follow from
    // it (ServerLogic.cpp). Per tick this costs a few comparisons, logic only runs on an event.
    const bool voting = defense_.phase == DefensePhase::Setup || defense_.phase == DefensePhase::Prepare;
    const bool allReady = voting && defense_.voters > 0 && defense_.ready >= defense_.voters;
    if (allReady && !allReady_) fireLogic(LogicEvent::AllReady);
    allReady_ = allReady;
    if (defense_.secondsLeft > 0) defense_.secondsLeft = std::max(0.0f, defense_.secondsLeft - kTickDt);
    if (defense_.secondsLeft == 0 && !timeUpFired_) {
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
    if (!monsters_.empty() || monstersToSpawn_ > 0) updateMonsters(now);
    if (botCount() > 0) updateBots(now); // computer players: their step of this tick
    updatePowers(now);
    if (!pickups_.empty()) updatePickups(now);
    if (defenseMode() && styles_.anySide()) updateSideGame(now);
    if (!volumes_.empty()) updateVolumes();
    if (waveActive_ && monstersToSpawn_ == 0 && defense_.enemiesLeft == 0) {
        waveActive_ = false;
        fireLogic(LogicEvent::WaveDefeated);
    }
    runLogic(now);
    if (tick_ % kTickRate == 0 && resourceField_.update(now)) resourcesDirty_ = true; // regrowth
    if (resourcesDirty_ || tick_ % kTickRate == kTickRate / 3) sendResources(now);
    if (buildingsDirty_ || tick_ % (2 * kTickRate) == kTickRate / 2) sendBuildings();
    if (defenseDirty_ || tick_ % kDefenseInterval == 0) sendDefense();
    // Live objects: 20/s while one moves, at once after a change that is none (hidden), otherwise every second
    if (!live_.empty() && ((objectsDirty_ && (!objectsMoving_ || tick_ % 3 == 0)) || tick_ % kTickRate == 11)) sendObjects();
    if (tick_ % kSnapshotInterval == 0 && (!projectiles_.empty() || projectilesShown_)) sendProjectiles();
    for (Client& c : clients_) // values for the HUD rune: after a change (at most 10/s) and every 2 s
        if (c.connected() && ((c.hudDirty && now - c.hudSentAt >= 0.1) || now - c.hudSentAt >= 2.0)) sendHud(c, now);
    // Enemies 20 times per s; if only resting guards stand around, twice per s (30 guards would otherwise be ~8 KB/s
    // per player)
    const int monsterInterval = monstersQuiet_ && !monsters_.empty() ? kTickRate / 2 : kMonsterInterval;
    if (tick_ % monsterInterval == 0 && (!monsters_.empty() || monstersShown_)) sendMonsters();
}

void Server::sendDefense() {
    defenseDirty_ = false;
    defense_.voters = (uint8_t)activeCount();
    defense_.ready = (uint8_t)readyCount();
    sendToAll(DefenseMsg{defense_, bedViews()});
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
