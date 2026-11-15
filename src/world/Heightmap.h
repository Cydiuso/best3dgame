#pragma once

#include <cstdint>
#include <vector>

// Großräumige Höhenkarte: das Tal um den Startpunkt und die Berge ringsum (Kulisse bis zum Horizont).
//
// Aufbau (Entfernung r vom Weltmittelpunkt):
//   r < 250 m      nichts – dort gilt allein das feine Gelände aus Terrain (Hügel, Teich), wie es immer war
//   250 .. 900 m   sanfte Vorhügel (einige zehn Meter)
//   ab ~800 m      Berge, deren Fuß unregelmäßig um das Tal läuft; bis 1,5 km hoch, steil, mit Graten und Rinnen
//                  und darauf feineren Felsrippen und Runsen (bis ~30 m klein). Die Ketten sind verbogen (Domain
//                  Warping), Rinnen laufen hangabwärts (radialChannels), stellenweise Felsstufen mit Grasbändern
//                  (terraced, Schichtgestein)
//
// Die Berge entstehen aus "erodiertem Rauschen": mehrere Lagen Rauschen, bei denen feine Lagen dort schwächer
// werden, wo das Gelände schon steil ist. So bilden sich glatte Täler, scharfe Grate und Rinnen wie bei
// Wassererosion – aber als feste Formel. (Eine echte Erosions-Simulation ist chaotisch: winzige Rechenunterschiede
// zwischen zwei Rechnern, etwa Windows-Client und Linux-Server, gäben dort sichtbar andere Täler. Hier bleiben sie
// winzig, wie beim übrigen Gelände.)
//
// Beim Laden wird die Formel einmal in ein Gitter gerechnet (kCells² Punkte, kSpacing m Abstand): die Formel ist
// teuer, die Abfrage im Gitter billig. Zwischen den Punkten wird kubisch interpoliert (glatte Hänge, keine Knicke).
// Spiel und Server rechnen dasselbe Gitter aus dem Seed.
class Heightmap {
public:
    static constexpr int   kCells = 2048;         // Punkte je Kante
    static constexpr float kSpacing = 8.0f;       // m zwischen zwei Punkten (feinste Formen der Formel: ~30 m)
    static constexpr float kHalfExtent = 0.5f * kCells * kSpacing; // reicht von -8192 bis +8192 m
    static constexpr float kCoreRadius = 250.0f;  // bis hierhin trägt die Karte nichts bei

    // mountainScale: Faktor auf die Berghöhe (WorldSettings, 1 = Standard)
    explicit Heightmap(uint32_t seed, float mountainScale = 1.0f);

    // Beitrag der Karte zur Geländehöhe bei (x, z) in m (außerhalb der Karte: Randwert)
    float heightAt(float x, float z) const;

    const std::vector<float>& values() const { return values_; } // kCells², Zeile für Zeile (z, dann x)

private:
    float formula(float x, float z) const; // die eigentliche Höhenformel (teuer)
    float at(int ix, int iz) const;

    uint32_t           seed_;
    float              mountainScale_;
    std::vector<float> values_;
};
