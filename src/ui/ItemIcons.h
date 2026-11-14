#pragma once

#include <cstdint>

#include "rules/Equipment.h"

class Overlay;

// Zeichnet das Symbol eines Gegenstands als 12x12-Pixelbild (Kantenlänge 12 * pixel).
// alpha 0..1 für halb durchsichtige Darstellung (z. B. gerade gezogen).
void drawItemIcon(Overlay& overlay, const ItemDef& item, float x, float y, float pixel, float alpha = 1.0f);

// Umriss einer Gegenstandsart in einer Farbe (leere Ausrüstungsplätze)
void drawItemSilhouette(Overlay& overlay, ItemKind kind, float x, float y, float pixel, uint32_t rgba);

constexpr int kItemIconPixels = 12;
