#include "rules/Race.h"

#include <algorithm>
#include <cctype>

namespace {
// Die Vorteile sind bewusst klein: sie sollen die Wahl spürbar machen, aber keine Rasse überlegen.
constexpr RaceDef kRaces[kRaceCount] = {
    {.name = "Mensch", .key = "mensch", .advantage = "+1 Holz je Baum", .moveSpeed = 1.0f, .jumpSpeed = 1.0f,
     .chopPower = kChopPowerNormal, .bonusWood = 1, .staminaRegen = 2, .eyeHeight = 1.7f},
    // 10 % schneller, Sprung ~1,45 m statt ~1,2 m
    {.name = "Elf", .key = "elf", .advantage = "schneller, springt höher", .moveSpeed = 1.1f, .jumpSpeed = 1.1f,
     .chopPower = kChopPowerNormal, .bonusWood = 0, .staminaRegen = 2, .eyeHeight = 1.76f},
    // 3 statt 2 Hiebpunkte: ein Baum fällt nach etwa zwei Dritteln der Hiebe
    {.name = "Orc", .key = "orc", .advantage = "fällt Bäume mit weniger Hieben", .moveSpeed = 1.0f, .jumpSpeed = 1.0f,
     .chopPower = 3, .bonusWood = 0, .staminaRegen = 2, .eyeHeight = 1.7f},
    // Kleines Waldvolk (~1,15 m, Kapuze aus Moos): Ausdauer kommt anderthalbmal so schnell zurück
    {.name = "Moosling", .key = "moosling", .advantage = "erholt Ausdauer schneller", .moveSpeed = 1.0f,
     .jumpSpeed = 1.0f, .chopPower = kChopPowerNormal, .bonusWood = 0, .staminaRegen = 3, .eyeHeight = 1.04f},
};
} // namespace

const RaceDef& raceDef(Race race) { return kRaces[(size_t)raceFromIndex((int)race)]; }

Race raceFromIndex(int index) { return index >= 0 && index < kRaceCount ? (Race)index : Race::Human; }

std::optional<Race> raceFromKey(std::string_view key) {
    for (int i = 0; i < kRaceCount; ++i) {
        const std::string_view k = kRaces[i].key;
        if (k.size() == key.size() && std::ranges::equal(k, key, [](char a, char b) {
                return a == std::tolower((unsigned char)b);
            }))
            return (Race)i;
    }
    return std::nullopt;
}
