#pragma once

#include <array>
#include <cstdint>
#include <string_view>

// Equipment and bag of a player figure – shared by game and server.
//
// An inventory is a fixed row of slots: first the 9 equipment slots, then the bag. Every slot holds an item ID (0 =
// empty) and an amount (stackable items like wood, otherwise 1). The player can do exactly one thing: drag an item from
// one slot to another (if something is already there, they are swapped; equal stackable items are merged). Whether that
// is allowed is checked by moveItem() – the server uses it to apply the clients' wishes, the client to predict.
// Only the server puts new items (e.g. wood from felling trees) into the bag with addItem().

using ItemId = uint16_t; // 0 = empty

enum class ItemKind : uint8_t { Head, Necklace, Chest, Hands, Legs, Feet, Ring, Tool, Material };

enum class Rarity : uint8_t { Common, Uncommon, Rare, Epic };

// Surface for the look on the figure (gloss, reflection)
enum class ItemMaterial : uint8_t { Cloth, Leather, Metal };

// Equipment slots, index = slot number in the inventory
enum EquipSlot : uint8_t {
    kSlotHead,
    kSlotNecklace,
    kSlotChest,
    kSlotHands,
    kSlotLegs,
    kSlotFeet,
    kSlotRing1,
    kSlotRing2,
    kSlotTool, // tool in the right hand (axe)
    kEquipSlotCount,
};

constexpr int kBagColumns = 6;
constexpr int kBagRows = 4;
constexpr int kBagSlotCount = kBagColumns * kBagRows;
constexpr int kInventorySlotCount = kEquipSlotCount + kBagSlotCount;
constexpr int kFirstBagSlot = kEquipSlotCount;
constexpr int kHotbarSlots = kBagColumns; // quick bar = top row of the bag, keys 1..6

struct ItemStats {
    int armor = 0, strength = 0, agility = 0, stamina = 0;

    ItemStats& operator+=(const ItemStats& o) {
        armor += o.armor;
        strength += o.strength;
        agility += o.agility;
        stamina += o.stamina;
        return *this;
    }
};

struct ItemDef {
    ItemId           id;
    std::string_view name;
    ItemKind         kind;
    Rarity           rarity;
    uint32_t         color;  // sRGB 0xRRGGBB, main color (model and icon)
    uint32_t         accent; // sRGB, second color (gem, fittings, hat band)
    uint8_t          style;  // shape variant, see ItemStyle
    ItemStats        stats;
    std::string_view description;
    ItemMaterial     material = ItemMaterial::Cloth;
    uint16_t         maxStack = 1; // > 1: stackable, this many in one slot
    uint8_t          damage = 0;   // weapons (tool slot): damage per hit before strength and armor (Combat.h)
};

// Items the game refers to
constexpr ItemId kItemAxe = 25;       // fells trees, also works as a weapon
constexpr ItemId kItemWood = 26;
constexpr ItemId kItemBattleAxe = 27; // pure weapon: more damage, but fells no trees
constexpr ItemId kItemTorch = 28;     // glows in the hand (point light, game/TorchFire), weak striking weapon
constexpr ItemId kItemGold = 29;      // defense: from defeated enemies
constexpr ItemId kItemStone = 30;
constexpr ItemId kItemIronOre = 31;
constexpr ItemId kItemStoneAxe = 32;     // defense: first tool (wood + stone), fells trees
constexpr ItemId kItemStonePickaxe = 33; // mines rocks and ore
constexpr ItemId kItemIronPickaxe = 34;  // twice as much per blow

// Shape variants per kind (for figure and icon)
namespace ItemStyle {
constexpr uint8_t kCap = 0, kHelmet = 1, kHat = 2; // head
constexpr uint8_t kTunic = 0, kArmor = 1;          // chest
constexpr uint8_t kCloth = 0, kPlated = 1;         // legs
constexpr uint8_t kShoes = 0, kBoots = 1;          // shoes
constexpr uint8_t kWoodAxe = 0, kDoubleAxe = 1, kTorch = 2; // tool: lumberjack axe, battle axe, torch
constexpr uint8_t kStoneAxe = 3, kPickaxe = 4;              // stone axe, pickaxe (stone or iron)
constexpr uint8_t kLogs = 0, kStones = 1, kOre = 2, kNuggets = 3; // material: wood, stone, ore, gold
} // namespace ItemStyle

using EquipmentIds = std::array<ItemId, kEquipSlotCount>; // only the worn pieces (for the look)

// Resources do not lie in the bag but in a separate pouch without a limit (shown at the bottom right).
// addItem/countItem/removeItems redirect them there – crafting, building, felling and loot need not know about it.
// Order = display and network
constexpr ItemId kMaterials[] = {kItemWood, kItemStone, kItemIronOre, kItemGold};
constexpr int    kMaterialCount = (int)std::size(kMaterials);
constexpr int materialIndex(ItemId item) { // -1: not a resource
    for (int i = 0; i < kMaterialCount; ++i)
        if (kMaterials[i] == item) return i;
    return -1;
}

struct Inventory {
    std::array<ItemId, kInventorySlotCount>   slots{};
    std::array<uint16_t, kInventorySlotCount> counts{}; // amount per slot: 0 if empty, otherwise 1..maxStack
    std::array<uint32_t, kMaterialCount>      materials{}; // resource pouch (amount per kMaterials)

    void         set(int slot, ItemId item, int count = 1);
    int          count(int slot) const { return counts[(size_t)slot]; }
    EquipmentIds equipment() const;
    bool         operator==(const Inventory&) const = default;
};

// nullptr for 0 and unknown IDs
const ItemDef* findItem(ItemId id);

// A number of one item: what a recipe needs, what a structure costs
struct Ingredient {
    ItemId item = 0; // 0 = unused
    int    count = 0;
};

bool     isEquipSlot(int slot);
bool     isEquipable(ItemKind kind); // belongs on an equipment slot (wood e.g. does not)
bool     isBagSlot(int slot);
bool     canChop(ItemId tool); // fell trees: lumberjack axe or stone axe
int      minePower(ItemId tool); // mine rocks and ore: 0 = not possible, otherwise yield per blow (pickaxes)
bool     givesLight(ItemId tool); // burns in the hand (torch)
ItemKind slotKind(int equipSlot); // which kind belongs on an equipment slot
// May item lie in this slot? (empty is allowed everywhere, the bag takes everything)
bool slotAccepts(int slot, ItemId item);
// Move or swap, only if both items lie in allowed slots afterwards.
// Equal stackable items are merged as far as the stack has room.
bool canMoveItem(const Inventory& inv, int from, int to);
bool moveItem(Inventory& inv, int from, int to);
// Target for "quick equip/unequip" (right-click): bag -> fitting equipment slot, equipment -> first free bag slot. -1
// if there is none.
int  quickMoveTarget(const Inventory& inv, int from);

// Puts count pieces into the bag (first onto fitting stacks, then onto free slots). Returns how many had room.
int addItem(Inventory& inv, ItemId item, int count);
int countItem(const Inventory& inv, ItemId item);
// Removes count pieces from the bag (rearmost stacks first); false (and nothing removed) if there are not enough
bool removeItems(Inventory& inv, ItemId item, int count);
// Make amounts fit the IDs (empty = 0, otherwise 1..maxStack); returns the number of corrected slots
int fixCounts(Inventory& inv);
// Move resources from bag slots (old save states) into the pouch; returns the number of cleared slots
int moveMaterialsToPouch(Inventory& inv);

ItemStats totalStats(const Inventory& inv);
// Starting equipment of new player figures
Inventory starterInventory();

std::string_view slotName(int equipSlot);
std::string_view kindName(ItemKind kind);
std::string_view rarityName(Rarity rarity);
uint32_t         rarityColor(Rarity rarity); // sRGB 0xRRGGBB
