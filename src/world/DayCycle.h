#pragma once

#include <cstdint>

#include <string>

#include "world/WorldSettings.h"

// Tag und Nacht. Die Uhr führt der Server (lokal das Spiel) und schickt sie mit jedem Snapshot; alle sehen also
// denselben Himmel. Ein Durchlauf: Tag (Sonne geht auf, steht mittags am höchsten, geht unter), dann Nacht – Längen
// nach den Welteinstellungen (Standard 15 min Tag, 5 min Nacht; die Uhr trägt sie mit, setWorld).
// Mit jeder Nacht schreitet die Mondphase um ein Zehntel voran. Zum Ausprobieren lässt sich die Zeit anhalten.
constexpr float kMoonStepPerNight = 0.1f;

struct WorldClock {
    float time = 60.0f;      // s seit Sonnenaufgang, 0..cycleSeconds() (Start: Vormittag)
    float moonPhase = 0.5f;  // 0 = Neumond, 0,25 = zunehmender Halbmond, 0,5 = Vollmond, 0,75 = abnehmend
    bool  stopped = false;   // Debug: Zeit angehalten (Sonne und Mond stehen still)
    float clouds = -1.0f;    // Debug: feste Bewölkung 0..1; < 0 = das Wetter wechselt von selbst (weatherClouds)
    float cirrus = -1.0f;    // Debug: feste Menge Schleierwolken 0..1; < 0 = wechselt von selbst (weatherCirrus)
    float wind = -1.0f;      // Debug: feste Windstärke 0..1; < 0 = wechselt mit dem Wetter (weatherWind in Wind.h)
    // Wie weit der Wind die Wolken getragen hat (m, waagrecht). Führt der Server (advanceClouds in Wind.h): die
    // Geschwindigkeit hängt an der Windstärke, und eine fest eingestellte kennt nicht jeder Client von Anfang an
    double cloudX = 0, cloudZ = 0;
    // Aus den Welteinstellungen (setWorld): Wetterart und Stufen für Tages- und Nachtlänge
    uint8_t  weather = 0;
    uint16_t dayMinutes = 15, nightMinutes = 5;

    void setWorld(const WorldSettings& s) {
        weather = s.weather;
        dayMinutes = s.dayMinutes;
        nightMinutes = s.nightMinutes;
    }
    float daySeconds() const { return (float)dayMinutes * 60.0f; }     // Aufgang bis Untergang
    float nightSeconds() const { return (float)nightMinutes * 60.0f; } // Untergang bis Aufgang
    float cycleSeconds() const { return daySeconds() + nightSeconds(); }

    // Läuft dt Sekunden weiter (außer angehalten); bricht dabei die Nacht an, rückt die Mondphase vor
    void advance(float dt);

    bool  isNight() const { return time >= daySeconds(); }
    // Winkel der Sonne auf ihrer Bahn (Bogenmaß): 0 = Aufgang im Osten, π/2 = Mittag, π = Untergang; die Nacht
    // (π..2π) läuft schneller als der Tag, weil sie kürzer ist
    float sunAngle() const;
    // Uhrzeit für Menschen: der Tag reicht von 6 bis 20 Uhr, die Nacht von 20 bis 6 Uhr
    float hours() const;
};

// Uhr zu einer Uhrzeit in Stunden (0..24, z. B. 22,5 = 22:30), z. B. für --time; Tages-/Nachtlänge aus base
WorldClock  clockAtHours(float hours, float moonPhase, const WorldClock& base = {});
std::string clockText(const WorldClock& clock);  // "14:30"
std::string moonPhaseName(float phase);           // "Vollmond", "zunehmend", ...
float       moonIllumination(float phase);         // beleuchteter Anteil der Scheibe, 0 (Neumond) .. 1 (Vollmond)

// Wetter: Bewölkung 0 (klar) .. 1 (bedeckt) zur Serverzeit in s (für alle Spieler gleich, ohne Netzwerk). Wechselt
// in Phasen von etwa einer Viertelstunde zwischen klar, locker und dicht bewölkt. weather = WorldSettings::weather
// verschiebt das: meist sonnig = selten mehr als locker, meist trüb/stürmisch = oft dicht.
float       weatherClouds(double serverSeconds, uint32_t seed, int weather = 0);
// Bewölkung, die gerade gilt: die feste aus der Debug-Leiste oder das Wetter
inline float cloudCover(const WorldClock& clock, double serverSeconds, uint32_t seed) {
    return clock.clouds >= 0.0f ? clock.clouds : weatherClouds(serverSeconds, seed, clock.weather);
}
// Schleierwolken (hoch, dünn) 0 (keine) .. 1 (viele), unabhängig von der Bewölkung: wechseln in Phasen von etwa
// 20 min, etwa ein Drittel der Zeit ist der Himmel dort oben frei
float       weatherCirrus(double serverSeconds, uint32_t seed, int weather = 0);
inline float cirrusAmount(const WorldClock& clock, double serverSeconds, uint32_t seed) {
    return clock.cirrus >= 0.0f ? clock.cirrus : weatherCirrus(serverSeconds, seed, clock.weather);
}
