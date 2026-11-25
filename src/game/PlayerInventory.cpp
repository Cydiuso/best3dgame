#include "game/PlayerInventory.h"

#include <cmath>

namespace {
// a comes after b (with wraparound)
bool after(uint32_t a, uint32_t b) { return a != b && a - b < 0x80000000u; }
} // namespace

void PlayerInventory::reset(const Inventory& inventory, bool online) {
    confirmed_ = predicted_ = inventory;
    pending_.clear();
    nextSequence_ = 1;
    ack_ = revision_ = grants_ = 0;
    online_ = online;
    hasServerState_ = false;
    mispredictions_ = 0;
}

bool PlayerInventory::move(int from, int to) {
    if (online_ && (!hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions)) return false;
    if (!moveItem(predicted_, from, to)) return false;
    if (online_) pending_.push_back({.sequence = nextSequence_++, .from = (uint8_t)from, .to = (uint8_t)to});
    else confirmed_ = predicted_;
    return true;
}

bool PlayerInventory::chop(int tree) {
    if (!online_ || !hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions) return false;
    pending_.push_back({.sequence = nextSequence_++, .kind = InventoryAction::Kind::Chop, .tree = (uint16_t)tree});
    return true;
}

bool PlayerInventory::attack(uint8_t playerId) {
    if (!online_ || !hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions) return false;
    pending_.push_back({.sequence = nextSequence_++, .kind = InventoryAction::Kind::Attack, .target = playerId});
    return true;
}

bool PlayerInventory::vote(bool ready) {
    if (!online_ || !hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions) return false;
    pending_.push_back({.sequence = nextSequence_++, .kind = InventoryAction::Kind::Vote, .to = (uint8_t)ready});
    return true;
}

bool PlayerInventory::hitMonster(uint16_t id) {
    if (!online_ || !hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions) return false;
    pending_.push_back({.sequence = nextSequence_++, .kind = InventoryAction::Kind::HitMonster, .tree = id});
    return true;
}

bool PlayerInventory::debugDefense(uint8_t what) {
    if (!online_ || !hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions) return false;
    pending_.push_back({.sequence = nextSequence_++, .kind = InventoryAction::Kind::DebugDefense, .to = what});
    return true;
}

bool PlayerInventory::placeBed(float x, float z, float yaw) {
    if (!online_ || !hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions) return false;
    pending_.push_back({.sequence = nextSequence_++,
                        .kind = InventoryAction::Kind::PlaceBed,
                        .to = (uint8_t)(std::lround(std::remainder(yaw, 2.0f * kPi) / (2.0f * kPi) * 256.0f) & 0xFF),
                        .posX = (int16_t)std::lround(x * 10.0f),
                        .posZ = (int16_t)std::lround(z * 10.0f)});
    return true;
}

bool PlayerInventory::lieDown() {
    if (!online_ || !hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions) return false;
    pending_.push_back({.sequence = nextSequence_++, .kind = InventoryAction::Kind::LieDown});
    return true;
}

bool PlayerInventory::useObject(uint16_t object) {
    if (!online_ || !hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions) return false;
    pending_.push_back({.sequence = nextSequence_++, .kind = InventoryAction::Kind::UseObject, .tree = object});
    return true;
}

bool PlayerInventory::chooseFigure(uint8_t figure) {
    if (!online_ || !hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions) return false;
    pending_.push_back({.sequence = nextSequence_++, .kind = InventoryAction::Kind::ChooseFigure, .to = figure});
    return true;
}

bool PlayerInventory::moveNexus(float x, float z) {
    if (!online_ || !hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions) return false;
    pending_.push_back({.sequence = nextSequence_++,
                        .kind = InventoryAction::Kind::MoveNexus,
                        .posX = (int16_t)std::lround(x * 10.0f),
                        .posZ = (int16_t)std::lround(z * 10.0f)});
    return true;
}

bool PlayerInventory::pickBillet(int tree, int index) {
    if (!online_ || !hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions) return false;
    pending_.push_back({.sequence = nextSequence_++, .kind = InventoryAction::Kind::PickBillet, .tree = (uint16_t)tree,
                        .target = (uint8_t)index});
    return true;
}

bool PlayerInventory::pendingBillet(int tree, int index) const {
    for (const InventoryAction& a : pending_)
        if (a.kind == InventoryAction::Kind::PickBillet && a.tree == tree && a.target == index) return true;
    return false;
}

bool PlayerInventory::gather(uint16_t node, bool mine) {
    if (!online_ || !hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions) return false;
    pending_.push_back({.sequence = nextSequence_++,
                        .kind = mine ? InventoryAction::Kind::Mine : InventoryAction::Kind::Gather,
                        .tree = node});
    return true;
}

bool PlayerInventory::craftRecipe(uint8_t index) {
    if (!online_ || !hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions) return false;
    pending_.push_back({.sequence = nextSequence_++, .kind = InventoryAction::Kind::Craft, .to = index});
    return true;
}

bool PlayerInventory::build(uint8_t kind, int i, int j, int dir) {
    if (!online_ || !hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions) return false;
    pending_.push_back({.sequence = nextSequence_++,
                        .kind = InventoryAction::Kind::Build,
                        .to = (uint8_t)(kind | (dir & 3) << 4),
                        .posX = (int16_t)i,
                        .posZ = (int16_t)j});
    return true;
}

bool PlayerInventory::removePiece(uint16_t id) {
    if (!online_ || !hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions) return false;
    pending_.push_back({.sequence = nextSequence_++, .kind = InventoryAction::Kind::RemovePiece, .tree = id});
    return true;
}

bool PlayerInventory::debugNpcs(bool paused) {
    if (!online_ || !hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions) return false;
    pending_.push_back({.sequence = nextSequence_++, .kind = InventoryAction::Kind::DebugNpcs, .to = (uint8_t)paused});
    return true;
}

bool PlayerInventory::debugTime(uint16_t fraction) {
    if (!online_ || !hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions) return false;
    pending_.push_back({.sequence = nextSequence_++, .kind = InventoryAction::Kind::DebugTime, .tree = fraction});
    return true;
}

bool PlayerInventory::debugMoon(uint8_t phase) {
    if (!online_ || !hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions) return false;
    pending_.push_back({.sequence = nextSequence_++, .kind = InventoryAction::Kind::DebugMoon, .to = phase});
    return true;
}

bool PlayerInventory::debugClouds(uint8_t clouds) {
    if (!online_ || !hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions) return false;
    pending_.push_back({.sequence = nextSequence_++, .kind = InventoryAction::Kind::DebugClouds, .to = clouds});
    return true;
}

bool PlayerInventory::debugCirrus(uint8_t cirrus) {
    if (!online_ || !hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions) return false;
    pending_.push_back({.sequence = nextSequence_++, .kind = InventoryAction::Kind::DebugCirrus, .to = cirrus});
    return true;
}

bool PlayerInventory::debugWind(uint8_t wind) {
    if (!online_ || !hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions) return false;
    pending_.push_back({.sequence = nextSequence_++, .kind = InventoryAction::Kind::DebugWind, .to = wind});
    return true;
}

bool PlayerInventory::debugClockStop(bool stopped) {
    if (!online_ || !hasServerState_ || pending_.size() >= (size_t)kMaxInventoryActions) return false;
    pending_.push_back({.sequence = nextSequence_++, .kind = InventoryAction::Kind::DebugClockStop, .to = (uint8_t)stopped});
    return true;
}

int PlayerInventory::grant(ItemId item, int count) {
    if (online_) return 0; // online the server distributes
    const int added = addItem(predicted_, item, count);
    confirmed_ = predicted_;
    return added;
}

int PlayerInventory::pendingChops(int tree) const {
    int n = 0;
    for (const InventoryAction& a : pending_) n += a.kind == InventoryAction::Kind::Chop && a.tree == tree;
    return n;
}

void PlayerInventory::onServerInventory(const InventoryMsg& msg) {
    if (!online_) return;
    const bool first = !hasServerState_;
    if (!first) {
        // swapped or duplicate packets
        if (after(ack_, msg.ackAction)) return;
        if (ack_ == msg.ackAction && !after(msg.revision, revision_) && msg.revision != revision_) return;
    }
    const bool granted = msg.grants != grants_; // e.g. wood received: the client does not predict that
    ack_ = msg.ackAction;
    revision_ = msg.revision;
    grants_ = msg.grants;
    hasServerState_ = true;

    while (!pending_.empty() && !after(pending_.front().sequence, ack_)) pending_.pop_front();

    // Re-apply the open actions from the server state
    Inventory state = msg.inventory;
    for (const InventoryAction& a : pending_)
        if (a.kind == InventoryAction::Kind::Move) moveItem(state, a.from, a.to);
    if (!first && !granted && state != predicted_) ++mispredictions_;
    confirmed_ = msg.inventory;
    predicted_ = state;
}
