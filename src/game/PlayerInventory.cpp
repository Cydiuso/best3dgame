#include "game/PlayerInventory.h"

namespace {
// a comes after b (with wraparound)
bool after(uint32_t a, uint32_t b) { return a != b && a - b < 0x80000000u; }
} // namespace

void PlayerInventory::reset(const Inventory& inventory) {
    confirmed_ = predicted_ = inventory;
    revision_ = grants_ = 0;
    mispredictions_ = 0;
}

bool PlayerInventory::move(int from, int to) {
    if (!actions_.online()) {
        if (!moveItem(predicted_, from, to)) return false;
        confirmed_ = predicted_;
        return true;
    }
    Inventory moved = predicted_;
    if (!actions_.ready() || !moveItem(moved, from, to)) return false;
    actions_.moveItem(from, to);
    predicted_ = moved;
    return true;
}

int PlayerInventory::grant(ItemId item, int count) {
    if (actions_.online()) return 0; // online the server distributes
    const int added = addItem(predicted_, item, count);
    confirmed_ = predicted_;
    return added;
}

void PlayerInventory::onServerInventory(const InventoryMsg& msg) {
    if (!actions_.online()) return;
    const bool first = !actions_.hasServerState();
    if (!first) {
        // swapped or duplicate packets
        const uint32_t ack = actions_.acknowledged();
        if (after(ack, msg.ackAction)) return;
        if (ack == msg.ackAction && !after(msg.revision, revision_) && msg.revision != revision_) return;
    }
    const bool granted = msg.grants != grants_; // e.g. wood received: the client does not predict that
    revision_ = msg.revision;
    grants_ = msg.grants;
    actions_.acknowledge(msg.ackAction);

    // Re-apply the open moves from the server state
    Inventory state = msg.inventory;
    for (const PlayerAction& a : actions_.pending())
        if (a.kind == PlayerAction::Kind::Move) moveItem(state, a.from, a.to);
    if (!first && !granted && state != predicted_) ++mispredictions_;
    confirmed_ = msg.inventory;
    predicted_ = state;
}
