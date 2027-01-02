// Buttons of a screen rune chosen by keys (ui/Ui.h widgetBeside, node "Buttons by keys") and what becomes of the values
// of a match when all of them arrive anew (net/Protocol.h ScreenMsg::full), a list that scrolls, and the loading screen
// of a title
#include "core/Text.h"
#include "game/Bindings.h"
#include "game/ScreenFiles.h"
#include "game/ScreenGraph.h"
#include "net/Protocol.h"
#include "platform/Window.h"
#include "renderer/overlay/Overlay.h"
#include "ui/Ui.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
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
    // Two values with arrows at their ends, right below a row of buttons: over the gap of a value, not up into that row
    const std::array<WidgetPlace, 5> dock{{{60, 582, 180, 46, 0}, {248, 582, 180, 46, 1}, {60, 635, 46, 46, 2},
                                           {286, 635, 46, 46, 3}, {344, 635, 46, 46, 4}}};
    check(widgetBeside(dock, 2, 1, 0) == 3 && widgetBeside(dock, 3, 1, 0) == 4 && widgetBeside(dock, 4, -1, 0) == 3 &&
          widgetBeside(dock, 3, -1, 0) == 2 && widgetBeside(dock, 2, 0, -1) == 0, "the row goes first");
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

    // A button that keeps left and right for itself (a row with a value) is left by up, down and Tab only
    style.graph.parseLine(splitLine("value 3 \"steps\" 1"), error);
    ScreenGraph steps;
    steps.load(style);
    const auto walk = [&](int x, int tab = 0) {
        ScreenGraph::Frame frame;
        frame.width = 1280, frame.height = 720, frame.scale = 1;
        frame.arrowX = x, frame.tab = tab;
        steps.draw(frame, overlay);
        return steps.takePresses();
    };
    walk(0), walk(0);
    walk(1); // shows the first one
    walk(1);
    steps.requestConfirm();
    pressed = walk(0);
    check(pressed.size() == 1 && pressed[0].button == 0, "right stays on a row with a value");
    walk(0, 1);
    steps.requestConfirm();
    pressed = walk(0);
    check(pressed.size() == 1 && pressed[0].button == 1, "Tab leads on from it");

    // The pointer is a hand over a button, but not while a press that began beside it passes over
    const auto point = [&](float x, bool down, bool clicked) {
        ScreenGraph::Frame frame;
        frame.width = 1280, frame.height = 720, frame.scale = 1;
        frame.pointerX = x, frame.pointerY = 360;
        frame.primaryDown = down, frame.clicked = clicked;
        screen.draw(frame, overlay);
        screen.takePresses();
        return screen.pointsAtButton();
    };
    check(!point(5, false, false) && point(540, false, false), "a hand over the button only");
    check(point(540, true, true) && point(540, true, false), "still one while it is pressed");
    check(!point(5, false, false) && !point(5, true, true) && !point(540, true, false), "a press from the field passes over");
    check(point(540, false, false), "a hand again once the mouse button is up");

    // A page opened with a gamepad: its default button is chosen at once, the first direction moves on from there
    ScreenGraph page;
    page.load(style);
    const auto pad = [&](int x) {
        ScreenGraph::Frame frame;
        frame.width = 1280, frame.height = 720, frame.scale = 1;
        frame.arrowX = x, frame.padUsed = true;
        page.draw(frame, overlay);
        return page.takePresses();
    };
    page.requestConfirm(); // (the press that opened it)
    pad(0);
    check(pad(0).empty(), "the press that opened the page presses nothing on it");
    pad(-1);
    page.requestConfirm();
    pressed = pad(0);
    check(pressed.size() == 1 && pressed[0].button == 0, "one to the left of the default button");

    // A menu over it (no pointer, no gamepad for the HUD) takes nothing away, a mouse does until the gamepad is back
    const auto at = [&](float pointer, bool padUsed, int x = 0) {
        ScreenGraph::Frame frame;
        frame.width = 1280, frame.height = 720, frame.scale = 1;
        frame.pointerX = frame.pointerY = pointer;
        frame.arrowX = x, frame.padUsed = padUsed;
        page.draw(frame, overlay);
        return page.takePresses();
    };
    at(5, true);
    at(6, true); // (a table that shakes)
    at(-1, false);
    at(-1, false);
    at(5, true);
    page.requestConfirm();
    pressed = at(5, true);
    check(pressed.size() == 1 && pressed[0].button == 0, "the choice is still there after a menu");
    at(50, false);
    at(50, true);
    page.requestConfirm();
    pressed = at(50, true);
    check(pressed.size() == 1 && pressed[0].button == 1, "after the mouse the gamepad has the default button at once");

    // The very press that brings the gamepad back counts: a button as well as a direction
    const auto mouse = [&](float x) {
        ScreenGraph::Frame frame;
        frame.width = 1280, frame.height = 720, frame.scale = 1;
        frame.pointerX = x, frame.pointerY = 360;
        page.draw(frame, overlay);
        page.takePresses();
    };
    mouse(60);
    check(page.takesEnter(true), "a gamepad has something to press");
    page.requestConfirm(true);
    pressed = pad(0);
    check(pressed.size() == 1 && pressed[0].button == 1, "the first press takes the default button");
    mouse(540), mouse(60);
    page.requestConfirm(true);
    pressed = pad(0);
    check(pressed.size() == 1 && pressed[0].button == 0, "or the one the mouse pointed at last");
    mouse(740), mouse(60);
    pad(-1);
    page.requestConfirm(true);
    pressed = pad(0);
    check(pressed.size() == 1 && pressed[0].button == 0, "and the first direction already moves on");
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

    // As many lists as there may be, in packets that fit; one more is not sent
    ScreenMsg many{.update = 4, .full = true};
    for (int i = 0; i <= kMaxScreenLists; ++i) many.lists.push_back({.name = std::to_string(i), .entries = {(float)i, 2}});
    const auto read = decodeServerMessage(encode(many));
    check(read && std::get<ScreenMsg>(*read).lists.size() == (size_t)kMaxScreenLists && std::get<ScreenMsg>(*read).lists.back().name == std::to_string(kMaxScreenLists - 1),
          "the most lists");
}

// A click belongs to what stood there before it: the second button appears when the first is clicked, at its place
void appearing() {
    ScreenStyle style;
    std::istringstream input(R"(variable asked bool 0
node 1 screen.frame 0 0
node 2 flow.branch 200 0
node 3 variable.get 0 100 asked
data 3 "value" 2 "condition"
node 4 screen.button 400 200
value 4 "name" "Delete"
node 5 flow.branch 600 200
node 6 variable.set 800 200 asked
value 6 "value" 1
node 7 screen.button 1000 0
value 7 "name" "Sure"
flow 1 "out" 2
flow 2 "false" 4
flow 2 "true" 7
flow 4 "out" 5
data 4 "pressed" 5 "condition"
flow 5 "true" 6
flow 6 "out" 7
)");
    std::string line, error;
    while (std::getline(input, line))
        if (!style.graph.parseLine(splitLine(line), error)) check(false, error.c_str());
    ScreenGraph screen;
    screen.load(style);
    Overlay overlay;
    auto click = [&](bool down) {
        ScreenGraph::Frame frame;
        frame.width = 1280, frame.height = 720, frame.scale = 1;
        frame.pointerX = 640, frame.pointerY = 360;
        frame.clicked = down;
        screen.draw(frame, overlay);
        return screen.takePresses();
    };
    click(false);
    auto pressed = click(true);
    check(pressed.size() == 1 && pressed[0].button == 0, "one click is one button, not also the one it brings up");
    pressed = click(true);
    check(pressed.size() == 1 && pressed[0].button == 1, "the next click is for the new one");
}

// A list whose entries move up when one is clicked away: the next one lies there at once, but not for this click.
// And a control whose number follows the pointer, new in every picture, takes every click
void numbered() {
    auto loaded = [](const char* text) {
        ScreenStyle style;
        std::istringstream input(text);
        std::string line, error;
        while (std::getline(input, line))
            if (!style.graph.parseLine(splitLine(line), error)) check(false, error.c_str());
        return style;
    };
    ScreenGraph screen;
    Overlay overlay;
    auto click = [&](float x, bool down) {
        ScreenGraph::Frame frame;
        frame.width = 1280, frame.height = 720, frame.scale = 1;
        frame.pointerX = x, frame.pointerY = 410; // (the first entry: 50 below the middle)
        frame.clicked = down;
        screen.draw(frame, overlay);
        return screen.takePresses();
    };
    screen.load(loaded(R"(variable gone number 0
node 1 screen.frame 0 0
node 2 flow.repeat 200 0
value 2 "count" 3
flow 1 "out" 2
node 3 variable.get 200 200 gone
node 4 math.formula 400 200 "(i - g)*50"
data 2 "index" 4 "i"
data 3 "value" 4 "g"
node 5 screen.button 600 0
value 5 "name" "Remove"
data 2 "index" 5 "number"
data 4 "result" 5 "y"
flow 2 "loop" 5
node 6 flow.branch 800 0
flow 5 "out" 6
data 5 "pressed" 6 "condition"
node 7 math.formula 800 200 "g + 1"
data 3 "value" 7 "g"
node 8 variable.set 1000 0 gone
data 7 "result" 8 "value"
flow 6 "true" 8
)"));
    click(640, false);
    auto pressed = click(640, true);
    check(pressed.size() == 1 && pressed[0].number == 1, "one click removes one entry");
    pressed = click(640, true);
    check(pressed.size() == 1 && pressed[0].number == 2, "the next click the one that moved up");

    screen.load(loaded(R"(node 1 screen.frame 0 0
node 2 screen.pointer_position 0 200
node 3 screen.button 300 0
value 3 "name" "Board"
value 3 "width" 1000
value 3 "height" 400
data 2 "x" 3 "number"
flow 1 "out" 3
)"));
    click(600, false);
    pressed = click(640, true);
    check(pressed.size() == 1 && pressed[0].number == 640, "a click while the pointer moves over a board");

    ScreenGraph::Frame frame; // (as a menu that was closed for a while: what lay there then does not count)
    frame.width = 1280, frame.height = 720, frame.scale = 1;
    frame.pointerX = 640, frame.pointerY = 410;
    auto at = [&](uint32_t picture) {
        frame.picture = picture;
        frame.clicked = true;
        screen.draw(frame, overlay);
        return screen.takePresses().size();
    };
    at(5);
    check(at(6) == 1 && at(9) == 0 && at(10) == 1, "a picture that comes back does not take the click that brought it");
}

// A button that comes or goes before the chosen one does not move the choice (here the first one is there every other time)
void choiceStays() {
    ScreenStyle style;
    style.addScript("Choice", R"(--!screen
on("screen.frame", function(seconds, time)
    screen.button_keys()
    if time >= 1 and time < 2 then screen.button({ name = "More", x = -300 }) end
    for i = 1, 3 do screen.button({ name = "One", number = i, x = -100 + 100 * i }) end
end)
)");
    ScreenGraph screen;
    screen.load(style);
    Overlay overlay;
    const auto draw = [&](double time, int x = 0) {
        ScreenGraph::Frame frame;
        frame.width = 1280, frame.height = 720, frame.scale = 1;
        frame.time = (float)time, frame.arrowX = x;
        screen.draw(frame, overlay);
        return screen.takePresses();
    };
    const auto chosen = [&](double time) {
        draw(time);
        screen.requestConfirm();
        const auto pressed = draw(time);
        check(pressed.size() == 1, "the keys stand on a button");
        return pressed[0].number;
    };
    draw(0), draw(0);
    draw(0, 1), draw(0, 1); // the first press shows where they are, the second goes on
    check(chosen(0) == 2, "the middle one");
    check(chosen(1) == 2, "another button has come before it");
    check(chosen(2) == 2, "and has gone again");
    draw(2, 1);
    check(chosen(2) == 3, "the keys go on from there");
}

// A list of 50 buttons that scrolls, 200 high at the top left: clicks, the wheel, the keys, and what is cut off
void scrolling() {
    ScreenStyle style;
    std::istringstream input(R"(node 1 screen.frame 0 0
node 2 screen.button_keys 100 0
flow 1 "out" 2
node 3 screen.grid 200 0
value 3 "width" 300
value 3 "height" 200
value 3 "anchor" 7
value 3 "count" 50
value 3 "cell_height" 40
value 3 "gap" 0
value 3 "scroll" 1
flow 2 "out" 3
node 4 screen.button 400 0
value 4 "name" "Row"
value 4 "x" 0
value 4 "y" 0
value 4 "width" 250
value 4 "height" 40
value 4 "anchor" 7
data 3 "number" 4 "number"
flow 3 "inside" 4
node 5 screen.button 400 200
value 5 "name" "Below"
value 5 "x" 0
value 5 "y" 205
value 5 "width" 250
value 5 "height" 40
value 5 "anchor" 7
flow 3 "done" 5
)");
    std::string line, error;
    while (std::getline(input, line))
        if (!style.graph.parseLine(splitLine(line), error)) check(false, error.c_str());
    ScreenGraph screen;
    screen.load(style);
    Overlay overlay;
    ScreenGraph::Frame frame;
    frame.width = 1280, frame.height = 720, frame.scale = 1;
    frame.seconds = 0.1f;
    auto draw = [&](float x, float y, bool click = false, float wheel = 0) {
        overlay.clear();
        frame.pointerX = x, frame.pointerY = y, frame.clicked = click, frame.wheel = wheel;
        screen.draw(frame, overlay);
        const auto presses = screen.takePresses();
        return presses.empty() ? -1 : presses[0].button * 1000 + (int)presses[0].number;
    };
    draw(100, 60);
    check(draw(100, 60, true) == 2, "the second row");
    check(draw(100, 215, true) == 1000, "below the list its rows are cut off: the button there takes the click");
    draw(100, 60, false, -10); // (a row per notch)
    for (int i = 0; i < 20; ++i) draw(100, 60);
    check(draw(100, 60, true) == 12, "ten rows on");
    const auto clips = overlay.clips();
    check(clips.size() == 2 && clips[0].on && clips[0].h == 208 && !clips[1].on, "one clip for the list");
    // The keys: from the row clicked last down to one far out of sight
    frame.arrowY = 1;
    draw(100, 60);
    for (int i = 0; i < 20; ++i) {
        frame.arrowY = 1;
        draw(100, 60);
        frame.arrowY = 0;
        for (int k = 0; k < 10; ++k) draw(100, 60);
    }
    screen.requestConfirm();
    check(draw(100, 60) == 32, "twenty rows further with the arrow keys");
    // Held: a step every third picture, faster than the list scrolls, through all rows to the button below and no further
    frame.seconds = 1 / 60.0f;
    frame.arrowHeld = true;
    for (int i = 0; i < 60; ++i) {
        frame.arrowY = 1;
        draw(100, 60);
        frame.arrowY = 0;
        draw(100, 60), draw(100, 60);
        if (i != 9) continue;
        screen.requestConfirm();
        check(draw(100, 60) == 42, "ten rows further while the arrow is held");
    }
    screen.requestConfirm();
    check(draw(100, 60) == 1000, "a held arrow stops at the last button");
    frame.arrowHeld = false, frame.arrowY = 1;
    draw(100, 60);
    frame.arrowY = 0;
    for (int k = 0; k < 90; ++k) draw(100, 60);
    screen.requestConfirm();
    check(draw(100, 60) != 1000, "pressed once more it goes round");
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

// Settings that would do nothing are not offered: the graph tells which parts of the built-in HUD its rune ever shows, and
// whether it scales itself to the window
void neededSettings() {
    const auto shows = [](const char* part) {
        ScreenStyle style;
        std::string error;
        check(style.graph.parseLine(splitLine("node 1 screen.frame 0 0"), error) &&
                  style.graph.parseLine(splitLine("node 2 screen.show_part 200 0"), error) &&
                  style.graph.parseLine(splitLine(std::string("value 2 \"part\" ") + part), error) &&
                  style.graph.parseLine(splitLine("flow 1 \"out\" 2"), error), error.c_str());
        check(parseScreenLine({"fits", "1"}, style), "the line of a screen that fits itself");
        ScreenGraph screen;
        check(!screen.fitsWindow() && !screen.mayShow(ScreenGraph::Map), "nothing without a rune");
        screen.load(style);
        check(screen.fitsWindow(), "it fits itself to the window");
        return std::pair(screen.mayShow(ScreenGraph::Map), screen.mayShow(ScreenGraph::Players));
    };
    check(shows("2") == std::pair(true, false), "only the map");
    check(shows("6") == std::pair(false, true), "only the players");
}

// A text sent without a field: what this computer keeps (place 0) goes to the rules as letters
void sending() {
    ScreenStyle style;
    std::istringstream input(R"(node 1 screen.frame 0 0
node 2 screen.send_text 200 0
value 2 "name" "Bring"
value 2 "number" 7
value 2 "text" "{save_letters Names 5}"
value 2 "number1" 0
value 2 "number2" 3
flow 1 "out" 2
)");
    std::string line, error;
    while (std::getline(input, line))
        if (!style.graph.parseLine(splitLine(line), error)) check(false, error.c_str());
    ScreenGraph screen;
    screen.load(style);
    Overlay overlay;
    ScreenGraph::Frame frame;
    frame.width = 1280, frame.height = 720, frame.scale = 1;
    frame.saveValue = [](int place, std::string_view name, int entry) {
        constexpr double kKept[] = {0, 0, 'O', 0xDF, 'e', 0, 'x'}; // (a letter beyond ASCII, then the end of the name)
        return place == 0 && name == "Names" && entry >= 1 && entry <= 7 ? kKept[entry - 1] : 0.0;
    };
    screen.draw(frame, overlay);
    const auto sent = screen.takeSubmission();
    check(sent.has_value() && sent->field == 0 && sent->number == 7 && sent->letters == "O\xDF" "e", "the kept name is sent, one byte per letter");
    check(!screen.takeSubmission(), "once per picture");
}

// What the screen remembers on this computer, its films: what the nodes ask of the game, and what the game does with it
void filesOfTheScreen() {
    ScreenStyle style;
    std::istringstream input(R"(node 1 screen.frame 0 0
node 2 screen.remember 200 0
value 2 "name" "Seen"
value 2 "entry" 3
value 2 "value" 41
node 3 screen.film 400 0
value 3 "film" "Ball"
value 3 "width" 480
value 3 "time" 0.25
node 4 screen.send_text 600 0
value 4 "name" "Bring"
value 4 "text" "{remembered_letters Name 2}"
value 4 "number1" 2
flow 1 "out" 2
flow 2 "out" 3
flow 3 "out" 4
)");
    std::string line, error;
    while (std::getline(input, line))
        if (!style.graph.parseLine(splitLine(line), error)) check(false, error.c_str());
    ScreenGraph screen;
    screen.load(style);
    Overlay overlay;
    ScreenGraph::Frame frame;
    frame.width = 1280, frame.height = 720, frame.scale = 2;
    double written = 0;
    frame.remember = [&](std::string_view name, int entry, double value) { written = name == "Seen" && entry == 3 ? value : -1; };
    frame.remembered = [](std::string_view name, int entry) { return name == "Name" && entry >= 2 && entry <= 3 ? 'a' + entry : 0.0; };
    frame.film = [](std::string_view film, double time, double rate) {
        return film == "Ball" && time == 0.25 && rate == 12 ? ScreenGraph::Frame::FilmPicture{480, 270, 0.5f, 0.5f} : ScreenGraph::Frame::FilmPicture{};
    };
    screen.draw(frame, overlay);
    check(written == 41, "a number is remembered under its name and entry");
    const auto sent = screen.takeSubmission();
    check(sent.has_value() && sent->letters == "cd", "remembered letters from their first entry on");
    const auto film = std::ranges::find_if(overlay.quads(), [](const OverlayQuad& q) { return q.u0 == 8.0f; });
    check(film != overlay.quads().end() && film->w == 960 && film->h == 540 && film->u1 == 8.5f, "the film keeps its shape");

    namespace fs = std::filesystem;
    const fs::path folder = fs::temp_directory_path() / "best3dgame_test_screen_files";
    fs::remove_all(folder);
#ifdef _WIN32
    _wputenv_s(L"LOCALAPPDATA", folder.c_str());
#else
    setenv("XDG_DATA_HOME", folder.c_str(), 1);
#endif
    {
        ScreenMemory one, two; // two games at once at this computer
        one.write("Test", "Seen", 1, 5);
        one.write("Test", "bad[name]", 1, 5);
        one.write("Test", "Seen", ScreenMemory::kMaxEntries + 1, 5);
        check(one.read("Test", "Seen", 1) == 5 && one.read("Test", "bad[name]", 1) == 0, "known at once; no name that breaks the file");
        check(two.read("Test", "Seen", 1) == 0, "not in the file yet");
        one.flush();
        two.write("Test", "Seen", 2, 1.5);
        two.flush();
        check(two.read("Test", "Seen", 1) == 5, "what the other one wrote is taken over");
        one.write("Other", "Seen", 1, 1); // (another project: its own file)
        one.write("Test", "Seen", 1, 0);
        check(one.read("Test", "Seen", 2) == 1.5, "both changes are in the file");
    }
    ScreenMemory later;
    check(later.read("Test", "Seen", 1) == 0 && later.read("Test", "Seen", 2) == 1.5 && later.read("Other", "Seen", 1) == 1,
          "written when the game ends, 0 is forgotten");

    // Two pictures of 8 x 8 pixels: a dark and a light one (they differ in the third byte from the end)
    std::vector<uint8_t> dark = {
        0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 0x4A, 0x46, 0x49, 0x46, 0x00, 0x01, 0x01, 0x00, 0x00, 0x01, 0x00, 0x01,
        0x00, 0x00, 0xFF, 0xDB, 0x00, 0x43, 0x00, 0x1B, 0x12, 0x14, 0x17, 0x14, 0x11, 0x1B, 0x17, 0x16, 0x17, 0x1E,
        0x1C, 0x1B, 0x20, 0x28, 0x42, 0x2B, 0x28, 0x25, 0x25, 0x28, 0x51, 0x3A, 0x3D, 0x30, 0x42, 0x60, 0x55, 0x65,
        0x64, 0x5F, 0x55, 0x5D, 0x5B, 0x6A, 0x78, 0x99, 0x81, 0x6A, 0x71, 0x90, 0x73, 0x5B, 0x5D, 0x85, 0xB5, 0x86,
        0x90, 0x9E, 0xA3, 0xAB, 0xAD, 0xAB, 0x67, 0x80, 0xBC, 0xC9, 0xBA, 0xA6, 0xC7, 0x99, 0xA8, 0xAB, 0xA4, 0xFF,
        0xC0, 0x00, 0x0B, 0x08, 0x00, 0x08, 0x00, 0x08, 0x01, 0x01, 0x11, 0x00, 0xFF, 0xC4, 0x00, 0x14, 0x00, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0xFF, 0xC4,
        0x00, 0x14, 0x10, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0xFF, 0xDA, 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x3F, 0x00, 0x15, 0xFF, 0xD9,
    };
    std::vector<uint8_t> bytes = dark;
    dark[dark.size() - 3] = 0x55;
    bytes.insert(bytes.end(), dark.begin(), dark.end());
    std::ofstream(folder / "Two.mjpg", std::ios::binary).write((const char*)bytes.data(), (std::streamsize)bytes.size());
    ScreenFilm two;
    ScreenFilm::Picture picture = two.at(folder / "Two.mjpg", 0, 10);
    check(picture.fresh && picture.width == 8 && picture.height == 8 && two.pixels().size() == 64, "the first picture");
    const uint32_t first = two.pixels()[0];
    check(!two.at(folder / "Two.mjpg", 0.05, 10).fresh, "the same one for a tenth of a second");
    check(two.at(folder / "Two.mjpg", 0.1, 10).fresh && two.pixels()[0] != first, "then the next");
    check(two.at(folder / "Two.mjpg", 0.2, 10).fresh && two.pixels()[0] == first, "and from the start again");
    check(two.at(folder / "None.mjpg", 0, 10).width == 0, "no such film");
    fs::remove_all(folder);
}

// A page that waits for the ground (node "Ground is loading"): what the game says of it, 1 while nothing loads
void groundOnItsWay() {
    ScreenStyle style;
    std::istringstream input(R"(node 1 screen.frame 0 0
node 2 screen.ground_loading 0 100
node 3 screen.text 300 0
value 3 "text" "{}"
flow 1 "out" 3
data 2 "share" 3 "number"
)");
    std::string error;
    for (std::string line; std::getline(input, line);)
        if (!style.graph.parseLine(splitLine(line), error)) check(false, error.c_str());
    ScreenGraph screen;
    screen.load(style);
    std::vector<Ui::WidgetInfo> labels;
    screen.setLabels(&labels);
    ScreenGraph::Frame frame;
    Overlay overlay;
    auto says = [&](const char* text) {
        labels.clear();
        screen.draw(frame, overlay);
        return labels.size() == 1 && labels[0].label == text;
    };
    frame.groundShare = 0.5f;
    check(says("1"), "nothing loads");
    frame.groundLoading = true;
    check(says("0.5") || says("0,5"), "half of it");
}

// Pictures of keys in a text (core/InputCode.h keyPicture)
void keyPictures() {
    const std::string cross = keyPicture(input::kPadA, input::PadBrand::PlayStation), a = keyPicture(input::kPadA);
    check(cross != a && keyWords("{" + cross + "} jump") == "{Cross} jump" && keyWords(a) == "Pad A", "logs read words");
    check(keyWords(keyPicture(anyInputCode("esc")) + keyPicture(anyInputCode("f2")) + keyPicture(anyInputCode("pad-start"))) == "EscF2Pad Start",
          "also of keys nobody can bind");
    check(keyPicture(input::kNone).empty() && !anyInputCode("nonsense") && keyWords("Gr\xC3\xBC\xC3\x9F") == "Gr\xC3\xBC\xC3\x9F", "other text stays");
    for (int code = 1; code < 0x200; ++code) // every one is drawn, at any size
        for (const float scale : {0.5f, 1.0f, 3.3f}) {
            if (!input::isPad((InputCode)code) && keyCapText((InputCode)code).empty() && code > 8) continue;
            for (int brand = 0; brand < (input::isPad((InputCode)code) ? input::kPadBrands : 1); ++brand) {
                const std::string picture = keyPicture((InputCode)code, (input::PadBrand)brand);
                const float width = Overlay::textWidth(picture, scale), line = Overlay::lineHeight(scale);
                check(width > line * 0.6f && width < line * 6, "a picture has a width of its own");
                check(!input::isPad((InputCode)code) || (!keyWords(picture).empty() && keyWords(picture) != "?" && keyWords(picture).size() < 24), "and words for the logs");
            }
        }
    check(Overlay::textWidth("Jump " + cross + " now") > Overlay::textWidth("Jump  now") + 10, "a text counts it");
    Overlay overlay;
    const float width = overlay.text(0, 0, cross, 0xFFAA0080, 1, false);
    check(overlay.quads().size() == 1 && overlay.quads()[0].color == 0xFFAA0080 && width == Overlay::textWidth(cross), "one quad in the color of the text");
    const float english = Overlay::textWidth(keyPicture(0x11));
    setLanguage("de");
    check(keyCapText(0x11) == "Strg" && Overlay::textWidth(keyPicture(0x11)) != english, "caps follow the language");
    setLanguage("en");

    // In a text of a screen rune: the key of a command, a certain one, and of two that of what the player uses
    ScreenStyle style;
    std::istringstream file(R"(node 1 screen.frame 0 0
node 2 screen.text 300 0
value 2 "text" "{key jump}: jump {button esc pad-b} back {button nothing}"
flow 1 "out" 2
)");
    std::string line, error;
    while (std::getline(file, line))
        if (!style.graph.parseLine(splitLine(line), error)) check(false, error.c_str());
    ScreenGraph screen;
    screen.load(style);
    std::vector<Ui::WidgetInfo> labels;
    screen.setLabels(&labels);
    Input input;
    Bindings keys(input);
    auto shown = [&] {
        ScreenGraph::Frame frame;
        frame.width = 1280, frame.height = 720, frame.scale = 1;
        frame.bindings = &keys;
        frame.padBrand = input.padBrand();
        labels.clear(), overlay.clear();
        screen.draw(frame, overlay);
        return labels.empty() ? std::string() : labels[0].label;
    };
    check(shown() == "Space: jump Esc back {button nothing}", "the keys of the keyboard");
    input.setPadBrand(input::PadBrand::PlayStation);
    input.onPadButton(input::kPadY, true);
    check(shown() == "Cross: jump Circle back {button nothing}", "the buttons of the gamepad in use");
    input.setPadBrand(input::PadBrand::Nintendo);
    check(shown() == "B: jump A back {button nothing}", "Nintendo has A and B the other way round");
    input.setPadBrand(input::PadBrand::Generic);
    check(shown() == "Lower button: jump Right button back {button nothing}", "an unknown one is named by its places");
    input.choosePadPictures(1 + (int)input::PadBrand::Xbox);
    check(shown() == "Pad A: jump Pad B back {button nothing}", "the player has the last word");
}

// Another window in front, and the cursor of the system (platform/Window.h; no window is shown)
void anotherWindow() {
    Window window;
    window.setHidden(true);
    window.create("test", 320, 200);
    window.setMousePointer(true);
    window.setMouseCaptured(true);
    window.setPointerHidden(true);
    check(!window.pointerShown() && !window.captureWaits(), "hidden while playing");
    window.input().onKey('W', true);
    window.pretendFocus(false);
    check(!window.input().isMouseCaptured() && window.captureWaits() && !window.input().isKeyHeld('W'), "the focus takes mouse and keys away");
    check(!window.pointerShown(), "over the picture there is still no cursor");
    window.setMouseCaptured(true);
    check(!window.input().isMouseCaptured(), "nobody catches the mouse from behind");
    window.pretendFocus(true);
    window.setMousePointer(false);
    window.setMousePointer(true);
    window.setMouseCaptured(true);
    check(window.input().isMouseCaptured() && !window.pointerShown(), "back: caught again, the cursor stays hidden");
    window.setMouseCaptured(false);
    check(window.pointerShown() && !window.captureWaits(), "let go on purpose: it is seen, nothing waits");
    window.destroy();

    ScreenStyle style;
    std::istringstream file("node 1 screen.frame 0 0\nnode 2 screen.no_pause 300 0\nflow 1 \"out\" 2\n");
    std::string line, error;
    while (std::getline(file, line))
        if (!style.graph.parseLine(splitLine(line), error)) check(false, error.c_str());
    ScreenGraph screen;
    screen.load(style);
    Overlay overlay;
    check(!screen.goesOn(), "only once it was drawn");
    screen.draw({}, overlay);
    check(screen.goesOn(), "a screen that wants no menu");
    screen.clear();
    check(!screen.goesOn(), "gone with the screen");
}
} // namespace

int main() {
    keyPictures();
    groundOnItsWay();
    anotherWindow();
    places();
    byKeys();
    values();
    appearing();
    numbered();
    choiceStays();
    scrolling();
    loading();
    neededSettings();
    sending();
    filesOfTheScreen();
    std::puts("Buttons, values and loading screen of a screen rune OK");
}
