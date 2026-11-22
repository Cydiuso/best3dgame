#include "scene/Scene.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <sstream>

#include "core/System.h"
#include "rules/Defense.h"
#include "world/Terrain.h"
#include "world/World.h"

namespace fs = std::filesystem;

namespace {
// Eingebaute Beispielszene (assets/szenen/sprunglauf: Level des Beispielprojekts "Sprunglauf"), von CMake eingebettet
const unsigned char kBuiltinSideLevel[] = {
#include "sprunglauf-szene.txt.inc"
};
constexpr std::string_view kBuiltinSideLevelName = "Sprunglauf";

// Arten wie in treeHeight/TreeModels: Laubbaum unter Variante 0,3 Birke, sonst Eiche; Nadelbaum unter 0,35 Kiefer
constexpr AssetDef kAssets[] = {
    {"gruppe", "Gruppe", "Allgemein", AssetKind::Group},
    {"spawn", "Spawnpunkt", "Allgemein", AssetKind::Spawn},
    {"dorf", "Gegnerdorf", "Allgemein", AssetKind::Village},
    // Gegner aus einer Vorlage des Projekts: der Asset-Browser zeigt unter "Vorlagen" je Vorlage eine Karte
    {"gegner", "Gegner", "Vorlagen", AssetKind::Enemy},
    {"baum.eiche", "Eiche", "Bäume", AssetKind::Tree, TreeType::Broadleaf, 0.3f, 1.0f},
    {"baum.birke", "Birke", "Bäume", AssetKind::Tree, TreeType::Broadleaf, 0.0f, 0.3f},
    {"baum.kiefer", "Kiefer", "Bäume", AssetKind::Tree, TreeType::Conifer, 0.0f, 0.35f},
    {"baum.fichte", "Fichte", "Bäume", AssetKind::Tree, TreeType::Conifer, 0.35f, 1.0f},
    {"modell.bett", "Bett", "Modelle", AssetKind::Model, TreeType::Broadleaf, 0, 1, ModelId::Bed},
    {"modell.banner", "Lagerbanner", "Modelle", AssetKind::Banner},
    {"modell.nexus", "Nexus", "Modelle", AssetKind::Nexus},
    {"licht.fackel", "Fackel", "Licht", AssetKind::Light},
    // Sammelstellen (rules/Resources.h ResourceKind: Ast, Stein, Fels, Erzader)
    {"sammeln.ast", "Äste", "Sammeln", AssetKind::Resource, TreeType::Broadleaf, 0, 1, ModelId::Bed, 0},
    {"sammeln.stein", "Steine", "Sammeln", AssetKind::Resource, TreeType::Broadleaf, 0, 1, ModelId::Bed, 1},
    {"sammeln.fels", "Fels", "Sammeln", AssetKind::Resource, TreeType::Broadleaf, 0, 1, ModelId::Bed, 2},
    {"sammeln.erz", "Erzader", "Sammeln", AssetKind::Resource, TreeType::Broadleaf, 0, 1, ModelId::Bed, 3},
    // Bauteile (rules/Building.h PieceKind)
    {"bau.boden", "Boden", "Bauteile", AssetKind::Piece, TreeType::Broadleaf, 0, 1, ModelId::Bed, 0},
    {"bau.holzwand", "Holzwand", "Bauteile", AssetKind::Piece, TreeType::Broadleaf, 0, 1, ModelId::Bed, 1},
    {"bau.steinwand", "Steinwand", "Bauteile", AssetKind::Piece, TreeType::Broadleaf, 0, 1, ModelId::Bed, 2},
    {"bau.tuer", "Tür", "Bauteile", AssetKind::Piece, TreeType::Broadleaf, 0, 1, ModelId::Bed, 3},
    {"bau.palisade", "Palisade", "Bauteile", AssetKind::Piece, TreeType::Broadleaf, 0, 1, ModelId::Bed, 4},
    {"bau.werkbank", "Werkbank", "Bauteile", AssetKind::Piece, TreeType::Broadleaf, 0, 1, ModelId::Bed, 5},
    // Spielart Seitenansicht (rules/SideScroller.h): Blöcke (sub = Aussehen) und Aufsammelbares (sub = Art)
    {"block.gras", "Grasblock", "Sprunglauf", AssetKind::Block, TreeType::Broadleaf, 0, 1, ModelId::Bed, 0},
    {"block.stein", "Steinblock", "Sprunglauf", AssetKind::Block, TreeType::Broadleaf, 0, 1, ModelId::Bed, 1},
    {"aufsammeln.feder", "Sprungfeder", "Sprunglauf", AssetKind::Pickup, TreeType::Broadleaf, 0, 1, ModelId::Bed, 0},
};

fs::path pathOf(std::string_view utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }
std::string utf8Of(const fs::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

// Drehung um die Hochachse wie eine Blickrichtung (yaw 0 = -z, positiv nach rechts, siehe forwardFromYawPitch)
void rotateYaw(float yaw, float& x, float& z) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    const float rx = c * x - s * z, rz = s * x + c * z;
    x = rx;
    z = rz;
}
} // namespace

std::span<const AssetDef> assetCatalog() { return kAssets; }

const AssetDef* findAsset(std::string_view key) {
    for (const AssetDef& a : kAssets)
        if (key == a.key) return &a;
    return nullptr;
}

Scene Scene::customMap(std::string name, float halfSize, float base) {
    Scene s;
    s.name = std::move(name);
    s.terrainMode = TerrainMode::Custom;
    s.grid = std::make_shared<HeightGrid>();
    s.grid->reset(halfSize, base);
    return s;
}

Scene Scene::seedMap(std::string name, uint32_t seed, const WorldSettings& settings) {
    Scene s;
    s.name = std::move(name);
    s.terrainMode = TerrainMode::Seed;
    s.seed = seed;
    s.settings = settings;
    return s;
}

SceneEntity* Scene::find(uint32_t id) {
    for (SceneEntity& e : entities)
        if (e.id == id) return &e;
    return nullptr;
}
const SceneEntity* Scene::find(uint32_t id) const { return const_cast<Scene*>(this)->find(id); }

uint32_t Scene::nextId() const {
    uint32_t id = 0;
    for (const SceneEntity& e : entities) id = std::max(id, e.id);
    return id + 1;
}

uint32_t Scene::add(std::string_view asset, uint32_t parent, const Vec3& position, float yaw) {
    SceneEntity e;
    e.id = nextId();
    e.parent = find(parent) ? parent : 0;
    e.asset = std::string(asset);
    const AssetDef* def = findAsset(asset);
    e.name = def ? def->name : std::string(asset);
    e.position = position;
    e.yaw = yaw;
    entities.push_back(e);
    return e.id;
}

void Scene::remove(uint32_t id) {
    std::erase_if(entities, [&](const SceneEntity& e) { return e.id == id || isAncestor(id, e.id); });
}

uint32_t Scene::duplicate(uint32_t id) {
    const SceneEntity* source = find(id);
    if (!source) return 0;
    // Alle Objekte des Teilbaums in Baumreihenfolge kopieren, Eltern auf die Kopien umbiegen
    std::vector<std::pair<uint32_t, uint32_t>> mapping; // alt -> neu
    std::vector<SceneEntity> copies;
    uint32_t next = nextId();
    for (uint32_t old : treeOrder()) {
        if (old != id && !isAncestor(id, old)) continue;
        SceneEntity c = *find(old);
        c.id = next++;
        for (const auto& [from, to] : mapping)
            if (c.parent == from) c.parent = to;
        if (old == id) {
            c.position.x += 2.0f; // etwas daneben, damit man die Kopie sieht
            c.name += " (Kopie)";
        }
        mapping.push_back({old, c.id});
        copies.push_back(c);
    }
    entities.insert(entities.end(), copies.begin(), copies.end());
    return mapping.empty() ? 0 : mapping.front().second;
}

bool Scene::isAncestor(uint32_t ancestor, uint32_t id) const {
    const SceneEntity* e = find(id);
    for (int guard = 0; e && e->parent != 0 && guard < 1000; ++guard) {
        if (e->parent == ancestor) return true;
        e = find(e->parent);
    }
    return false;
}

int Scene::depth(uint32_t id) const {
    int d = 0;
    const SceneEntity* e = find(id);
    while (e && e->parent != 0 && d < 64) {
        e = find(e->parent);
        ++d;
    }
    return d;
}

std::vector<uint32_t> Scene::treeOrder() const {
    std::vector<uint32_t> order;
    order.reserve(entities.size());
    // Tiefensuche je Ebene in der Reihenfolge der Liste (fehlende Eltern gelten als oberste Ebene)
    auto visit = [&](auto&& self, uint32_t parent) -> void {
        for (const SceneEntity& e : entities) {
            const bool top = e.parent == 0 || !find(e.parent);
            if ((parent == 0 && top) || (parent != 0 && e.parent == parent)) {
                order.push_back(e.id);
                self(self, e.id);
            }
        }
    };
    visit(visit, 0);
    return order;
}

WorldPlacement Scene::placement(const SceneEntity& e, const Terrain& terrain) const {
    // Kette bis zur obersten Ebene: erst die eigene Lage, dann je Elternobjekt drehen, skalieren, verschieben
    float x = e.position.x, z = e.position.z, yaw = radians(e.yaw), scale = e.scale;
    const SceneEntity* p = e.parent ? find(e.parent) : nullptr;
    for (int guard = 0; p && guard < 64; ++guard) {
        x *= p->scale;
        z *= p->scale;
        rotateYaw(radians(p->yaw), x, z);
        x += p->position.x;
        z += p->position.z;
        yaw += radians(p->yaw);
        scale *= p->scale;
        p = p->parent ? find(p->parent) : nullptr;
    }
    float y = e.position.y;
    if (e.grounded) y += terrain.heightAt(x, z);
    else if (const SceneEntity* parent = e.parent ? find(e.parent) : nullptr) y += placement(*parent, terrain).position.y;
    return {{x, y, z}, yaw, scale};
}

void Scene::setGrounded(SceneEntity& e, bool grounded, const Terrain& terrain) {
    if (e.grounded == grounded) return;
    const WorldPlacement before = placement(e, terrain);
    e.grounded = grounded;
    e.position.y = 0;
    const float base = placement(e, terrain).position.y; // Bezug der neuen Art (Boden bzw. Elternobjekt)
    e.position.y = before.position.y - base;
    if (grounded) e.position.y = std::max(e.position.y, 0.0f); // nicht im Boden versenken
}

void Scene::setWorldXZ(SceneEntity& e, float x, float z, const Terrain& terrain) {
    if (const SceneEntity* p = e.parent ? find(e.parent) : nullptr) {
        // in die Koordinaten des Elternobjekts zurückrechnen
        const WorldPlacement pp = placement(*p, terrain);
        x -= pp.position.x;
        z -= pp.position.z;
        rotateYaw(-pp.yaw, x, z);
        x /= std::max(pp.scale, 1e-4f);
        z /= std::max(pp.scale, 1e-4f);
    }
    e.position.x = x;
    e.position.z = z;
}

bool Scene::reparent(uint32_t id, uint32_t parent, const Terrain& terrain) {
    SceneEntity* e = find(id);
    if (!e || id == parent || (parent != 0 && isAncestor(id, parent))) return false;
    const WorldPlacement before = placement(*e, terrain);
    float parentYaw = 0, parentScale = 1;
    if (const SceneEntity* p = parent ? find(parent) : nullptr) {
        const WorldPlacement pp = placement(*p, terrain);
        parentYaw = pp.yaw;
        parentScale = pp.scale;
    }
    e->parent = find(parent) ? parent : 0;
    setWorldXZ(*e, before.position.x, before.position.z, terrain);
    e->yaw = (before.yaw - parentYaw) * 180.0f / kPi;
    e->scale = before.scale / std::max(parentScale, 1e-4f);
    if (!e->grounded) { // feste Höhe gilt über dem Elternobjekt: so umrechnen, dass sie in der Welt gleich bleibt
        e->position.y = 0;
        e->position.y = before.position.y - placement(*e, terrain).position.y;
    }
    return true;
}

std::vector<Tree> Scene::trees(const Terrain& terrain) const {
    std::vector<Tree> out;
    for (const SceneEntity& e : entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def || def->kind != AssetKind::Tree) continue;
        const WorldPlacement p = placement(e, terrain);
        Tree t;
        t.type = def->treeType;
        t.x = p.position.x;
        t.y = p.position.y - 0.1f; // wie makeTree: Fuß etwas im Boden (frei in der Luft genauso)
        t.z = p.position.z;
        t.scale = std::max(p.scale, 0.01f); // nach oben offen (Editor: Zahlenfeld)
        t.rotation = p.yaw;
        t.variant = def->variantMin + (def->variantMax - def->variantMin) * std::clamp(e.variant, 0.0f, 0.999f);
        out.push_back(t);
    }
    return out;
}

std::vector<Vec3> Scene::spawns(const Terrain& terrain) const {
    std::vector<Vec3> out;
    for (const SceneEntity& e : entities)
        if (const AssetDef* def = findAsset(e.asset); def && def->kind == AssetKind::Spawn)
            out.push_back(placement(e, terrain).position);
    return out;
}

// --- Karte einer Partie --------------------------------------------------------------------------------------------
WorldSettings Scene::worldSettings(const WorldSettings& match) const {
    WorldSettings w = match;
    if (terrainMode == TerrainMode::Seed) { // die Landschaft bestimmt die Szene; Wetter und Tageslänge die Partie
        w.mountains = settings.mountains;
        w.valleyMountains = settings.valleyMountains;
        w.lakes = settings.lakes;
        w.rivers = settings.rivers;
        w.trees = settings.trees;
    } else if (grid) { // Spielergebiet nicht größer als die Karte (außerhalb ginge es nur eben weiter)
        while (w.area > 0 && areaRadius(w) > grid->halfSize) --w.area;
    }
    return w;
}

std::unique_ptr<World> Scene::makeWorld(const WorldSettings& match) const {
    const WorldSettings w = worldSettings(match);
    std::unique_ptr<World> world = terrainMode == TerrainMode::Custom && grid
                                       ? std::make_unique<World>(seed, grid, std::span<const Tree>{}, w)
                                       : std::make_unique<World>(seed, w);
    world->addTrees(trees(world->terrain())); // die von Hand gesetzten (Seed-Modus: zum Wald dazu)
    world->setPlaces(places(world->terrain()));
    return world;
}

MapPlaces Scene::places(const Terrain& terrain) const {
    MapPlaces out;
    for (const SceneEntity& e : entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def) continue;
        const WorldPlacement p = placement(e, terrain);
        if (def->kind == AssetKind::Nexus && !out.nexus) out.nexus = p.position;
        else if (def->kind == AssetKind::Spawn) out.spawns.push_back({p.position.x, p.position.z, p.yaw, p.position.y});
        else if (def->kind == AssetKind::Village)
            out.villages.push_back({p.position.x, terrain.heightAt(p.position.x, p.position.z), p.position.z});
    }
    return out;
}

ResourceNode sceneResource(const AssetDef& def, const WorldPlacement& p) {
    static constexpr float kSizes[] = {0.6f, 0.45f, 1.1f, 1.0f}; // m, etwa wie die Sammelstellen aus dem Seed
    return {p.position, p.yaw, kSizes[def.sub % 4] * p.scale, (ResourceKind)(def.sub % 4)};
}

std::vector<ResourceNode> Scene::resources(const Terrain& terrain) const {
    std::vector<ResourceNode> out;
    for (const SceneEntity& e : entities)
        if (const AssetDef* def = findAsset(e.asset); def && def->kind == AssetKind::Resource)
            out.push_back(sceneResource(*def, placement(e, terrain)));
    return out;
}

Piece scenePiece(PieceKind kind, const WorldPlacement& p) {
    Piece piece;
    piece.kind = kind;
    if (pieceDef(kind).edge) {
        const int quarter = ((int)std::lround(p.yaw / (kPi * 0.5f)) % 4 + 4) % 4;
        piece.dir = (uint8_t)(quarter % 2); // 0: entlang x, 1: entlang z
        if (piece.dir == 0) {
            piece.i = (int16_t)std::floor(p.position.x / kGridSize);
            piece.j = (int16_t)std::lround(p.position.z / kGridSize);
        } else {
            piece.i = (int16_t)std::lround(p.position.x / kGridSize);
            piece.j = (int16_t)std::floor(p.position.z / kGridSize);
        }
    } else {
        piece.i = (int16_t)std::floor(p.position.x / kGridSize);
        piece.j = (int16_t)std::floor(p.position.z / kGridSize);
    }
    piece.health = (uint16_t)std::max(1, pieceDef(kind).maxHealth);
    return piece;
}

std::vector<Piece> Scene::pieces(const Terrain& terrain) const {
    std::vector<Piece> out;
    for (const SceneEntity& e : entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def || def->kind != AssetKind::Piece) continue;
        const Piece piece = scenePiece((PieceKind)def->sub, placement(e, terrain));
        // Zwei Teile am selben Platz (im Editor übereinander gesetzt): nur das erste zählt
        const bool edge = pieceDef(piece.kind).edge;
        const bool taken = std::ranges::any_of(out, [&](const Piece& other) {
            return pieceDef(other.kind).edge == edge && other.i == piece.i && other.j == piece.j && (!edge || other.dir == piece.dir);
        });
        if (!taken) out.push_back(piece);
    }
    return out;
}

BoxCollider sceneBlock(const WorldPlacement& p) {
    BoxCollider box{};
    box.minX = std::floor(p.position.x / kBlockSize) * kBlockSize;
    box.maxX = box.minX + kBlockSize;
    const float middle = std::round(p.position.z / kBlockSize) * kBlockSize; // um die Spielebene herum
    box.minZ = middle - kBlockDepth * 0.5f;
    box.maxZ = middle + kBlockDepth * 0.5f;
    box.bottom = std::round(p.position.y);
    box.top = box.bottom + kBlockSize;
    return box;
}

std::vector<BoxCollider> Scene::blocks(const Terrain& terrain) const {
    std::vector<BoxCollider> out;
    for (const SceneEntity& e : entities)
        if (const AssetDef* def = findAsset(e.asset); def && def->kind == AssetKind::Block)
            out.push_back(sceneBlock(placement(e, terrain)));
    return out;
}

std::vector<ScenePickup> Scene::pickups(const Terrain& terrain) const {
    std::vector<ScenePickup> out;
    for (const SceneEntity& e : entities)
        if (const AssetDef* def = findAsset(e.asset); def && def->kind == AssetKind::Pickup && out.size() < (size_t)kMaxPickups)
            out.push_back({e.id, def->sub, placement(e, terrain).position});
    return out;
}

std::vector<PlacedEnemy> Scene::enemies(const Terrain& terrain) const {
    std::vector<PlacedEnemy> out;
    for (const SceneEntity& e : entities)
        if (const AssetDef* def = findAsset(e.asset); def && def->kind == AssetKind::Enemy) {
            const WorldPlacement p = placement(e, terrain);
            out.push_back({e.id, e.templateName, p.position, p.yaw});
        }
    return out;
}

// --- Datei ---------------------------------------------------------------------------------------------------------
// szene.txt, eine Zeile je Eintrag:
//   szene 1
//   name TEXT
//   gelaende eigen HALBE_KANTE        (Höhen in hoehen.bin)   bzw.   gelaende seed SEED B T S F W W
//   gelaende eigen HALBE_KANTE eben H (ohne hoehen.bin: überall Höhe H – für von Hand geschriebene bzw. erzeugte Szenen)
//   seed SEED                         (eigene Karte: Baummodelle, Gras)
//   zeit STUNDEN
//   objekt ID ELTERN ASSET X Y Z GIER GROESSE VARIANTE NAME...
//   schwebt ID                        (Objekt haftet nicht am Boden: Y ist eine feste Höhe, SceneEntity::grounded)
//   vorlage ID NAME...                (Gegner: Name seiner Vorlage im Projekt, SceneEntity::templateName)
std::string Scene::text() const {
    std::ostringstream out;
    out << "szene 1\n";
    out << "name " << name << "\n";
    if (terrainMode == TerrainMode::Custom && grid) {
        out << std::format("gelaende eigen {}\n", grid->halfSize);
        out << std::format("seed {}\n", seed);
    } else {
        const WorldSettings& w = settings;
        out << std::format("gelaende seed {} {} {} {} {} {} {}\n", seed, w.mountains, w.valleyMountains, w.lakes,
                           w.rivers, w.trees, w.weather);
    }
    out << std::format("zeit {}\n", hours);
    for (const SceneEntity& e : entities)
        out << std::format("objekt {} {} {} {} {} {} {} {} {} {}\n", e.id, e.parent, e.asset, e.position.x,
                           e.position.y, e.position.z, e.yaw, e.scale, e.variant, e.name);
    for (const SceneEntity& e : entities)
        if (!e.grounded) out << std::format("schwebt {}\n", e.id);
    for (const SceneEntity& e : entities)
        if (!e.templateName.empty()) out << std::format("vorlage {} {}\n", e.id, e.templateName);
    return out.str();
}

std::span<const uint8_t> Scene::heightBytes() const {
    if (terrainMode != TerrainMode::Custom || !grid) return {};
    return {reinterpret_cast<const uint8_t*>(grid->heights.data()), grid->heights.size() * sizeof(float)};
}

bool Scene::save(const fs::path& dir, std::string& error) const {
    std::error_code ec;
    fs::create_directories(dir, ec);
    auto writeAtomic = [&](const fs::path& path, const char* data, size_t size) {
        fs::path tmp = path;
        tmp += ".tmp";
        {
            std::ofstream file(tmp, std::ios::binary | std::ios::trunc);
            file.write(data, (std::streamsize)size);
            if (!file) {
                error = std::format("Kann {} nicht schreiben", utf8Of(tmp));
                return false;
            }
        }
        fs::rename(tmp, path, ec); // ersetzt die alte Datei in einem Schritt
        if (ec) error = std::format("Kann {} nicht ersetzen: {}", utf8Of(path), ec.message());
        return !ec;
    };
    const std::span<const uint8_t> heights = heightBytes();
    if (!heights.empty() && !writeAtomic(dir / "hoehen.bin", reinterpret_cast<const char*>(heights.data()), heights.size()))
        return false;
    const std::string content = text();
    return writeAtomic(dir / "szene.txt", content.data(), content.size());
}

std::optional<Scene> Scene::load(const fs::path& dir, std::string& error) {
    auto readAll = [](const fs::path& path, std::string& out) {
        std::ifstream in(path, std::ios::binary);
        if (!in) return false;
        std::ostringstream bytes;
        bytes << in.rdbuf();
        out = bytes.str();
        return true;
    };
    std::string content, heights;
    if (!readAll(dir / "szene.txt", content)) {
        error = std::format("{} fehlt", utf8Of(dir / "szene.txt"));
        return std::nullopt;
    }
    readAll(dir / "hoehen.bin", heights); // fehlt im Seed-Modus
    std::optional<Scene> scene =
        parse(content, {reinterpret_cast<const uint8_t*>(heights.data()), heights.size()}, error);
    if (!scene && !error.empty()) error = std::format("{}: {}", utf8Of(dir), error);
    return scene;
}

std::optional<Scene> Scene::parse(std::string_view text, std::span<const uint8_t> heights, std::string& error) {
    std::istringstream in{std::string(text)};
    Scene s;
    float halfSize = -1, flatHeight = 0;
    bool flat = false; // "eben": die Karte kommt ohne Höhendaten aus
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream ls(line);
        std::string key;
        ls >> key;
        if (key == "name") {
            std::getline(ls >> std::ws, s.name);
        } else if (key == "gelaende") {
            std::string mode;
            ls >> mode;
            if (mode == "eigen") {
                s.terrainMode = TerrainMode::Custom;
                ls >> halfSize;
                if (std::string word; ls >> word && word == "eben") {
                    flat = true;
                    ls >> flatHeight;
                }
            } else {
                s.terrainMode = TerrainMode::Seed;
                int v[6] = {2, 0, 0, 0, 1, 0};
                ls >> s.seed >> v[0] >> v[1] >> v[2] >> v[3] >> v[4] >> v[5];
                s.settings.mountains = (uint8_t)v[0];
                s.settings.valleyMountains = (uint8_t)v[1];
                s.settings.lakes = (uint8_t)v[2];
                s.settings.rivers = (uint8_t)v[3];
                s.settings.trees = (uint8_t)v[4];
                s.settings.weather = (uint8_t)v[5];
                s.settings.clamp();
            }
        } else if (key == "seed") {
            ls >> s.seed;
        } else if (key == "zeit") {
            ls >> s.hours;
        } else if (key == "objekt") {
            SceneEntity e;
            ls >> e.id >> e.parent >> e.asset >> e.position.x >> e.position.y >> e.position.z >> e.yaw >> e.scale >>
                e.variant;
            std::getline(ls >> std::ws, e.name);
            if (ls.fail() && e.name.empty()) e.name = e.asset;
            if (e.id != 0 && !s.find(e.id)) s.entities.push_back(e);
        } else if (key == "schwebt") {
            uint32_t id = 0;
            ls >> id;
            if (SceneEntity* e = s.find(id)) e->grounded = false;
        } else if (key == "vorlage") {
            uint32_t id = 0;
            ls >> id;
            if (SceneEntity* e = s.find(id)) std::getline(ls >> std::ws, e->templateName);
        }
    }
    if (s.terrainMode == TerrainMode::Custom) {
        s.grid = std::make_shared<HeightGrid>();
        s.grid->reset(halfSize > 0 ? halfSize : 256.0f, flat && std::isfinite(flatHeight) ? flatHeight : 0.0f);
        const size_t bytes = s.grid->heights.size() * sizeof(float);
        if (heights.size() < bytes && !flat) {
            error = "hoehen.bin fehlt oder ist zu kurz (passt nicht zur Kartengröße)";
            return std::nullopt;
        }
        if (heights.size() >= bytes) std::memcpy(s.grid->heights.data(), heights.data(), bytes);
        for (float& h : s.grid->heights) // kaputte Datei bzw. Übertragung: keine NaN ins Gelände
            if (!std::isfinite(h)) h = 0.0f;
    }
    return s;
}

fs::path scenesDir() { return userDataDir() / "szenen"; }

std::vector<std::string> listScenes() {
    std::vector<std::string> names;
    std::error_code ec;
    for (const fs::directory_entry& d : fs::directory_iterator(scenesDir(), ec))
        if (d.is_directory() && fs::exists(d.path() / "szene.txt")) names.push_back(utf8Of(d.path().filename()));
    if (std::find(names.begin(), names.end(), kBuiltinSideLevelName) == names.end())
        names.emplace_back(kBuiltinSideLevelName); // eingebautes Beispiel
    std::sort(names.begin(), names.end());
    return names;
}

std::optional<Scene> loadSceneNamed(std::string_view name, std::string& error) {
    std::error_code ec;
    if (name == kBuiltinSideLevelName && !fs::exists(sceneDirFor(name) / "szene.txt", ec)) {
        // ohne die Null am Ende; eine ebene Karte braucht keine Höhendaten
        return Scene::parse({(const char*)kBuiltinSideLevel, sizeof(kBuiltinSideLevel) - 1}, {}, error);
    }
    return Scene::load(sceneDirFor(name), error);
}

fs::path sceneDirFor(std::string_view name) {
    std::string safe;
    for (char c : name) safe += std::strchr("/\\:*?\"<>|", c) || (unsigned char)c < 0x20 ? '_' : c;
    if (safe.empty() || safe == "." || safe == "..") safe = "Szene";
    return scenesDir() / pathOf(safe);
}
