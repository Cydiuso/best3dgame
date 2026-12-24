#pragma once

#include <cstdint>
#include <deque>

#include "net/Protocol.h"

// What the own player does that the server has to carry out reliably and in order (PlayerAction, net/Protocol.h): a
// blow, picking something up, building, a click on a button of the screen rune, moving an item, debug switches ...
// Online every action gets a sequence number and is sent along with the input until the server acknowledges it (the
// acknowledgement comes with the state of the inventory, PlayerInventory::onServerInventory). A local game has no
// server: every function returns false there and the game carries the action out itself.
class PlayerActions {
public:
    void reset(bool online);

    bool online() const { return online_; }
    // Whether an action can be sent now: online, the first state of the server is there and the queue has room
    bool ready() const { return online_ && hasServerState_ && pending_.size() < (size_t)kMaxPlayerActions; }
    bool hasServerState() const { return !online_ || hasServerState_; }

    // Not yet acknowledged actions, oldest first
    const std::deque<PlayerAction>& pending() const { return pending_; }
    // The server carried out everything up to this sequence number
    void     acknowledge(uint32_t sequence);
    uint32_t acknowledged() const { return ack_; }

    bool moveItem(int from, int to); // drag an item from one slot to another (the inventory predicts it)
    // An axe blow against a tree (the result comes back with Inventory/Felling); pendingChops returns how many of them
    // are still unacknowledged for a tree
    bool chop(int tree);
    int  pendingChops(int tree) const;
    bool attack(uint8_t playerId);     // blow against the player with this ID (the server decides the damage)
    bool hitMonster(uint16_t id);      // blow against an enemy
    bool swing();                      // side view: a blow ahead (the server finds what it hits)
    bool pickBillet(int tree, int index);          // pick up a billet
    bool pendingBillet(int tree, int index) const; // already picked up, the server has not confirmed it yet
    bool gather(uint16_t node, bool mine);         // pick up a gathering spot (hand) or mine it with the pickaxe
    bool craftRecipe(uint8_t index);               // craft a recipe (its place among those of the match)
    // Place a structure of a template players place (rules/Structure.h) as the build mode shows it: in the grid its
    // cell or edge and direction, free its position and facing
    bool placeStructure(const StructureView& spot);
    bool removeStructure(uint16_t id);          // tear it down
    bool lieDown(uint16_t structure);           // lie down in this structure (getting up: just start walking)
    bool chooseFigure(uint8_t figure);          // side view: play with this figure
    bool chooseRace(uint8_t race);              // play as this race of the project (Race)
    bool chooseSide(uint8_t faction);           // fight for this side of the project (Faction)
    bool useObject(uint16_t object);            // "use" at a live object of the map (scene/LiveObjects.h)
    bool submitText(uint16_t field, int16_t number, const std::string& letters);
    bool pressButton(uint16_t button, int16_t number); // a button of the screen rune (game/ScreenGraph.h)
    // Debug switches (they apply to all players)
    bool debugNpcs(bool paused);       // stop the NPCs
    bool debugTime(uint16_t fraction); // set the time of day: share of the day-night cycle in 1/65535
    bool debugMoon(uint8_t phase);     // moon phase in 1/255
    bool debugClouds(uint8_t clouds);  // cloud cover in 1/254, 255 = weather changes
    bool debugCirrus(uint8_t cirrus);  // cirrus in 1/254, 255 = change by themselves
    bool debugWind(uint8_t wind);      // wind strength in 1/254, 255 = changes with the weather
    bool debugRain(uint8_t rain);      // rain in 1/254, 255 = with the weather
    bool debugMist(uint8_t mist);      // mist in 1/254, 255 = none
    bool debugClockStop(bool stopped);
    bool debugMatch(uint8_t what);     // 1 next phase, 2 defeat all, 3 restart ... (PlayerAction::Kind::DebugMatch)

private:
    bool send(PlayerAction action); // gives it its sequence number and queues it; false if not ready()

    std::deque<PlayerAction> pending_;
    uint32_t                 nextSequence_ = 1;
    uint32_t                 ack_ = 0;
    bool                     online_ = false;
    bool                     hasServerState_ = false;
};
