#pragma once

#include <cstdint>

// Einstellungen beim Anlegen einer Welt (Menü "Neue Welt", Server --mountains ...). Zusammen mit dem Seed legen sie die
// Welt fest: Client und Server erzeugen daraus dasselbe Gelände (der Server schickt sie im Welcome mit), gespeichert in
// world.txt (WorldStore). Jede Einstellung ist eine Stufe 0..kLevels-1; die Standardwerte ergeben genau die Welt, wie
// sie vor diesen Einstellungen war – ältere Welten ohne Einträge bleiben also unverändert.
struct WorldSettings {
    static constexpr int kLevels = 4;

    uint8_t mountains = 2; // Berge: Hügelland, Mittelgebirge, Gebirge, Hochgebirge
    uint8_t water = 1;     // Teich: klein, normal, groß, See
    uint8_t trees = 1;     // Wald: licht, normal, dicht, Urwald
    uint8_t weather = 0;   // Wetter: wechselhaft, meist sonnig, meist trüb, stürmisch
    uint8_t day = 1;       // Tageslänge: 10, 15, 30, 60 min
    uint8_t night = 1;     // Nachtlänge: 2, 5, 10, 15 min

    bool operator==(const WorldSettings&) const = default;

    // Auf gültige Stufen begrenzen (Dateien, Netzwerk)
    void clamp() {
        for (uint8_t* v : {&mountains, &water, &trees, &weather, &day, &night})
            if (*v >= kLevels) *v = kLevels - 1;
    }
};

// Werte der Stufen (Index = Stufe). Mittlere Stufe = bisherige Welt.
constexpr float kMountainScale[WorldSettings::kLevels] = {0.3f, 0.6f, 1.0f, 1.4f}; // Faktor auf die Berghöhe
constexpr float kPondRadius[WorldSettings::kLevels] = {8.0f, 13.0f, 19.0f, 26.0f}; // m, Teich (mittlerer Radius)
constexpr float kDayMinutes[WorldSettings::kLevels] = {10.0f, 15.0f, 30.0f, 60.0f};
constexpr float kNightMinutes[WorldSettings::kLevels] = {2.0f, 5.0f, 10.0f, 15.0f};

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
