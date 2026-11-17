#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "math/Math.h"
#include "renderer/ModelData.h" // ModelId
#include "world/HeightGrid.h"
#include "world/Trees.h"
#include "world/WorldSettings.h"

// Szene (Map) wie in Unreal/Unity: das Gelände und die von Hand gesetzten Objekte darin – gemeinsamer Code, damit
// Editor, Spiel und Server dieselbe Datei lesen.
//
// Gelände in zwei Modi:
// - Eigene Karte: Höhenraster (HeightGrid), im Editor mit dem Pinsel geformt, ohne Wasser und ohne Wald aus dem Seed.
// - Seed-Modus: das Tal wie bisher aus Seed und Welteinstellungen (Berge, Seen, Flüsse, Wald) – die Objekte kommen
//   dazu.
//
// Objekte bilden einen Baum (Szenenbaum): jedes hat ein Elternobjekt (0 = oberste Ebene). Lage x/z und Drehung gelten
// relativ zum Elternobjekt (Gruppe verschieben/drehen nimmt die Kinder mit); die Höhe ist ein Abstand über dem Boden an
// der eigenen Stelle – so bleiben Objekte auf dem Gelände stehen, auch wenn man es darunter umformt. Wer nicht am
// Boden haftet (SceneEntity::grounded), hat eine feste Höhe über dem Elternobjekt (frei in der Luft).
//
// Datei: Ordner je Szene (userDataDir()/szenen/NAME) mit szene.txt (Text, eine Zeile je Eintrag, siehe Scene.cpp) und
// bei eigener Karte hoehen.bin (Höhen als float, little endian).

// Was ein Objekt ist (bestimmt, wie es gezeichnet und im Spiel benutzt wird)
// Resource: Sammelstelle (rules/Resources.h, sub = ResourceKind); Piece: Bauteil (rules/Building.h, sub = PieceKind,
// rastet im Raster kGridSize ein wie beim Bauen im Spiel)
enum class AssetKind : uint8_t { Group, Tree, Model, Light, Spawn, Resource, Piece, Banner, Nexus };

// Eintrag im Asset-Browser
struct AssetDef {
    const char* key;      // in der Datei, z. B. "baum.eiche"
    const char* name;     // angezeigt
    const char* category; // Reiter im Asset-Browser
    AssetKind   kind;
    TreeType    treeType = TreeType::Broadleaf;
    float       variantMin = 0, variantMax = 1; // Bäume: Bereich der Variante (wählt die Art, siehe treeHeight)
    ModelId     model = ModelId::Bed;
    uint8_t     sub = 0; // Art innerhalb von kind (ResourceKind, PieceKind)
};
std::span<const AssetDef> assetCatalog();
const AssetDef*           findAsset(std::string_view key);

struct SceneEntity {
    uint32_t    id = 0;     // fest, > 0
    uint32_t    parent = 0; // 0 = oberste Ebene
    std::string name;
    std::string asset;      // AssetDef::key
    Vec3        position;   // x, z relativ zum Elternobjekt; y siehe grounded (m)
    bool        grounded = true; // y = Höhe über dem Boden (folgt dem Gelände); sonst feste Höhe über dem
                                 // Elternobjekt (oberste Ebene: über y = 0) – frei in der Luft
    float       yaw = 0;    // Grad um die Hochachse, relativ zum Elternobjekt
    float       scale = 1;
    float       variant = 0.5f; // 0..1: Wuchs eines Baums innerhalb seiner Art, Farbe eines Lichts ...
};

// Lage eines Objekts in der Welt (Elternobjekte eingerechnet)
struct WorldPlacement {
    Vec3  position; // m, y = Boden + Höhe darüber
    float yaw = 0;  // Bogenmaß
    float scale = 1;
};

class Scene {
public:
    enum class TerrainMode : uint8_t { Custom, Seed };

    std::string   name = "Neue Szene";
    TerrainMode   terrainMode = TerrainMode::Custom;
    uint32_t      seed = 1337;          // Seed-Modus: das Tal; eigene Karte: Baummodelle und Gras
    WorldSettings settings;             // Seed-Modus
    std::shared_ptr<HeightGrid> grid;   // eigene Karte
    float         hours = 13.0f;        // Uhrzeit, mit der die Szene startet (Editor: Licht)
    std::vector<SceneEntity> entities;

    // Neue Szene: eigene Karte (halfSize m um den Ursprung, eben auf Höhe base) bzw. Tal aus Seed
    static Scene customMap(std::string name, float halfSize, float base);
    static Scene seedMap(std::string name, uint32_t seed, const WorldSettings& settings);

    SceneEntity*       find(uint32_t id);
    const SceneEntity* find(uint32_t id) const;
    uint32_t           nextId() const;
    // Neues Objekt (Name aus dem Asset), liefert seine Nummer
    uint32_t add(std::string_view asset, uint32_t parent, const Vec3& position, float yaw);
    // Objekt mit allen Kindern entfernen
    void     remove(uint32_t id);
    // Kopie (mit Kindern) daneben, liefert die Nummer der Kopie
    uint32_t duplicate(uint32_t id);
    // Elternobjekt wechseln, ohne dass sich die Lage in der Welt ändert; false, wenn es ein eigenes Kind wäre
    bool     reparent(uint32_t id, uint32_t parent, const class Terrain& terrain);
    bool     isAncestor(uint32_t ancestor, uint32_t id) const;
    int      depth(uint32_t id) const;
    // Reihenfolge für den Szenenbaum: Eltern vor ihren Kindern
    std::vector<uint32_t> treeOrder() const;

    WorldPlacement placement(const SceneEntity& e, const class Terrain& terrain) const;
    // Weltlage x/z (und Drehung) in Werte relativ zum Elternobjekt umrechnen
    void setWorldXZ(SceneEntity& e, float x, float z, const class Terrain& terrain);
    // Am Boden haften an/aus, ohne dass sich die Lage in der Welt ändert (rechnet y um)
    void setGrounded(SceneEntity& e, bool grounded, const class Terrain& terrain);

    // Bäume aus den Objekten (für World im Modus eigene Karte bzw. zusätzlich im Seed-Modus)
    std::vector<Tree> trees(const class Terrain& terrain) const;
    // Spawnpunkte (Lage in der Welt) – leer: das Spiel nimmt den Ursprung
    std::vector<Vec3> spawns(const class Terrain& terrain) const;

    // Laden/Speichern im Szenenordner; Fehlertext bei Misserfolg
    bool save(const std::filesystem::path& dir, std::string& error) const;
    static std::optional<Scene> load(const std::filesystem::path& dir, std::string& error);
};

// Ordner aller Szenen (userDataDir()/szenen) und die Namen darin (alphabetisch)
std::filesystem::path scenesDir();
std::vector<std::string> listScenes();
// Ordner für eine Szene mit diesem Namen (Zeichen, die im Dateinamen stören, werden ersetzt)
std::filesystem::path sceneDirFor(std::string_view name);
