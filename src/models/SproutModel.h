#pragma once

#include "math/Math.h"
#include "models/PlayerModel.h" // PlayerAnimation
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
// Haltung: Winkel in Bogenmaß um die Querachse, positiv = nach vorn. Index 0 = rechte Seite der Figur (-x), 1 = linke.
// Beine schwingen in der Hüfte, Knie beugen nach hinten; Arme schwingen in der Schulter, Ellbogen beugen nach vorn;
// lean neigt den ganzen Körper um die Füße nach vorn, lift hebt ihn an (m). Alles 0 = die Pose des Konzeptbilds
struct SproutPose {
    float leg[2] = {0, 0}, knee[2] = {0, 0};
    float arm[2] = {0, 0}, elbow[2] = {0, 0};
    float lean = 0, lift = 0;
};
void appendSproutModel(MeshData& mesh, const Vec3& feet, float yaw, const SproutPose& pose = {});

// Haltung aus der Animation einer Spielfigur (Schrittzyklus, Laufen, Sprung – PlayerModel.h): Beine und Arme
// schwingen gegengleich, im Sprung zieht sie ein Knie an und hebt die Arme
SproutPose sproutPoseFrom(const PlayerAnimation& animation);

// Als Spielfigur (Seitenansicht): je Frame neu gebaut in der Haltung der Animation (viele Querschnitte – kostet etwas
// CPU je Sprößling im Bild)
void appendSproutFigure(MeshData& toon, const Vec3& feet, float yaw, const PlayerAnimation& animation);
