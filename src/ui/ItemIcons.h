#pragma once

#include <string>

#include <cstdint>

#include "rules/Equipment.h"

class Overlay;

// Draws the icon of an item as a 12x12 pixel image (edge length 12 * pixel).
// alpha 0..1 for a semi-transparent display (e.g. currently dragged).
void drawItemIcon(Overlay& overlay, const ItemDef& item, float x, float y, float pixel, float alpha = 1.0f);
// Name and description of an item as shown: those of the standard items of the engine are translated, those of the
// items of a project are its content and shown as they are
std::string itemName(const ItemDef& item);
std::string itemDescription(const ItemDef& item);

// Outline of an item type in one color (empty equipment slots)
void drawItemSilhouette(Overlay& overlay, ItemKind kind, float x, float y, float pixel, uint32_t rgba);

constexpr int kItemIconPixels = 12;

// Icons of the action bar (a match) in the same pixel style: main color color, second color accent
enum class ActionIcon { Gather, Craft, Build };
void drawActionIcon(Overlay& overlay, ActionIcon icon, float x, float y, float pixel, uint32_t color, uint32_t accent,
                    float alpha = 1.0f);
