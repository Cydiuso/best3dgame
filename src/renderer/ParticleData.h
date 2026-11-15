#pragma once

#include <cstdint>

#include "math/Math.h"

// Teilchen der Atmosphäre (src/effects/Ambience.h): Nebelschwaden, fallendes Laub, Vögel, Insekten, Leuchtkäfer.
// Jedes ist ein Viereck, das zur Kamera zeigt (oder flach am Boden liegt); die Form zeichnet particle.frag je Art.
enum class ParticleKind : uint8_t {
    Fog,        // weiche Nebelschwade (breit, unten ausgeblendet)
    Leaf,       // fallendes Blatt, taumelt (phase)
    LeafGround, // gelandetes Blatt, liegt flach
    Bird,       // Vogel-Umriss, Flügelschlag (phase), fliegt Richtung angle
    Firefly,    // Leuchtkäfer: leuchtet (additiv), alpha = Helligkeit
    Gnat,       // Mücke: dunkler Punkt
    Butterfly,  // Schmetterling, Flügelschlag (phase), fliegt Richtung angle
    Beetle,     // Käfer, krabbelt flach am Boden Richtung angle
    Flame,      // Flammenzunge (Fackel): leuchtet (additiv), unten breit, oben spitz; phase = Flackern
};

// Muss zu den Eingängen von shaders/particle.vert passen (48 Byte)
struct ParticleInstance {
    Vec3  position;  // Mitte (m)
    float size;      // halbe Kantenlänge (m)
    Vec3  color;     // Grundfarbe (linear)
    float alpha;     // Deckkraft 0..1 (Leuchtkäfer: Helligkeit)
    float kind;      // ParticleKind
    float angle;     // Bogenmaß: Blatt = Drehung im Bild; Vogel/Schmetterling/Käfer/liegendes Blatt = Richtung um
                     // die Hochachse (0 = +z)
    float phase;     // Animation 0..1 (Flügelschlag, Taumeln)
    float seed;      // Zufallswert 0..1 je Teilchen (Muster)
};
static_assert(sizeof(ParticleInstance) == 48);
