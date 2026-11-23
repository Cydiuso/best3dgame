#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>

// Settings when creating a world (menu "Neue Welt", server --mountains ...). The defaults here are the world as it was
// before the settings existed (missing entries of old worlds); "Neue Welt" suggests somewhat more. Together with the
// seed they define the world: client and server generate the same terrain from them (the server sends them in the
// welcome), stored in world.txt (WorldStore). Landscape and weather are levels 0..kLevels-1, day and night minutes (5
// min steps up to 12 h); the defaults give exactly the world as it was before these settings – older worlds without
// entries thus stay unchanged.
struct WorldSettings {
    static constexpr int kLevels = 4;
    static constexpr int kMinMinutes = 5, kMaxMinutes = 12 * 60, kMinuteStep = 5; // day and night length

    uint8_t mountains = 2;       // mountains around: hill country, low mountains, mountains, high mountains
    uint8_t valleyMountains = 0; // mountains in the valley: none, hills, single mountains, many mountains
    uint8_t lakes = 0;           // lakes (in addition to the pond at the start): none, few, some, many
    uint8_t rivers = 0;          // rivers: none, brooks, brooks and rivers, plus a stream
    uint8_t trees = 1;           // forest: sparse, normal, dense, primeval forest
    uint8_t weather = 0;   // weather: changeable, mostly sunny, mostly overcast, stormy
    uint16_t dayMinutes = 15;  // sunrise to sunset
    uint16_t nightMinutes = 5; // sunset to sunrise
    // Game mode (docs/CONCEPT.md): 0 = free play (factions, camps, NPC), 1 = defense (nexus, rounds)
    uint8_t mode = 0;
    // Defense only, per level 0..kLevels-1 (values in rules/Defense.h): number of rounds, difficulty, size of the
    // player area, preparation time between the rounds
    uint8_t rounds = 1, difficulty = 1, area = 1, prepare = 1;

    bool defense() const { return mode == 1; }

    bool operator==(const WorldSettings&) const = default;

    // Clamp to valid levels (files, network)
    void clamp() {
        for (uint8_t* v : {&mountains, &valleyMountains, &lakes, &rivers, &trees, &weather, &rounds, &difficulty, &area,
                           &prepare})
            if (*v >= kLevels) *v = kLevels - 1;
        if (mode > 1) mode = 1;
        for (uint16_t* m : {&dayMinutes, &nightMinutes}) // round to 5 min steps
            *m = (uint16_t)(std::clamp((*m + kMinuteStep / 2) / kMinuteStep * kMinuteStep, kMinMinutes, kMaxMinutes));
    }
};

// Values of the levels (index = level). Middle level = previous world.
constexpr float kMountainScale[WorldSettings::kLevels] = {0.3f, 0.6f, 1.0f, 1.4f}; // factor on the mountain height

// Names for the menu and the world list
inline const char* mountainsName(int level) {
    static const char* names[] = {"Hügelland", "Mittelgebirge", "Gebirge", "Hochgebirge"};
    return names[level % WorldSettings::kLevels];
}
inline const char* valleyMountainsName(int level) {
    static const char* names[] = {"Keine", "Hügel", "Einzelne Berge", "Viele Berge"};
    return names[level % WorldSettings::kLevels];
}
inline const char* lakesName(int level) {
    static const char* names[] = {"Keine", "Wenige", "Einige", "Viele"};
    return names[level % WorldSettings::kLevels];
}
inline const char* riversName(int level) {
    static const char* names[] = {"Keine", "Bäche", "Bäche, Flüsse", "Mit Strom"};
    return names[level % WorldSettings::kLevels];
}
inline const char* treesName(int level) {
    static const char* names[] = {"Licht", "Normal", "Dicht", "Urwald"};
    return names[level % WorldSettings::kLevels];
}
inline const char* weatherName(int level) {
    static const char* names[] = {"Wechselhaft", "Meist sonnig", "Meist trüb", "Stürmisch"};
    return names[level % WorldSettings::kLevels];
}
inline const char* gameModeName(int mode) { return mode == 1 ? "Verteidigung" : "Freies Spiel"; }
inline const char* roundsName(int level) {
    static const char* names[] = {"5 Runden", "10 Runden", "15 Runden", "20 Runden"};
    return names[level % WorldSettings::kLevels];
}
inline const char* difficultyName(int level) {
    static const char* names[] = {"Leicht", "Normal", "Schwer", "Sehr schwer"};
    return names[level % WorldSettings::kLevels];
}
inline const char* areaName(int level) {
    static const char* names[] = {"Klein", "Mittel", "Groß", "Riesig"};
    return names[level % WorldSettings::kLevels];
}
inline const char* prepareName(int level) {
    static const char* names[] = {"2 min", "3 min", "4 min", "5 min"};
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
