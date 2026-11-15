#pragma once

#include "renderer/Renderer.h"
#include "world/DayCycle.h"
#include "world/Wind.h"

// Himmel und Licht zur Uhrzeit: Lage von Sonne und Mond, Farbe des Lichts, Himmels- und Nebelfarben.
//
// Die Sonne läuft auf einem schrägen Bogen von Osten (+x) über den Mittag (~55° hoch, Richtung -z) nach Westen; der
// Mond steht ihr genau gegenüber. Hauptlichtquelle (Licht und Schatten) ist die Sonne, solange sie über dem Horizont
// steht, sonst der Mond – an der Grenze sind beide fast dunkel, der Wechsel springt also nicht.
// Farben: Mittag wie früher der feste Sommernachmittag; Morgen/Abend warm, Nacht dunkelblau. Mondlicht kühl und
// schwach, je nach Phase (Neumond: nur noch Sternenlicht).
Environment environmentAt(const WorldClock& clock);

// Wolken und Wind eintragen: Bedeckung (cloudCover in DayCycle.h), wie weit der Wind die Wolken getragen hat und der
// Wind für Bäume und Gras (Wind.h, aus der Serverzeit, also bei allen gleich). Bedeckter Himmel dämpft die Sonne und
// macht Himmel und Licht grauer.
void applyClouds(Environment& env, float cover, const Wind& wind);
