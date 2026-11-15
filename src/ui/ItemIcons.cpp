#include "ui/ItemIcons.h"

#include <algorithm>
#include <cmath>

#include "renderer/overlay/Overlay.h"

namespace {

// Zeichen: '#' Hauptfarbe, 'x' Hauptfarbe dunkel, '-' Hauptfarbe hell,
//          '+' Zweitfarbe, '*' Zweitfarbe hell, '.' durchsichtig
using Bitmap = const char* [kItemIconPixels];

constexpr Bitmap kCap = {
    "............", "............", "............", "...#####....", "..#-#####...", ".#-#######..",
    ".#########..", ".#########..", ".xxxxxxxxx++", ".........+++", "............", "............",
};
constexpr Bitmap kHelmet = {
    ".....++.....", "...##++##...", "..#-#++###..", ".#-##++####.", ".#-########.", ".##########.",
    ".###....###.", ".###.++.###.", ".##..++..##.", ".##..++..##.", ".xx......xx.", "............",
};
constexpr Bitmap kHat = {
    "............", "............", "....####....", "...#-####...", "...#-####...", "...######...",
    "...++++++...", "...######...", "############", ".xxxxxxxxxx.", "............", "............",
};
constexpr Bitmap kTunic = {
    "............", "..###..###..", ".####++####.", "############", "##.######.##", "##.#-####.##",
    "xx.#-####.xx", "...######...", "...######...", "...######...", "...xxxxxx...", "............",
};
constexpr Bitmap kArmor = {
    "............", "++++....++++", "++++####++++", "x++######++x", "..##-#####..", "..#-######..",
    "..########..", "..++++++++..", "..########..", "..########..", "...xxxxxx...", "............",
};
constexpr Bitmap kPants = {
    "............", "..########..", "..++++++++..", "..########..", "..#-######..", "..###..###..",
    "..#-#..###..", "..###..###..", "..###..###..", "..###..###..", "..xxx..xxx..", "............",
};
constexpr Bitmap kPlatedPants = {
    "............", "..########..", "..++++++++..", "..########..", "..#-######..", "..###..###..",
    "..+*+..+*+..", "..+++..+++..", "..###..###..", "..###..###..", "..xxx..xxx..", "............",
};
constexpr Bitmap kBoots = {
    "............", "...+++++....", "...#####....", "...#-###....", "...#-###....", "...#####....",
    "...#####....", "...######...", "...########.", "..#########.", "..xxxxxxxxx.", "............",
};
constexpr Bitmap kShoes = {
    "............", "............", "............", "............", "............", "....####....",
    "...#-####...", "...#######..", "..#########.", "..#########.", "..+++++++++.", "............",
};
constexpr Bitmap kGloves = {
    "............", "....#.#.#...", "...##.#.#.#.", "...##.#.#.#.", ".#.########.", ".##########.",
    "..#########.", "...#######..", "....+++++...", "....+++++...", "....xxxxx...", "............",
};
constexpr Bitmap kRing = {
    "............", ".....++.....", "....+*++....", "....++++....", ".....++.....", "...######...",
    "..##....##..", "..#......#..", "..#......#..", "..x#....#x..", "...xxxxxx...", "............",
};
constexpr Bitmap kNecklace = {
    "............", ".#........#.", ".#........#.", "..#......#..", "..#......#..", "...#....#...",
    "....#..#....", ".....##.....", "....+*++....", "....++++....", ".....++.....", "............",
};

constexpr Bitmap kAxe = {
    "............", "......++*...", ".....+++**..", "....#++++*..", "....#.+++*..", "....#..++...",
    "...#-.......", "...#........", "..#-........", "..#.........", ".xx.........", "............",
};
constexpr Bitmap kDoubleAxe = {
    "............", ".+*......*+.", ".++*.++.*++.", ".++++++++++.", ".++*.++.*++.", ".+*..#-..*+.",
    ".....#-.....", ".....#-.....", ".....#-.....", ".....#-.....", ".....xx.....", "............",
};
constexpr Bitmap kTorch = {
    ".....**.....", "....*++*....", "....+**+....", ".....++.....", "....xxxx....", "....#--#....",
    ".....#-.....", ".....#-.....", ".....#-.....", ".....#-.....", ".....xx.....", "............",
};
constexpr Bitmap kLogs = {
    "............", "............", "..#######++.", ".#-------+*+", ".#########++", "..xxxxxxx++.",
    "..#######++.", ".#-------+*+", ".#########++", "..xxxxxxx++.", "............", "............",
};

constexpr Bitmap kPickaxe = {
    "............", "..++++++....", ".+*****++...", "+*.....#++..", "......#..+..", ".....#......",
    "....#.......", "...#........", "..#.........", ".#..........", "#...........", "............",
};

constexpr Bitmap kStonePile = {
    "............", "............", "............", "....###.....", "...#-##x....", "...####x###.",
    "..##xx#-##x.", ".#-####xxxx.", ".######xxx..", "..xxxxxxx...", "............", "............",
};
constexpr Bitmap kOrePile = {
    "............", "............", "............", "....###.....", "...#-+#x....", "...##+#x###.",
    "..##xx#-+#x.", ".#-+##+xxxx.", ".###+##xx...", "..xxxxxxx...", "............", "............",
};
constexpr Bitmap kNuggetPile = {
    "............", "............", "............", "............", ".....##.....", "....#*#x....",
    "..##.##x.##.", ".#*#x...#*#x", ".###x...###x", "..xx.....xx.", "............", "............",
};

// Aktionen: Hand (aufheben), Amboss mit Hammer (herstellen), Hammer über Mauer (bauen), Bett, Kristall (Nexus),
// Fahne (bereit)
constexpr Bitmap kHand = {
    "....#.#.....", "...##.#.#...", "...##.#.#.#.", "...##.#.#.#.", ".#.########.", ".##-#######.",
    "..#-#######.", "..########..", "...######...", "....xxxx....", "....++++....", "....++++....",
};
constexpr Bitmap kAnvil = {
    "........++..", ".......+*+..", "......+*+...", ".....xx+....", "....xx......", "............",
    ".##########.", "#-#########.", "..#######...", "....###.....", "...#####....", "..xxxxxxx...",
};
constexpr Bitmap kWallHammer = {
    "...++++.....", "...+*++.....", "....xx......", "....xx......", "....xx......", "............",
    "############", "x##x###x##x#", "##x###x###x#", "#-##x###x###", "x###x###x###", "xxxxxxxxxxxx",
};
constexpr Bitmap kBed = {
    "............", "............", "#...........", "#...........", "#**.........", "#**+++++++#.",
    "#+++++++++#.", "############", "#-#########x", "#xxxxxxxxxx#", "#..........#", "x..........x",
};
constexpr Bitmap kCrystal = {
    ".....++.....", "....+*++....", "....+*++....", "...+**+++...", "...+*++++...", "...+*++++...",
    "....+*++....", "....++++....", ".....++.....", "...######...", "..#-######..", "..xxxxxxxx..",
};
constexpr Bitmap kFlag = {
    "..#.........", "..#+++++....", "..#+**+++++.", "..#++*+++++.", "..#+++++++..", "..#++++.....",
    "..#.........", "..#.........", "..#.........", "..#.........", ".###........", "xxxxx.......",
};

const Bitmap& bitmapFor(ItemKind kind, uint8_t style) {
    switch (kind) {
    case ItemKind::Head: return style == ItemStyle::kHelmet ? kHelmet : style == ItemStyle::kHat ? kHat : kCap;
    case ItemKind::Chest: return style == ItemStyle::kArmor ? kArmor : kTunic;
    case ItemKind::Legs: return style == ItemStyle::kPlated ? kPlatedPants : kPants;
    case ItemKind::Feet: return style == ItemStyle::kBoots ? kBoots : kShoes;
    case ItemKind::Hands: return kGloves;
    case ItemKind::Ring: return kRing;
    case ItemKind::Necklace: return kNecklace;
    case ItemKind::Tool:
        return style == ItemStyle::kDoubleAxe ? kDoubleAxe : style == ItemStyle::kTorch ? kTorch
             : style == ItemStyle::kPickaxe ? kPickaxe : kAxe;
    case ItemKind::Material:
        return style == ItemStyle::kStones ? kStonePile : style == ItemStyle::kOre ? kOrePile
             : style == ItemStyle::kNuggets ? kNuggetPile : kLogs;
    }
    return kCap;
}

uint32_t mix(uint32_t rgb, uint32_t target, float t) {
    uint32_t out = 0;
    for (int shift = 0; shift <= 16; shift += 8) {
        float a = (float)((rgb >> shift) & 0xFF), b = (float)((target >> shift) & 0xFF);
        out |= (uint32_t)std::lround(a + (b - a) * t) << shift;
    }
    return out;
}

// Gleiche Zeichen einer Zeile zu einem Rechteck zusammenfassen
template <class ColorOf>
void drawBitmap(Overlay& o, const Bitmap& bitmap, float x, float y, float pixel, ColorOf colorOf) {
    for (int row = 0; row < kItemIconPixels; ++row) {
        const char* line = bitmap[row];
        for (int col = 0; col < kItemIconPixels;) {
            char c = line[col];
            int end = col + 1;
            while (end < kItemIconPixels && line[end] == c) ++end;
            if (c != '.') o.rect(x + (float)col * pixel, y + (float)row * pixel, (float)(end - col) * pixel, pixel, colorOf(c));
            col = end;
        }
    }
}

} // namespace

void drawItemIcon(Overlay& overlay, const ItemDef& item, float x, float y, float pixel, float alpha) {
    const uint32_t a = (uint32_t)std::clamp(alpha * 255.0f, 0.0f, 255.0f);
    drawBitmap(overlay, bitmapFor(item.kind, item.style), x, y, pixel, [&](char c) {
        uint32_t rgb = item.color;
        switch (c) {
        case 'x': rgb = mix(item.color, 0x000000, 0.45f); break;
        case '-': rgb = mix(item.color, 0xFFFFFF, 0.5f); break;
        case '+': rgb = item.accent; break;
        case '*': rgb = mix(item.accent, 0xFFFFFF, 0.6f); break;
        default: break;
        }
        return (rgb << 8) | a;
    });
}

void drawItemSilhouette(Overlay& overlay, ItemKind kind, float x, float y, float pixel, uint32_t rgba) {
    drawBitmap(overlay, bitmapFor(kind, 0), x, y, pixel, [&](char) { return rgba; });
}

void drawActionIcon(Overlay& overlay, ActionIcon icon, float x, float y, float pixel, uint32_t color, uint32_t accent,
                    float alpha) {
    const Bitmap* bitmaps[] = {&kHand, &kAnvil, &kWallHammer, &kBed, &kCrystal, &kFlag};
    const uint32_t a = (uint32_t)std::clamp(alpha * 255.0f, 0.0f, 255.0f);
    drawBitmap(overlay, *bitmaps[(int)icon], x, y, pixel, [&](char c) {
        uint32_t rgb = color;
        switch (c) {
        case 'x': rgb = mix(color, 0x000000, 0.45f); break;
        case '-': rgb = mix(color, 0xFFFFFF, 0.5f); break;
        case '+': rgb = accent; break;
        case '*': rgb = mix(accent, 0xFFFFFF, 0.6f); break;
        default: break;
        }
        return (rgb << 8) | a;
    });
}
