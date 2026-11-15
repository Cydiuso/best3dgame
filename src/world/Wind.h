#pragma once

#include <cstdint>
#include <vector>

#include "math/Math.h"

struct WorldClock;

// Wind: eine gemeinsame Windrichtung und -stärke für Bäume, Gras, Wolken, Laub, Nebel und den Ton.
//
// Wie das Wetter (DayCycle.h) eine feste Funktion aus Serverzeit und Seed – alle Spieler sehen und hören denselben
// Wind, ohne dass etwas übertragen wird. Nur eine fest eingestellte Stärke (Debug-Leiste, --wind) schickt der
// Server in der Uhr (WorldClock::wind) mit.
//
// - Stärke 0 (still) .. 1 (Sturm): wechselt in Phasen von etwa 12 min, meist eine leichte bis frische Brise.
// - Richtung: eine Hauptrichtung je Welt; dreht langsam (±70° in Phasen von 10 min) und pendelt dazu leicht
//   (±12° in etwa einer halben Minute) – "leichte Varianzen".
// - Böen: ein Muster aus Flecken (etwa 30 m groß), das mit dem Wind über das Land zieht. In einer Böe weht es
//   stärker, dazwischen schwächer. windGust() hier und in shaders/common.glsl rechnen dasselbe (gleicher Hash), so
//   passt der Ton zu dem, was das Gras gerade tut.
// - Böenmuster: wie weit der Wind es seit Serverzeit 0 getragen hat – das Integral über die wechselnde Richtung, mit
//   fester Geschwindigkeit (so rechnet es jeder Client für sich, auch für vergangene Zeiten).
// - Wolken: ziehen je nach Stärke schneller oder langsamer, aber nie gar nicht (oben weht es immer etwas). Weil eine
//   fest eingestellte Stärke nicht jeder Client von Anfang an kennt, führt der Server die Verschiebung in der Uhr
//   (WorldClock::cloudX/Z, advanceClouds) und schickt sie mit; dazwischen rechnet der Client genauso weiter.

// Wolken in der Höhe: 3 m/s bei Flaute, ~10 m/s bei einer Brise (0,3), 25 m/s im Sturm
inline float cloudSpeed(float strength) { return 3.0f + 22.0f * strength; }
constexpr float kWindGustSpeed = 7.0f;   // m/s, so schnell zieht das Böenmuster über den Boden
constexpr float kWindGustCell = 32.0f;   // m, Größe der Böenflecken (Gitter des Rauschens)
constexpr int   kWindGustCells = 64;     // Muster wiederholt sich nach 64 Zellen (2048 m) – nahtlos verschiebbar
constexpr float kWindGustPeriod = kWindGustCell * (float)kWindGustCells;

// Stärke aus dem Wetter, 0..1
float weatherWind(double serverSeconds, uint32_t seed, int weather = 0); // weather: WorldSettings::weather
// Stärke, die gerade gilt: die feste aus der Debug-Leiste oder das Wetter
float windStrength(const WorldClock& clock, double serverSeconds, uint32_t seed);
// Windgeschwindigkeit am Boden zur Stärke (m/s): 0 -> 1 m/s, 0,3 -> ~5 m/s (Brise), 1 -> 18 m/s (Sturm)
inline float windSpeed(float strength) { return 1.0f + 17.0f * strength; }

// Richtung, in die der Wind weht (waagrecht, normiert). slowOnly: ohne das kurze Pendeln (Wolken)
Vec3 windDirection(double serverSeconds, uint32_t seed, bool slowOnly = false);

// Wolken um dt Sekunden mit dem Wind weiterziehen lassen (WorldClock::cloudX/Z); Server, lokales Spiel und Client
// zwischen zwei Snapshots. Nach 200 km beginnt die Verschiebung von vorn (für Gleitkommazahlen sonst zu groß; selten
// ein Sprung)
void advanceClouds(WorldClock& clock, double serverSeconds, uint32_t seed, float dt);

// Wind eines Frames
struct Wind {
    Vec3  direction{0.85f, 0.0f, 0.53f}; // wohin er weht (normiert)
    float strength = 0.3f;               // 0..1
    float gustX = 0, gustZ = 0;          // Verschiebung des Böenmusters (m, 0..kWindGustPeriod)
    float cloudX = 0, cloudZ = 0;        // Verschiebung der Wolken (m, aus WorldClock)
};

// Böe an (x, z): 0 (Flaute zwischen den Böen) .. 1 (mitten in einer Böe)
float windGust(const Wind& wind, float x, float z);
// Stärke vor Ort samt Böe (0..~1,4)
inline float windLocal(const Wind& wind, float x, float z) {
    return wind.strength * (0.55f + 0.9f * windGust(wind, x, z));
}

// Rechnet den Wind zu einer Serverzeit. Hält die aufsummierte Verschiebung je 10-min-Abschnitt vor (das Integral
// von 0 an wäre sonst bei langer Laufzeit jedes Frame teuer); die Summen entstehen immer in derselben Reihenfolge,
// das Ergebnis ist also bei allen Clients gleich, egal wann sie dazukommen.
class WindModel {
public:
    void reset(uint32_t seed);
    uint32_t seed() const { return seed_; }
    Wind at(const WorldClock& clock, double serverSeconds) const;

private:
    // Verschiebung bei Windgeschwindigkeit 1 m/s (m) zur Zeit t
    void drift(double t, double& x, double& z) const;

    uint32_t                    seed_ = 0;
    mutable std::vector<double> prefix_; // je Abschnitt k: Verschiebung zu Beginn (x, z abwechselnd)
};
