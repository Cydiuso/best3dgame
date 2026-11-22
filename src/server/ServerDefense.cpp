// Bausteine des Spielmodus Verteidigung auf dem Server (docs/KONZEPT.md, Regeln in rules/Defense.h): Abstimmung, Gegner
// aus dem Gegnerdorf mit KI und Kampf gegen Spieler und Nexus, Betten, Bauen, Sammeln. Teil der Klasse Server (Server.h).
// Den Ablauf der Partie (Phasen, Runden, Wellen, Belohnung, Sieg und Niederlage) bestimmt der Graph des Projekts
// (ServerLogic.cpp): hier werden nur die Ereignisse gemeldet (fireLogic).
#include "server/Server.h"

#include <algorithm>
#include <cmath>

#include "server/ServerLog.h"

namespace {
constexpr int   kDefenseInterval = 30;  // Ticks zwischen zwei DefenseMsg ohne Änderung (2/s)
constexpr float kHitTolerance = 1.5f;   // m mehr Reichweite als beim Client (wie bei Angriffen auf Spieler)
} // namespace

PlayerState Server::nexusSpawn() {
    // Karte mit Spawnpunkten: an einem davon (zufällig, etwas verteilt), Blick wie gesetzt
    if (const std::vector<MapPlaces::Spawn>& spawns = world_.places().spawns; !spawns.empty()) {
        const MapPlaces::Spawn& s = spawns[std::min((size_t)(rng_.uniform() * (float)spawns.size()), spawns.size() - 1)];
        if (const SideRules* side = sideRules()) { // Seitenansicht: genau dort, auf dem Block darunter, Blick nach rechts
            PlayerState state = spawnPlayerState(world_, s.x, side->laneZ, kPi * 0.5f);
            state.feet.y = sideStandHeight(s.x, s.y + 1.0f);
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
    return spawnPlayerState(world_, p.x, p.z, angle); // Blick vom Nexus weg, hinaus ins Gebiet
}

PlayerState Server::bedSpawn(const Client& client) {
    const auto it = beds_.find(client.key);
    if (it == beds_.end()) return nexusSpawn();
    // Neben dem Bett (Kopfende zeigt in Blickrichtung des Betts), Blick wie das Bett; außerhalb seiner Kollision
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
            if (clients_[i].active && !clients_[i].npc && clients_[i].key == key) v.owner = (uint8_t)i;
        views.push_back(v);
    }
    return views;
}

void Server::handlePlaceBed(Client& client, float x, float z, float yaw) {
    if (defense_.phase == DefensePhase::Won || defense_.phase == DefensePhase::Lost || client.life.health <= 0) return;
    // Nur in der Nähe (wo man gerade steht), nicht irgendwo auf der Karte
    if (std::hypot(x - client.state.feet.x, z - client.state.feet.z) > kBedDistance + 2.0f) return;
    const uint8_t self = (uint8_t)(&client - clients_.data());
    const std::string problem = bedSpotProblem(world_, x, z, defense_.nexusX, defense_.nexusZ, bedViews(), self);
    if (!problem.empty()) return;
    if (!beds_.contains(client.key) && beds_.size() >= (size_t)kMaxBeds) return;
    const bool moved = beds_.contains(client.key);
    wakeUp(client); // liegt man gerade darin, steht man vorher auf
    beds_[client.key] = {x, z, yaw};
    bedsChanged();
    defenseDirty_ = true;
    saveDefense();
    serverLog("{} hat {} Bett bei ({:.0f}, {:.0f}) {}", client.name, moved ? "sein" : "ein", x, z,
              moved ? "versetzt" : "aufgestellt");
}

void Server::handleLieDown(Client& client) {
    if (!client.life.alive() || client.state.lying) return;
    const auto it = beds_.find(client.key);
    if (it == beds_.end()) return;
    const BedView bed{.x = it->second.x, .z = it->second.z, .yaw = bedYawStep(it->second.yaw)};
    // Etwas Spielraum (Verzögerung): der Client prüft kBedReach genau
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
    // Zur rechten Seite hinaus; dafür zählen nur die Betten (obstaclesFor nicht: dessen Zwischenspeicher ist evtl. in Gebrauch)
    standUpFromBed(client.state, client.state.yaw + kPi * 0.5f, world_, {.furniture = bedBoxes_});
}

void Server::handleMoveNexus(Client& client, float x, float z) {
    if (!nexusAllowed_ || nexusMoved_ || client.life.health <= 0) return; // die Logik erlaubt es (Knoten "Nexus versetzbar")
    if (std::hypot(x - client.state.feet.x, z - client.state.feet.z) > 8.0f) return;
    if (!nexusSpotProblem(world_, x, z, bedViews()).empty()) return;
    defense_.nexusX = x;
    defense_.nexusZ = z;
    nexusMoved_ = true;
    rebuildFlow();
    defense_.nexusMovable = false;
    ++defense_.changes; // Meldung bei allen
    defenseDirty_ = true;
    saveDefense();
    serverLog("{} hat den Nexus nach ({:.0f}, {:.0f}) versetzt", client.name, x, z);
}

void Server::handleGather(Client& client, int node, bool mine, double now) {
    if (node < 0 || (size_t)node >= resources_.size() || client.life.health <= 0) return;
    const ResourceNode& n = resources_[(size_t)node];
    if (needsPickaxe(n.kind) != mine) return;
    const ItemId tool = client.inventory.slots[kSlotTool];
    if (mine && minePower(tool) == 0) return;
    const float dist = std::hypot(n.pos.x - client.state.feet.x, n.pos.z - client.state.feet.z) -
                       (mine ? n.size * 0.6f : 0.0f);
    if (dist > kGatherReach + 1.0f) return; // etwas Spielraum (Verzögerung)
    if (mine) {
        if (client.swingCredit < 1.0f) return;
        client.swingCredit -= 1.0f;
        ++client.chops; // Animation bei den anderen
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
    boxes_.clear();
    for (const Piece& p : pieces_) {
        BoxCollider box{};
        if (pieceBox(p, world_.terrain(), box)) boxes_.push_back(box);
    }
    boxes_.insert(boxes_.end(), blockBoxes_.begin(), blockBoxes_.end()); // Blöcke der Karte
    ++buildingsRevision_;
    buildingsDirty_ = true;
    rebuildFlow();
    std::string error;
    if (!store_.saveBuildings(pieces_, error)) serverLog("FEHLER beim Speichern der Bauteile: {}", error);
    buildingsSave_ = false;
}

void Server::rebuildFlow() {
    const double start = nowSeconds();
    const Vec3 nexus{defense_.nexusX, world_.terrain().heightAt(defense_.nexusX, defense_.nexusZ), defense_.nexusZ};
    flow_.build(world_, pieces_, nexus);
    const double ms = (nowSeconds() - start) * 1000.0;
    if (ms > 5.0) serverLog("Wegfindung: {} Felder in {:.1f} ms", flow_.cellCount(), ms);
}

bool Server::hitPiece(uint16_t id, int damage) {
    auto it = std::ranges::find_if(pieces_, [&](const Piece& p) { return p.id == id; });
    if (it == pieces_.end() || pieceDef(it->kind).maxHealth == 0) return false;
    it->health = (uint16_t)std::max(0, (int)it->health - damage);
    if (it->health > 0) { // nur die Haltbarkeit: verschicken, später speichern (Kollision und Wege bleiben)
        ++buildingsRevision_;
        buildingsDirty_ = true;
        buildingsSave_ = true;
        return false;
    }
    serverLog("Die Waldwesen haben ein Bauteil zerstört ({})", pieceDef(it->kind).name);
    pieces_.erase(it);
    buildingsChanged();
    return true;
}

void Server::handleBuild(Client& client, PieceKind kind, int i, int j, int dir) {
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
    if (!placementProblem(world_, pieces_, piece, defense_.nexusX, defense_.nexusZ, people).empty()) return;
    // Kosten aus der Tasche (alles oder nichts)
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
    if (client.life.health <= 0 || defense_.phase == DefensePhase::Attack) return; // im Angriff wird nicht abgerissen
    auto it = std::ranges::find_if(pieces_, [&](const Piece& p) { return p.id == id; });
    if (it == pieces_.end()) return;
    const Vec3 c = pieceCenter(*it, world_.terrain());
    if (std::hypot(c.x - client.state.feet.x, c.z - client.state.feet.z) > kBuildReach + 1.5f) return;
    // Die Hälfte der Kosten zurück (abgerundet)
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
    if (index < 0 || (size_t)index >= list.size() || client.life.health <= 0) return;
    const Recipe& recipe = list[(size_t)index];
    if (recipe.workbench && !nearWorkbench(client)) return;
    if (!craft(client.inventory, recipe)) return;
    ++client.inventoryRevision;
    ++client.inventoryGrants;
    serverLog("{} hat {} hergestellt", client.name, findItem(recipe.result)->name);
}

void Server::sendResources(double now) {
    resourcesDirty_ = false;
    std::vector<uint16_t> taken;
    std::vector<ResourceField::Damage> damaged;
    resourceField_.export_(now, taken, damaged);
    // In Bereiche aufteilen, die je in ein Paket passen (wie beim Wald)
    const uint16_t count = (uint16_t)resources_.size();
    size_t t = 0, d = 0;
    uint16_t first = 0;
    while (true) {
        ResourcesMsg msg{.revision = resourceField_.revision(), .nodeCount = count, .first = first, .end = count};
        while (t < taken.size() && msg.taken.size() < (size_t)kResourcesTakenPerMsg) msg.taken.push_back(taken[t++]);
        while (d < damaged.size() && msg.damaged.size() < (size_t)kResourcesDamagedPerMsg) msg.damaged.push_back(damaged[d++]);
        // Was nicht mehr hineinpasst, gehört in die nächste Nachricht: Bereich vor der ersten offenen Stelle enden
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
    // Blöcke und Aufsammelbares der Karte (fest; die Clients lesen dasselbe aus der Szene)
    blockBoxes_ = scene_ ? scene_->blocks(world_.terrain()) : std::vector<BoxCollider>{};
    pickups_ = scene_ ? scene_->pickups(world_.terrain()) : std::vector<ScenePickup>{};
    pickupBackAt_.assign(pickups_.size(), 0.0);
    if (!blockBoxes_.empty() || !pickups_.empty())
        serverLog("Karte: {} Blöcke, {} zum Aufsammeln{}", blockBoxes_.size(), pickups_.size(),
                  sideRules() ? " - Spielart Seitenansicht" : "");
    resources_ = generateResources(world_, scene_ ? scene_->resources(world_.terrain()) : std::vector<ResourceNode>{});
    resourceField_.reset(resources_.size());
    const double now = nowSeconds();
    for (const ResourceField::Taken& t : store_.loadResources(resources_.size())) resourceField_.restore(t.node, t.regrowIn, now);
    serverLog("Verteidigung: {} Sammelstellen", resources_.size());
    pieces_ = store_.loadBuildings();
    const DefenseRecord record = store_.loadDefense();
    if (scene_ && !record.exists && pieces_.empty()) { // neue Welt: was die Karte an Bauteilen vorgibt
        pieces_ = scene_->pieces(world_.terrain());
        if (pieces_.size() > (size_t)kMaxPieces) pieces_.resize((size_t)kMaxPieces);
        for (size_t i = 0; i < pieces_.size(); ++i) pieces_[i].id = (uint16_t)(i + 1);
        buildingsSave_ = !pieces_.empty();
        if (!pieces_.empty()) serverLog("Verteidigung: {} Bauteile aus der Karte", pieces_.size());
    }
    nextPieceId_ = (uint16_t)(pieces_.size() + 1);
    beds_.clear();
    for (const DefenseRecord::Bed& b : record.beds) beds_[b.key] = {b.x, b.z, b.yaw};
    bedsChanged();
    defense_ = DefenseState{};
    const Vec3 nexus = record.hasNexus ? Vec3{record.nexusX, 0, record.nexusZ} : defaultNexus(world_);
    defense_.nexusX = nexus.x;
    defense_.nexusZ = nexus.z;
    nexusMoved_ = record.nexusMoved;
    buildingsChanged(); // braucht den Nexus (Wegfindung)
    if (!pieces_.empty() && !buildingsSave_) serverLog("Verteidigung: {} Bauteile geladen", pieces_.size());
    // Wachen: Gegner, die die Karte an feste Plätze stellt – alle bis auf die schon besiegten
    mapGuards_ = scene_ ? scene_->enemies(world_.terrain()) : std::vector<PlacedEnemy>{};
    if (mapGuards_.size() > (size_t)kMaxGuards) {
        serverLog("Verteidigung: die Karte stellt {} Gegner auf - es gelten die ersten {}", mapGuards_.size(), kMaxGuards);
        mapGuards_.resize((size_t)kMaxGuards);
    }
    for (const PlacedEnemy& e : mapGuards_) // einmal melden (aufgestellt wird bei jeder neuen Partie)
        if (!e.templateName.empty() && project_.templateIndex(e.templateName) < 0)
            serverLog("Karte: Gegner #{} nennt die Vorlage \"{}\", die es im Projekt nicht gibt - es gilt \"{}\"",
                      e.entity, e.templateName, monsterDefs_.front().name);
    guardsDefeated_ = std::set<uint32_t>(record.guardsDefeated.begin(), record.guardsDefeated.end());
    placeGuards();
    if (!record.exists) {
        // Neue Welt: die Regel "Neue Partie beginnt" setzt Startwerte und erste Phase
        logic_.resetVariables();
        fireLogic(LogicEvent::MatchStart);
        runLogic(now);
    } else {
        // Gespeicherte Partie: Variablen, Nexus und die Phase, in der es weitergeht (ohne "Phase beginnt")
        const std::vector<ModePhase>& phases = project_.mode.phases;
        for (const LogicProgram::Variable& v : logic_.program().variables) {
            const auto it = std::ranges::find_if(record.variables, [&](const auto& saved) { return saved.first == v.name; });
            if (it != record.variables.end()) {
                if (v.saved) logic_.setValue(v, it->second);
            } else if (v.show == LogicVariable::Show::Round) { // Spielstand von früher: nur die Anzeige stand darin
                logic_.setValue(v, record.round);
            } else if (v.show == LogicVariable::Show::Rounds) {
                logic_.setValue(v, record.rounds > 0 ? record.rounds : roundCount(world_.settings()));
            }
        }
        defense_.nexusHealth = (uint16_t)std::clamp(record.nexusHealth, 0, kNexusHealth);
        nexusAllowed_ = record.nexusAllowed >= 0 ? record.nexusAllowed != 0 : record.phase == DefensePhase::Setup;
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
    serverLog("Verteidigung: {}, Runde {} von {}, Nexus bei ({:.0f}, {:.0f}) mit {} Leben",
              project_.mode.phases[(size_t)phaseIndex_].name, defense_.round, defense_.rounds, defense_.nexusX,
              defense_.nexusZ, defense_.nexusHealth);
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
    for (const LogicProgram::Variable& v : logic_.program().variables)
        if (v.saved) record.variables.emplace_back(v.name, logic_.value(v));
    for (const auto& [key, bed] : beds_) record.beds.push_back({key, bed.x, bed.z, bed.yaw});
    record.guardsDefeated.assign(guardsDefeated_.begin(), guardsDefeated_.end());
    std::string error;
    if (!store_.saveDefense(record, error)) serverLog("FEHLER beim Speichern der Verteidigung: {}", error);
    if (!store_.saveResources(resourceField_.takenNodes(nowSeconds()), resources_.size(), error))
        serverLog("FEHLER beim Speichern der Sammelstellen: {}", error);
    if (buildingsSave_ && store_.saveBuildings(pieces_, error)) buildingsSave_ = false;
}

void Server::resetDefense(double now) {
    // Alles auf Anfang; die Regel "Neue Partie beginnt" des Projekts setzt Startwerte und erste Phase
    monsters_.clear();
    guardsDefeated_.clear(); // die Wachen der Karte stehen wieder alle
    placeGuards();
    pickupBackAt_.assign(pickups_.size(), 0.0); // alles Aufsammelbare liegt wieder da
    defense_.pickupsTaken = 0;
    monstersToSpawn_ = 0;
    waveActive_ = false;
    defense_.enemiesLeft = 0;
    timers_.clear();
    logicQueue_.clear();
    logic_.resetVariables();
    fireLogic(LogicEvent::MatchStart);
    runLogic(now);
    defenseDirty_ = true;
    saveDefense();
    serverLog("Verteidigung: neue Partie, {} Runden", defense_.rounds);
}

int Server::readyCount() const {
    return (int)std::ranges::count_if(clients_, [](const Client& c) { return c.active && !c.npc && c.ready; });
}

void Server::handleVote(Client& client, bool ready) {
    if (defense_.phase != DefensePhase::Setup && defense_.phase != DefensePhase::Prepare) return;
    if (client.ready == ready) return;
    if (ready && !beds_.contains(client.key)) return; // erst ein Bett aufstellen (der Client zeigt den Hinweis)
    client.ready = ready;
    defenseDirty_ = true;
    serverLog("{} ist {} ({} von {})", client.name, ready ? "bereit" : "nicht mehr bereit", readyCount(), activeCount());
}

void Server::handleDebugDefense(Client& client, int what, double now) {
    if (what == 1) { // nächste Phase sofort
        serverLog("{} beendet die Phase ({})", client.name, project_.mode.phases[(size_t)phaseIndex_].name);
        skipPhase(now);
    } else if (what == 2 && defense_.phase == DefensePhase::Attack) { // alle Gegner besiegen
        serverLog("{} besiegt alle Gegner (Debug)", client.name);
        for (Monster& m : monsters_) // die der Welle; Wachen der Karte bleiben stehen
            if (m.life.alive() && !m.guard) defeatMonster(m, now);
        monstersToSpawn_ = 0;
    } else if (what == 3) {
        serverLog("{} beginnt die Partie neu (Debug)", client.name);
        resetDefense(now);
    } else if (what == 5) { // Nexus mit Holzwänden einmauern (Wegfindung testen)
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
        serverLog("{} mauert den Nexus ein (Debug, {} Bauteile)", client.name, pieces_.size());
    } else if (what == 6 && defense_.phase == DefensePhase::Attack) { // Gegner nah heranholen (Tests)
        const float a = rng_.range(0.0f, 2.0f * kPi);
        defense_.villageX = defense_.nexusX + std::sin(a) * 40.0f;
        defense_.villageZ = defense_.nexusZ - std::cos(a) * 40.0f;
        for (Monster& m : monsters_)
            if (!m.guard) m.state = spawnPlayerState(world_, defense_.villageX, defense_.villageZ, m.state.yaw);
        defenseDirty_ = true;
        serverLog("{} holt die Gegner heran (Debug)", client.name);
    } else if (what == 8 && defense_.phase == DefensePhase::Attack) { // zehn Gegner sofort, 40 m vor dem Nexus (Tests)
        const float a = rng_.range(0.0f, 2.0f * kPi);
        defense_.villageX = defense_.nexusX + std::sin(a) * 40.0f;
        defense_.villageZ = defense_.nexusZ - std::cos(a) * 40.0f;
        for (int i = 0; i < 10 && (int)monsters_.size() < kMaxMonsters; ++i) spawnMonster(now);
        defense_.enemiesLeft = (uint8_t)std::min(255, (int)defense_.enemiesLeft + 10);
        defenseDirty_ = true;
        serverLog("{} ruft zehn Gegner herbei (Debug)", client.name);
    } else if (what == 4) { // Rohstoffe zum Ausprobieren
        for (ItemId item : {kItemWood, kItemStone, kItemIronOre, kItemGold}) addItem(client.inventory, item, 50);
        ++client.inventoryRevision;
        ++client.inventoryGrants;
        serverLog("{} bekommt Rohstoffe (Debug)", client.name);
    } else if (what == 7 && client.life.alive()) { // eigenes Leben halbieren (Heilung testen, z. B. im Bett)
        client.life.health = std::max(1, client.life.health / 2);
        client.life.lastHurtAt = now;
        client.life.regen = 0;
        serverLog("{} hat nur noch {} Leben (Debug)", client.name, client.life.health);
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
    monsters_.push_back(m);
    (void)now;
}

void Server::placeGuards() {
    std::erase_if(monsters_, [](const Monster& m) { return m.guard; });
    const float hard = difficultyFactor(world_.settings()); // wie bei den Wellen: Leben und Schaden nach Schwierigkeit
    int placed = 0;
    for (const PlacedEnemy& e : mapGuards_) {
        if (guardsDefeated_.contains(e.entity)) continue;
        // Vorlage mit seinem Namen; ohne Namen oder unbekannt (loadDefense meldet es): die erste
        const WaveValues values = templateWave(std::max(0, project_.templateIndex(e.templateName)));
        Vec3 p{e.position.x, 0, e.position.z};
        world_.resolveCollision(p, 0.6f);
        Monster m;
        m.id = nextMonsterId_++;
        if (nextMonsterId_ == 0) nextMonsterId_ = 1;
        m.kind = (MonsterKind)values.kind;
        m.state = spawnPlayerState(world_, p.x, p.z, e.yaw);
        if (const SideRules* side = sideRules()) { // Seitenansicht: in der Spielebene, auf dem Block unter seinem Platz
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
        monsters_.push_back(m);
        ++placed;
    }
    if (!mapGuards_.empty())
        serverLog("Verteidigung: {} Wachen aus der Karte aufgestellt ({} besiegt)", placed, mapGuards_.size() - (size_t)placed);
}

// Wache an ihrem Platz und niemand in der Nähe: nichts zu simulieren (keine Bewegung, keine Kollision) – sie dreht
// sich in ihre Blickrichtung und erholt sich. So kosten Wachen fern der Spieler nur den Abstandsvergleich
void Server::restGuard(Monster& m) {
    const float turn = std::remainder(m.homeYaw - m.state.yaw, 2.0f * kPi), step = 3.0f * kTickDt;
    m.state.yaw = std::remainder(m.state.yaw + std::clamp(turn, -step, step), 2.0f * kPi);
    m.state.velForward = m.state.velRight = 0;
    // die letzten Zentimeter gleitet sie genau auf ihren Platz (sonst stünde sie nach jedem Kampf etwas daneben)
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

float Server::sideStandHeight(float x, float maxY) const {
    const SideRules* side = sideRules();
    return standHeight(boxes_, world_.terrain(), x, side ? side->laneZ : 0.0f, maxY);
}

// Seitenansicht: Streife. Der Gegner läuft in seine Richtung, kehrt um, wenn der Boden vor ihm endet oder etwas im
// Weg steht, und fällt wie ein Spieler (dieselbe Bewegung, simulatePlayer). Wer in den Abgrund fällt, ist weg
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
    if (m.state.onGround) { // Kante voraus: kein Boden auf Fußhöhe ein Stück vor ihm
        const float ahead = m.state.feet.x + m.patrolDir * (def.radius + 0.4f);
        if (sideStandHeight(ahead, m.state.feet.y + 0.3f) < m.state.feet.y - 0.6f) turn();
    }
    PlayerCommand command;
    command.sequence = ++m.brain.sequence;
    command.buttons = m.patrolDir > 0 ? kButtonRight : kButtonLeft;
    simulatePlayer(m.state, command, world_, Race::Human,
                   {.boxes = boxes_, .throughDoors = false, .roamFree = true, .speedFactor = m.speed, .side = &side});
    if (m.state.onGround && std::abs(m.state.velForward) < 0.05f) turn(); // Wand: die Bewegung hat ihn angehalten
    m.moving = std::abs(m.state.velForward) > 0.2f;
}

// Seitenansicht, je Tick: was die Spieler berühren. Die Regeln selbst (was nach Absturz, Ziel oder Aufsammeln
// geschieht) stehen im Graphen des Projekts – hier werden nur die Ereignisse gemeldet
void Server::updateSideGame(double now) {
    const SideRules& side = *sideRules();
    const float goalY = sideStandHeight(defense_.nexusX, world_.places().nexus ? world_.places().nexus->y + 1.0f : 1e9f);
    for (size_t i = 0; i < pickups_.size(); ++i) // Aufsammelbares kommt wieder
        if (pickupBackAt_[i] != 0 && now >= pickupBackAt_[i]) {
            pickupBackAt_[i] = 0;
            defense_.pickupsTaken &= ~(1u << i);
            defenseDirty_ = true;
        }
    for (size_t id = 0; id < clients_.size(); ++id) {
        Client& c = clients_[id];
        if (!c.active || c.npc) continue;
        if (c.powersUntil > 0 && now >= c.powersUntil) { // Fähigkeit auf Zeit ist abgelaufen
            c.state.powers = 0;
            c.powersUntil = 0;
        }
        if (!c.life.alive()) continue;
        const Vec3& feet = c.state.feet;
        // Absturz und Ziel: einmal melden, erst wieder nach dem Verlassen
        const bool fell = feet.y < side.abyss;
        if (fell && !c.fell) fireLogic(LogicEvent::PlayerFell, {(double)id});
        c.fell = fell;
        const bool atGoal = std::abs(feet.x - defense_.nexusX) < kGoalReach && std::abs(feet.y - goalY) < 3.0f;
        if (atGoal && !c.atGoal) fireLogic(LogicEvent::GoalReached, {(double)id});
        c.atGoal = atGoal;
        for (size_t p = 0; p < pickups_.size(); ++p) {
            const Vec3& at = pickups_[p].position;
            if (pickupBackAt_[p] != 0 || std::abs(feet.x - at.x) > kPickupReach || feet.y > at.y + 2.0f || feet.y + 1.8f < at.y)
                continue;
            pickupBackAt_[p] = now + kPickupSeconds;
            defense_.pickupsTaken |= 1u << p;
            defenseDirty_ = true;
            fireLogic(LogicEvent::PickedUp, {(double)id, (double)pickups_[p].kind});
        }
        // Gegner berühren: von oben besiegt man sie und federt ab, sonst treffen sie
        const float facing = c.state.yaw >= 0 ? 1.0f : -1.0f;
        for (Monster& m : monsters_) {
            if (!m.life.alive()) continue;
            const MonsterDef& def = defOf(m);
            const Vec3& mf = m.state.feet;
            if (std::abs(feet.x - mf.x) > kPlayerRadius + def.radius || feet.y > mf.y + def.height || feet.y + 1.8f < mf.y)
                continue;
            if (c.state.velY < -0.5f && feet.y > mf.y + def.height * 0.45f) {
                defeatMonster(m, now);
                c.state.velY = side.jumpSpeed() * kStompBounce; // Taste gehalten: hoch hinaus, sonst kappt sideStep
                c.state.onGround = false;
                c.state.sideFlags = (uint8_t)((c.state.sideFlags | kSideRising) & ~kSideAirJumped);
                serverLog("{} ist auf ein {} gesprungen", c.name, def.name);
                fireLogic(LogicEvent::EnemyDefeated, {(double)m.id, (double)id, (double)m.kind});
            } else if (c.life.vulnerable(now)) {
                const float away = feet.x >= mf.x ? 1.0f : -1.0f;
                c.state.velForward = away * 6.0f * facing; // Rückstoß weg vom Gegner (velForward zählt in Blickrichtung)
                c.state.velY = 7.0f;
                c.state.onGround = false;
                c.state.sideFlags &= (uint8_t)~kSideRising;
                if (applyHit(c.life, m.damage, kMonsterAttacker, now)) {
                    c.life.respawnAt = now + kDefenseRespawnSeconds;
                    serverLog("{} wurde von einem {} besiegt", c.name, def.name);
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
    guardsDefeated_.insert(m.entity); // bleibt besiegt, bis eine neue Partie beginnt (bzw. die Logik sie neu aufstellt)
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
    if (attackBlocked(boxes_, client.state.feet, m.state.feet)) return; // nicht durch Wände
    if (client.swingCredit < 1.0f) return;
    client.swingCredit -= 1.0f;
    ++client.chops; // Animation bei den anderen
    const int damage = damageAfterArmor(attackDamage(client.inventory.equipment()), 0);
    m.life.health = std::max(0, m.life.health - damage);
    m.life.lastAttacker = (uint8_t)(&client - clients_.data());
    m.life.lastHurtAt = now; // Wachen bemerken und verfolgen ihren Angreifer danach weiter (rules/Defense.h)
    m.knock = knockbackFrom(client.state.feet, m.state.feet);
    if (m.life.alive()) return;
    defeatMonster(m, now);
    serverLog("{} hat ein {} besiegt", client.name, defOf(m).name);
    // Belohnung und alles Weitere regelt der Graph (Ereignis "Gegner wurde besiegt")
    fireLogic(LogicEvent::EnemyDefeated, {(double)m.id, (double)(&client - clients_.data()), (double)m.kind});
    runLogic(now);
}

bool Server::nearBox(const Vec3& p, float distance) const {
    for (const BoxCollider& box : boxes_) {
        const float cx = std::clamp(p.x, box.minX, box.maxX), cz = std::clamp(p.z, box.minZ, box.maxZ);
        if (std::hypot(p.x - cx, p.z - cz) < distance) return true;
    }
    return false;
}

// Auf offenem Gelände: Richtung zum nächsten Feld etwas verändern, damit die Gruppe breit statt im Gänsemarsch läuft.
// Nachbarn näher als kSpreadRadius schieben weg (je näher, desto stärker, wie bei Schwärmen), dazu pendelt jeder
// langsam um ein paar Grad hin und her (eigener Takt aus der ID – bleibt begrenzt, driftet nicht ab)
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
        // genau übereinander: nach der ID zur Seite
        const Vec3 unit = dist > 1e-3f ? d * (1.0f / dist) : Vec3{m.id < o.id ? 1.0f : -1.0f, 0, 0};
        away = away + unit * (1.0f - dist / kSpreadRadius);
    }
    const Vec3 side{-dir.z, 0, dir.x};
    const float sway = 0.25f * std::sin((float)now * 0.35f + (float)m.id * 1.7f);
    Vec3 want = dir + away * 1.2f + side * sway;
    // nie zurück: höchstens quer zum Weg (sonst stauen sich die hinteren)
    const float ahead = want.x * dir.x + want.z * dir.z;
    if (ahead < 0.2f) want = want + dir * (0.2f - ahead);
    const float wl = length(want);
    return m.state.feet + want * (3.0f / std::max(wl, 1e-3f));
}

void Server::updateMonsters(double now) {
    // Nachschub aus dem Dorf
    const int alive = (int)std::ranges::count_if(monsters_, [](const Monster& m) { return m.life.alive(); });
    if (monstersToSpawn_ > 0 && now >= nextSpawnAt_ && alive < kMaxMonsters) {
        spawnMonster(now);
        --monstersToSpawn_;
        nextSpawnAt_ = now + wave_.interval;
    }

    const Vec3 nexus{defense_.nexusX, world_.terrain().heightAt(defense_.nexusX, defense_.nexusZ), defense_.nexusZ};
    std::vector<Vec3> others, crowd;
    int busy = 0; // Gegner, die in diesem Tick etwas tun (alle außer ruhenden Wachen)
    for (Monster& m : monsters_) {
        if (!m.life.alive()) continue;
        if (sideRules()) { // Seitenansicht: alle laufen Streife
            updateSideMonster(m, now);
            ++busy;
            continue;
        }
        const MonsterDef& def = defOf(m);
        // Ziele: Spieler in der Nähe (eine Bedrohung), sonst der Nexus. Wachen: nur wer im Umkreis ihres Platzes
        // bleibt; wer sie eben geschlagen hat, den bemerken und verfolgen sie doppelt so weit
        const float keen = m.guard && now - m.life.lastHurtAt < 5.0 ? 2.0f : 1.0f;
        std::vector<NpcTarget> enemies;
        for (size_t i = 0; i < clients_.size(); ++i) {
            const Client& c = clients_[i];
            if (!c.active || c.npc || !c.life.vulnerable(now)) continue;
            if (length(Vec3{c.state.feet.x - m.state.feet.x, 0, c.state.feet.z - m.state.feet.z}) >= def.aggroRange * keen)
                continue;
            if (m.guard && std::hypot(c.state.feet.x - m.home.x, c.state.feet.z - m.home.z) > kGuardLeash * keen) continue;
            enemies.push_back({(uint8_t)i, c.state.feet});
        }
        const float toHome = m.guard ? std::hypot(m.home.x - m.state.feet.x, m.home.z - m.state.feet.z) : 0.0f;
        if (m.guard && enemies.empty() && m.strikeIn < 0 && toHome < 0.6f && length(m.knock) < 0.1f) {
            restGuard(m);
            continue;
        }
        ++busy;
        // Ohne Spieler in der Nähe: dem Flussfeld nach (um die Bauten herum bzw. durch die schwächste Stelle). Ein
        // Bauteil, das den nächsten Schritt versperrt, wird angegriffen; ebenso, wer zu lange festhängt
        NpcAction action;
        uint16_t pieceTarget = 0;
        const float toNexus = length(Vec3{nexus.x - m.state.feet.x, 0, nexus.z - m.state.feet.z});
        const bool atNexus = !m.guard && toNexus <= kNexusRadius + def.reach + 0.9f;
        uint16_t blocker = 0;
        if (!enemies.empty() || atNexus) {
            action = thinkNpc(m.brain, m.state, nexus, enemies, def.swingSeconds, false);
        } else if (m.guard) { // niemand mehr da: geradewegs zurück an ihren Platz (das Flussfeld führt zum Nexus)
            float unused = 0;
            action = steerNpc(m.brain, m.state, m.home, unused);
        } else {
            Vec3 next;
            flow_.steer(m.state.feet, next, blocker);
            if (blocker == 0 && !nearBox(m.state.feet, 3.0f)) next = spreadOut(m, next, now);
            float unused = 0; // festhängen zählt unten für alle Gegner gleich
            action = steerNpc(m.brain, m.state, next, unused);
        }
        // Bauteil im Weg (bzw. festgehangen – auch hinter einem Spieler her: das nächste in Reichweite) und nah
        // genug: stehen bleiben, zuschlagen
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
        action.command.buttons &= (uint8_t)~kButtonSprint; // Waldwesen gehen nur (man kann ihnen davonlaufen)
        if (m.strikeIn >= 0) { // beim Hieb stehen bleiben, die Richtung steht fest (so kann man ausweichen)
            action.command.buttons = 0;
            action.command.yaw = m.strikeYaw;
            action.attackTarget = -1;
            pieceTarget = 0;
        }

        // Andere Figuren als Hindernisse: Spieler wie zwischen Spielern, die übrigen Gegner mit ihrem breiten Körper
        // (sonst stehen die Modelle ineinander); Gegner dürfen von draußen herein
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
                        .logs = logs_, .boxes = boxes_, .felled = forest_.felledFlags(), .throughDoors = false, .roamFree = true, .speedFactor = m.speed});
        const float moved = length(Vec3{m.state.feet.x - before.x, 0, m.state.feet.z - before.z});
        m.moving = moved > 0.3f * kTickDt;
        // Fortschritt zum Ziel: zum Spieler der Abstand, sonst die Wegkosten im Flussfeld (Umwege um Bauten zählen als
        // Fortschritt). Sinkt das 4 s lang nicht um wenigstens 0,5, hängt er fest (an einer Wand entlangrutschen
        // zählt also nicht) – dann greift er oben das nächste Bauteil an
        float progress = m.guard ? 1e9f : flow_.cost(m.state.feet);
        if (!enemies.empty() || progress >= 1e8f) {
            progress = 1e9f;
            for (const NpcTarget& e : enemies)
                progress = std::min(progress, length(Vec3{e.feet.x - m.state.feet.x, 0, e.feet.z - m.state.feet.z}));
            if (enemies.empty()) progress = m.guard ? toHome : toNexus;
        }
        if (atNexus || progress < m.progressRef - 0.5f) {
            m.progressRef = progress;
            if (pieceTarget == 0) m.stuckFor = 0;
        } else {
            m.stuckFor += kTickDt;
        }
        if (progress > m.progressRef) m.progressRef = std::max(m.progressRef, progress - 0.5f); // Ziel gewechselt

        // Hieb beginnen: ausholen (die Clients zeigen es über swings), getroffen wird erst nach kMonsterStrikeAt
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
    // Besiegte verschwinden nach der Sterbeanimation
    std::erase_if(monsters_, [&](const Monster& m) { return !m.life.alive() && now >= m.removeAt; });
    // Ruhen alle (nur Wachen an ihrem Platz, keiner liegt besiegt da), genügt den Clients ein seltener Stand
    monstersQuiet_ = busy == 0 && std::ranges::all_of(monsters_, [](const Monster& m) { return m.life.alive(); });
    const int left = waveMonsters() + monstersToSpawn_; // Wachen zählen nicht zur Welle
    if (left != defense_.enemiesLeft) {
        defense_.enemiesLeft = (uint8_t)std::min(left, 255);
        defenseDirty_ = true;
    }
}

// Ende des Ausholens: die Hand ist vorn. Ein Spieler wird nur getroffen, wenn er noch in Reichweite und in der Richtung
// des Hiebs steht (zurücktreten oder zur Seite springen weicht aus); Bauteile und Nexus bewegen sich nicht
void Server::finishStrike(Monster& m, double now) {
    m.strikeIn = -1;
    const MonsterDef& def = defOf(m);
    if (m.strikePlayer >= 0) {
        m.missed = true; // bis ein Treffer feststeht
        Client& target = clients_[(size_t)m.strikePlayer];
        const Vec3 d{target.state.feet.x - m.state.feet.x, 0, target.state.feet.z - m.state.feet.z};
        const float off = std::abs(std::remainder(std::atan2(d.x, -d.z) - m.strikeYaw, 2.0f * kPi));
        const bool aimed = length(d) < 0.5f || off <= kAttackAim;
        if (target.active && target.life.vulnerable(now) && aimed &&
            inAttackRange(m.state.feet, target.state.feet, 0.3f) &&
            !attackBlocked(boxes_, m.state.feet, target.state.feet)) { // nicht durch Wände
            m.missed = false;
            const int armor = equipmentStats(target.inventory.equipment()).armor;
            wakeUp(target); // ein Treffer weckt
            if (applyHit(target.life, damageAfterArmor(m.damage, armor), kMonsterAttacker, now)) {
                target.life.respawnAt = now + kDefenseRespawnSeconds;
                serverLog("{} wurde von einem {} besiegt", target.name, def.name);
                fireLogic(LogicEvent::PlayerDefeated, {(double)m.strikePlayer});
            }
        }
    } else if (m.strikePiece != 0) {
        // Bauteil (Holz und Stein halten mehr aus als Spieler: anderthalbfacher Schaden je Hieb)
        if (hitPiece(m.strikePiece, m.damage + m.damage / 2)) m.stuckFor = 0;
    } else if (m.strikeNexus && defense_.nexusHealth > 0) {
        // Was daraus folgt (Niederlage), regelt der Graph – erst nach der Schleife über die Gegner (runLogic)
        defense_.nexusHealth = (uint16_t)std::max(0, (int)defense_.nexusHealth - m.nexusDamage);
        defenseDirty_ = true;
        fireLogic(LogicEvent::NexusHit, {(double)defense_.nexusHealth});
        if (defense_.nexusHealth == 0) fireLogic(LogicEvent::NexusDestroyed);
    }
}

void Server::updateDefense(double now) {
    if (activeCount() == 0) return; // niemand da: die Partie ruht (Gegner greifen keinen leeren Nexus an)
    defense_.voters = (uint8_t)activeCount();
    defense_.ready = (uint8_t)readyCount();
    // Hier entscheidet nichts mehr selbst: die Bausteine melden, was passiert ist, die Regeln des Projekts folgen
    // daraus (ServerLogic.cpp). Je Tick kostet das ein paar Vergleiche, Logik läuft nur bei einem Ereignis.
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
    runLogic(now);
    // Gegner einer Welle und von der KI gerufene (Chat "/ki") laufen in jeder Phase
    if (!monsters_.empty() || monstersToSpawn_ > 0) updateMonsters(now);
    if (sideRules()) updateSideGame(now);
    if (waveActive_ && monstersToSpawn_ == 0 && defense_.enemiesLeft == 0) {
        waveActive_ = false;
        fireLogic(LogicEvent::WaveDefeated);
    }
    runLogic(now);
    if (tick_ % kTickRate == 0 && resourceField_.update(now)) resourcesDirty_ = true; // Nachwachsen
    if (resourcesDirty_ || tick_ % kTickRate == kTickRate / 3) sendResources(now);
    if (buildingsDirty_ || tick_ % (2 * kTickRate) == kTickRate / 2) sendBuildings();
    if (defenseDirty_ || tick_ % kDefenseInterval == 0) sendDefense();
    // Gegner 20-mal je s; stehen nur ruhende Wachen da, zweimal je s (30 Wachen wären sonst ~8 KB/s je Spieler)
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
