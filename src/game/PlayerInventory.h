#pragma once

#include <cstdint>

#include "game/PlayerActions.h"
#include "rules/Equipment.h"

// Equipment and bag of the own figure on the client.
// Locally it moves directly. Online the inventory belongs to the server: moving an item is predicted right away (so
// view() shows it without delay) and goes to the server as an action (PlayerActions). When the server state arrives,
// the still open moves are applied to it again - as with the movement. That state also acknowledges the actions of
// the player, whatever they are.
class PlayerInventory {
public:
    explicit PlayerInventory(PlayerActions& actions) : actions_(actions) {}
    void reset(const Inventory& inventory); // (reset the actions first: they say whether the game is online)

    // Content including not yet acknowledged moves
    const Inventory& view() const { return predicted_; }

    // Moves or swaps; false if that is not allowed (or too many actions are open)
    bool move(int from, int to);
    // Local game: receive items (e.g. wood from felling); returns how many fitted into the bag
    int grant(ItemId item, int count);

    void onServerInventory(const InventoryMsg& msg);

    // How often the prediction deviated from the server (should be 0)
    int mispredictions() const { return mispredictions_; }

private:
    PlayerActions& actions_;
    Inventory      confirmed_, predicted_;
    uint32_t       revision_ = 0, grants_ = 0;
    int            mispredictions_ = 0;
};
