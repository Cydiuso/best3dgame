#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>

// Einstellungen beim Anlegen einer Welt (Menü "Neue Welt", Server --mountains ...). Die Standardwerte hier sind die
// Welt, wie sie vor den Einstellungen war (fehlende Einträge alter Welten); "Neue Welt" schlägt etwas mehr vor. Zusammen mit dem Seed legen sie die
// Welt fest: Client und Server erzeugen daraus dasselbe Gelände (der Server schickt sie im Welcome mit), gespeichert in
// world.txt (WorldStore). Landschaft und Wetter sind Stufen 0..kLevels-1, Tag und Nacht Minuten (5-min-Schritte bis
// 12 h); die Standardwerte ergeben genau die Welt, wie sie vor diesen Einstellungen war – ältere Welten ohne Einträge
// bleiben also unverändert.
struct WorldSettings {
    static constexpr int kLevels = 4;
    static constexpr int kMinMinutes = 5, kMaxMinutes = 12 * 60, kMinuteStep = 5; // Tages- und Nachtlänge

    uint8_t mountains = 2;       // Berge ringsum: Hügelland, Mittelgebirge, Gebirge, Hochgebirge
    uint8_t valleyMountains = 0; // Berge im Tal: keine, Hügel, einzelne Berge, viele Berge
    uint8_t lakes = 0;           // Seen (zum Teich am Start dazu): keine, wenige, einige, viele
    uint8_t rivers = 0;          // Flüsse: keine, Bäche, Bäche und Flüsse, dazu ein Strom
    uint8_t trees = 1;           // Wald: licht, normal, dicht, Urwald
    uint8_t weather = 0;   // Wetter: wechselhaft, meist sonnig, meist trüb, stürmisch
    uint16_t dayMinutes = 15;  // Sonnenaufgang bis -untergang
    uint16_t nightMinutes = 5; // Sonnenuntergang bis -aufgang
    // Spielmodus (docs/KONZEPT.md): 0 = freies Spiel (Fraktionen, Lager, NPC), 1 = Verteidigung (Nexus, Runden)
    uint8_t mode = 0;
    // Nur Verteidigung, je Stufe 0..kLevels-1 (Werte in rules/Defense.h): Rundenzahl, Schwierigkeit, Größe des
    // Spielergebiets, Vorbereitungszeit zwischen den Runden
    uint8_t rounds = 1, difficulty = 1, area = 1, prepare = 1;

    bool defense() const { return mode == 1; }

    bool operator==(const WorldSettings&) const = default;

    // Auf gültige Stufen begrenzen (Dateien, Netzwerk)
    void clamp() {
        for (uint8_t* v : {&mountains, &valleyMountains, &lakes, &rivers, &trees, &weather, &rounds, &difficulty, &area,
                           &prepare})
            if (*v >= kLevels) *v = kLevels - 1;
        if (mode > 1) mode = 1;
        for (uint16_t* m : {&dayMinutes, &nightMinutes}) // auf 5-min-Schritte runden
            *m = (uint16_t)(std::clamp((*m + kMinuteStep / 2) / kMinuteStep * kMinuteStep, kMinMinutes, kMaxMinutes));
    }
};

// Werte der Stufen (Index = Stufe). Mittlere Stufe = bisherige Welt.
constexpr float kMountainScale[WorldSettings::kLevels] = {0.3f, 0.6f, 1.0f, 1.4f}; // Faktor auf die Berghöhe

// Namen für Menü und Weltenliste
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
// Dauer für Menschen: "45 min", "2 h", "1 h 30 min"
inline std::string durationText(int minutes) {
    if (minutes < 60) return std::to_string(minutes) + " min";
    if (minutes % 60 == 0) return std::to_string(minutes / 60) + " h";
    return std::to_string(minutes / 60) + " h " + std::to_string(minutes % 60) + " min";
}

// Welt als kurzer Code "SEED-BTSFWW-TAG-NACHT" (Stufen Berge, Berge im Tal, Seen, Flüsse, Wald, Wetter als Ziffern,
// Tag und Nacht in Minuten), z. B. "1337-200010-15-5". Steht oben links im Spiel und im F3-Befehl: --welt CODE spielt
// genau diese Welt nach (ohne Spielstand) – so lässt sich eine Stelle aus jeder Welt nachstellen.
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
