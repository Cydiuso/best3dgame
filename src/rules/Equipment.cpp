#include "rules/Equipment.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace {

using namespace ItemStyle;
using K = ItemKind;
using R = Rarity;

// Alle Gegenstände des Spiels. IDs nie umnummerieren: sie gehen so über das Netzwerk.
constexpr ItemDef kItems[] = {
    // Kopf
    {1, "Lederkappe", K::Head, R::Common, 0x7A5634, 0x5A3E28, kCap, {2, 0, 0, 0}, "Schützt vor Sonne und tiefen Ästen.", ItemMaterial::Leather},
    {2, "Strohhut", K::Head, R::Common, 0xD9BE6A, 0x9A3B2E, kHat, {1, 0, 0, 1}, "Luftig und leicht."},
    {3, "Eisenhelm", K::Head, R::Uncommon, 0x9AA3AD, 0x3A3F46, kHelmet, {6, 0, 0, 0}, "Schwer, aber verlässlich.", ItemMaterial::Metal},
    {4, "Hut des Waldläufers", K::Head, R::Rare, 0x3E6B3A, 0xC9A13A, kHat, {3, 0, 4, 0}, "Riecht nach Tannennadeln."},
    {5, "Goldhelm der Könige", K::Head, R::Epic, 0xE2B43C, 0xC0302A, kHelmet, {9, 3, 0, 3}, "Einst von Herrschern getragen.", ItemMaterial::Metal},
    // Brust
    {6, "Leinenhemd", K::Chest, R::Common, 0xC2B494, 0x958766, kTunic, {2, 0, 0, 0}, "Einfach und bequem."},
    {7, "Lederwams", K::Chest, R::Uncommon, 0x8A5A32, 0x5A3A20, kTunic, {5, 0, 1, 0}, "Gegerbtes Leder, gut vernäht.", ItemMaterial::Leather},
    {8, "Kettenhemd", K::Chest, R::Rare, 0x8C949C, 0x5E656D, kArmor, {10, 0, 0, 0}, "Tausende kleiner Eisenringe.", ItemMaterial::Metal},
    {9, "Drachenschuppenpanzer", K::Chest, R::Epic, 0x2F7D5B, 0xD4AF37, kArmor, {16, 4, 0, 4}, "Hart wie Stein, leicht wie Leder.", ItemMaterial::Metal},
    // Hose
    {10, "Leinenhose", K::Legs, R::Common, 0x6B5E4A, 0x4A4034, kCloth, {1, 0, 0, 0}, "Hat schon bessere Tage gesehen."},
    {11, "Wanderhose", K::Legs, R::Uncommon, 0x3E5A3A, 0x2C4028, kCloth, {3, 0, 2, 0}, "Für lange Wege durchs Grün."},
    {12, "Eiserne Beinschienen", K::Legs, R::Rare, 0x9AA3AD, 0x5E656D, kPlated, {7, 1, 0, 0}, "Klirren bei jedem Schritt.", ItemMaterial::Metal},
    // Schuhe
    {13, "Lederstiefel", K::Feet, R::Common, 0x5A3E28, 0x3A2818, kBoots, {1, 0, 1, 0}, "Eingelaufen und wasserfest.", ItemMaterial::Leather},
    {14, "Eisenstiefel", K::Feet, R::Uncommon, 0x8C949C, 0x5E656D, kBoots, {4, 0, 0, 0}, "Man hört dich kommen.", ItemMaterial::Metal},
    {15, "Siebenmeilenstiefel", K::Feet, R::Epic, 0x6A2E8C, 0xE0C060, kShoes, {3, 0, 6, 2}, "Jeder Schritt fühlt sich leichter an.", ItemMaterial::Leather},
    // Handschuhe
    {16, "Lederhandschuhe", K::Hands, R::Common, 0x7A5634, 0x5A3E28, 0, {1, 0, 1, 0}, "Gegen Dornen und Blasen.", ItemMaterial::Leather},
    {17, "Panzerhandschuhe", K::Hands, R::Rare, 0x9AA3AD, 0x4A3020, 0, {4, 2, 0, 0}, "Eisenplatten auf festem Leder.", ItemMaterial::Metal},
    // Ringe
    {18, "Kupferring", K::Ring, R::Common, 0xC07A45, 0xE09A65, 0, {0, 0, 0, 1}, "Ein schlichter Reif.", ItemMaterial::Metal},
    {19, "Silberring mit Aquamarin", K::Ring, R::Uncommon, 0xC8CED6, 0x5FA8D8, 0, {0, 0, 2, 0}, "Funkelt wie der Teich.", ItemMaterial::Metal},
    {20, "Rubinring", K::Ring, R::Rare, 0xE2B43C, 0xD02040, 0, {0, 4, 0, 0}, "Warm wie Glut.", ItemMaterial::Metal},
    {21, "Smaragdring des Hains", K::Ring, R::Epic, 0x2A2A30, 0x3FAF7A, 0, {0, 0, 2, 5}, "Leise summt der Wald darin.", ItemMaterial::Metal},
    // Halsketten
    {22, "Wolfszahnkette", K::Necklace, R::Common, 0x6A4A30, 0xEDE6D6, 0, {0, 1, 0, 0}, "Ein Andenken an eine laute Nacht.", ItemMaterial::Leather},
    {23, "Bernsteinkette", K::Necklace, R::Uncommon, 0x8A6A40, 0xF0A030, 0, {0, 0, 0, 2}, "Ein Insekt schläft im Stein.", ItemMaterial::Leather},
    {24, "Mondsteinamulett", K::Necklace, R::Rare, 0xC8CED6, 0xBFD8FF, 0, {0, 0, 2, 2}, "Schimmert auch im Schatten.", ItemMaterial::Metal},
    // Werkzeug und Material (Farbe = Stiel bzw. Rinde, Zweitfarbe = Axtkopf, Flamme bzw. Schnittfläche)
    {kItemAxe, "Holzfälleraxt", K::Tool, R::Common, 0x9A6A3C, 0x9AA3AD, kWoodAxe, {0, 1, 0, 0}, "Scharf genug für jeden Stamm.", ItemMaterial::Metal, 1, 12},
    {kItemWood, "Holz", K::Material, R::Common, 0x6E4A2C, 0xD9B47E, 0, {}, "Frisch geschlagen, riecht nach Harz.", ItemMaterial::Cloth, 50},
    {kItemBattleAxe, "Streitaxt", K::Tool, R::Rare, 0x4A3424, 0x6E767F, kDoubleAxe, {0, 3, 0, 0}, "Für Bäume viel zu schade.", ItemMaterial::Metal, 1, 18},
    {kItemTorch, "Fackel", K::Tool, R::Common, 0x6A4A2C, 0xD8701E, kTorch, {}, "Pech und Leinen, brennt die ganze Nacht.", ItemMaterial::Cloth, 1, 6},
    {kItemGold, "Gold", K::Material, R::Rare, 0xD6A22E, 0xFFF0A8, kNuggets, {}, "Die Waldwesen tragen es tief in ihren Wurzeln.", ItemMaterial::Metal, 999},
    {kItemStone, "Stein", K::Material, R::Common, 0x8C8880, 0xB4B0A8, kStones, {}, "Schwer, kalt, verlässlich.", ItemMaterial::Cloth, 50},
    {kItemIronOre, "Eisenerz", K::Material, R::Uncommon, 0x6E625A, 0xB0582E, kOre, {}, "Rostrote Adern im grauen Stein.", ItemMaterial::Metal, 50},
    {kItemStoneAxe, "Steinaxt", K::Tool, R::Common, 0x8A6A44, 0x7E7A72, kStoneAxe, {}, "Ein scharfer Stein, fest an einen Stiel gebunden.", ItemMaterial::Cloth, 1, 8},
    {kItemStonePickaxe, "Steinspitzhacke", K::Tool, R::Common, 0x8A6A44, 0x7E7A72, kPickaxe, {}, "Spaltet Fels, wenn man geduldig ist.", ItemMaterial::Cloth, 1, 7},
    {kItemIronPickaxe, "Eisenspitzhacke", K::Tool, R::Uncommon, 0x6A4A2C, 0x9AA3AD, kPickaxe, {0, 1, 0, 0}, "Frisst sich durch jeden Stein.", ItemMaterial::Metal, 1, 10},
};
static_assert(kItems[kItemAxe - 1].id == kItemAxe && kItems[kItemWood - 1].id == kItemWood &&
              kItems[kItemBattleAxe - 1].id == kItemBattleAxe && kItems[kItemTorch - 1].id == kItemTorch &&
              kItems[kItemGold - 1].id == kItemGold && kItems[kItemStone - 1].id == kItemStone &&
              kItems[kItemIronOre - 1].id == kItemIronOre && kItems[kItemStoneAxe - 1].id == kItemStoneAxe &&
              kItems[kItemStonePickaxe - 1].id == kItemStonePickaxe &&
              kItems[kItemIronPickaxe - 1].id == kItemIronPickaxe);

} // namespace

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

bool canChop(ItemId tool) { return tool == kItemAxe || tool == kItemStoneAxe; }
int  minePower(ItemId tool) { return tool == kItemIronPickaxe ? 2 : tool == kItemStonePickaxe ? 1 : 0; }
bool givesLight(ItemId tool) { return tool == kItemTorch; }

void Inventory::set(int slot, ItemId item, int count) {
    slots[(size_t)slot] = item;
    counts[(size_t)slot] = item ? (uint16_t)std::max(count, 1) : 0;
}

EquipmentIds Inventory::equipment() const {
    EquipmentIds e{};
    std::copy_n(slots.begin(), kEquipSlotCount, e.begin());
    return e;
}

const ItemDef* findItem(ItemId id) {
    // IDs sind fortlaufend ab 1
    if (id == 0 || id > std::size(kItems)) return nullptr;
    return &kItems[id - 1];
}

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
// Würde from auf to gestapelt (statt getauscht)?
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
    if (const int m = materialIndex(item); m >= 0) { // Beutel: passt immer
        uint32_t& n = inv.materials[(size_t)m];
        n = (uint32_t)std::min<uint64_t>((uint64_t)n + (uint64_t)count, 999999999u);
        return count;
    }
    int left = count;
    for (int pass = 0; pass < 2 && left > 0; ++pass) { // erst vorhandene Stapel auffüllen, dann freie Plätze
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
        return -1; // Tasche voll
    }
    if (def->kind == K::Ring) // freien Ringfinger bevorzugen, sonst den ersten tauschen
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
    inv.set(kSlotHead, 1);  // Lederkappe
    inv.set(kSlotChest, 6); // Leinenhemd
    inv.set(kSlotLegs, 10); // Leinenhose
    inv.set(kSlotFeet, 13); // Lederstiefel
    inv.set(kSlotTool, kItemAxe);
    // Streitaxt und Fackel vorne in der Tasche = Tasten 1 und 2 der Schnellleiste. Alle anderen Ausrüstungsteile
    // liegen dahinter (drei Plätze bleiben frei, z. B. für Holz)
    inv.set(kFirstBagSlot, kItemBattleAxe);
    inv.set(kFirstBagSlot + 1, kItemTorch);
    int bag = kFirstBagSlot + 2;
    for (const ItemDef& def : kItems)
        if (isEquipable(def.kind) && std::ranges::find(inv.slots, def.id) == inv.slots.end() && bag < kInventorySlotCount)
            inv.set(bag++, def.id);
    return inv;
}

std::string_view slotName(int equipSlot) {
    switch (equipSlot) {
    case kSlotHead: return "Kopf";
    case kSlotNecklace: return "Halskette";
    case kSlotChest: return "Brust";
    case kSlotHands: return "Handschuhe";
    case kSlotLegs: return "Hose";
    case kSlotFeet: return "Schuhe";
    case kSlotRing1: return "Ring 1";
    case kSlotRing2: return "Ring 2";
    case kSlotTool: return "Werkzeug";
    default: return "Tasche";
    }
}

std::string_view kindName(ItemKind kind) {
    switch (kind) {
    case K::Head: return "Kopf";
    case K::Necklace: return "Halskette";
    case K::Chest: return "Brust";
    case K::Hands: return "Handschuhe";
    case K::Legs: return "Hose";
    case K::Feet: return "Schuhe";
    case K::Ring: return "Ring";
    case K::Tool: return "Werkzeug";
    case K::Material: return "Material";
    }
    return "";
}

std::string_view rarityName(Rarity rarity) {
    switch (rarity) {
    case R::Common: return "Gewöhnlich";
    case R::Uncommon: return "Ungewöhnlich";
    case R::Rare: return "Selten";
    case R::Epic: return "Episch";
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
