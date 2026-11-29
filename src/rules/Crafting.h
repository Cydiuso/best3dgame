#pragma once

#include <array>
#include <cstdint>
#include <span>

#include "rules/Equipment.h"

// Crafting in defense mode (docs/CONCEPT.md): simple recipes anywhere from the bag, everything else only at a
// workbench – a structure whose template serves as the station kWorkbenchStation (rules/Structure.h). The server
// checks and executes (action Craft with the index of the recipe), the client shows the list and what is missing.
constexpr const char* kWorkbenchStation = "workbench";

struct Recipe {
    ItemId                    result;
    int                       count;
    std::array<Ingredient, 3> needs;     // item 0 = unused
    bool                      workbench; // only at a workbench
};

std::span<const Recipe> recipes();
// Is the content of the bag enough (equipment does not count)?
bool canCraft(const Inventory& inv, const Recipe& recipe);
// Remove the ingredients and put the result into the bag; false (nothing changed) if something is missing or there is
// no room
bool craft(Inventory& inv, const Recipe& recipe);
