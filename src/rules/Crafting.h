#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>

#include "rules/Equipment.h"

// Crafting: the recipes of a match are templates of its project (base type "recipe", logic/Project.h: what comes out,
// what it needs, and the station it needs – a structure nearby whose template serves as that station,
// rules/Structure.h StructureDef::station; without one it is made by hand, anywhere). A match without such templates
// has no crafting. The server checks and executes (action Craft with the number of the recipe = its place among the
// recipes of the project), the client shows the list and what is missing.
constexpr size_t kMaxRecipeNeeds = 6; // ingredients of a recipe at most
struct Recipe {
    std::string               name;      // of its template
    ItemId                    result = 0;
    int                       count = 1;
    std::array<Ingredient, kMaxRecipeNeeds> needs{}; // item 0 = unused
    std::string               station;   // empty = by hand
};

// How many of an item a recipe can take: what lies in the bag or, a resource, in the pouch (worn equipment is not
// consumed)
int  craftSupply(const Inventory& inv, ItemId item);
// Is the content of the bag enough (equipment does not count)?
bool canCraft(const Inventory& inv, const Recipe& recipe);
// Remove the ingredients and put the result into the bag; false (nothing changed) if something is missing or there is
// no room
bool craft(Inventory& inv, const Recipe& recipe);
