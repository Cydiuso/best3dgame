#include "core/Text.h"
#include "rules/Equipment.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace {

using namespace ItemStyle;
using K = ItemKind;
using R = Rarity;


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
        // (new looks only at the end: the property "look" of a template is the place in this list)
        {"crowbar", trKey("Crowbar"), K::Tool, kCrowbar},
        {"pistol", trKey("Pistol"), K::Tool, kPistol},
        {"rifle", trKey("Rifle"), K::Tool, kRifle},
        {"flashlight", trKey("Flashlight"), K::Tool, kFlashlight},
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

int workPower(ItemId tool) {
    const ItemDef* def = findItem(tool);
    return def ? def->work : 0;
}
int minePower(ItemId tool) {
    const ItemDef* def = findItem(tool);
    return def ? def->mine : 0;
}
bool givesLight(ItemId tool) {
    const ItemDef* def = findItem(tool);
    return def && def->light;
}
bool shinesAhead(ItemId tool) {
    const ItemDef* def = findItem(tool);
    if (!def || !def->light || def->kind != ItemKind::Tool) return false;
    // (a gun with light carries a lamp under its barrel)
    return def->style == ItemStyle::kFlashlight || def->style == ItemStyle::kPistol || def->style == ItemStyle::kRifle;
}

// ---------------------------------------------------------------------------------------------------------------------
// The catalog
// ---------------------------------------------------------------------------------------------------------------------
ItemId ItemCatalog::named(std::string_view name) const {
    for (const ItemDef& def : items)
        if (def.name == name) return def.id;
    for (const ItemDef& def : items)
        if (!name.empty() && def.replaces == name) return def.id;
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
    // The resources take the places of the pouch: those that name one first, in that order, then the others as listed
    std::vector<size_t> resources;
    for (size_t i = 0; i < items.size(); ++i) {
        ItemDef& def = items[i];
        def.id = (ItemId)(i + 1);
        def.pouch = -1;
        if (def.resource) resources.push_back(i);
    }
    std::stable_sort(resources.begin(), resources.end(), [&](size_t a, size_t b) {
        const int placeA = items[a].pouchPlace ? items[a].pouchPlace : 255, placeB = items[b].pouchPlace ? items[b].pouchPlace : 255;
        return placeA < placeB;
    });
    for (size_t place = 0; place < resources.size() && place < (size_t)kPouchSlots; ++place) {
        items[resources[place]].pouch = (int8_t)place;
        pouch[place] = items[resources[place]].id;
    }
}

namespace {
thread_local std::shared_ptr<const ItemCatalog> currentItems; // (empty: no items)
const ItemCatalog kNoItems;
}

void useItems(std::shared_ptr<const ItemCatalog> catalog) { currentItems = std::move(catalog); }

const ItemCatalog& items() { return currentItems ? *currentItems : kNoItems; }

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
    Inventory inv;
    const ItemCatalog& catalog = items();
    for (const ItemDef& def : catalog.items) // worn: the first free slot of its kind
        if (def.start == ItemStart::Worn)
            for (int slot = 0; slot < kEquipSlotCount; ++slot)
                if (slotKind(slot) == def.kind && inv.slots[(size_t)slot] == 0) {
                    inv.set(slot, def.id);
                    break;
                }
    // The quick bar is the front of the bag: first what belongs there, then the rest - as far as the bag has room
    int bag = kFirstBagSlot;
    for (const ItemStart where : {ItemStart::Quick, ItemStart::Bag})
        for (const ItemDef& def : catalog.items)
            if (def.start == where && bag < kInventorySlotCount) inv.set(bag++, def.id);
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
