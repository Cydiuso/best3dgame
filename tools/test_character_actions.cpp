#include "game/Bindings.h"
#include "net/Protocol.h"
#include "platform/Input.h"
#include "rules/PlayStyle.h"

#include <cstdio>
#include <cstdlib>

namespace {
void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}
} // namespace

int main() {
    CharacterStyle style;
    for (int i = 0; i <= 16; ++i)
        parseCharacterLine({"action", std::to_string(i), std::string(1, char('a' + i))}, style);
    check(style.actions.size() == 16, "Character action count");
    Input input;
    input.setCaptured(true);
    Bindings keys(input);
    keys.setActions(style.actions);
    for (int key : {'A', 'I', 'P'}) input.onKey(key, true);
    uint16_t mask = 0;
    for (size_t i = 0; i < style.actions.size(); ++i)
        if (keys.actionHeld(i)) mask |= (uint16_t)(1u << i);
    check(mask == 0x8101, "Lower and upper action bindings");

    InputMsg msg;
    msg.commands.push_back({.sequence = 1, .buttons = kButtonForward, .actions = mask});
    msg.commands.push_back({.sequence = 2, .actions = 0});
    const auto commands = decodeClientMessage(encode(ClientMessage{msg}));
    check(commands && std::holds_alternative<InputMsg>(*commands), "Input packet");
    const auto& steps = std::get<InputMsg>(*commands).commands;
    check(steps.size() == 2 && steps[0].buttons == kButtonForward && steps[0].actions == mask &&
              steps[1].sequence == 2 && steps[1].actions == 0, "Held and released actions");

    SnapshotMsg snapshot;
    snapshot.players.resize(2);
    PlayerState& state = snapshot.players[0].state;
    state.actionsHeld = mask;
    state.onGround = true;
    state.lying = true;
    state.memory[0] = -3;
    state.memory[kCharacterMemory - 1] = 17;
    snapshot.players[1].id = 7;
    const auto reply = decodeServerMessage(encode(ServerMessage{snapshot}));
    check(reply && std::holds_alternative<SnapshotMsg>(*reply), "Snapshot packet");
    const auto& players = std::get<SnapshotMsg>(*reply).players;
    check(players.size() == 2 && players[1].id == 7 && players[1].state.actionsHeld == 0, "Snapshot alignment");
    const PlayerState& copy = players[0].state;
    check(copy.actionsHeld == mask && copy.onGround && copy.lying, "Snapshot actions and flags");
    for (int i = 0; i < kCharacterMemory; ++i)
        check(copy.memory[i] == state.memory[i], "Character memory");
    std::puts("Character actions OK");
}
