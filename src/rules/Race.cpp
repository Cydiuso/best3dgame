// Races: the built-in figure looks and the catalog of the races of a project (rules/Race.h)
#include "core/Text.h"
#include "rules/Race.h"

#include <algorithm>
#include <cctype>

namespace {
// The looks with neutral values: the eye height belongs to the model (Mossling: small forest folk of ~1.15 m)
const std::array<RaceDef, kRaceCount>& looks() {
    static const std::array<RaceDef, kRaceCount> table = [] {
        std::array<RaceDef, kRaceCount> t;
        t[0] = {.name = trKey("Human"), .key = "human", .advantage = trKey("medium height"), .eyeHeight = 1.7f};
        t[1] = {.name = trKey("Elf"), .key = "elf", .advantage = trKey("tall and slim"), .eyeHeight = 1.76f};
        t[2] = {.name = trKey("Orc"), .key = "orc", .advantage = trKey("broad and strong"), .eyeHeight = 1.7f};
        t[3] = {.name = trKey("Mossling"), .key = "mossling", .advantage = trKey("small, with a hood of moss"),
                .eyeHeight = 1.04f};
        return t;
    }();
    return table;
}

thread_local std::shared_ptr<const RaceCatalog> currentRaces; // (empty: no project races)
} // namespace

void useRaces(std::shared_ptr<const RaceCatalog> catalog) { currentRaces = std::move(catalog); }

const RaceDef& raceLook(Race race) { return looks()[(size_t)raceFromIndex((int)race)]; }

const RaceDef& raceDef(Race race) {
    const size_t i = (size_t)raceFromIndex((int)race);
    return currentRaces ? currentRaces->races[i] : looks()[i];
}

bool racesOffered() { return currentRaces && currentRaces->any(); }

Race offeredRace(Race wish) {
    if (!racesOffered() || currentRaces->offered[(size_t)raceFromIndex((int)wish)]) return raceFromIndex((int)wish);
    for (int i = 0; i < kRaceCount; ++i)
        if (currentRaces->offered[(size_t)i]) return (Race)i;
    return wish;
}

std::string raceName(Race race) {
    const RaceDef& def = raceDef(race);
    return def.translated ? tr(def.name) : def.name;
}

std::string raceAdvantage(Race race) {
    const RaceDef& def = raceDef(race);
    return def.translated ? tr(def.advantage) : def.advantage;
}

Race raceFromIndex(int index) { return index >= 0 && index < kRaceCount ? (Race)index : Race::Human; }

std::optional<Race> raceFromKey(std::string_view key) {
    for (int i = 0; i < kRaceCount; ++i) {
        const std::string_view k = looks()[(size_t)i].key;
        if (k.size() == key.size() && std::ranges::equal(k, key, [](char a, char b) {
                return a == std::tolower((unsigned char)b);
            }))
            return (Race)i;
    }
    return std::nullopt;
}
