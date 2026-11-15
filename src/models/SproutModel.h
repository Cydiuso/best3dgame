#pragma once

#include "math/Math.h"
#include "renderer/MeshData.h"

// Figur im Anime-Stil nach dem Konzeptbild des Nutzers ("Sprössling"): Mädchen mit wuscheligem braunem Haar,
// grünem Stirnband mit zwei Blättern, offener brauner Jacke mit grüner Kapuze und Blattflicken, cremefarbenem Shirt,
// brauner kurzer Hose mit grünem Gürtel, fingerlosen Handschuhen und grün-braunen Sneakern.
// Farben aus der Palette des Bilds (#99AF5D, #634334, #76503D, #EDDCC9). Eigene Proportionen (~1,52 m, großer Kopf,
// lange Beine), nicht an die Spielfiguren angepasst. Hoch aufgelöst (viele Querschnitte) – für den Modellbetrachter
// gedacht, nicht für viele Figuren gleichzeitig.
//
// Gezeichnet mit toon.vert/toon.frag (Cel-Shading, Material im Rotkanal) und Rückseiten-Culling; das Mesh enthält
// seine Umriss-Hülle schon. Steht bei feet und schaut bei yaw = 0 nach -z.
void appendSproutModel(MeshData& mesh, const Vec3& feet, float yaw);
