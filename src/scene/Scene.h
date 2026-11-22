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
#include "rules/Building.h"
#include "rules/Resources.h"
#include "world/HeightGrid.h"
#include "world/Trees.h"
#include "world/WorldSettings.h"

class World;
struct MapPlaces;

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
//
// Karte einer Partie: ein Projekt (logic/Project.h, Project::map) nennt eine Szene als Karte. Der Server baut daraus
// die Welt (makeWorld) und liest, was die Szene der Partie vorgibt: Nexus, Spawnpunkte, Gegnerdörfer (places),
// Sammelstellen (resources) und Bauteile zu Beginn (pieces). Die Clients bekommen die Szene beim Verbinden vom Server
// (net/Content.h) und bauen dieselbe Welt – Reihenfolge der Bäume und Sammelstellen muss deshalb überall gleich sein.

// Was ein Objekt ist (bestimmt, wie es gezeichnet und im Spiel benutzt wird)
// Resource: Sammelstelle (rules/Resources.h, sub = ResourceKind); Piece: Bauteil (rules/Building.h, sub = PieceKind,
// rastet im Raster kGridSize ein wie beim Bauen im Spiel); Village: Gegnerdorf der Verteidigung (von dort ziehen die
// Gegner einer Runde los – im Spiel steht das Dorf nur während des Angriffs); Enemy: Gegner aus einer Vorlage des
// Projekts (logic/Project.h, SceneEntity::templateName) – in der Partie stellt ihn der Server als Wache an diesen
// Platz (rules/Defense.h); Block: fester Würfel im Raster (sceneBlock) – Boden und Plattformen eines Levels in der
// Spielart Seitenansicht (rules/SideScroller.h), sub = Aussehen; Pickup: Aufsammelbares (sub = Art), verschwindet bei
// Berührung und meldet es der Logik
enum class AssetKind : uint8_t {
    Group, Tree, Model, Light, Spawn, Resource, Piece, Banner, Nexus, Village, Enemy, Block, Pickup
};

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
    // AssetKind::Enemy: Name der Vorlage im Projekt (leer bzw. unbekannt = die erste). Die Szene nennt nur den Namen –
    // Werte und Aussehen kommen aus dem Projekt, das die Szene als Karte benutzt
    std::string templateName;
};

// Blöcke: Würfel mit kBlockSize Kante im Raster (x in Schritten von kBlockSize, Unterkante in Schritten von 1 m),
// quer zur Spielebene kBlockDepth tief – von der Seite sieht man so eine geschlossene Wand
constexpr float kBlockSize = 2.0f;  // m
constexpr float kBlockDepth = 4.0f; // m
constexpr int   kMaxPickups = 32;   // Aufsammelbares je Karte (Bitmaske im Netz, DefenseState::pickupsTaken)

// Aufsammelbares auf der Karte
struct ScenePickup {
    uint32_t entity = 0;
    uint8_t  kind = 0;  // AssetDef::sub
    Vec3     position;  // Fußpunkt (es schwebt etwas darüber)
};

// Ein auf die Karte gesetzter Gegner (Wache), Lage in der Welt
struct PlacedEnemy {
    uint32_t    entity = 0;   // Nummer des Objekts in der Szene (daran merkt sich der Spielstand die Besiegten)
    std::string templateName;
    Vec3        position;
    float       yaw = 0;      // Bogenmaß, Blickrichtung an seinem Platz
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

    // --- Karte einer Partie ---
    // Einstellungen der Welt: match (Spielmodus, Runden, Gebiet, Tageslänge ... der Partie) mit der Landschaft dieser
    // Szene. Eigene Karte: das Spielergebiet höchstens so groß wie die Karte
    WorldSettings worldSettings(const WorldSettings& match) const;
    // Welt dieser Szene: Gelände, Bäume (in der Reihenfolge der Objekte) und Orte
    std::unique_ptr<World> makeWorld(const WorldSettings& match = {}) const;
    MapPlaces                 places(const class Terrain& terrain) const;
    std::vector<ResourceNode> resources(const class Terrain& terrain) const; // gesetzte Sammelstellen
    std::vector<Piece>        pieces(const class Terrain& terrain) const;    // Bauteile zu Beginn (ohne Nummern)
    std::vector<PlacedEnemy>  enemies(const class Terrain& terrain) const;   // gesetzte Gegner (Wachen)
    std::vector<BoxCollider>  blocks(const class Terrain& terrain) const;    // Blöcke als Kästen (Kollision)
    std::vector<ScenePickup>  pickups(const class Terrain& terrain) const;   // Aufsammelbares (höchstens kMaxPickups)

    // Laden/Speichern im Szenenordner; Fehlertext bei Misserfolg
    bool save(const std::filesystem::path& dir, std::string& error) const;
    static std::optional<Scene> load(const std::filesystem::path& dir, std::string& error);
    // Dasselbe ohne Dateien (Übertragung an die Clients): Inhalt von szene.txt und die Höhen wie in hoehen.bin
    std::string              text() const;
    std::span<const uint8_t> heightBytes() const; // leer im Seed-Modus
    static std::optional<Scene> parse(std::string_view text, std::span<const uint8_t> heights, std::string& error);
};

// Bauteil an einer Objektlage: rastet im 2-m-Raster ein wie beim Bauen im Spiel (Kanten nach der Drehung)
Piece scenePiece(PieceKind kind, const WorldPlacement& placement);
// Block an einer Objektlage: rastet im Raster ein (siehe kBlockSize)
BoxCollider sceneBlock(const WorldPlacement& placement);
// Sammelstelle an einer Objektlage (Größe nach Art und Skalierung)
ResourceNode sceneResource(const AssetDef& def, const WorldPlacement& placement);

// Ordner aller Szenen (userDataDir()/szenen) und die Namen darin (alphabetisch) – dazu die eingebauten Beispiele
// (assets/szenen, ins Programm eingebettet), solange keine Szene gleichen Namens im Ordner liegt
std::filesystem::path scenesDir();
std::vector<std::string> listScenes();
// Szene mit diesem Namen: aus dem Ordner des Nutzers, sonst das eingebaute Beispiel
std::optional<Scene> loadSceneNamed(std::string_view name, std::string& error);
// Ordner für eine Szene mit diesem Namen (Zeichen, die im Dateinamen stören, werden ersetzt)
std::filesystem::path sceneDirFor(std::string_view name);
