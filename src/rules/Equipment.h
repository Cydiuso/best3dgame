#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Equipment and bag of a player figure – shared by game and server.
//
// Which items there are is data: the items of the templates of a project (base type "item", logic/Project.h – name,
// where it is worn and how it looks, values, what a tool can do, whether a new player starts with it). The engine
// brings none itself: free play and the menus have those of the built-in project "Freies Spiel" (standardItems).
// ItemCatalog below.
//
// An inventory is a fixed row of slots: first the 9 equipment slots, then the bag. Every slot holds an item ID (0 =
// empty) and an amount (stackable items like wood, otherwise 1). The player can do exactly one thing: drag an item from
// one slot to another (if something is already there, they are swapped; equal stackable items are merged). Whether that
// is allowed is checked by moveItem() – the server uses it to apply the clients' wishes, the client to predict.
// Only the server puts new items (e.g. wood from felling trees) into the bag with addItem().

using ItemId = uint16_t; // 0 = empty

enum class ItemKind : uint8_t { Head, Necklace, Chest, Hands, Legs, Feet, Ring, Tool, Material };

enum class Rarity : uint8_t { Common, Uncommon, Rare, Epic };

// What a new player has of an item (template property "start"): nothing, wearing it (in the slot of its kind), at the
// front of the bag (the quick bar, keys 1..6) or in the bag
enum class ItemStart : uint8_t { None, Worn, Quick, Bag };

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
    ItemId       id = 0;
    std::string  name;         // as its project names it (see translated)
    ItemKind     kind = ItemKind::Material;
    Rarity       rarity = Rarity::Common;
    // Custom model for the item held in the hand instead of the built-in one: .glb in the project's "models" folder
    // (its +y along the handle, -z where the edge of an axe points; modelScale = factor on it). modelIndex is set by
    // the client once it has loaded the file (renderer/ModelData.h; -1 = built-in)
    std::string  model;
    int          modelIndex = -1;
    float        modelScale = 1.0f;
    uint32_t     color = 0x8C8880;  // sRGB 0xRRGGBB, main color (model and icon)
    uint32_t     accent = 0xB4B0A8; // sRGB, second color (gem, fittings, hat band)
    uint8_t      style = 0;    // shape variant, see ItemStyle
    ItemStats    stats;
    std::string  description;
    ItemMaterial material = ItemMaterial::Cloth;
    uint16_t     maxStack = 1; // > 1: stackable, this many in one slot
    uint8_t      damage = 0;   // weapons (tool slot): damage per hit before strength and armor (Combat.h)
    // What it can do in the hand (tool slot)
    bool         chops = false; // fells trees
    uint8_t      mine = 0;      // mines gathering spots that need a tool: yield per blow (0 = it cannot)
    bool         light = false; // burns: a point light (a torch)
    // A resource: it does not lie in the bag but in the pouch without a limit (at most kPouchSlots items of a
    // catalog; ItemCatalog::finish gives them their places in the order of the items)
    bool         resource = false;
    int8_t       pouch = -1;    // its place in the pouch, -1 = it lies in the bag
    bool         fromTrees = false; // felling trees and picking up their billets gives it (the first such item)
    uint8_t      pouchPlace = 0;    // a resource: its place in the pouch from 1, 0 = behind those that name one
    ItemStart    start = ItemStart::None; // what a new player has of it (starterInventory)
    // Name and description are English texts shown in the language of the player where a language file knows them
    // (core/Text.h) - the items of "Freies Spiel"; otherwise they are shown as written
    bool         translated = false;
};

// Resources do not lie in the bag but in a separate pouch without a limit (shown at the bottom right).
// addItem/countItem/removeItems redirect them there – crafting, building, felling and loot need not know about it
constexpr int kPouchSlots = 6;

// The items of a match, ItemId = place in the list + 1. Immutable once built.
struct ItemCatalog {
    std::vector<ItemDef>            items;
    std::array<ItemId, kPouchSlots> pouch{}; // the resources in the order of the pouch (0 = place unused)
    ItemId                          wood = 0; // what felling trees gives (0 = nothing)

    const ItemDef* find(ItemId id) const { return id == 0 || id > items.size() ? nullptr : &items[id - 1]; }
    ItemId         named(std::string_view name) const; // 0 = no such item
    // The item that looks like this one of another catalog (kind, shape, colors): the bag of an older save state
    ItemId         like(const ItemDef& other) const;
    void           finish(); // after filling `items`: their ids, the places in the pouch, what trees give
};
// The items of the built-in project "Freies Spiel" (logic/Project.cpp): what free play (worlds without a project)
// and the menus have. Not items of the engine - a table of that project, read once
const ItemCatalog& standardItems();
// The catalog this thread computes with – every function below reads it. The server sets the one of its project when
// it loads it, the game the one from the content of its server (Project::itemCatalogOf); nullptr = the standard items.
// Per thread, because a server inside the game (HostedServer) runs next to it and shares no state with it
void               useItems(std::shared_ptr<const ItemCatalog> catalog);
const ItemCatalog& items();

// Items of "Freies Spiel" by their place among its templates, as older save states of free play name them (the
// repairs of WorldStore, the templates an older project of the defense gets) - never reorder those templates
constexpr ItemId kItemAxe = 25;       // fells trees, also works as a weapon
constexpr ItemId kItemWood = 26;
constexpr ItemId kItemBattleAxe = 27; // pure weapon: more damage, but fells no trees
constexpr ItemId kItemTorch = 28;     // glows in the hand (point light, game/TorchFire), weak striking weapon
constexpr ItemId kItemGold = 29;
constexpr ItemId kItemStone = 30;
constexpr ItemId kItemIronOre = 31;
constexpr ItemId kItemStoneAxe = 32;     // first tool (wood + stone), fells trees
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

// The built-in looks of items (model on the figure and icon): each belongs to a kind – where the item is worn –
// and is one of its shapes. An item of a project chooses one (property "look" of its template)
struct ItemLook {
    const char* key;  // in the files
    const char* name; // displayed (English, core/Text.h)
    ItemKind    kind;
    uint8_t     style;
};
std::span<const ItemLook> itemLooks();
int itemLookOf(ItemKind kind, uint8_t style); // its number among itemLooks()

using EquipmentIds = std::array<ItemId, kEquipSlotCount>; // only the worn pieces (for the look)

struct Inventory {
    std::array<ItemId, kInventorySlotCount>   slots{};
    std::array<uint16_t, kInventorySlotCount> counts{}; // amount per slot: 0 if empty, otherwise 1..maxStack
    std::array<uint32_t, kPouchSlots>         materials{}; // resource pouch (amount per ItemCatalog::pouch)

    void         set(int slot, ItemId item, int count = 1);
    int          count(int slot) const { return counts[(size_t)slot]; }
    EquipmentIds equipment() const;
    bool         operator==(const Inventory&) const = default;
};

// nullptr for 0 and unknown IDs (in the catalog of this thread: items())
const ItemDef* findItem(ItemId id);

// A number of one item: what a recipe needs, what a structure costs
struct Ingredient {
    ItemId item = 0; // 0 = unused
    int    count = 0;
};

bool     isEquipSlot(int slot);
bool     isEquipable(ItemKind kind); // belongs on an equipment slot (wood e.g. does not)
bool     isBagSlot(int slot);
bool     canChop(ItemId tool); // fells trees (ItemDef::chops)
int      minePower(ItemId tool); // mines rocks and ore: 0 = not possible, otherwise yield per blow (ItemDef::mine)
bool     givesLight(ItemId tool); // burns in the hand (ItemDef::light)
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
// Starting equipment of a new player figure: what the items of the project say (ItemDef::start) - a project whose
// items say nothing starts empty and its rules give what there is
Inventory starterInventory();

std::string_view slotName(int equipSlot);
std::string_view kindName(ItemKind kind);
std::string_view rarityName(Rarity rarity);
uint32_t         rarityColor(Rarity rarity); // sRGB 0xRRGGBB
