// The looks of figures (FigureShape) and the catalog of the races of a project (rules/Race.h)
#include "rules/Race.h"

#include <cctype>
#include <charconv>

namespace {
thread_local std::shared_ptr<const RaceCatalog> currentRaces; // (empty: the project has no races)
} // namespace

float standingEyeHeight(const FigureShape& shape) {
    // The bones of models/PlayerModel: pelvis at 0.93 m (0.11 m foot and joint, 0.82 m leg), 0.12 m to the chest, 0.42 m
    // to the neck, 0.095 m to the chin, 0.135 m to the eyes
    return shape.body.y * (0.11f + 0.82f * shape.legLength + 0.12f + 0.42f + 0.095f + 0.135f * shape.head.y);
}

const FigureShape& neutralFigure() {
    static const FigureShape shape;
    return shape;
}

void useRaces(std::shared_ptr<const RaceCatalog> catalog) { currentRaces = std::move(catalog); }

const RaceDef& raceDef(Race race) {
    static const RaceDef neutral;
    const size_t i = (size_t)race;
    return currentRaces && i < currentRaces->races.size() ? currentRaces->races[i] : neutral;
}

int raceCount() { return currentRaces ? (int)currentRaces->races.size() : 0; }

bool racesOffered() { return raceCount() > 0; }

Race offeredRace(std::string_view wish) { return raceFromName(wish).value_or(Race::First); }

Race raceFromIndex(int index) { return index >= 0 && index < kMaxRaces ? (Race)index : Race::First; }

std::optional<Race> raceFromName(std::string_view name) {
    auto lower = [](char c) { return std::tolower((unsigned char)c); };
    for (int i = 0; i < raceCount(); ++i)
        if (std::ranges::equal(currentRaces->races[(size_t)i].name, name, {}, lower, lower)) return (Race)i;
    int place = 0;
    const auto [end, error] = std::from_chars(name.data(), name.data() + name.size(), place);
    if (error == std::errc() && end == name.data() + name.size() && place >= 1 && place <= raceCount()) return (Race)(place - 1);
    return std::nullopt;
}
