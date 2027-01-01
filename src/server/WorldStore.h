#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rules/Equipment.h"
#include "rules/Match.h"
#include "rules/Faction.h"
#include "rules/Resources.h"
#include "world/DayCycle.h"
#include "world/Felling.h"
#include "world/PixelGround.h"
#include "world/WorldSettings.h"
#include "rules/Race.h"
#include "math/Math.h"

// Saved state of a player in a world
struct PlayerRecord {
    std::string name;            // last used name (for information only)
    Race        race = Race::First; // chosen on the first visit, fixed afterwards
    std::optional<Faction> faction;  // last played faction (older save states: none)
    bool        hasPosition = false;
    Vec3        feet;
    float       yaw = 0;
    Inventory   inventory;
    double      playSeconds = 0; // total play time in this world
    std::string firstSeen, lastSeen; // local time "YYYY-MM-DD hh:mm:ss"
};

// State of a match (match.txt). A running attack is not saved: after loading, the preparation of the same
// round starts over
struct MatchRecord {
    bool         exists = false;              // match.txt existed (otherwise: new match)
    PhaseKind phase = PhaseKind::Setup; // kind of the phase: Setup, Prepare, Won or Lost
    // Phase of the project with its name and its whole duration (< 0 without time limit); empty or kSecondsUnknown for
    // save states from earlier (then phase counts)
    static constexpr float kSecondsUnknown = -2.0f;
    std::string  phaseName;
    float        phaseSeconds = kSecondsUnknown;
    // Saved variables of the logic (LogicVariable::saved)
    std::vector<std::pair<std::string, double>> variables;
    // Where players without another place start (otherwise the default of the map)
    bool         hasStart = false;
    float        startX = 0, startZ = 0;
    // Structures of the match (rules/Structure.h): the template by its name
    struct Structure {
        std::string templateName, name;
        float       x = 0, y = 0, z = 0, yaw = 0;
        int         health = 0;
        uint32_t    entity = 0; // its object in the scene if the map placed it
        std::string owner;      // player key of who it belongs to (empty: nobody)
        bool        built = false; // a player placed it
    };
    std::vector<Structure> structures;
    // Defeated guards (enemies the map places): numbers of their objects in the scene
    std::vector<uint32_t> guardsDefeated;
};

struct WorldInfo {
    std::filesystem::path dir;
    uint32_t              seed = 0;
    // Only what world.txt has: whether it plays its project (mode) and what was chosen for the settings of that
    // (match). The rest the project says (Project::worldSettings)
    WorldSettings         settings;
    std::string           created;
    std::string           project = "Verteidigung"; // project with the game mode (logic/Project.h, world.txt)
    bool                  projectNamed = false;     // world.txt names it (older worlds do not: the default above)
    int                   players = 0;
    bool                  copy = false; // a copy somebody kept (Server::saveCopy): it stays as it is, whoever plays it on gets a new world
    std::string           lastPlayed; // most recent lastSeen of all players (only from list()), empty = never played
};

// World names are folder names: short enough that "Spiel von <Name> · <Welt>" fits into the server name (64 B)
constexpr size_t kMaxWorldNameBytes = 24;

// A saved world on disk:
//
//   <world folder>/world.txt               seed, project, what was chosen for its settings and creation date
//   <world folder>/plants.txt              felled trees and when they grow back
//   <world folder>/sky.txt                 time of day and moon phase
//   <world folder>/match.txt             match: phase, variables of the rules, start place, structures
//   <world folder>/resources.txt           a match: taken gathering spots and when they grow back
//   <world folder>/players/<key>.txt       one player (name, race, faction, position, equipment, bag,
//                                          play time)
//   <world folder>/server.lock             exists while a server uses the world
//
// All files are plain text (UTF-8, "key=value"). Writing first goes into a temporary file that then replaces the old
// one – so a crash in the middle of saving never leaves a half file.
class WorldStore {
public:
    WorldStore() = default;
    WorldStore(const WorldStore&) = delete;
    WorldStore& operator=(const WorldStore&) = delete;
    ~WorldStore() { close(); }

    // Opens the world in the folder dir or creates it with newSeed and newSettings (for an existing world its saved
    // ones apply). Releases the world for other servers as soon as this object is destroyed. false + error text if that
    // does not work.
    bool open(const std::filesystem::path& dir, uint32_t newSeed, const WorldSettings& newSettings,
              std::string& error, const std::string& newProject = {});
    // Releases the world (deletes server.lock)
    void close();
    // Whether a server (also of another process) uses the world in this folder right now
    static bool inUse(const std::filesystem::path& dir);
    // A name for a new world beside others that none of them has: the name itself, else "Name 2", "Name 3" ...
    static std::string freeName(const std::filesystem::path& worldsDir, const std::string& name);
    // Copies a saved world into a folder that does not exist yet. kept: the copy stays as it is (WorldInfo::copy)
    static bool copyWorld(const std::filesystem::path& from, const std::filesystem::path& to, bool kept, std::string& error);
    static bool isCopy(const std::filesystem::path& dir);

    bool                         isNew() const { return isNew_; }
    uint32_t                     seed() const { return info_.seed; }
    const WorldSettings&         settings() const { return info_.settings; }
    // What applies for the settings of the project from now on (WorldSettings::match): written into world.txt
    bool                         saveMatchSettings(std::vector<MatchSetting> match, std::string& error);
    const std::string&           project() const { return info_.project; }
    const WorldInfo&             info() const { return info_; }
    const std::filesystem::path& dir() const { return info_.dir; }

    // nullopt if the player has never been here. Broken files are put aside (*.defekt).
    std::optional<PlayerRecord> loadPlayer(const std::string& key);
    bool                        savePlayer(const std::string& key, const PlayerRecord& record, std::string& error);
    int                         playerCount() const;

    // Felled trees. treeCount makes sure the file fits the world (otherwise it is ignored).
    std::vector<Felling::FelledTree> loadFelled(size_t treeCount) const;
    bool saveFelled(const std::vector<Felling::FelledTree>& felled, size_t treeCount, std::string& error) const;

    // A match: taken gathering spots with the remaining time (nodeCount as a check like for the felled plants)
    std::vector<ResourceField::Taken> loadResources(size_t nodeCount) const;
    bool saveResources(const std::vector<ResourceField::Taken>& taken, size_t nodeCount, std::string& error) const;

    // A match on a map with a ground of pixels: what was dug away (ground.txt; its size as a check - another map: none).
    // loadGround returns the chunks it set. Refining 8 to 16 pixels per metre preserves damage at the same extent.
    int  loadGround(PixelGround& ground, const char* file = "ground.txt") const;
    bool saveGround(const PixelGround& ground, std::string& error, const char* file = "ground.txt") const;

    // A match: state of the match (new world: preparation of the first round)
    MatchRecord loadMatch() const;
    bool          saveMatch(const MatchRecord& record, std::string& error) const;

    // What the rules keep for the next worlds of this project (LogicVariable::kept): NAME or NAME[ENTRY] with its
    // number, one file per project for all worlds of this computer
    using KeptValues = std::vector<std::pair<std::string, double>>;
    static KeptValues loadKept(const std::string& project);
    static bool       saveKept(const std::string& project, const KeptValues& values, std::string& error);

    // What the screen rune of a project remembers on this computer (game/ScreenFiles.h ScreenMemory), host or guest: the
    // same form, another file - the server never reads it
    static KeptValues loadRemembered(const std::string& project, bool* unreadable = nullptr); // (true: there is a file, but it cannot be read now)
    static bool       saveRemembered(const std::string& project, const KeptValues& values, std::string& error);

    // A ground of pixels the rules keep for later matches of this project (node "Keep the ground"), place 1 ..: a file of
    // its own beside the kept values, for all worlds of this computer. It fits only the map it was kept on
    // (PixelGround::mapNumber) and ends with a checksum; load puts it into a ground that is that map with nothing dug.
    // Empty text: loaded, otherwise why not
    static bool        saveKeptGround(const std::string& project, int place, const PixelGround& ground, std::string& error);
    static std::string loadKeptGround(const std::string& project, int place, PixelGround& ground);
    static void        removeKeptGround(const std::string& project, int place);

    // A moment the rules have kept (node "Keep this moment"), place 1 ..: moment1.txt with its variables, moment1-ground.txt.
    // ground: the one of the map without anything dug. false: there is none
    struct SavedMoment {
        KeptValues  variables;
        uint64_t    random = 0;
        PixelGround ground;
    };
    bool loadMoment(int place, SavedMoment& moment) const;
    bool saveMoment(int place, const SavedMoment& moment, std::string& error) const;
    void removeMoment(int place) const;

    // The saved variables of the rules of a world that is not open (match.txt; empty: none) - for the title screen
    static KeptValues savedVariables(const std::filesystem::path& worldDir);
    static std::filesystem::file_time_type savedAt(const std::filesystem::path& worldDir); // when match.txt was written

    // Time of day and moon phase (new world: morning, full moon); world: its weather and length of day
    WorldClock loadClock(const WorldSettings& world) const;
    bool       hasClock() const; // false = new world, the clock has never been saved
    bool       saveClock(const WorldClock& clock, std::string& error) const;

    // All worlds in a folder, sorted by name (for --list-worlds and the world selection when hosting).
    // Reads every player file for that (lastPlayed) – only call when opening a menu, not per frame.
    static std::vector<WorldInfo> list(const std::filesystem::path& worldsDir);

private:
    std::filesystem::path playerPath(const std::string& key) const;

    WorldInfo info_;
    bool      isNew_ = false;
    intptr_t  lock_ = -1; // HANDLE or file descriptor of server.lock
};

// Player key: 32 hex digits (lowercase), generated randomly once by the game
bool        isValidPlayerKey(const std::string& key);
std::string localTimestamp();

// Checks a new world name (becomes the folder name). Allowed is what works as a folder on Windows and Linux alike.
// false + error text for the UI.
bool checkWorldName(std::string_view name, std::string& error);

// UTF-8 <-> path
std::filesystem::path pathFromUtf8(const std::string& utf8);
std::string           pathToUtf8(const std::filesystem::path& path);
