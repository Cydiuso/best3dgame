#include "core/Text.h"
#include "rules/Race.h"

#include <algorithm>
#include <cctype>

namespace {
// The advantages are deliberately small: they should make the choice noticeable but no race superior.
constexpr RaceDef kRaces[kRaceCount] = {
    {.name = trKey("Human"), .key = "human", .advantage = trKey("+1 wood per tree"), .moveSpeed = 1.0f, .jumpSpeed = 1.0f,
     .chopPower = kChopPowerNormal, .bonusWood = 1, .staminaRegen = 2, .eyeHeight = 1.7f},
    // 10 % faster, jump ~1.45 m instead of ~1.2 m
    {.name = trKey("Elf"), .key = "elf", .advantage = trKey("faster, jumps higher"), .moveSpeed = 1.1f, .jumpSpeed = 1.1f,
     .chopPower = kChopPowerNormal, .bonusWood = 0, .staminaRegen = 2, .eyeHeight = 1.76f},
    // 3 instead of 2 chop points: a tree falls after about two thirds of the blows
    {.name = trKey("Orc"), .key = "orc", .advantage = trKey("fells trees with fewer blows"), .moveSpeed = 1.0f, .jumpSpeed = 1.0f,
     .chopPower = 3, .bonusWood = 0, .staminaRegen = 2, .eyeHeight = 1.7f},
    // Small forest folk (~1.15 m, hood of moss): stamina comes back one and a half times as fast
    {.name = trKey("Mossling"), .key = "mossling", .advantage = trKey("recovers stamina faster"), .moveSpeed = 1.0f,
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
