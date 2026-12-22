// Buttons of a screen rune chosen by keys (ui/Ui.h widgetBeside, node "Buttons by keys") and what becomes of the values
// of a match when all of them arrive anew (net/Protocol.h ScreenMsg::full), and the loading screen of a title
#include "core/Text.h"
#include "game/ScreenGraph.h"
#include "net/Protocol.h"
#include "renderer/overlay/Overlay.h"
#include "ui/Ui.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace {
void check(bool ok, const char* message) {
    if (ok) return;
    std::fprintf(stderr, "FAILED: %s\n", message);
    std::exit(1);
}

void places() {
    // A row of three cards, below it a wide button, on the right a column of two small ones
    const std::array<WidgetPlace, 6> at{{{0, 0, 100, 80, 0}, {110, 0, 100, 80, 1}, {220, 0, 100, 80, 2},
                                         {0, 100, 320, 40, 3}, {340, 0, 60, 30, 4}, {340, 40, 60, 30, 5}}};
    check(widgetBeside(at, 0, 1, 0) == 1 && widgetBeside(at, 1, 1, 0) == 2 && widgetBeside(at, 2, -1, 0) == 1, "along the row");
    check(widgetBeside(at, 1, 0, 1) == 3 && widgetBeside(at, 3, 0, -1) == 1, "down to the wide one and up again");
    check(widgetBeside(at, 4, 0, 1) == 5 && widgetBeside(at, 5, 0, -1) == 4, "within the column");
    check(widgetBeside(at, 4, -1, 0) == 2, "from the column to the row");
    check(widgetBeside(at, 0, -1, 0) == -1 && widgetBeside(at, 0, 0, -1) == -1 && widgetBeside(at, 9, 1, 0) == -1, "nothing there");
}

void byKeys() {
    ScreenStyle style;
    std::istringstream input(R"(node 1 screen.frame 0 0
node 2 screen.button_keys 200 0
flow 1 "out" 2
node 3 screen.button 400 0
value 3 "name" "Left"
value 3 "x" -100
flow 2 "out" 3
node 4 screen.button 600 0
value 4 "name" "Right"
value 4 "x" 100
value 4 "confirm" 1
flow 3 "out" 4
)");
    std::string line, error;
    while (std::getline(input, line))
        if (!style.graph.parseLine(splitLine(line), error)) check(false, error.c_str());
    ScreenGraph screen;
    screen.load(style);
    Overlay overlay;
    auto draw = [&](int x = 0, float pointer = -1) {
        ScreenGraph::Frame frame;
        frame.width = 1280, frame.height = 720, frame.scale = 1;
        frame.arrowX = x;
        frame.pointerX = frame.pointerY = pointer;
        screen.draw(frame, overlay);
        return screen.takePresses();
    };
    draw();
    draw();
    check(screen.buttonsByKeys(), "asked for");
    check(screen.requestConfirm(), "Enter has the default button");
    auto pressed = draw();
    check(pressed.size() == 1 && pressed[0].button == 1, "the default button takes Enter");
    draw(1); // shows the first one
    draw();
    screen.requestConfirm();
    pressed = draw();
    check(pressed.size() == 1 && pressed[0].button == 0, "the chosen button takes Enter");
    draw(1);
    screen.requestConfirm();
    pressed = draw();
    check(pressed.size() == 1 && pressed[0].button == 1, "one to the right");
    draw(-1);
    draw(0, 5); // the mouse takes over
    screen.requestConfirm();
    pressed = draw(0, 5);
    check(pressed.size() == 1 && pressed[0].button == 1, "back at the default button with the mouse");
}

// What the text "{score}" shows cannot be read from here: the graph itself presses a button while the value is 12
void values() {
    ScreenStyle style;
    std::istringstream input(R"(node 1 screen.frame 0 0
node 2 screen.value 0 100
value 2 "name" "score"
node 3 screen.send_button 300 0
value 3 "name" "Score"
flow 1 "out" 3
data 2 "value" 3 "number"
)");
    std::string line, error;
    while (std::getline(input, line))
        if (!style.graph.parseLine(splitLine(line), error)) check(false, error.c_str());
    ScreenGraph screen;
    screen.load(style);
    Overlay overlay;
    auto score = [&] {
        screen.draw({}, overlay);
        const auto presses = screen.takePresses();
        return presses.empty() ? -1 : (int)presses[0].number;
    };
    auto sent = [&](ScreenMsg msg) { // over the wire and back
        const auto back = decodeServerMessage(encode(msg));
        check(back && std::holds_alternative<ScreenMsg>(*back), "decoded");
        screen.setValues(std::get<ScreenMsg>(*back));
    };
    sent({.update = 1, .full = true, .values = {{"score", 12}}});
    check(score() == 12, "a value");
    sent({.update = 2, .values = {{"other", 3}}});
    check(score() == 12, "a change of another one leaves it");
    sent({.update = 3, .part = 1, .parts = 2, .full = true, .values = {{"other", 4}}});
    check(score() == 12, "half an update shows nothing");
    sent({.update = 3, .part = 0, .parts = 2, .full = true});
    check(score() == 0, "all values without it: it is gone");
}

// The loading screen gives up when others are joined with half of their content here
void loading() {
    ScreenStyle style;
    std::istringstream input(R"(node 1 screen.loading 0 0
node 2 flow.branch 200 0
node 3 compare.less 100 100
value 3 "b" 0.5
node 4 flow.branch 400 0
node 5 screen.leave 600 0
flow 1 "out" 2
data 1 "joining" 2 "condition"
flow 2 "true" 4
data 1 "share" 3 "a"
data 3 "result" 4 "condition"
flow 4 "false" 5
)");
    std::string line, error;
    while (std::getline(input, line))
        if (!style.graph.parseLine(splitLine(line), error)) check(false, error.c_str());
    ScreenGraph screen;
    check(!screen.hasLoading(), "none without a rune");
    screen.load(style);
    check(screen.hasLoading() && !screen.hasTitle(), "the event is found");
    Overlay overlay;
    Ui ui;
    auto leaves = [&](float share, bool joining) {
        screen.drawLoading({}, overlay, ui, share, joining);
        return screen.takeCommands().size() == 1;
    };
    check(!leaves(.7f, false) && !leaves(.2f, true) && leaves(.7f, true), "share and joining reach the rune");
}
} // namespace

int main() {
    places();
    byKeys();
    values();
    loading();
    std::puts("Buttons, values and loading screen of a screen rune OK");
}
