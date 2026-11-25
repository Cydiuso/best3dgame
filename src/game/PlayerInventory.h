#pragma once

#include <cstdint>
#include <deque>

#include "rules/Equipment.h"
#include "net/Protocol.h"

// Equipment and bag of the own figure on the client.
// Locally it moves directly. Online the inventory belongs to the server: every action is predicted right away (so
// view() shows it without delay) and sent along until acknowledged.
// When the server state arrives, the still open actions are applied to it again – as with the movement.
class PlayerInventory {
public:
    void reset(const Inventory& inventory, bool online);

    // Content including not yet acknowledged actions
    const Inventory& view() const { return predicted_; }

    // Moves or swaps; false if that is not allowed (or too many actions are open)
    bool move(int from, int to);
    // Online: send an axe blow against a tree to the server (the result comes back with Inventory/Forest).
    // pendingChops returns how many of them are still unacknowledged for a tree.
    bool chop(int tree);
    int  pendingChops(int tree) const;
    // Online: blow against the player with this ID (the server decides the damage)
    bool attack(uint8_t playerId);
    // Online: send the debug switch "stop NPCs" to the server
    bool debugNpcs(bool paused);
    bool debugTime(uint16_t fraction); // set the time of day: share of the day-night cycle in 1/65535
    bool debugMoon(uint8_t phase);     // moon phase in 1/255
    bool debugClouds(uint8_t clouds);  // cloud cover in 1/254, 255 = weather changes
    bool debugCirrus(uint8_t cirrus);  // cirrus in 1/254, 255 = change by themselves
    bool debugWind(uint8_t wind);      // wind strength in 1/254, 255 = changes with the weather
    bool debugClockStop(bool stopped);
    // Defense: ready for the next round, blow against an enemy, debug (1 next phase, 2 defeat all, 3 restart)
    bool vote(bool ready);
    bool hitMonster(uint16_t id);
    bool debugDefense(uint8_t what);
    bool placeBed(float x, float z, float yaw); // set up or move the own bed
    bool lieDown();                             // lie down in the own bed (getting up: just start walking)
    bool chooseFigure(uint8_t figure);          // side view: play with this figure
    bool useObject(uint16_t object);            // "use" at a live object of the map (scene/LiveObjects.h)
    bool moveNexus(float x, float z);           // move the nexus (before the first round, once)
    bool pickBillet(int tree, int index);       // pick up a billet (online; locally the game does it itself)
    bool pendingBillet(int tree, int index) const; // already picked up, the server has not confirmed it yet
    bool gather(uint16_t node, bool mine);      // pick up a gathering spot (hand) or mine it with the pickaxe
    bool craftRecipe(uint8_t index);            // craft a recipe (index into recipes())
    bool build(uint8_t kind, int i, int j, int dir); // building piece (rules/Building.h) on cell or edge i/j
    bool removePiece(uint16_t id);
    // Local game: receive items (e.g. wood from felling); returns how many fitted into the bag
    int grant(ItemId item, int count);

    void onServerInventory(const InventoryMsg& msg);

    // Not yet acknowledged actions, oldest first
    const std::deque<InventoryAction>& pendingActions() const { return pending_; }
    // How often the prediction deviated from the server (should be 0)
    int  mispredictions() const { return mispredictions_; }
    bool hasServerState() const { return !online_ || hasServerState_; }

private:
    Inventory                   confirmed_, predicted_;
    std::deque<InventoryAction> pending_;
    uint32_t                    nextSequence_ = 1;
    uint32_t                    ack_ = 0, revision_ = 0, grants_ = 0;
    bool                        online_ = false;
    bool                        hasServerState_ = false;
    int                         mispredictions_ = 0;
};
