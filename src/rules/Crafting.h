#pragma once

#include <array>
#include <cstdint>
#include <span>

#include "rules/Equipment.h"

// Herstellen im Verteidigungsmodus (docs/KONZEPT.md): einfache Rezepte überall aus der Tasche, alles Weitere nur an
// einer Werkbank. Der Server prüft und führt aus (Aktion Craft mit dem Index des Rezepts), der Client zeigt die Liste
// und was fehlt.
struct Ingredient {
    ItemId item = 0;
    int    count = 0;
};

struct Recipe {
    ItemId                    result;
    int                       count;
    std::array<Ingredient, 3> needs;     // item 0 = unbenutzt
    bool                      workbench; // nur an einer Werkbank
};

constexpr float kWorkbenchReach = 4.0f; // m: so nah muss man an einer Werkbank stehen

std::span<const Recipe> recipes();
// Reicht der Inhalt der Tasche (Ausrüstung zählt nicht mit)?
bool canCraft(const Inventory& inv, const Recipe& recipe);
// Zutaten entfernen und das Ergebnis in die Tasche legen; false (nichts geändert), wenn etwas fehlt oder kein Platz ist
bool craft(Inventory& inv, const Recipe& recipe);
