#pragma once

#include <array>
#include <cstdint>
#include <string_view>

// Ausrüstung und Tasche einer Spielfigur – gemeinsam für Spiel und Server.
//
// Ein Inventar ist eine feste Reihe von Plätzen: zuerst die 9 Ausrüstungsplätze, dann die Tasche.
// Jeder Platz enthält eine Gegenstands-ID (0 = leer) und eine Menge (stapelbare Gegenstände wie Holz, sonst 1).
// Der Spieler kann genau eines: einen Gegenstand von einem Platz auf einen anderen ziehen (liegt dort schon
// etwas, wird getauscht; gleiche stapelbare Gegenstände werden zusammengelegt). Ob das erlaubt ist, prüft
// moveItem() – der Server wendet damit die Wünsche der Clients an, der Client sagt damit voraus.
// Neue Gegenstände (z. B. Holz vom Bäumefällen) legt nur der Server mit addItem() in die Tasche.

using ItemId = uint16_t; // 0 = leer

enum class ItemKind : uint8_t { Head, Necklace, Chest, Hands, Legs, Feet, Ring, Tool, Material };

enum class Rarity : uint8_t { Common, Uncommon, Rare, Epic };

// Oberfläche fürs Aussehen an der Figur (Glanz, Spiegelung)
enum class ItemMaterial : uint8_t { Cloth, Leather, Metal };

// Ausrüstungsplätze, Index = Platznummer im Inventar
enum EquipSlot : uint8_t {
    kSlotHead,
    kSlotNecklace,
    kSlotChest,
    kSlotHands,
    kSlotLegs,
    kSlotFeet,
    kSlotRing1,
    kSlotRing2,
    kSlotTool, // Werkzeug in der rechten Hand (Axt)
    kEquipSlotCount,
};

constexpr int kBagColumns = 6;
constexpr int kBagRows = 4;
constexpr int kBagSlotCount = kBagColumns * kBagRows;
constexpr int kInventorySlotCount = kEquipSlotCount + kBagSlotCount;
constexpr int kFirstBagSlot = kEquipSlotCount;
constexpr int kHotbarSlots = kBagColumns; // Schnellleiste = oberste Reihe der Tasche, Tasten 1..6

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
    uint32_t         color;  // sRGB 0xRRGGBB, Hauptfarbe (Modell und Symbol)
    uint32_t         accent; // sRGB, Zweitfarbe (Edelstein, Beschläge, Hutband)
    uint8_t          style;  // Formvariante, siehe ItemStyle
    ItemStats        stats;
    std::string_view description;
    ItemMaterial     material = ItemMaterial::Cloth;
    uint16_t         maxStack = 1; // > 1: stapelbar, so viele auf einem Platz
    uint8_t          damage = 0;   // Waffen (Werkzeugplatz): Schaden je Treffer vor Stärke und Rüstung (Combat.h)
};

// Gegenstände, auf die sich das Spiel bezieht
constexpr ItemId kItemAxe = 25;       // fällt Bäume, taugt auch als Waffe
constexpr ItemId kItemWood = 26;
constexpr ItemId kItemBattleAxe = 27; // reine Waffe: mehr Schaden, fällt aber keine Bäume
constexpr ItemId kItemTorch = 28;     // leuchtet in der Hand (Punktlicht, game/TorchFire), schwache Schlagwaffe
constexpr ItemId kItemGold = 29;      // Verteidigung: von besiegten Gegnern
constexpr ItemId kItemStone = 30;
constexpr ItemId kItemIronOre = 31;
constexpr ItemId kItemStoneAxe = 32;     // Verteidigung: erstes Werkzeug (Holz + Stein), fällt Bäume
constexpr ItemId kItemStonePickaxe = 33; // baut Felsen und Erz ab
constexpr ItemId kItemIronPickaxe = 34;  // doppelt so viel je Hieb

// Formvarianten je Art (für Figur und Symbol)
namespace ItemStyle {
constexpr uint8_t kCap = 0, kHelmet = 1, kHat = 2; // Kopf
constexpr uint8_t kTunic = 0, kArmor = 1;          // Brust
constexpr uint8_t kCloth = 0, kPlated = 1;         // Hose
constexpr uint8_t kShoes = 0, kBoots = 1;          // Schuhe
constexpr uint8_t kWoodAxe = 0, kDoubleAxe = 1, kTorch = 2; // Werkzeug: Holzfälleraxt, Streitaxt, Fackel
constexpr uint8_t kStoneAxe = 3, kPickaxe = 4;              // Steinaxt, Spitzhacke (Stein oder Eisen)
constexpr uint8_t kLogs = 0, kStones = 1, kOre = 2, kNuggets = 3; // Material: Holz, Stein, Erz, Gold
} // namespace ItemStyle

using EquipmentIds = std::array<ItemId, kEquipSlotCount>; // nur die angelegten Teile (fürs Aussehen)

// Rohstoffe liegen nicht in der Tasche, sondern in einem eigenen Beutel ohne Obergrenze (unten rechts angezeigt).
// addItem/countItem/removeItems leiten sie dorthin um – Herstellen, Bauen, Fällen und Beute brauchen nichts davon
// zu wissen. Reihenfolge = Anzeige und Netz
constexpr ItemId kMaterials[] = {kItemWood, kItemStone, kItemIronOre, kItemGold};
constexpr int    kMaterialCount = (int)std::size(kMaterials);
constexpr int materialIndex(ItemId item) { // -1: kein Rohstoff
    for (int i = 0; i < kMaterialCount; ++i)
        if (kMaterials[i] == item) return i;
    return -1;
}

struct Inventory {
    std::array<ItemId, kInventorySlotCount>   slots{};
    std::array<uint16_t, kInventorySlotCount> counts{}; // Menge je Platz: 0 wenn leer, sonst 1..maxStack
    std::array<uint32_t, kMaterialCount>      materials{}; // Rohstoffbeutel (Menge je kMaterials)

    void         set(int slot, ItemId item, int count = 1);
    int          count(int slot) const { return counts[(size_t)slot]; }
    EquipmentIds equipment() const;
    bool         operator==(const Inventory&) const = default;
};

// nullptr für 0 und unbekannte IDs
const ItemDef* findItem(ItemId id);

bool     isEquipSlot(int slot);
bool     isEquipable(ItemKind kind); // gehört auf einen Ausrüstungsplatz (Holz z. B. nicht)
bool     isBagSlot(int slot);
bool     canChop(ItemId tool); // Bäume fällen: Holzfälleraxt oder Steinaxt
int      minePower(ItemId tool); // Felsen und Erz abbauen: 0 = geht nicht, sonst Ertrag je Hieb (Spitzhacken)
bool     givesLight(ItemId tool); // brennt in der Hand (Fackel)
ItemKind slotKind(int equipSlot); // welche Art auf einen Ausrüstungsplatz gehört
// Darf item auf diesem Platz liegen? (leer ist überall erlaubt, die Tasche nimmt alles)
bool slotAccepts(int slot, ItemId item);
// Verschieben bzw. Tauschen, nur wenn beide Gegenstände danach auf erlaubten Plätzen liegen.
// Gleiche stapelbare Gegenstände werden zusammengelegt, soweit der Stapel Platz hat.
bool canMoveItem(const Inventory& inv, int from, int to);
bool moveItem(Inventory& inv, int from, int to);
// Ziel für "schnell anlegen/ablegen" (Rechtsklick): Tasche -> passender Ausrüstungsplatz,
// Ausrüstung -> erster freier Taschenplatz. -1, wenn es keins gibt.
int  quickMoveTarget(const Inventory& inv, int from);

// Legt count Stück in die Tasche (erst auf passende Stapel, dann auf freie Plätze). Liefert, wie viele Platz hatten.
int addItem(Inventory& inv, ItemId item, int count);
int countItem(const Inventory& inv, ItemId item);
// Entfernt count Stück aus der Tasche (hinterste Stapel zuerst); false (und nichts entfernt), wenn es nicht reicht
bool removeItems(Inventory& inv, ItemId item, int count);
// Mengen zu den IDs passend machen (leer = 0, sonst 1..maxStack); liefert die Anzahl korrigierter Plätze
int fixCounts(Inventory& inv);
// Rohstoffe aus Taschenplätzen (alte Spielstände) in den Beutel legen; liefert die Anzahl geräumter Plätze
int moveMaterialsToPouch(Inventory& inv);

ItemStats totalStats(const Inventory& inv);
// Startausstattung neuer Spielfiguren
Inventory starterInventory();

std::string_view slotName(int equipSlot);
std::string_view kindName(ItemKind kind);
std::string_view rarityName(Rarity rarity);
uint32_t         rarityColor(Rarity rarity); // sRGB 0xRRGGBB
