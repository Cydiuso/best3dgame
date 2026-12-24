#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

#include "core/Text.h"

// Settings when creating a world (menu "Neue Welt", server --mountains ...). The defaults here are the world as it was
// before the settings existed (missing entries of old worlds); "Neue Welt" suggests somewhat more. Together with the
// seed they define the world: client and server generate the same terrain from them (the server sends them in the
// welcome), stored in world.txt (WorldStore). Landscape and weather are levels 0..kLevels-1, day and night minutes (5
// min steps up to 12 h); the defaults give exactly the world as it was before these settings – older worlds without
// entries thus stay unchanged.
// What was chosen for a setting of the project when the world was created (logic/Project.h ProjectSetting): its name
// and the number the rules get. (An entry "old:rounds", "old:difficulty", "old:prepare" or "old:area" is the level
// 0..3 of a world from when the engine itself had these settings: it goes to the setting of the project that has the
// values of then, Project::chosenValue.)
struct MatchSetting {
    std::string name;
    double      value = 0;
    bool operator==(const MatchSetting&) const = default;
};

struct WorldSettings {
    static constexpr int kLevels = 4;
    static constexpr int kMinMinutes = 5, kMaxMinutes = 12 * 60, kMinuteStep = 5; // day and night length
    static constexpr int kMinArea = 30, kMaxArea = 1200;                         // m, radius of the player area

    uint8_t mountains = 2;       // mountains around: hill country, low mountains, mountains, high mountains
    uint8_t valleyMountains = 0; // mountains in the valley: none, hills, single mountains, many mountains
    uint8_t lakes = 0;           // lakes (in addition to the pond at the start): none, few, some, many
    uint8_t rivers = 0;          // rivers: none, brooks, brooks and rivers, plus a stream
    uint8_t trees = 1;           // forest: sparse, normal, dense, primeval forest
    uint8_t weather = 0;   // weather: changeable, mostly sunny, mostly overcast, stormy
    uint16_t dayMinutes = 15;  // sunrise to sunset
    uint16_t nightMinutes = 5; // sunset to sunrise
    // Which project the world plays: 1 = the project the world names (every world the menu "New world" makes),
    // 0 = none - the bare valley from the seed (older worlds, a server or a test run without --mode 1 / --match;
    // logic/Project.h projectOfWorld)
    uint8_t mode = 0;
    // A match: radius of the player area around the middle of the world in m, 0 = no border (rules/Match.h
    // areaRadius). The project of the world says it (Project::areaOf – a fixed radius or one of its settings); the
    // server puts it here when it builds the world, and the welcome carries it to the clients. Not in world.txt
    uint16_t areaMeters = 250;
    // No landscape: a flat, bare ground without trees, grass, water and small details - nothing is generated from the
    // seed. For a project that shows no world (a game on the screen, Project::hasWorld): the server puts it here when
    // it builds the world and the welcome carries it to the clients, like the area. Not in world.txt
    bool empty = false;
    // Which plants grow by themselves in a landscape made from the seed: names of templates of the base type "plant" of
    // the project with their shares, groups that form groves of their own divided by "|", e.g.
    // "Oak 7, Birch 3 | Spruce 65, Pine 35". Empty = none. The project says it (its landscape); put here and carried to
    // the clients like the area. Not in world.txt
    std::string plants;
    static constexpr size_t kMaxPlantsText = 200; // bytes
    // The players have factions (Project::factions): each starts and comes back at the camp of theirs, the camps
    // stand in the world. The project says it; put here and carried to the clients like the area. Not in world.txt
    bool factions = false;
    // The settings of the project of the world as chosen for it (only what was chosen: a setting that is missing here
    // has the standard of the project). Only the server needs them – they do not travel in the welcome
    std::vector<MatchSetting> match;

    bool isMatch() const { return mode == 1; }

    bool operator==(const WorldSettings&) const = default;

    // Clamp to valid levels (files, network)
    void clamp() {
        for (uint8_t* v : {&mountains, &valleyMountains, &lakes, &rivers, &trees, &weather})
            if (*v >= kLevels) *v = kLevels - 1;
        if (areaMeters != 0) areaMeters = (uint16_t)std::clamp((int)areaMeters, kMinArea, kMaxArea);
        if (mode > 1) mode = 1;
        for (uint16_t* m : {&dayMinutes, &nightMinutes}) // round to 5 min steps
            *m = (uint16_t)(std::clamp((*m + kMinuteStep / 2) / kMinuteStep * kMinuteStep, kMinMinutes, kMaxMinutes));
    }
};

// Values of the levels (index = level). Middle level = previous world.
constexpr float kMountainScale[WorldSettings::kLevels] = {0.3f, 0.6f, 1.0f, 1.4f}; // factor on the mountain height

// Names for the menu and the world list
inline const char* mountainsName(int level) {
    static const char* names[] = {trKey("Hill country"), trKey("Low mountains"), trKey("Mountain range"),
                                  trKey("High mountains")};
    return names[level % WorldSettings::kLevels];
}
inline const char* valleyMountainsName(int level) {
    static const char* names[] = {trKey("None"), trKey("Hills"), trKey("Single mountains"), trKey("Many mountains")};
    return names[level % WorldSettings::kLevels];
}
inline const char* lakesName(int level) {
    static const char* names[] = {trKey("None"), trKey("Few"), trKey("Some"), trKey("Many")};
    return names[level % WorldSettings::kLevels];
}
inline const char* riversName(int level) {
    static const char* names[] = {trKey("None"), trKey("Brooks"), trKey("Brooks, rivers"), trKey("Large river")};
    return names[level % WorldSettings::kLevels];
}
inline const char* treesName(int level) {
    static const char* names[] = {trKey("Sparse"), trKey("Normal"), trKey("Dense"), trKey("Jungle")};
    return names[level % WorldSettings::kLevels];
}
inline const char* weatherName(int level) {
    static const char* names[] = {trKey("Changeable"), trKey("Mostly sunny"), trKey("Mostly overcast"), trKey("Stormy")};
    return names[level % WorldSettings::kLevels];
}
// Duration for humans: "45 min", "2 h", "1 h 30 min"
inline std::string durationText(int minutes) {
    if (minutes < 60) return std::to_string(minutes) + " min";
    if (minutes % 60 == 0) return std::to_string(minutes / 60) + " h";
    return std::to_string(minutes / 60) + " h " + std::to_string(minutes % 60) + " min";
}

// World as a short code "SEED-BTSFWW-DAY-NIGHT" (levels mountains, mountains in the valley, lakes, rivers, forest,
// weather as digits, day and night in minutes), e.g. "1337-200010-15-5". Shown at the top left in the game and in the
// F3 command: --world-code CODE replays exactly this world (without save state) – so a spot from any world can be reproduced.
struct WorldCode {
    uint32_t      seed = 0;
    WorldSettings settings;
};
inline std::string worldCode(uint32_t seed, const WorldSettings& w) {
    std::string levels;
    for (uint8_t v : {w.mountains, w.valleyMountains, w.lakes, w.rivers, w.trees, w.weather}) levels += char('0' + v);
    return std::to_string(seed) + "-" + levels + "-" + std::to_string(w.dayMinutes) + "-" +
           std::to_string(w.nightMinutes);
}
inline std::optional<WorldCode> parseWorldCode(const std::string& code) {
    WorldCode c;
    char* end = nullptr;
    c.seed = (uint32_t)std::strtoul(code.c_str(), &end, 10);
    if (end == code.c_str() || *end != '-') return std::nullopt;
    const char* p = end + 1;
    for (uint8_t* v : {&c.settings.mountains, &c.settings.valleyMountains, &c.settings.lakes, &c.settings.rivers,
                       &c.settings.trees, &c.settings.weather}) {
        if (*p < '0' || *p >= '0' + WorldSettings::kLevels) return std::nullopt;
        *v = (uint8_t)(*p++ - '0');
    }
    if (*p++ != '-') return std::nullopt;
    c.settings.dayMinutes = (uint16_t)std::strtoul(p, &end, 10);
    if (end == p || *end != '-') return std::nullopt;
    p = end + 1;
    c.settings.nightMinutes = (uint16_t)std::strtoul(p, &end, 10);
    if (end == p || *end != 0) return std::nullopt;
    c.settings.clamp();
    return c;
}
