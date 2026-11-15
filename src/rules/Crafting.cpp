#include "rules/Crafting.h"

namespace {
// Reihenfolge = Index im Netz (Aktion Craft) – neue Rezepte hinten anhängen
constexpr Recipe kRecipes[] = {
    // Aus der Hand
    {kItemStoneAxe, 1, {{{kItemWood, 3}, {kItemStone, 2}}}, false},
    {kItemStonePickaxe, 1, {{{kItemWood, 3}, {kItemStone, 3}}}, false},
    {kItemTorch, 1, {{{kItemWood, 2}}}, false},
    // An der Werkbank
    {kItemAxe, 1, {{{kItemWood, 2}, {kItemIronOre, 3}}}, true},
    {kItemIronPickaxe, 1, {{{kItemWood, 2}, {kItemIronOre, 4}}}, true},
    {kItemBattleAxe, 1, {{{kItemWood, 3}, {kItemIronOre, 6}, {kItemGold, 5}}}, true},
    {3, 1, {{{kItemIronOre, 5}}}, true},                    // Eisenhelm
    {8, 1, {{{kItemIronOre, 8}, {kItemGold, 3}}}, true},    // Kettenhemd
    {12, 1, {{{kItemIronOre, 6}}}, true},                   // Eiserne Beinschienen
    {14, 1, {{{kItemIronOre, 4}}}, true},                   // Eisenstiefel
    {17, 1, {{{kItemIronOre, 4}, {kItemGold, 2}}}, true},   // Panzerhandschuhe
    {5, 1, {{{kItemGold, 12}, {kItemIronOre, 4}}}, true},   // Goldhelm der Könige
};
} // namespace

std::span<const Recipe> recipes() { return kRecipes; }

bool canCraft(const Inventory& inv, const Recipe& recipe) {
    for (const Ingredient& i : recipe.needs) {
        if (i.item == 0) continue;
        int have = 0; // nur in der Tasche: angelegte Ausrüstung wird nicht verbraucht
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
    if (addItem(result, recipe.result, recipe.count) < recipe.count) return false; // kein Platz in der Tasche
    inv = result;
    return true;
}
