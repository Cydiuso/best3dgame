#include "rules/Crafting.h"

int craftSupply(const Inventory& inv, ItemId item) {
    if (const ItemDef* def = findItem(item); def && def->pouch >= 0) return (int)inv.materials[(size_t)def->pouch];
    int have = 0;
    for (int s = kFirstBagSlot; s < kInventorySlotCount; ++s)
        if (inv.slots[(size_t)s] == item) have += inv.count(s);
    return have;
}

bool canCraft(const Inventory& inv, const Recipe& recipe) {
    if (!findItem(recipe.result)) return false;
    for (const Ingredient& i : recipe.needs)
        if (i.item != 0 && craftSupply(inv, i.item) < i.count) return false;
    return true;
}

bool craft(Inventory& inv, const Recipe& recipe) {
    if (!canCraft(inv, recipe)) return false;
    Inventory result = inv;
    for (const Ingredient& i : recipe.needs)
        if (i.item != 0 && !removeItems(result, i.item, i.count)) return false;
    if (addItem(result, recipe.result, recipe.count) < recipe.count) return false; // no room in the bag
    inv = result;
    return true;
}
