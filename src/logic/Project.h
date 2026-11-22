#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "logic/LogicGraph.h"
#include "logic/LogicProgram.h"
#include "rules/Defense.h"
#include "rules/SideScroller.h"

// Projekt: was man im Editor ohne C++ entwickelt – Vorlagen (Assets mit Eigenschaften) und ein Spielmodus aus Phasen,
// Variablen und Regeln (visuelle Logik, LogicGraph.h). Gemeinsamer Code: Editor, Spiel und Server lesen dieselben
// Dateien.
//
// Ordner je Projekt (userDataDir()/best3dgame/projekte/NAME):
//   projekt.txt             Name des Projekts, Karte ("karte NAME": Szene aus dem Editor, scene/Scene.h), Spielart
//                           ("spielart seite" + "regel NAME WERT": Jump-and-Run in Seitenansicht, rules/SideScroller.h)
//   vorlagen.txt            Vorlagen: "vorlage NAME GRUNDTYP", darunter je Eigenschaft "eigenschaft NAME WERT"
//   modelle/DATEI.glb       eigene Modelle der Vorlagen (Eigenschaft "Modell", aus Blender als glTF Binary)
//   modus.txt               Spielmodus: Phasen ("phase NAME ART"), Variablen, Knoten und Verbindungen
//
// Das Beispielprojekt "Verteidigung" (assets/projekte/verteidigung) ist ins Programm eingebettet: der bisher fest in
// C++ geschriebene Spielmodus (docs/KONZEPT.md) als Graph. Liegt im Ordner des Nutzers ein Projekt gleichen Namens,
// gilt dieses (so bearbeitet man das Beispiel: der Editor speichert seine Kopie dorthin).
//
// Stand: ein Projekt hat genau einen Spielmodus; er baut auf den Bausteinen der Verteidigung auf (Nexus, Betten,
// Gegner mit Wegfindung, Bauen, Sammeln). Weitere Bausteine und Grundtypen kommen als Knoten bzw. Vorlagen dazu.

// --- Vorlagen ---
// Eine Eigenschaft, die der Grundtyp kennt (die Engine benutzt sie); eigene Eigenschaften kann jede Vorlage dazu
// haben – die liest nur die Logik (Knoten "Eigenschaft der Vorlage")
// Color: Farbe 0xRRGGBB (Datei: "#RRGGBB", Editor: Farbfeld); Model: Name einer Modelldatei im Ordner "modelle"
// des Projekts (Text statt Zahl, TemplateProperty::text)
enum class PropertyKind : uint8_t { Number, Color, Model };
struct PropertyDef {
    const char*  name;
    double       value;    // Vorgabe
    double       min, max;
    const char*  unit;     // für die Anzeige, z. B. "m"
    const char*  help;
    PropertyKind kind = PropertyKind::Number;
    bool         look = false; // gehört zum Aussehen (der Editor zeigt diese neben der Vorschau)
};
struct BaseTypeDef {
    const char*              key;  // in der Datei
    const char*              name; // angezeigt
    std::vector<PropertyDef> properties;
};
std::span<const BaseTypeDef> baseTypes();
const BaseTypeDef*           findBaseType(std::string_view key);

struct TemplateProperty {
    std::string name;
    double      value = 0;
    std::string text; // nur Eigenschaften mit Text (PropertyKind::Model)
};
struct AssetTemplate {
    std::string                   name;
    std::string                   base = "gegner"; // BaseTypeDef::key
    std::vector<TemplateProperty> properties;      // die des Grundtyps (alle) und eigene

    const TemplateProperty* find(std::string_view property) const;
    double value(std::string_view property, double fallback = 0) const;
    void   set(std::string_view property, double value); // legt sie an, falls neu
    std::string text(std::string_view property) const;   // Text einer Eigenschaft (leer, wenn es sie nicht gibt)
    void   setText(std::string_view property, std::string_view text);
    void   fillDefaults();                               // fehlende Eigenschaften des Grundtyps ergänzen
};

// --- Spielmodus ---
// Phase einer Partie. Die Art bestimmt, was die Engine in ihr erlaubt und wie das HUD sie zeigt (DefensePhase:
// Aufbau = ohne Zeitdruck, Nexus versetzbar; Vorbereitung; Kampf = nicht abreißen; Gewonnen/Verloren = Partie vorbei)
struct ModePhase {
    std::string  name;
    DefensePhase kind = DefensePhase::Setup;
};
const char* phaseKindKey(DefensePhase kind);  // in der Datei: aufbau, vorbereitung, kampf, gewonnen, verloren
const char* phaseKindName(DefensePhase kind); // angezeigt

struct GameMode {
    std::string            name = "Spielmodus";
    std::vector<ModePhase> phases;
    LogicGraph             graph;
};

struct Project {
    std::string                name = "Projekt";
    // Karte der Partie: Name einer Szene (scenesDir()/NAME). Leer = das Tal aus Seed und Einstellungen der Welt
    std::string                map;
    // Spielart: wie sich die Figuren bewegen und wie die Kamera schaut (Standard: frei in 3D, Blick aus den Augen;
    // Seitenansicht: Jump-and-Run). Geht mit den Inhalten an die Clients (net/Content.h)
    PlayRules                  play;
    std::vector<AssetTemplate> templates;
    GameMode                   mode;

    // Die eingebetteten Beispielprojekte: "Verteidigung" und "Sprunglauf" (Jump-and-Run in Seitenansicht mit eigener
    // Karte, assets/projekte/sprunglauf + assets/szenen/sprunglauf)
    static Project builtinDefense();
    static Project builtinSideScroller();
    // Projekt dieses Namens: aus dem Ordner des Nutzers, sonst das eingebettete Beispiel dieses Namens bzw.
    // "Verteidigung" (Meldung in note)
    static Project forName(std::string_view name, std::string& note);
    static std::optional<Project> load(const std::filesystem::path& dir, std::string& error);
    bool save(const std::filesystem::path& dir, std::string& error) const;
    // Die Vorlagen als Text (Inhalt von vorlagen.txt) – so schickt sie der Server den Clients (net/Content.h)
    std::string templatesText() const;
    static bool parseTemplates(std::string_view text, std::vector<AssetTemplate>& templates, std::string& error);

    // Für den Übersetzer: Namen der Phasen, Vorlagen und Gegenstände
    LogicContext context() const;
    // Übersetztes Programm des Spielmodus
    LogicProgram compile(std::vector<LogicError>& errors) const { return compileLogic(mode.graph, context(), errors); }
    // Gegnerarten: je Vorlage vom Grundtyp "gegner" eine (Index = MonsterKind = Wert eines Vorlage-Anschlusses)
    std::vector<MonsterDef> monsterDefs() const { return monsterDefsOf(templates); }
    static std::vector<MonsterDef> monsterDefsOf(std::span<const AssetTemplate> templates);
    // Modelldateien, die die Vorlagen nennen (jede einmal, in der Reihenfolge der Vorlagen)
    static std::vector<std::string> modelFilesOf(std::span<const AssetTemplate> templates);
    int templateIndex(std::string_view name) const; // -1 = gibt es nicht
};

inline constexpr std::string_view kDefaultProject = "Verteidigung";
inline constexpr std::string_view kSideProject = "Sprunglauf";

std::filesystem::path    projectsDir(); // userDataDir()/best3dgame/projekte
std::vector<std::string> listProjects(); // Namen der Projekte des Nutzers (alphabetisch)
std::filesystem::path    projectDirFor(std::string_view name);
// Gültiger Name einer Modelldatei: nur ein Dateiname (kein Pfad) mit der Endung .glb
bool isModelFileName(std::string_view name);
constexpr size_t kMaxModelFileBytes = 6u << 20; // größer wird ein Modell nicht an die Clients verschickt
