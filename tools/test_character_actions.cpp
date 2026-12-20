#include "game/Bindings.h"
#include "game/Player.h"
#include "world/World.h"
#include "game/ScreenGraph.h"
#include "renderer/overlay/Overlay.h"
#include "net/Protocol.h"
#include "platform/Input.h"
#include "rules/PlayStyle.h"

#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace {
void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

void shortTaps(const char* key, int code) {
    Input input;
    input.setCaptured(true);
    CharacterStyle style;
    parseCharacterLine({"action", "Select", key}, style);
    Bindings keys(input);
    keys.setActions(style.actions);
    WorldSettings settings;
    settings.empty = true;
    World world(42, settings);
    Player player;
    player.reset({}, true);
    player.setStyle(style);
    auto tap = [&] {
        input.onKey(code, true);
        input.onKey(code, false);
        input.beginFrame();
        player.update(input, keys, world, kTickDt * .2f);
        input.beginFrame();
    };
    tap();
    check(player.pendingCommands().empty(), "Tap fits between steps");
    player.update(input, keys, world, kTickDt * 2);
    const auto& commands = player.pendingCommands();
    check(commands.size() == 2 && commands[0].actions == 1 && commands[1].actions == 0, "Tap in one command only");
    tap();
    input.setCaptured(false);
    player.update(input, keys, world, kTickDt);
    check(commands.back().actions == 0, "Opening a menu discards pending taps");
    input.setCaptured(true);
    tap();
    player.reset({}, true);
    player.update(input, keys, world, kTickDt);
    check(commands.size() == 1 && commands.back().actions == 0, "Reset clears pending taps");
}

void hudConfirmation() {
    ScreenStyle style;
    std::istringstream input(R"(node 1 screen.frame 0 0
node 2 screen.button 300 0
value 2 "name" "Select"
value 2 "number" 3
value 2 "hit_only" 1
value 2 "confirm" 1
flow 1 "out" 2
node 3 screen.button 600 0
value 3 "name" "Other"
value 3 "number" 4
value 3 "confirm" 1
flow 2 "out" 3
)");
    std::string line, error;
    while (std::getline(input, line))
        if (!style.graph.parseLine(splitLine(line), error)) check(false, error.c_str());
    ScreenGraph screen;
    screen.load(style);
    Overlay overlay;
    check(!screen.requestConfirm(), "No HUD drawn yet");
    screen.draw({}, overlay);
    check(screen.takePresses().empty() && screen.requestConfirm(), "Visible HUD requests Enter");
    screen.draw({}, overlay);
    const auto presses = screen.takePresses();
    check(presses.size() == 1 && presses[0].number == 3, "Enter triggers the first default button");
    screen.draw({}, overlay);
    check(screen.takePresses().empty(), "Confirm only once");
    screen.clear();
    check(!screen.requestConfirm(), "Unload releases Enter");
}
} // namespace

int main() {
    hudConfirmation();
    shortTaps("tab", 9);
    shortTaps("f5", 0x74);
    check(inputCodeFromKey("f4") == 0, "Reserved debug shortcut");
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
