#include "rules/Crafting.h"

namespace {
// Order = index in the network (action Craft) – append new recipes at the end
constexpr Recipe kRecipes[] = {
    // By hand
    {kItemStoneAxe, 1, {{{kItemWood, 3}, {kItemStone, 2}}}, false},
    {kItemStonePickaxe, 1, {{{kItemWood, 3}, {kItemStone, 3}}}, false},
    {kItemTorch, 1, {{{kItemWood, 2}}}, false},
    // At the workbench
    {kItemAxe, 1, {{{kItemWood, 2}, {kItemIronOre, 3}}}, true},
    {kItemIronPickaxe, 1, {{{kItemWood, 2}, {kItemIronOre, 4}}}, true},
    {kItemBattleAxe, 1, {{{kItemWood, 3}, {kItemIronOre, 6}, {kItemGold, 5}}}, true},
    {3, 1, {{{kItemIronOre, 5}}}, true},                    // iron helmet
    {8, 1, {{{kItemIronOre, 8}, {kItemGold, 3}}}, true},    // chain mail
    {12, 1, {{{kItemIronOre, 6}}}, true},                   // iron greaves
    {14, 1, {{{kItemIronOre, 4}}}, true},                   // iron boots
    {17, 1, {{{kItemIronOre, 4}, {kItemGold, 2}}}, true},   // gauntlets
    {5, 1, {{{kItemGold, 12}, {kItemIronOre, 4}}}, true},   // golden helmet of kings
};
} // namespace

std::span<const Recipe> recipes() { return kRecipes; }

bool canCraft(const Inventory& inv, const Recipe& recipe) {
    for (const Ingredient& i : recipe.needs) {
        if (i.item == 0) continue;
        int have = 0; // only in the bag: worn equipment is not consumed
        for (int s = kFirstBagSlot; s < kInventorySlotCount; ++s)
            if (inv.slots[(size_t)s] == i.item) have += inv.count(s);
        if (have < i.count) return false;
    }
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
