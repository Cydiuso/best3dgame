#pragma once

#include <cstdint>

#include "renderer/MeshData.h"

class World;

// Kleinkram der Landschaft: Steine, Farne, abgebrochene Äste und Schilf am Teich. Rein optisch (keine Kollision,
// nicht im Spielzustand) und nur aus Seed und Gelände – bei allen Spielern gleich, ohne Netzverkehr.
// Ein festes Mesh in Weltkoordinaten (Renderer::uploadProps, props.vert + character.frag): Material im Rotkanal
// (Pflanze 6, Stein 7), im ganzzahligen Teil des Grünkanals der Ausschlag im Wind (props.vert).
// Nur im Kern des Tals (bis kPropRadius um den Startpunkt) und rund um den Teich; außerhalb sieht man aus der
// Entfernung ohnehin nur Bäume und Wiese.
constexpr float kPropRadius = 180.0f; // m

MeshData buildProps(const World& world, uint32_t seed);

// Sammelstelle der Verteidigung (rules/Resources.h) als Modell an mesh, für character.frag (wie die Figuren jedes Frame
// neu, nur die nahen). hits: schon abgebaute Hiebe – ein angeschlagener Fels wird kleiner. index wählt die Form
struct ResourceNode;
void appendResourceNode(MeshData& mesh, const ResourceNode& node, int index, int hits);
