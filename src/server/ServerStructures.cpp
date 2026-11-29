// Structures on the server (rules/Structure.h): things with health that the rules of the project place ("Place
// structure") or its map brings (scene asset "structure"). Enemies with the order to attack one march to it and strike
// it (updateMonsters, ServerDefense.cpp); here: placing, moving, removing, health, the events for the rules, the paths
// to them and what goes to the clients. Part of the class Server (Server.h).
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
    for (const Structure& s : structures_)
        views.push_back({.id = s.id,
                         .kind = s.kind,
                         .position = s.position,
                         .yaw = s.yaw,
                         .health = (uint16_t)std::clamp(s.health, 0, 65535),
                         .maxHealth = (uint16_t)std::clamp(s.maxHealth, 0, 65535)});
    return views;
}

std::vector<KeepClear> Server::takenSpots() const {
    std::vector<KeepClear> taken;
    taken.reserve(structures_.size());
    for (const Structure& s : structures_) taken.push_back({s.position.x, s.position.z, defOf(s).radius});
    return taken;
}

Server::Structure* Server::placeStructure(int kind, float x, float z, std::string_view name, std::string& problem) {
    if (kind < 0 || (size_t)kind >= structureDefs_.size() || !structureDefs_[(size_t)kind].structure) {
        problem = "the template is not one of the base type Structure";
        return nullptr;
    }
    const StructureDef& def = structureDefs_[(size_t)kind];
    const std::string wanted(name.empty() ? std::string_view(def.name) : name); // (without a name: that of its template)
    Structure* existing = structureNamed(wanted);
    if (!existing && structures_.size() >= (size_t)kMaxStructures) {
        problem = "there are too many structures";
        return nullptr;
    }
    // What is taken: the other structures and the beds
    std::vector<KeepClear> taken;
    for (const Structure& s : structures_)
        if (&s != existing) taken.push_back({s.position.x, s.position.z, defOf(s).radius});
    for (const auto& [key, bed] : beds_) taken.push_back({bed.x, bed.z, kBedClear});
    problem = plainText(structureSpotProblem(world_, x, z, def.radius, taken));
    if (!problem.empty()) return nullptr;
    const Vec3 position{x, world_.terrain().heightAt(x, z), z};
    if (existing) { // it moves and keeps its health (as a share, should the template be another one)
        const float share = existing->maxHealth > 0 ? (float)existing->health / (float)existing->maxHealth : 1.0f;
        existing->kind = (uint8_t)kind;
        existing->position = position;
        existing->maxHealth = def.health;
        existing->health = def.health > 0 ? std::max(1, (int)std::lround(share * (float)def.health)) : 0;
        existing->entity = 0; // (no longer where the map put it)
        serverLog("Structure \"{}\" moved to ({:.0f}, {:.0f})", existing->name, x, z);
    } else {
        Structure s{.id = nextStructureId_++, .kind = (uint8_t)kind, .name = wanted, .position = position,
                    .health = def.health, .maxHealth = def.health};
        if (nextStructureId_ == 0) nextStructureId_ = 1;
        structures_.push_back(std::move(s));
        existing = &structures_.back();
        serverLog("Structure \"{}\" ({}) placed at ({:.0f}, {:.0f}) with {} health", existing->name, def.name, x, z,
                  def.health);
    }
    structuresChanged();
    return existing;
}

void Server::removeStructure(uint16_t id) {
    if (std::erase_if(structures_, [&](const Structure& s) { return s.id == id; }) > 0) structuresChanged();
}

void Server::setStructureHealth(Structure& s, int health) {
    if (s.maxHealth <= 0) return; // (one that cannot be hurt has none)
    if (health <= 0) {
        removeStructure(s.id);
        return;
    }
    s.health = std::min(health, s.maxHealth);
    structuresDirty_ = true;
}

void Server::hitStructure(Structure& s, int damage, const Monster& by) {
    if (s.maxHealth <= 0 || s.health <= 0 || damage <= 0) return;
    s.health = std::max(0, s.health - damage);
    structuresDirty_ = true;
    // What follows from it (a message, defeat) is up to the rules – they run after the loop over the enemies (runLogic)
    const double name = logicTextOf(s.name);
    fireLogic(LogicEvent::StructureHit, {name, (double)s.health, (double)by.id});
    if (s.health == 0) fireLogic(LogicEvent::StructureDestroyed, {name, (double)s.position.x, (double)s.position.z});
}

void Server::sweepStructures() {
    const size_t gone = std::erase_if(structures_, [](const Structure& s) {
        if (s.maxHealth <= 0 || s.health > 0) return false;
        serverLog("Structure \"{}\" was destroyed", s.name);
        return true;
    });
    if (gone > 0) structuresChanged();
}

void Server::placeMapStructures() {
    structures_.clear();
    if (scene_) {
        const auto firstStructure = std::ranges::find_if(structureDefs_, [](const StructureDef& d) { return d.structure; });
        for (const PlacedStructure& p : scene_->structures(world_.terrain())) {
            if (structures_.size() >= (size_t)kMaxStructures) {
                serverLog("Map: more than {} structures - the rest is left out", kMaxStructures);
                break;
            }
            // Template with its name; without a name or unknown: the first of the base type
            int kind = project_.templateIndex(p.templateName);
            if (kind < 0 || !structureDefs_[(size_t)kind].structure) {
                if (firstStructure == structureDefs_.end()) {
                    serverLog("Map: structure #{} (\"{}\") is left out - the project has no template of the base type Structure",
                              p.entity, p.name);
                    continue;
                }
                kind = (int)(firstStructure - structureDefs_.begin());
                if (!p.templateName.empty())
                    serverLog("Map: structure #{} names the template \"{}\", which is no structure of the project - \"{}\" applies",
                              p.entity, p.templateName, firstStructure->name);
            }
            const StructureDef& def = structureDefs_[(size_t)kind];
            structures_.push_back({.id = nextStructureId_++, .kind = (uint8_t)kind, .name = p.name, .position = p.position,
                                   .yaw = p.yaw, .health = def.health, .maxHealth = def.health, .entity = p.entity});
            if (nextStructureId_ == 0) nextStructureId_ = 1;
        }
        if (!structures_.empty()) serverLog("Match: {} structures placed from the map", structures_.size());
    }
    structuresChanged();
}

void Server::structuresChanged() {
    structuresDirty_ = true;
    defenseSave_ = true;
    flows_.clear(); // (the paths to them: anew when an enemy next asks)
}

void Server::sendStructures() {
    structuresDirty_ = false;
    sendToAll(StructuresMsg{structureViews()});
}

const FlowField& Server::flowTo(const Structure& s) {
    for (const Flow& f : flows_)
        if (f.structure == s.id) return f.field;
    const double start = nowSeconds();
    flows_.push_back({.structure = s.id});
    flows_.back().field.build(world_, pieces_, s.position, defOf(s).radius);
    const double ms = (nowSeconds() - start) * 1000.0;
    if (ms > 5.0) serverLog("Pathfinding to \"{}\": {} cells in {:.1f} ms", s.name, flows_.back().field.cellCount(), ms);
    return flows_.back().field;
}

void Server::rebuildFlow() {
    // Only the fields some enemy still follows; the others are dropped
    std::erase_if(flows_, [&](const Flow& f) {
        return !structureById(f.structure) || std::ranges::none_of(monsters_, [&](const Monster& m) {
            return m.life.alive() && m.order == Monster::Order::Attack && m.orderStructure == f.structure;
        });
    });
    for (Flow& f : flows_) {
        const Structure& s = *structureById(f.structure);
        f.field.build(world_, pieces_, s.position, defOf(s).radius);
    }
}
