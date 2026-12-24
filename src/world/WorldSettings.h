#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

// What a world is made of besides its seed: the runtime description that travels to the clients in the welcome, so
// client and server make the same world. Nobody chooses it level by level: the project of the world says it with its
// templates (base type "landscape": levels, plants, weather, length of day; Project::worldSettings fills this in for the
// server, the game and the editor), and only what was chosen for the settings of the project is saved with the world
// (world.txt, WorldStore). Levels go from 0 to kLevels-1; the defaults here are the standards of such a template.

// What was chosen for a setting of the project when the world was created (logic/Project.h ProjectSetting): its name
// and the number the rules get. (An entry "old:rounds", "old:difficulty", "old:prepare" or "old:area" is the level
// 0..3 of a world from when the engine itself had these settings: it goes to the setting of the project that has the
// values of then, Project::chosenValue.)
struct MatchSetting {
    std::string name;
    double      value = 0;
    bool operator==(const MatchSetting&) const = default;
};

// The shape of the land itself, on which the levels of WorldSettings put water and plants. The standard is a green
// valley: gentle hills with mountains all around. Heights and lengths in m
struct LandForm {
    enum class Hills : uint8_t { Round, Dunes }; // Dunes: long ridges with a gentle and a steep side
    Hills    hills = Hills::Round;
    uint8_t  hillHeight = 14;      // from the hollows to the tops; 0 = an even plain
    uint16_t hillLength = 125;     // from one hill to the next
    uint8_t  stepHeight = 0;       // the land rises in steps with flat tops and steep walls; 0 = smooth
    uint16_t mountainsFrom = 900;  // so far from the middle the mountains around begin
    uint8_t  mountainHeight = 100; // % of what the level of the mountains says; 0 = none around
    static constexpr int kMaxHillHeight = 80, kMinHillLength = 40, kMaxHillLength = 1000, kMaxStepHeight = 80;
    static constexpr int kMinMountainsFrom = 300, kMaxMountainsFrom = 6000, kMaxMountainHeight = 200;

    bool operator==(const LandForm&) const = default;
    void clamp() {
        if (hills > Hills::Dunes) hills = Hills::Round;
        hillHeight = (uint8_t)std::min<int>(hillHeight, kMaxHillHeight);
        hillLength = (uint16_t)std::clamp<int>(hillLength, kMinHillLength, kMaxHillLength);
        stepHeight = (uint8_t)std::min<int>(stepHeight, kMaxStepHeight);
        mountainsFrom = (uint16_t)std::clamp<int>(mountainsFrom, kMinMountainsFrom, kMaxMountainsFrom);
        mountainHeight = (uint8_t)std::min<int>(mountainHeight, kMaxMountainHeight);
    }
};

struct WorldSettings {
    static constexpr int kLevels = 4;
    static constexpr int kMinMinutes = 5, kMaxMinutes = 12 * 60, kMinuteStep = 5; // day and night length
    static constexpr int kMinArea = 30, kMaxArea = 1200;                         // m, radius of the player area

    uint8_t mountains = 2;      // mountains around: hill country, low mountains, mountains, high mountains
    uint8_t innerMountains = 0; // mountains in the middle: none, hills, single mountains, many mountains
    uint8_t lakes = 0;          // lakes (in addition to the pond at the start): none, few, some, many
    uint8_t rivers = 0;         // rivers: none, brooks, brooks and rivers, plus a stream
    uint8_t trees = 1;          // how dense the plants stand: sparse, normal, dense, very dense
    uint8_t weather = 0;   // weather: changeable, mostly sunny, mostly overcast, stormy
    uint16_t dayMinutes = 15;  // sunrise to sunset
    uint16_t nightMinutes = 5; // sunset to sunrise
    uint16_t sunrise = 6 * 60, sunset = 20 * 60; // what the clock shows then: minutes since midnight
    static constexpr int kMinSunHours = 1, kMaxSunHours = 23; // the sun is up at least and at most this long by the clock
    bool     pond = true;      // a pond near the start
    bool     grass = true;     // grass grows on the ground
    LandForm form;             // the shape of the land
    // Which project the world plays: 1 = the project the world names (every world the menu "New world" makes),
    // 0 = none - a flat bare ground (a server or a test run without --mode 1 / --match; logic/Project.h projectOfWorld)
    uint8_t mode = 0;
    // A match: radius of the player area around the middle of the world in m, 0 = no border (rules/Match.h
    // areaRadius). The project of the world says it (Project::areaOf – a fixed radius or one of its settings); the
    // server puts it here when it builds the world, and the welcome carries it to the clients. Not in world.txt
    uint16_t areaMeters = 250;
    // No landscape: a flat, bare ground without trees, grass, water and small details - nothing is generated from the
    // seed. For a project that shows no world (a game on the screen, Project::hasWorld): the server puts it here when
    // it builds the world and the welcome carries it to the clients, like the area. Not in world.txt
    bool empty = false;
    // A flat bare ground that is drawn, without plants, grass and water: a world without a project, or one whose
    // project names a landscape it does not have. Nothing is generated from the seed either
    bool bare = false;
    // Which plants grow by themselves in a landscape made from the seed: names of templates of the base type "plant" of
    // the project with their shares, groups that form groves of their own divided by "|", e.g.
    // "Oak 7, Birch 3 | Spruce 65, Pine 35". Empty = none. The project says it (its landscape); put here and carried to
    // the clients like the area. Not in world.txt
    std::string plants;
    static constexpr size_t kMaxPlantsText = 250; // bytes (one byte of the message says how many)
    // The players have factions (Project::factions): each starts and comes back at the camp of theirs, the camps
    // stand in the world. The project says it; put here and carried to the clients like the area. Not in world.txt
    bool factions = false;
    // The settings of the project of the world as chosen for it (only what was chosen: a setting that is missing here
    // has the standard of the project). Only the server needs them – they do not travel in the welcome
    std::vector<MatchSetting> match;

    bool isMatch() const { return mode == 1; }
    bool generated() const { return !empty && !bare; } // a landscape is made from the seed

    bool operator==(const WorldSettings&) const = default;

    // Clamp to valid levels (files, network)
    void clamp() {
        for (uint8_t* v : {&mountains, &innerMountains, &lakes, &rivers, &trees, &weather})
            if (*v >= kLevels) *v = kLevels - 1;
        form.clamp();
        if (areaMeters != 0) areaMeters = (uint16_t)std::clamp((int)areaMeters, kMinArea, kMaxArea);
        if (mode > 1) mode = 1;
        for (uint16_t* m : {&dayMinutes, &nightMinutes}) // round to 5 min steps
            *m = (uint16_t)(std::clamp((*m + kMinuteStep / 2) / kMinuteStep * kMinuteStep, kMinMinutes, kMaxMinutes));
        sunrise = std::min<uint16_t>(sunrise, (24 - kMinSunHours) * 60);
        sunset = (uint16_t)std::clamp<int>(sunset, sunrise + kMinSunHours * 60, std::min(sunrise + kMaxSunHours * 60, 24 * 60));
    }
};

// Values of the levels (index = level). Middle level = previous world.
constexpr float kMountainScale[WorldSettings::kLevels] = {0.3f, 0.6f, 1.0f, 1.4f}; // factor on the mountain height

// Duration for humans: "45 min", "2 h", "1 h 30 min"
inline std::string durationText(int minutes) {
    if (minutes < 60) return std::to_string(minutes) + " min";
    if (minutes % 60 == 0) return std::to_string(minutes / 60) + " h";
    return std::to_string(minutes / 60) + " h " + std::to_string(minutes % 60) + " min";
}
