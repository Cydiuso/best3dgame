#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rules/Equipment.h"
#include "rules/Building.h"
#include "rules/Defense.h"
#include "rules/Faction.h"
#include "rules/Resources.h"
#include "world/DayCycle.h"
#include "world/Forest.h"
#include "world/WorldSettings.h"
#include "rules/Race.h"
#include "math/Math.h"

// Gespeicherter Stand eines Spielers in einer Welt
struct PlayerRecord {
    std::string name;            // zuletzt benutzter Name (nur zur Information)
    Race        race = Race::Human; // beim ersten Betreten gewählt, danach fest
    std::optional<Faction> faction;  // zuletzt gespielte Fraktion (ältere Spielstände: keine)
    bool        hasPosition = false;
    Vec3        feet;
    float       yaw = 0;
    Inventory   inventory;
    double      playSeconds = 0; // gesamte Spielzeit in dieser Welt
    std::string firstSeen, lastSeen; // Ortszeit "JJJJ-MM-TT hh:mm:ss"
};

// Stand einer Verteidigungspartie (defense.txt). Ein laufender Angriff wird nicht gespeichert: nach dem Laden beginnt
// die Vorbereitung derselben Runde von vorn
struct DefenseRecord {
    bool         exists = false;              // defense.txt gab es (sonst: neue Partie)
    DefensePhase phase = DefensePhase::Setup; // Art der Phase: Setup, Prepare, Won oder Lost
    // Phase des Projekts mit Namen und ihre ganze Dauer (< 0 ohne Zeitlimit); leer bzw. kSecondsUnknown bei
    // Spielständen von früher (dann zählt phase)
    static constexpr float kSecondsUnknown = -2.0f;
    std::string  phaseName;
    float        phaseSeconds = kSecondsUnknown;
    int          round = 1;
    int          rounds = 0;                  // Runden der Partie (Anzeige), 0 = nicht gespeichert
    int          nexusAllowed = -1;           // Nexus darf versetzt werden (Logik): 0, 1, -1 = nicht gespeichert
    // Gespeicherte Variablen der Logik (LogicVariable::saved)
    std::vector<std::pair<std::string, double>> variables;
    int          nexusHealth = kNexusHealth;
    bool         hasNexus = false;  // Lage gespeichert (sonst Standard)
    float        nexusX = 0, nexusZ = 0;
    bool         nexusMoved = false; // vor der ersten Runde schon einmal versetzt
    struct Bed {
        std::string key; // Spielerschlüssel des Besitzers
        float       x = 0, z = 0, yaw = 0;
    };
    std::vector<Bed> beds;
    // Besiegte Wachen (Gegner, die die Karte aufstellt): Nummern ihrer Objekte in der Szene
    std::vector<uint32_t> guardsDefeated;
};

struct WorldInfo {
    std::filesystem::path dir;
    uint32_t              seed = 0;
    WorldSettings         settings;   // Berge, Wasser, Wald, Wetter, Tag/Nacht (world.txt, fehlt = Standard)
    std::string           created;
    std::string           project = "Verteidigung"; // Projekt mit dem Spielmodus (logic/Project.h, world.txt)
    int                   players = 0;
    std::string           lastPlayed; // jüngstes lastSeen aller Spieler (nur von list()), leer = nie gespielt
};

// Weltnamen sind Ordnernamen: so kurz, dass "Spiel von <Name> · <Welt>" in den Servernamen (64 B) passt
constexpr size_t kMaxWorldNameBytes = 24;

// Eine gespeicherte Welt auf der Festplatte:
//
//   <Weltordner>/world.txt               Seed, Welteinstellungen und Erstellungsdatum
//   <Weltordner>/forest.txt              gefällte Bäume und wann sie nachwachsen
//   <Weltordner>/sky.txt                 Tageszeit und Mondphase
//   <Weltordner>/defense.txt             Verteidigung: Phase, Runde, Nexus, Betten
//   <Weltordner>/resources.txt           Verteidigung: genommene Sammelstellen und wann sie nachwachsen
//   <Weltordner>/buildings.txt           Verteidigung: Bauteile (Art, Feld, Richtung, Haltbarkeit)
//   <Weltordner>/players/<Schlüssel>.txt ein Spieler (Name, Rasse, Fraktion, Position, Ausrüstung, Tasche,
//                                        Spielzeit)
//   <Weltordner>/server.lock             existiert, solange ein Server die Welt benutzt
//
// Alle Dateien sind einfacher Text (UTF-8, "schlüssel=wert"). Geschrieben wird erst in eine temporäre Datei,
// die dann die alte ersetzt – ein Absturz mitten im Speichern hinterlässt also nie eine halbe Datei.
class WorldStore {
public:
    WorldStore() = default;
    WorldStore(const WorldStore&) = delete;
    WorldStore& operator=(const WorldStore&) = delete;
    ~WorldStore() { close(); }

    // Öffnet die Welt im Ordner dir oder legt sie mit newSeed und newSettings an (bei einer vorhandenen Welt gelten
    // deren gespeicherte). Gibt die Welt für andere Server frei, sobald dieses Objekt zerstört wird. false +
    // Fehlertext, wenn das nicht geht.
    bool open(const std::filesystem::path& dir, uint32_t newSeed, const WorldSettings& newSettings,
              std::string& error, const std::string& newProject = {});
    // Gibt die Welt frei (löscht server.lock)
    void close();

    bool                         isNew() const { return isNew_; }
    uint32_t                     seed() const { return info_.seed; }
    const WorldSettings&         settings() const { return info_.settings; }
    const std::string&           project() const { return info_.project; }
    const WorldInfo&             info() const { return info_; }
    const std::filesystem::path& dir() const { return info_.dir; }

    // nullopt, wenn der Spieler hier noch nie war. Kaputte Dateien werden beiseitegelegt (*.defekt).
    std::optional<PlayerRecord> loadPlayer(const std::string& key);
    bool                        savePlayer(const std::string& key, const PlayerRecord& record, std::string& error);
    int                         playerCount() const;

    // Gefällte Bäume. treeCount sichert ab, dass die Datei zur Welt passt (sonst wird sie ignoriert).
    std::vector<Forest::FelledTree> loadForest(size_t treeCount) const;
    bool saveForest(const std::vector<Forest::FelledTree>& felled, size_t treeCount, std::string& error) const;

    // Verteidigung: genommene Sammelstellen mit verbleibender Zeit (nodeCount wie beim Wald zur Kontrolle)
    std::vector<ResourceField::Taken> loadResources(size_t nodeCount) const;
    bool saveResources(const std::vector<ResourceField::Taken>& taken, size_t nodeCount, std::string& error) const;

    // Verteidigung: Bauteile (IDs werden beim Laden neu vergeben)
    std::vector<Piece> loadBuildings() const;
    bool               saveBuildings(std::span<const Piece> pieces, std::string& error) const;

    // Verteidigung: Stand der Partie (neue Welt: Vorbereitung der ersten Runde)
    DefenseRecord loadDefense() const;
    bool          saveDefense(const DefenseRecord& record, std::string& error) const;

    // Tageszeit und Mondphase (neue Welt: Vormittag, Vollmond)
    WorldClock loadClock() const;
    bool       hasClock() const; // false = neue Welt, die Uhr wurde noch nie gespeichert
    bool       saveClock(const WorldClock& clock, std::string& error) const;

    // Alle Welten in einem Ordner, nach Namen sortiert (für --list-worlds und die Weltauswahl beim Hosten).
    // Liest dafür jede Spielerdatei (lastPlayed) – nur beim Öffnen eines Menüs aufrufen, nicht pro Frame.
    static std::vector<WorldInfo> list(const std::filesystem::path& worldsDir);

private:
    std::filesystem::path playerPath(const std::string& key) const;

    WorldInfo info_;
    bool      isNew_ = false;
    intptr_t  lock_ = -1; // HANDLE bzw. Dateideskriptor von server.lock
};

// Spielerschlüssel: 32 Hex-Ziffern (klein), vom Spiel einmal zufällig erzeugt
bool        isValidPlayerKey(const std::string& key);
std::string localTimestamp();

// Prüft einen neuen Weltnamen (wird zum Ordnernamen). Erlaubt ist, was unter Windows und Linux
// gleichermaßen als Ordner geht. false + Fehlertext für die Oberfläche.
bool checkWorldName(std::string_view name, std::string& error);

// UTF-8 <-> Pfad
std::filesystem::path pathFromUtf8(const std::string& utf8);
std::string           pathToUtf8(const std::filesystem::path& path);
