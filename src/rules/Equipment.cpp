#include "core/Text.h"
#include "rules/Equipment.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace {

using namespace ItemStyle;
using K = ItemKind;
using R = Rarity;

// The standard items of the engine as a table (the catalog is built from it once)
struct StandardItem {
    ItemId           id;
    std::string_view name;
    ItemKind         kind;
    Rarity           rarity;
    uint32_t         color, accent;
    uint8_t          style;
    ItemStats        stats;
    std::string_view description;
    ItemMaterial     material = ItemMaterial::Cloth;
    uint16_t         maxStack = 1;
    uint8_t          damage = 0;
};
// Never renumber IDs: older save states of free play name them.
constexpr StandardItem kItems[] = {
    // Head
    {1, trKey("Leather cap"), K::Head, R::Common, 0x7A5634, 0x5A3E28, kCap, {2, 0, 0, 0}, trKey("Protects from sun and low branches."), ItemMaterial::Leather},
    {2, trKey("Straw hat"), K::Head, R::Common, 0xD9BE6A, 0x9A3B2E, kHat, {1, 0, 0, 1}, trKey("Airy and light.")},
    {3, trKey("Iron helmet"), K::Head, R::Uncommon, 0x9AA3AD, 0x3A3F46, kHelmet, {6, 0, 0, 0}, trKey("Heavy but reliable."), ItemMaterial::Metal},
    {4, trKey("Ranger's hat"), K::Head, R::Rare, 0x3E6B3A, 0xC9A13A, kHat, {3, 0, 4, 0}, trKey("Smells of fir needles.")},
    {5, trKey("Golden helmet of the kings"), K::Head, R::Epic, 0xE2B43C, 0xC0302A, kHelmet, {9, 3, 0, 3}, trKey("Once worn by rulers."), ItemMaterial::Metal},
    // Chest
    {6, trKey("Linen shirt"), K::Chest, R::Common, 0xC2B494, 0x958766, kTunic, {2, 0, 0, 0}, trKey("Simple and comfortable.")},
    {7, trKey("Leather jerkin"), K::Chest, R::Uncommon, 0x8A5A32, 0x5A3A20, kTunic, {5, 0, 1, 0}, trKey("Tanned leather, well stitched."), ItemMaterial::Leather},
    {8, trKey("Chain mail"), K::Chest, R::Rare, 0x8C949C, 0x5E656D, kArmor, {10, 0, 0, 0}, trKey("Thousands of small iron rings."), ItemMaterial::Metal},
    {9, trKey("Dragon scale armor"), K::Chest, R::Epic, 0x2F7D5B, 0xD4AF37, kArmor, {16, 4, 0, 4}, trKey("Hard as stone, light as leather."), ItemMaterial::Metal},
    // Legs
    {10, trKey("Linen trousers"), K::Legs, R::Common, 0x6B5E4A, 0x4A4034, kCloth, {1, 0, 0, 0}, trKey("Has seen better days.")},
    {11, trKey("Hiking trousers"), K::Legs, R::Uncommon, 0x3E5A3A, 0x2C4028, kCloth, {3, 0, 2, 0}, trKey("For long ways through the green.")},
    {12, trKey("Iron greaves"), K::Legs, R::Rare, 0x9AA3AD, 0x5E656D, kPlated, {7, 1, 0, 0}, trKey("Clank with every step."), ItemMaterial::Metal},
    // Shoes
    {13, trKey("Leather boots"), K::Feet, R::Common, 0x5A3E28, 0x3A2818, kBoots, {1, 0, 1, 0}, trKey("Broken in and waterproof."), ItemMaterial::Leather},
    {14, trKey("Iron boots"), K::Feet, R::Uncommon, 0x8C949C, 0x5E656D, kBoots, {4, 0, 0, 0}, trKey("They hear you coming."), ItemMaterial::Metal},
    {15, trKey("Seven-league boots"), K::Feet, R::Epic, 0x6A2E8C, 0xE0C060, kShoes, {3, 0, 6, 2}, trKey("Every step feels lighter."), ItemMaterial::Leather},
    // Gloves
    {16, trKey("Leather gloves"), K::Hands, R::Common, 0x7A5634, 0x5A3E28, 0, {1, 0, 1, 0}, trKey("Against thorns and blisters."), ItemMaterial::Leather},
    {17, trKey("Gauntlets"), K::Hands, R::Rare, 0x9AA3AD, 0x4A3020, 0, {4, 2, 0, 0}, trKey("Iron plates on sturdy leather."), ItemMaterial::Metal},
    // Rings
    {18, trKey("Copper ring"), K::Ring, R::Common, 0xC07A45, 0xE09A65, 0, {0, 0, 0, 1}, trKey("A plain band."), ItemMaterial::Metal},
    {19, trKey("Silver ring with aquamarine"), K::Ring, R::Uncommon, 0xC8CED6, 0x5FA8D8, 0, {0, 0, 2, 0}, trKey("Sparkles like the pond."), ItemMaterial::Metal},
    {20, trKey("Ruby ring"), K::Ring, R::Rare, 0xE2B43C, 0xD02040, 0, {0, 4, 0, 0}, trKey("Warm as embers."), ItemMaterial::Metal},
    {21, trKey("Emerald ring of the grove"), K::Ring, R::Epic, 0x2A2A30, 0x3FAF7A, 0, {0, 0, 2, 5}, trKey("The forest hums softly inside."), ItemMaterial::Metal},
    // Necklaces
    {22, trKey("Wolf tooth necklace"), K::Necklace, R::Common, 0x6A4A30, 0xEDE6D6, 0, {0, 1, 0, 0}, trKey("A keepsake of a loud night."), ItemMaterial::Leather},
    {23, trKey("Amber necklace"), K::Necklace, R::Uncommon, 0x8A6A40, 0xF0A030, 0, {0, 0, 0, 2}, trKey("An insect sleeps in the stone."), ItemMaterial::Leather},
    {24, trKey("Moonstone amulet"), K::Necklace, R::Rare, 0xC8CED6, 0xBFD8FF, 0, {0, 0, 2, 2}, trKey("Shimmers even in the shade."), ItemMaterial::Metal},
    // Tools and material (color = handle or bark, second color = axe head, flame or cut face)
    {kItemAxe, trKey("Lumberjack's axe"), K::Tool, R::Common, 0x9A6A3C, 0x9AA3AD, kWoodAxe, {0, 1, 0, 0}, trKey("Sharp enough for any trunk."), ItemMaterial::Metal, 1, 12},
    {kItemWood, trKey("Wood"), K::Material, R::Common, 0x6E4A2C, 0xD9B47E, 0, {}, trKey("Freshly cut, smells of resin."), ItemMaterial::Cloth, 50},
    {kItemBattleAxe, trKey("Battle axe"), K::Tool, R::Rare, 0x4A3424, 0x6E767F, kDoubleAxe, {0, 3, 0, 0}, trKey("Far too good for trees."), ItemMaterial::Metal, 1, 18},
    {kItemTorch, trKey("Torch"), K::Tool, R::Common, 0x6A4A2C, 0xD8701E, kTorch, {}, trKey("Pitch and linen, burns all night."), ItemMaterial::Cloth, 1, 6},
    {kItemGold, trKey("Gold"), K::Material, R::Rare, 0xD6A22E, 0xFFF0A8, kNuggets, {}, trKey("The forest creatures carry it deep in their roots."), ItemMaterial::Metal, 999},
    {kItemStone, trKey("Stone"), K::Material, R::Common, 0x8C8880, 0xB4B0A8, kStones, {}, trKey("Heavy, cold, reliable."), ItemMaterial::Cloth, 50},
    {kItemIronOre, trKey("Iron ore"), K::Material, R::Uncommon, 0x6E625A, 0xB0582E, kOre, {}, trKey("Rust-red veins in the gray stone."), ItemMaterial::Metal, 50},
    {kItemStoneAxe, trKey("Stone axe"), K::Tool, R::Common, 0x8A6A44, 0x7E7A72, kStoneAxe, {}, trKey("A sharp stone, tied firmly to a handle."), ItemMaterial::Cloth, 1, 8},
    {kItemStonePickaxe, trKey("Stone pickaxe"), K::Tool, R::Common, 0x8A6A44, 0x7E7A72, kPickaxe, {}, trKey("Splits rock if you are patient."), ItemMaterial::Cloth, 1, 7},
    {kItemIronPickaxe, trKey("Iron pickaxe"), K::Tool, R::Uncommon, 0x6A4A2C, 0x9AA3AD, kPickaxe, {0, 1, 0, 0}, trKey("Eats through any stone."), ItemMaterial::Metal, 1, 10},
};
static_assert(kItems[kItemAxe - 1].id == kItemAxe && kItems[kItemWood - 1].id == kItemWood &&
              kItems[kItemBattleAxe - 1].id == kItemBattleAxe && kItems[kItemTorch - 1].id == kItemTorch &&
              kItems[kItemGold - 1].id == kItemGold && kItems[kItemStone - 1].id == kItemStone &&
              kItems[kItemIronOre - 1].id == kItemIronOre && kItems[kItemStoneAxe - 1].id == kItemStoneAxe &&
              kItems[kItemStonePickaxe - 1].id == kItemStonePickaxe &&
              kItems[kItemIronPickaxe - 1].id == kItemIronPickaxe);

} // namespace

std::span<const ItemLook> itemLooks() {
    static const ItemLook looks[] = {
        {"cap", trKey("Cap"), K::Head, kCap},
        {"helmet", trKey("Helmet"), K::Head, kHelmet},
        {"hat", trKey("Hat"), K::Head, kHat},
        {"necklace", trKey("Necklace"), K::Necklace, 0},
        {"tunic", trKey("Shirt"), K::Chest, kTunic},
        {"armor", trKey("Armor"), K::Chest, kArmor},
        {"gloves", trKey("Gloves"), K::Hands, 0},
        {"trousers", trKey("Trousers"), K::Legs, kCloth},
        {"plated_trousers", trKey("Greaves"), K::Legs, kPlated},
        {"shoes", trKey("Shoes"), K::Feet, kShoes},
        {"boots", trKey("Boots"), K::Feet, kBoots},
        {"ring", trKey("Ring"), K::Ring, 0},
        {"axe", trKey("Axe"), K::Tool, kWoodAxe},
        {"double_axe", trKey("Double axe"), K::Tool, kDoubleAxe},
        {"torch", trKey("Torch"), K::Tool, kTorch},
        {"stone_axe", trKey("Stone axe"), K::Tool, kStoneAxe},
        {"pickaxe", trKey("Pickaxe"), K::Tool, kPickaxe},
        {"logs", trKey("Logs"), K::Material, kLogs},
        {"stones", trKey("Stones"), K::Material, kStones},
        {"ore", trKey("Ore"), K::Material, kOre},
        {"nuggets", trKey("Nuggets"), K::Material, kNuggets},
    };
    return looks;
}

int itemLookOf(ItemKind kind, uint8_t style) {
    const std::span<const ItemLook> looks = itemLooks();
    int first = -1;
    for (size_t i = 0; i < looks.size(); ++i) {
        if (looks[i].kind != kind) continue;
        if (looks[i].style == style) return (int)i;
        if (first < 0) first = (int)i;
    }
    return std::max(first, 0);
}

ItemKind slotKind(int equipSlot) {
    switch (equipSlot) {
    case kSlotHead: return K::Head;
    case kSlotNecklace: return K::Necklace;
    case kSlotChest: return K::Chest;
    case kSlotHands: return K::Hands;
    case kSlotLegs: return K::Legs;
    case kSlotFeet: return K::Feet;
    case kSlotTool: return K::Tool;
    default: return K::Ring;
    }
}

namespace {
bool validSlot(int slot) { return slot >= 0 && slot < kInventorySlotCount; }

} // namespace

bool canChop(ItemId tool) {
    const ItemDef* def = findItem(tool);
    return def && def->chops;
}
int minePower(ItemId tool) {
    const ItemDef* def = findItem(tool);
    return def ? def->mine : 0;
}
bool givesLight(ItemId tool) {
    const ItemDef* def = findItem(tool);
    return def && def->light;
}

// ---------------------------------------------------------------------------------------------------------------------
// The catalog
// ---------------------------------------------------------------------------------------------------------------------
ItemId ItemCatalog::named(std::string_view name) const {
    for (const ItemDef& def : items)
        if (def.name == name) return def.id;
    return 0;
}

ItemId ItemCatalog::like(const ItemDef& other) const {
    for (const ItemDef& def : items)
        if (def.kind == other.kind && def.style == other.style && def.color == other.color && def.accent == other.accent)
            return def.id;
    return 0;
}

void ItemCatalog::finish() {
    pouch = {};
    wood = 0;
    int places = 0;
    for (size_t i = 0; i < items.size(); ++i) {
        ItemDef& def = items[i];
        def.id = (ItemId)(i + 1);
        def.pouch = -1;
        if (def.resource && places < kPouchSlots) {
            def.pouch = (int8_t)places;
            pouch[(size_t)places++] = def.id;
        }
        if (def.fromTrees && wood == 0) wood = def.id;
    }
}

const ItemCatalog& standardItems() {
    static const ItemCatalog catalog = [] {
        ItemCatalog c;
        for (const StandardItem& item : kItems) {
            ItemDef def{.id = item.id, .name = std::string(item.name), .kind = item.kind, .rarity = item.rarity,
                        .color = item.color, .accent = item.accent, .style = item.style, .stats = item.stats,
                        .description = std::string(item.description), .material = item.material,
                        .maxStack = item.maxStack, .damage = item.damage};
            def.chops = item.id == kItemAxe || item.id == kItemStoneAxe;
            def.mine = item.id == kItemIronPickaxe ? 2 : item.id == kItemStonePickaxe ? 1 : 0;
            def.light = item.id == kItemTorch;
            def.fromTrees = item.id == kItemWood;
            def.translated = true;
            c.items.push_back(std::move(def));
        }
        for (ItemId id : {kItemWood, kItemStone, kItemIronOre, kItemGold}) c.items[id - 1].resource = true;
        c.finish();
        // The pouch in its order: wood, stone, ore, gold (the table lists gold before the other two)
        c.pouch = {kItemWood, kItemStone, kItemIronOre, kItemGold};
        for (int place = 0; place < kPouchSlots; ++place)
            if (c.pouch[(size_t)place]) c.items[c.pouch[(size_t)place] - 1].pouch = (int8_t)place;
        return c;
    }();
    return catalog;
}

namespace {
thread_local std::shared_ptr<const ItemCatalog> currentItems; // (empty: the standard items)
}

void useItems(std::shared_ptr<const ItemCatalog> catalog) { currentItems = std::move(catalog); }

const ItemCatalog& items() { return currentItems ? *currentItems : standardItems(); }

namespace {
// Its place in the pouch, -1: it lies in the bag
int materialIndex(ItemId item) {
    const ItemDef* def = findItem(item);
    return def ? def->pouch : -1;
}
} // namespace

void Inventory::set(int slot, ItemId item, int count) {
    slots[(size_t)slot] = item;
    counts[(size_t)slot] = item ? (uint16_t)std::max(count, 1) : 0;
}

EquipmentIds Inventory::equipment() const {
    EquipmentIds e{};
    std::copy_n(slots.begin(), kEquipSlotCount, e.begin());
    return e;
}

const ItemDef* findItem(ItemId id) { return items().find(id); }

bool isEquipSlot(int slot) { return slot >= 0 && slot < kEquipSlotCount; }
bool isBagSlot(int slot) { return slot >= kFirstBagSlot && slot < kInventorySlotCount; }
bool isEquipable(ItemKind kind) { return kind != K::Material; }

bool slotAccepts(int slot, ItemId item) {
    if (!validSlot(slot)) return false;
    if (item == 0 || isBagSlot(slot)) return true;
    const ItemDef* def = findItem(item);
    return def && def->kind == slotKind(slot);
}

namespace {
// Would from be stacked onto to (instead of swapped)?
bool merges(const Inventory& inv, int from, int to) {
    const ItemId item = inv.slots[(size_t)from];
    const ItemDef* def = findItem(item);
    return def && def->maxStack > 1 && inv.slots[(size_t)to] == item && inv.count(to) < def->maxStack;
}
} // namespace

bool canMoveItem(const Inventory& inv, int from, int to) {
    if (!validSlot(from) || !validSlot(to) || from == to) return false;
    const ItemId moving = inv.slots[(size_t)from], other = inv.slots[(size_t)to];
    return moving != 0 && slotAccepts(to, moving) && slotAccepts(from, other);
}

bool moveItem(Inventory& inv, int from, int to) {
    if (!canMoveItem(inv, from, to)) return false;
    if (merges(inv, from, to)) {
        const ItemId item = inv.slots[(size_t)to];
        const int n = std::min(inv.count(from), findItem(item)->maxStack - inv.count(to));
        inv.set(to, item, inv.count(to) + n);
        if (inv.count(from) == n) inv.set(from, 0);
        else inv.set(from, item, inv.count(from) - n);
        return true;
    }
    std::swap(inv.slots[(size_t)from], inv.slots[(size_t)to]);
    std::swap(inv.counts[(size_t)from], inv.counts[(size_t)to]);
    return true;
}

int addItem(Inventory& inv, ItemId item, int count) {
    const ItemDef* def = findItem(item);
    if (!def || count <= 0) return 0;
    if (const int m = materialIndex(item); m >= 0) { // bag: always fits
        uint32_t& n = inv.materials[(size_t)m];
        n = (uint32_t)std::min<uint64_t>((uint64_t)n + (uint64_t)count, 999999999u);
        return count;
    }
    int left = count;
    for (int pass = 0; pass < 2 && left > 0; ++pass) { // fill existing stacks first, then free slots
        for (int s = kFirstBagSlot; s < kInventorySlotCount && left > 0; ++s) {
            const ItemId here = inv.slots[(size_t)s];
            if (pass == 0 ? here != item : here != 0) continue;
            const int n = std::min(left, def->maxStack - inv.count(s));
            if (n <= 0) continue;
            inv.set(s, item, inv.count(s) + n);
            left -= n;
        }
    }
    return count - left;
}

int countItem(const Inventory& inv, ItemId item) {
    if (const int m = materialIndex(item); m >= 0) return (int)inv.materials[(size_t)m];
    int n = 0;
    for (int s = 0; s < kInventorySlotCount; ++s)
        if (inv.slots[(size_t)s] == item) n += inv.count(s);
    return n;
}

bool removeItems(Inventory& inv, ItemId item, int count) {
    if (countItem(inv, item) < count) return false;
    if (const int m = materialIndex(item); m >= 0) {
        inv.materials[(size_t)m] -= (uint32_t)std::max(count, 0);
        return true;
    }
    for (int s = kInventorySlotCount - 1; s >= kFirstBagSlot && count > 0; --s) {
        if (inv.slots[(size_t)s] != item) continue;
        const int n = std::min(count, inv.count(s));
        const int left = inv.count(s) - n;
        if (left > 0) inv.set(s, item, left);
        else inv.set(s, 0, 0);
        count -= n;
    }
    return count == 0;
}

int moveMaterialsToPouch(Inventory& inv) {
    int moved = 0;
    for (int s = 0; s < kInventorySlotCount; ++s) {
        const ItemId item = inv.slots[(size_t)s];
        if (materialIndex(item) < 0) continue;
        const int count = inv.count(s);
        inv.set(s, 0, 0);
        addItem(inv, item, count);
        ++moved;
    }
    return moved;
}

int fixCounts(Inventory& inv) {
    int fixed = 0;
    for (int s = 0; s < kInventorySlotCount; ++s) {
        const ItemDef* def = findItem(inv.slots[(size_t)s]);
        const int want = def ? std::clamp(inv.count(s), 1, (int)def->maxStack) : 0;
        if (want != inv.count(s)) {
            inv.counts[(size_t)s] = (uint16_t)want;
            ++fixed;
        }
    }
    return fixed;
}

int quickMoveTarget(const Inventory& inv, int from) {
    if (!validSlot(from)) return -1;
    const ItemDef* def = findItem(inv.slots[(size_t)from]);
    if (!def || !isEquipable(def->kind)) return -1;

    if (isEquipSlot(from)) {
        for (int s = kFirstBagSlot; s < kInventorySlotCount; ++s)
            if (inv.slots[(size_t)s] == 0) return s;
        return -1; // bag full
    }
    if (def->kind == K::Ring) // prefer a free ring finger, otherwise swap the first
        return inv.slots[kSlotRing1] == 0 || inv.slots[kSlotRing2] != 0 ? kSlotRing1 : kSlotRing2;
    for (int s = 0; s < kEquipSlotCount; ++s)
        if (slotKind(s) == def->kind) return s;
    return -1;
}

ItemStats totalStats(const Inventory& inv) {
    ItemStats total;
    for (int s = 0; s < kEquipSlotCount; ++s)
        if (const ItemDef* def = findItem(inv.slots[(size_t)s])) total += def->stats;
    return total;
}

Inventory starterInventory() {
    Inventory inv; // (ids of the standard items)
    if (&items() != &standardItems()) return inv; // (a match with a project: its rules give what there is)
    inv.set(kSlotHead, 1);  // leather cap
    inv.set(kSlotChest, 6); // linen shirt
    inv.set(kSlotLegs, 10); // linen trousers
    inv.set(kSlotFeet, 13); // leather boots
    inv.set(kSlotTool, kItemAxe);
    // Battle axe and torch at the front of the bag = keys 1 and 2 of the quick bar. All other equipment lies behind
    // them (three slots stay free, e.g. for wood)
    inv.set(kFirstBagSlot, kItemBattleAxe);
    inv.set(kFirstBagSlot + 1, kItemTorch);
    int bag = kFirstBagSlot + 2;
    for (const StandardItem& def : kItems)
        if (isEquipable(def.kind) && std::ranges::find(inv.slots, def.id) == inv.slots.end() && bag < kInventorySlotCount)
            inv.set(bag++, def.id);
    return inv;
}

std::string_view slotName(int equipSlot) {
    switch (equipSlot) {
    case kSlotHead: return trKey("Head");
    case kSlotNecklace: return trKey("Necklace");
    case kSlotChest: return trKey("Chest");
    case kSlotHands: return trKey("Gloves");
    case kSlotLegs: return trKey("Trousers");
    case kSlotFeet: return trKey("Shoes");
    case kSlotRing1: return trKey("Ring 1");
    case kSlotRing2: return trKey("Ring 2");
    case kSlotTool: return trKey("Tool");
    default: return trKey("Bag");
    }
}

std::string_view kindName(ItemKind kind) {
    switch (kind) {
    case K::Head: return trKey("Head");
    case K::Necklace: return trKey("Necklace");
    case K::Chest: return trKey("Chest");
    case K::Hands: return trKey("Gloves");
    case K::Legs: return trKey("Trousers");
    case K::Feet: return trKey("Shoes");
    case K::Ring: return trKey("Ring");
    case K::Tool: return trKey("Tool");
    case K::Material: return trKey("Material");
    }
    return "";
}

std::string_view rarityName(Rarity rarity) {
    switch (rarity) {
    case R::Common: return trKey("Common");
    case R::Uncommon: return trKey("Uncommon");
    case R::Rare: return trKey("Rare");
    case R::Epic: return trKey("Epic");
    }
    return "";
}

uint32_t rarityColor(Rarity rarity) {
    switch (rarity) {
    case R::Common: return 0xC8CCD4;
    case R::Uncommon: return 0x6CC064;
    case R::Rare: return 0x5E92E0;
    case R::Epic: return 0xA874E0;
    }
    return 0xFFFFFF;
}
