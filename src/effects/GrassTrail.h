#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "renderer/GrassData.h"

class Terrain;

// Gras weicht Figuren aus: jede Figur (eigene, andere Spieler, NPCs) hinterlässt eine kurze Spur aus Trittpunkten.
// Unter den Füßen liegt das Gras ganz zur Seite gedrückt, hinter der Figur richtet es sich in ein paar Sekunden wieder
// auf. grass.vert biegt jeden Büschel von den Punkten weg (FrameLight.grassBenders).
// Rein optisch und nur aus den Positionen, die jeder Client ohnehin kennt – bei allen gleich, ohne Netzwerk.
class GrassTrail {
public:
    struct Walker {
        uint32_t id;   // gleichbleibend je Figur (Spur-Zuordnung)
        Vec3     feet; // m
    };

    // Einmal je Frame: aktuelle Figuren, Zeit (s), Kamera (die nächsten Punkte zählen, wenn es zu viele sind)
    void update(std::span<const Walker> walkers, float time, const Vec3& camera, const Terrain& terrain);
    void clear() { trails_.clear(); benders_.clear(); }

    std::span<const GrassBender> benders() const { return benders_; }

private:
    struct Step {
        Vec3  position;
        float time;
    };
    struct Trail {
        uint32_t          id;
        Vec3              feet;
        bool              onGround = false;
        bool              seen = false;
        std::vector<Step> steps; // älteste zuerst
    };
    std::vector<Trail>       trails_;
    std::vector<GrassBender> benders_;
};
