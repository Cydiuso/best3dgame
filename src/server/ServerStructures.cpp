// Structures on the server (rules/Structure.h): things that stand in a match – what the rules of the project place
// ("Place structure"), what its map brings (scene asset "structure") and what players build from the templates that
// allow it (build mode of the game, node "Player places a structure"). Enemies with the order to attack one march to
// it and strike it, and strike what stands in their way (updateMonsters, ServerMatch.cpp); here: placing, moving,
// tearing down, owners, lying in one, health, the events for the rules, the collision, the paths to them and what
// goes to the clients. Part of the class Server (Server.h).
#include "server/Server.h"

#include <algorithm>
#include <cmath>

#include "server/ServerLog.h"

Server::Structure* Server::structureById(uint16_t id) {
    for (Structure& s : structures_)
        if (s.id == id) return &s;
    return nullptr;
}

Server::Structure* Server::structureNamed(std::string_view name) {
    if (name.empty()) return nullptr; // (those players build have no name)
    for (Structure& s : structures_)
        if (s.name == name) return &s;
    return nullptr;
}

Server::Structure* Server::structureByText(double text) {
    const int index = (int)text;
    if (index < 0 || (size_t)index >= logicTexts_.size()) return nullptr;
    return structureNamed(logicTexts_[(size_t)index]);
}

std::vector<StructureView> Server::structureViews() const {
    std::vector<StructureView> views;
    views.reserve(structures_.size());
    for (const Structure& s : structures_) {
        StructureView v = s;
        v.owner = 255; // who it belongs to, if they are here
        if (!s.ownerKey.empty())
            for (size_t i = 0; i < clients_.size(); ++i)
                if (clients_[i].connected() && clients_[i].key == s.ownerKey) v.owner = (uint8_t)i;
        views.push_back(v);
    }
    return views;
}

Server::Structure& Server::addStructure(const StructureView& spot, std::string_view name) {
    const StructureDef& def = structureDefs_[spot.kind];
    Structure s;
    static_cast<StructureView&>(s) = spot;
    s.id = nextStructureId_++;
    if (nextStructureId_ == 0) nextStructureId_ = 1;
    s.health = s.maxHealth = (uint16_t)def.health;
    s.grid = def.inGrid();
    s.name = std::string(name);
    structures_.push_back(std::move(s));
    return structures_.back();
}

Server::Structure* Server::placeStructure(int kind, float x, float z, std::string_view name, std::string& problem,
                                          float yaw) {
    if (kind < 0 || (size_t)kind >= structureDefs_.size() || !structureDefs_[(size_t)kind].structure) {
        problem = "the template is not one of the base type Structure";
        return nullptr;
    }
    const StructureDef& def = structureDefs_[(size_t)kind];
    const std::string wanted(name.empty() ? shownName(def.name) : name); // (without a name: that of its template)
    Structure* existing = structureNamed(wanted);
    StructureView spot;
    spot.kind = (uint8_t)kind;
    setStructureSpot(spot, def, x, z, yaw, world_.terrain());
    problem = plainText(structureSpotProblem(world_, structureViews(), structureDefs_, spot, {}, existing ? existing->id : 0));
    if (!problem.empty()) return nullptr;
    if (existing) { // it moves and keeps its health (as a share, should the template be another one)
        const float share = existing->maxHealth > 0 ? (float)existing->health / (float)existing->maxHealth : 1.0f;
        existing->kind = (uint8_t)kind;
        existing->position = spot.position;
        existing->yaw = spot.yaw;
        existing->i = spot.i, existing->j = spot.j, existing->dir = spot.dir;
        existing->grid = def.inGrid();
        existing->maxHealth = (uint16_t)def.health;
        existing->health = (uint16_t)(def.health > 0 ? std::max(1, (int)std::lround(share * (float)def.health)) : 0);
        existing->entity = 0; // (no longer where the map put it)
        serverLog("Structure \"{}\" moved to ({:.0f}, {:.0f})", existing->name, x, z);
    } else {
        existing = &addStructure(spot, wanted);
        serverLog("Structure \"{}\" ({}) placed at ({:.0f}, {:.0f}) with {} health", existing->name, def.name, x, z,
                  def.health);
    }
    structuresChanged();
    return existing;
}

Server::Structure* Server::buildStructure(Client& client, const StructureView& spot, std::string& problem) {
    if ((size_t)spot.kind >= structureDefs_.size() || !structureDefs_[spot.kind].placeable) {
        problem = "players cannot place this";
        return nullptr;
    }
    const StructureDef& def = structureDefs_[spot.kind];
    if (client.life.health <= 0 || match_.phase == PhaseKind::Won || match_.phase == PhaseKind::Lost) {
        problem = "not now";
        return nullptr;
    }
    // Only nearby (where you stand right now), not anywhere on the map
    if (std::hypot(spot.position.x - client.state.feet.x, spot.position.z - client.state.feet.z) > kBuildReach + 1.5f) {
        problem = "too far away";
        return nullptr;
    }
    const uint8_t self = (uint8_t)(&client - clients_.data());
    const std::vector<StructureView> views = structureViews();
    // One more than a player may have: their oldest gives way (a bed moves)
    const int replaced = replacedStructure(views, def, spot.kind, self);
    std::vector<Vec3> people;
    for (const Client& o : clients_)
        if (o.active && o.life.alive() && !(o.state.lying && &o == &client)) people.push_back(o.state.feet);
    for (const Monster& m : monsters_)
        if (m.life.alive()) people.push_back(m.state.feet);
    problem = plainText(structureSpotProblem(world_, views, structureDefs_, spot, people,
                                             replaced >= 0 ? views[(size_t)replaced].id : (uint16_t)0));
    if (!problem.empty()) return nullptr;
    // Cost from the bag (all or nothing)
    Inventory paid = client.inventory;
    for (const Ingredient& in : def.cost)
        if (in.item != 0 && !removeItems(paid, in.item, in.count)) {
            problem = "not enough resources";
            return nullptr;
        }
    if (paid != client.inventory) {
        client.inventory = paid;
        ++client.inventoryRevision;
        ++client.inventoryGrants;
    }
    if (replaced >= 0) {
        wakeUp(client); // if you are lying in it right now, you get up first
        structures_.erase(structures_.begin() + replaced);
    }
    Structure& s = addStructure(spot, {});
    s.built = true;
    if (def.perPlayer > 0) s.ownerKey = client.key;
    structuresChanged();
    if (!def.inGrid()) // (walls by the dozen would fill the log)
        serverLog("{} {} a {} at ({:.0f}, {:.0f})", client.name, replaced >= 0 ? "moved" : "placed", def.name,
                  spot.position.x, spot.position.z);
    fireLogic(LogicEvent::StructureBuilt, {(double)self, (double)spot.kind, (double)spot.position.x, (double)spot.position.z});
    return &structures_.back();
}

void Server::handlePlaceStructure(Client& client, int kind, int posX, int posZ, int direction) {
    if (kind < 0 || (size_t)kind >= structureDefs_.size() || !structureDefs_[(size_t)kind].placeable) return;
    const StructureDef& def = structureDefs_[(size_t)kind];
    StructureView spot;
    spot.kind = (uint8_t)kind;
    if (def.inGrid()) { // its cell or edge, as the client snapped it
        spot.i = (int16_t)posX;
        spot.j = (int16_t)posZ;
        spot.dir = (uint8_t)(def.grid == StructureGrid::Edge ? direction & 1 : direction & 3);
        spot.position = gridCenter(def, spot.i, spot.j, spot.dir, world_.terrain());
        spot.yaw = (float)spot.dir * kPi * 0.5f;
    } else {
        setStructureSpot(spot, def, (float)posX * 0.1f, (float)posZ * 0.1f, (float)(int8_t)direction / 256.0f * 2.0f * kPi,
                         world_.terrain());
    }
    std::string problem;
    buildStructure(client, spot, problem); // (the client checked the same and told the player)
}

void Server::handleRemoveStructure(Client& client, int id) {
    if (client.life.health <= 0 || match_.phase == PhaseKind::Attack) return; // no tearing down during the attack
    Structure* s = structureById((uint16_t)id);
    if (!s || !defOf(*s).placeable) return;
    if (!s->ownerKey.empty() && s->ownerKey != client.key) return; // (it belongs to someone else)
    if (std::hypot(s->position.x - client.state.feet.x, s->position.z - client.state.feet.z) > kBuildReach + 1.5f) return;
    // The share of the cost its template gives back (rounded down)
    for (const Ingredient& in : defOf(*s).cost)
        if (const int back = in.item != 0 ? defOf(*s).givesBack(in) : 0; back > 0 && addItem(client.inventory, in.item, back) > 0) {
            ++client.inventoryRevision;
            ++client.inventoryGrants;
        }
    const double kind = s->kind, x = s->position.x, z = s->position.z;
    removeStructure(s->id);
    fireLogic(LogicEvent::StructureTornDown, {(double)(&client - clients_.data()), kind, x, z});
}

void Server::handleLieDown(Client& client, int id) {
    if (!client.life.alive() || client.state.lying) return;
    const Structure* s = structureById((uint16_t)id);
    if (!s || defOf(*s).rest <= 0) return;
    if (!s->ownerKey.empty() && s->ownerKey != client.key) return; // (the bed of someone else)
    // Some slack (delay): the client checks kRestReach exactly
    if (std::hypot(s->position.x - client.state.feet.x, s->position.z - client.state.feet.z) > kRestReach + 1.0f) return;
    client.state = restingState(world_, defOf(*s), *s, client.state);
    client.restRegen = defOf(*s).rest;
}

void Server::wakeUp(Client& client) {
    if (!client.state.lying) return;
    // Out to the right side; only the structures that stand free count for this (not obstaclesFor: its buffer may be
    // in use)
    standUpFromBed(client.state, client.state.yaw + kPi * 0.5f, world_, {.furniture = furniture_});
}

const Server::Structure* Server::spawnStructure(const Client& client) const {
    if (client.key.empty()) return nullptr; // (a computer player: nothing belongs to it)
    for (const Structure& s : structures_)
        if (s.ownerKey == client.key && defOf(s).spawn) return &s;
    return nullptr;
}

PlayerState Server::ownSpawn(const Client& client) {
    const Structure* s = spawnStructure(client);
    if (!s) return startSpawn(&client);
    // Next to it, view like it; outside its collision
    Vec3 p = spawnBeside(defOf(*s), *s);
    world_.resolveCollision(p, 0.5f);
    clampToArea(world_.settings(), p.x, p.z);
    return spawnPlayerState(world_, p.x, p.z, s->yaw);
}

int Server::ownedStructures(const Client& client, int kind) const {
    if (client.key.empty()) return 0;
    return (int)std::ranges::count_if(structures_, [&](const Structure& s) {
        return s.ownerKey == client.key && (kind < 0 || s.kind == kind);
    });
}

void Server::removeStructure(uint16_t id) {
    const Structure* s = structureById(id);
    if (!s) return;
    if (defOf(*s).rest > 0) // whoever lies in it gets up first
        for (Client& c : clients_)
            if (c.active && c.state.lying && std::hypot(c.state.feet.x - s->position.x, c.state.feet.z - s->position.z) < 2.0f)
                wakeUp(c);
    std::erase_if(structures_, [&](const Structure& o) { return o.id == id; });
    structuresChanged();
}

void Server::setStructureHealth(Structure& s, int health) {
    if (s.maxHealth <= 0) return; // (one that cannot be hurt has none)
    if (health <= 0) {
        removeStructure(s.id);
        return;
    }
    s.health = (uint16_t)std::min(health, (int)s.maxHealth);
    structuresDirty_ = true;
}

bool Server::hitStructure(Structure& s, int damage, uint16_t enemy) {
    if (s.maxHealth <= 0 || s.health <= 0 || damage <= 0) return false;
    s.health = (uint16_t)std::max(0, (int)s.health - damage);
    structuresDirty_ = true; // only the health: send, save later (collision and paths stay until it is gone)
    // What follows from it (a message, defeat) is up to the rules – they run after the loop over the enemies (runLogic)
    const double name = logicTextOf(s.name);
    fireLogic(LogicEvent::StructureHit, {name, (double)s.health, (double)enemy});
    if (s.health == 0) fireLogic(LogicEvent::StructureDestroyed, {name, (double)s.position.x, (double)s.position.z});
    return s.health == 0;
}

void Server::sweepStructures() {
    const size_t gone = std::erase_if(structures_, [&](const Structure& s) {
        if (s.maxHealth <= 0 || s.health > 0) return false;
        if (s.name.empty()) serverLog("A structure ({}) was destroyed", defOf(s).name);
        else serverLog("Structure \"{}\" was destroyed", s.name);
        return true;
    });
    if (gone > 0) structuresChanged();
}

int Server::lookTemplate(std::string_view lookKey) const {
    for (size_t k = 0; k < structureDefs_.size(); ++k)
        if (structureDefs_[k].structure && lookKey == structureLookKey(structureDefs_[k].look)) return (int)k;
    return -1;
}

void Server::placeMapStructures() {
    // What the rules placed and what the map placed goes; what players built stays over a new match
    std::erase_if(structures_, [](const Structure& s) { return !s.built; });
    if (scene_) {
        const auto firstStructure = std::ranges::find_if(structureDefs_, [](const StructureDef& d) { return d.structure; });
        size_t placed = 0;
        for (const PlacedStructure& p : scene_->structures(world_.terrain())) {
            if (structures_.size() >= (size_t)kMaxStructures) {
                serverLog("Map: more than {} structures - the rest is left out", kMaxStructures);
                break;
            }
            // Template with its name ("look:KEY" from an older scene: the first with that look); without a name or
            // unknown: the first of the base type
            int kind = p.templateName.starts_with("look:") ? lookTemplate(std::string_view(p.templateName).substr(5))
                                                           : project_.templateIndex(p.templateName);
            if (kind < 0 || !structureDefs_[(size_t)kind].structure) {
                if (firstStructure == structureDefs_.end() || p.templateName.starts_with("look:")) {
                    serverLog("Map: structure #{} (\"{}\") is left out - the project has no template for it", p.entity, p.name);
                    continue;
                }
                kind = (int)(firstStructure - structureDefs_.begin());
                if (!p.templateName.empty())
                    serverLog("Map: structure #{} names the template \"{}\", which is no structure of the project - \"{}\" applies",
                              p.entity, p.templateName, firstStructure->name);
            }
            const StructureDef& def = structureDefs_[(size_t)kind];
            StructureView spot;
            spot.kind = (uint8_t)kind;
            setStructureSpot(spot, def, p.position.x, p.position.z, p.yaw, world_.terrain());
            if (!def.inGrid()) spot.position.y = p.position.y; // (as the map has it: on a platform)
            // Two in the same spot of the grid (placed on top of each other in the editor): only the first counts
            if (def.inGrid() && std::ranges::any_of(structures_, [&](const Structure& o) {
                    const StructureDef& other = defOf(o);
                    return other.grid == def.grid && o.i == spot.i && o.j == spot.j &&
                           (def.grid == StructureGrid::Edge ? o.dir == spot.dir : other.hasBox() == def.hasBox());
                }))
                continue;
            addStructure(spot, p.name).entity = p.entity;
            ++placed;
        }
        if (placed > 0) serverLog("Match: {} structures placed from the map", placed);
    }
    structuresChanged();
}

void Server::structuresChanged() {
    structuresDirty_ = true;
    matchSave_ = true;
    ++structuresRevision_;
    flows_.clear(); // (the paths to them: anew when an enemy next asks)
    for (Client& c : clients_) c.wayAt = -1; // (and the ways of the computer players)
    mergeBoxes();   // their collision
}

void Server::sendStructures() {
    if (structuresDirty_) ++structuresRevision_; // (health changed: a new state for the clients)
    structuresDirty_ = false;
    // In parts that fit into a packet each
    const std::vector<StructureView> views = structureViews();
    std::vector<StructuresMsg> parts(1);
    int bytes = 0;
    for (const StructureView& v : views) {
        const int size = structureWireSize(v);
        if (bytes + size > kStructureBytesPerMsg || parts.back().structures.size() >= 255) {
            parts.emplace_back();
            bytes = 0;
        }
        parts.back().structures.push_back(v);
        bytes += size;
    }
    for (size_t part = 0; part < parts.size(); ++part) {
        parts[part].revision = structuresRevision_;
        parts[part].part = (uint8_t)part;
        parts[part].parts = (uint8_t)parts.size();
        sendToAll(parts[part]);
    }
}

const FlowField& Server::flowTo(const Structure& s) {
    for (const Flow& f : flows_)
        if (f.structure == s.id) return f.field;
    const double start = nowSeconds();
    flows_.push_back({.structure = s.id});
    flows_.back().field.build(world_, structureViews(), structureDefs_, s.position, defOf(s).radius, s.id);
    const double ms = (nowSeconds() - start) * 1000.0;
    if (ms > 5.0)
        serverLog("Pathfinding to \"{}\": {} cells in {:.1f} ms", s.name.empty() ? defOf(s).name : s.name,
                  flows_.back().field.cellCount(), ms);
    return flows_.back().field;
}
