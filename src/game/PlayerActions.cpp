#include "game/PlayerActions.h"

#include <cmath>

namespace {
// a comes after b (with wraparound)
bool after(uint32_t a, uint32_t b) { return a != b && a - b < 0x80000000u; }
using Kind = PlayerAction::Kind;
} // namespace

void PlayerActions::reset(bool online) {
    pending_.clear();
    nextSequence_ = 1;
    ack_ = 0;
    online_ = online;
    hasServerState_ = false;
}

void PlayerActions::acknowledge(uint32_t sequence) {
    ack_ = sequence;
    hasServerState_ = true;
    while (!pending_.empty() && !after(pending_.front().sequence, ack_)) pending_.pop_front();
}

bool PlayerActions::send(PlayerAction action) {
    if (!ready()) return false;
    action.sequence = nextSequence_++;
    pending_.push_back(action);
    return true;
}

bool PlayerActions::moveItem(int from, int to) { return send({.kind = Kind::Move, .from = (uint8_t)from, .to = (uint8_t)to}); }
bool PlayerActions::chop(int tree) { return send({.kind = Kind::Chop, .index = (uint16_t)tree}); }
bool PlayerActions::attack(uint8_t playerId) { return send({.kind = Kind::Attack, .target = playerId}); }
bool PlayerActions::hitMonster(uint16_t id) { return send({.kind = Kind::HitMonster, .index = id}); }
bool PlayerActions::swing() { return send({.kind = Kind::Swing}); }
bool PlayerActions::lieDown(uint16_t structure) { return send({.kind = Kind::LieDown, .index = structure}); }
bool PlayerActions::useObject(uint16_t object) { return send({.kind = Kind::UseObject, .index = object}); }
bool PlayerActions::chooseFigure(uint8_t figure) { return send({.kind = Kind::ChooseFigure, .to = figure}); }
bool PlayerActions::chooseRace(uint8_t race) { return send({.kind = Kind::ChooseRace, .to = race}); }
bool PlayerActions::chooseSide(uint8_t faction) { return send({.kind = Kind::ChooseSide, .to = faction}); }
bool PlayerActions::craftRecipe(uint8_t index) { return send({.kind = Kind::Craft, .to = index}); }
bool PlayerActions::removeStructure(uint16_t id) { return send({.kind = Kind::RemoveStructure, .index = id}); }
bool PlayerActions::gather(uint16_t node, bool mine) { return send({.kind = mine ? Kind::Mine : Kind::Gather, .index = node}); }

bool PlayerActions::submitText(uint16_t field, int32_t number, const std::string& letters) {
    return send({.kind = Kind::SubmitText, .index = field, .letters = letters, .number = number});
}

bool PlayerActions::pressButton(uint16_t button, int32_t number) {
    return send({.kind = Kind::Button, .index = button, .number = number});
}

bool PlayerActions::pickBillet(int tree, int index) {
    return send({.kind = Kind::PickBillet, .index = (uint16_t)tree, .target = (uint8_t)index});
}

bool PlayerActions::pendingBillet(int tree, int index) const {
    for (const PlayerAction& a : pending_)
        if (a.kind == Kind::PickBillet && a.index == tree && a.target == index) return true;
    return false;
}

int PlayerActions::pendingChops(int tree) const {
    int n = 0;
    for (const PlayerAction& a : pending_) n += a.kind == Kind::Chop && a.index == tree;
    return n;
}

bool PlayerActions::placeStructure(const StructureView& spot) {
    PlayerAction action{.kind = Kind::PlaceStructure, .to = spot.kind};
    if (spot.grid) {
        action.target = spot.dir;
        action.posX = spot.i;
        action.posZ = spot.j;
    } else {
        action.target = (uint8_t)(std::lround(std::remainder(spot.yaw, 2.0f * kPi) / (2.0f * kPi) * 256.0f) & 0xFF);
        action.posX = (int16_t)std::lround(spot.position.x * 10.0f);
        action.posZ = (int16_t)std::lround(spot.position.z * 10.0f);
    }
    return send(action);
}

bool PlayerActions::debugNpcs(bool paused) { return send({.kind = Kind::DebugNpcs, .to = (uint8_t)paused}); }
bool PlayerActions::debugTime(uint16_t fraction) { return send({.kind = Kind::DebugTime, .index = fraction}); }
bool PlayerActions::debugMoon(uint8_t phase) { return send({.kind = Kind::DebugMoon, .to = phase}); }
bool PlayerActions::debugClouds(uint8_t clouds) { return send({.kind = Kind::DebugClouds, .to = clouds}); }
bool PlayerActions::debugCirrus(uint8_t cirrus) { return send({.kind = Kind::DebugCirrus, .to = cirrus}); }
bool PlayerActions::debugWind(uint8_t wind) { return send({.kind = Kind::DebugWind, .to = wind}); }
bool PlayerActions::debugRain(uint8_t rain) { return send({.kind = Kind::DebugRain, .to = rain}); }
bool PlayerActions::debugMist(uint8_t mist) { return send({.kind = Kind::DebugMist, .to = mist}); }
bool PlayerActions::debugClockStop(bool stopped) { return send({.kind = Kind::DebugClockStop, .to = (uint8_t)stopped}); }
bool PlayerActions::debugMatch(uint8_t what) { return send({.kind = Kind::DebugMatch, .to = what}); }
