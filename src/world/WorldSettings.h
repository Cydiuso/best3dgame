#pragma once

#include <algorithm>
#include <cstdint>
#include <string>

// Einstellungen beim Anlegen einer Welt (Menü "Neue Welt", Server --mountains ...). Zusammen mit dem Seed legen sie die
// Welt fest: Client und Server erzeugen daraus dasselbe Gelände (der Server schickt sie im Welcome mit), gespeichert in
// world.txt (WorldStore). Landschaft und Wetter sind Stufen 0..kLevels-1, Tag und Nacht Minuten (5-min-Schritte bis
// 12 h); die Standardwerte ergeben genau die Welt, wie sie vor diesen Einstellungen war – ältere Welten ohne Einträge
// bleiben also unverändert.
struct WorldSettings {
    static constexpr int kLevels = 4;
    static constexpr int kMinMinutes = 5, kMaxMinutes = 12 * 60, kMinuteStep = 5; // Tages- und Nachtlänge

    uint8_t mountains = 2; // Berge: Hügelland, Mittelgebirge, Gebirge, Hochgebirge
    uint8_t water = 1;     // Teich: klein, normal, groß, See
    uint8_t trees = 1;     // Wald: licht, normal, dicht, Urwald
    uint8_t weather = 0;   // Wetter: wechselhaft, meist sonnig, meist trüb, stürmisch
    uint16_t dayMinutes = 15;  // Sonnenaufgang bis -untergang
    uint16_t nightMinutes = 5; // Sonnenuntergang bis -aufgang

    bool operator==(const WorldSettings&) const = default;

    // Auf gültige Stufen begrenzen (Dateien, Netzwerk)
    void clamp() {
        for (uint8_t* v : {&mountains, &water, &trees, &weather})
            if (*v >= kLevels) *v = kLevels - 1;
        for (uint16_t* m : {&dayMinutes, &nightMinutes}) // auf 5-min-Schritte runden
            *m = (uint16_t)(std::clamp((*m + kMinuteStep / 2) / kMinuteStep * kMinuteStep, kMinMinutes, kMaxMinutes));
    }
};

// Werte der Stufen (Index = Stufe). Mittlere Stufe = bisherige Welt.
constexpr float kMountainScale[WorldSettings::kLevels] = {0.3f, 0.6f, 1.0f, 1.4f}; // Faktor auf die Berghöhe
constexpr float kPondRadius[WorldSettings::kLevels] = {8.0f, 13.0f, 19.0f, 26.0f}; // m, Teich (mittlerer Radius)

// Namen für Menü und Weltenliste
inline const char* mountainsName(int level) {
    static const char* names[] = {"Hügelland", "Mittelgebirge", "Gebirge", "Hochgebirge"};
    return names[level % WorldSettings::kLevels];
}
inline const char* waterName(int level) {
    static const char* names[] = {"Kleiner Teich", "Teich", "Großer Teich", "See"};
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
// Dauer für Menschen: "45 min", "2 h", "1 h 30 min"
inline std::string durationText(int minutes) {
    if (minutes < 60) return std::to_string(minutes) + " min";
    if (minutes % 60 == 0) return std::to_string(minutes / 60) + " h";
    return std::to_string(minutes / 60) + " h " + std::to_string(minutes % 60) + " min";
}
