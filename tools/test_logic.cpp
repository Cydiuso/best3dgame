// The rune language itself (logic/LogicProgram.h) without a game: custom events that take values and give some back,
// how their nodes follow the text of the event, and what is said when a rule never ends or nests too deeply. And the
// areas a screen rune draws in (logic/ScreenLayout.h): their places, lists that scroll by wheel, bar and keys
#include "core/Text.h"
#include "logic/LogicProgram.h"
#include "logic/Project.h"
#include "logic/ScreenLayout.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace {
void check(bool ok, const std::string& message) {
    if (ok) return;
    std::fprintf(stderr, "FAILED: %s\n", message.c_str());
    std::exit(1);
}

LogicGraph graphOf(const std::string& text) {
    LogicGraph         graph;
    std::istringstream input(text);
    std::string        line, error;
    while (std::getline(input, line))
        if (!line.empty() && !graph.parseLine(splitLine(line), error)) check(false, line + ": " + error);
    return graph;
}

struct NoHost : LogicHost {
    void logicCall(LogicFn, const double*, double*, std::span<const std::string>) override {}
};

struct Run {
    std::vector<LogicError> errors;
    LogicVm                 vm;
    explicit Run(const LogicGraph& graph, const LogicContext& context = {}) {
        vm.load(compileLogic(graph, context, errors));
        NoHost host;
        if (errors.empty()) vm.run(LogicEvent::MatchStart, {}, host);
    }
    double value(const char* name) const {
        const LogicProgram::Variable* v = vm.program().variable(name);
        check(v != nullptr, name);
        return vm.value(*v);
    }
    std::string error() const { return errors.empty() ? std::string() : plainText(errors[0].text); }
};

// "Add" takes two numbers and a place, gives back their sum and the place; triggered twice, the second time with what
// the first gave back
const char* const kSum = R"(variable total number 0
variable far number 0
node 1 event.match_start 0 0
node 2 flow.trigger 200 0 "a, b, at: place -> sum, there: place"
value 2 "name" "Add"
value 2 "a" 3
value 2 "b" 4
node 3 place.from_xz 0 200
value 3 "x" 10
value 3 "z" 20
data 3 "place" 2 "at"
node 4 flow.trigger 400 0 "a, b, at: place -> sum, there: place"
value 4 "name" "Add"
value 4 "b" 100
data 2 "sum" 4 "a"
data 2 "there" 4 "at"
node 5 variable.set 600 0 total
data 4 "sum" 5 "value"
node 6 place.x 600 200
data 4 "there" 6 "place"
node 7 variable.set 800 0 far
data 6 "x" 7 "value"
flow 1 "out" 2
flow 2 "out" 4
flow 4 "out" 5
flow 5 "out" 7
node 10 event.custom 0 400 "a, b, at: place -> sum, there: place"
value 10 "name" "Add"
node 11 math.add 200 500
data 10 "a" 11 "a"
data 10 "b" 11 "b"
node 12 flow.give_back 400 400 "a, b, at: place -> sum, there: place"
value 12 "name" "Add"
data 11 "result" 12 "sum"
data 10 "at" 12 "there"
flow 10 "out" 12
)";

void values() {
    const LogicGraph graph = graphOf(kSum);
    const Run        run(graph);
    check(run.errors.empty(), run.error());
    check(run.value("total") == 107 && run.value("far") == 10, "values in and out, a place too");
    std::string text;
    graph.appendText(text);
    const Run again(graphOf(text));
    check(again.errors.empty() && again.value("total") == 107, "the same from its own file");
}

void withoutGivingBack() {
    LogicGraph graph = graphOf(kSum);
    graph.disconnectOutput(10, 0, true);
    const Run run(graph);
    check(run.errors.empty() && run.value("total") == 0, "nothing given back: 0, not what was there before");
}

void olderNames() {
    const LogicGraph graph = graphOf("node 1 enemy.place_village 0 0\nnode 2 screen.aim 0 0\nnode 3 flow.branch 0 0\n"
                                     "data 2 tree 3 condition\n");
    check(graph.nodes[0].type == "enemy.place_spawn" && graph.nodes[0].values[1].number == 1, "the huts are an input now");
    check(graph.links.size() == 1, "a plant in reach was a tree");
}

void parse() {
    const EventValues v = parseEventValues(" x , who:player,big one: bool->hits");
    check(v.error.empty() && v.in.size() == 3 && v.out.size() == 1 && std::string_view(v.in[2].key) == "big one" &&
              v.in[1].type == PinType::Player && v.in[2].type == PinType::Bool && v.out[0].type == PinType::Number,
          "names and kinds");
    check(parseEventValues("").error.empty() && parseEventValues("-> hits").out.size() == 1, "only one side");
    for (const char* wrong : {"x, x", "x: colour", "x,, y", "name", "x -> y -> z", ","})
        check(!parseEventValues(wrong).error.empty(), wrong);
}

void mistakes() {
    LogicGraph graph = graphOf(kSum);
    graph.setPinText(*graph.find(10), "a -> sum");
    check(Run(graph).error().find("other values") != std::string::npos, "a trigger with other values than its event");
    graph = graphOf(kSum);
    graph.find(2)->values[0].text = "Ad";
    check(Run(graph).error().find("no custom event \"Ad\"") != std::string::npos, "an unknown event");
    graph = graphOf(kSum);
    const uint32_t trigger = graph.add("flow.trigger", 0, 0, graph.find(10)->param);
    graph.find(trigger)->values[0].text = "Add";
    check(graph.connect({.from = 12, .to = trigger, .exec = true}).empty(), "connect");
    check(Run(graph).error().find("triggers itself") != std::string::npos, "an event with values that triggers itself");
    check(!graph.connect({.from = 11, .to = 2, .toPin = 0}).empty(), "the name of the event is no pin to connect");
}

// The text of the event changes: what still exists keeps its link and its value, also at the triggers of other runes
void follow() {
    Project project;
    Rune    rules, part;
    rules.path = "Rules";
    rules.uses = {"Part"};
    part.path = "Part";
    LogicGraph whole = graphOf(kSum);
    part.graph = whole;
    rules.graph = whole;
    for (uint32_t id : {1u, 2u, 3u, 4u, 5u, 6u, 7u}) part.graph.remove(id);
    for (uint32_t id : {10u, 11u, 12u}) rules.graph.remove(id);
    project.runes = {rules, part};
    LogicGraph& event = project.runes[1].graph;
    event.setPinText(*event.find(10), "at: place, extra, b, a -> there: place, sum");
    project.refreshParts();
    const LogicGraph& trigger = project.runes[0].graph;
    check(trigger.find(2)->param == event.find(10)->param && event.find(12)->param == event.find(10)->param, "the nodes follow");
    std::vector<LogicError> errors;
    LogicVm                 vm;
    vm.load(compileLogic(project.graphOf(project.runes[0]), {}, errors));
    check(errors.empty(), errors.empty() ? "" : plainText(errors[0].text));
    NoHost host;
    vm.run(LogicEvent::MatchStart, {}, host);
    check(vm.value(*vm.program().variable("total")) == 107, "links and values stayed at their pins");
}

// The whole uses two parts: the event stands in one, the other triggers it. And a rune that is run triggers an event of
// the one that runs it
void siblings() {
    for (const bool run : {false, true}) {
        Project project;
        Rune    whole, asks, has;
        whole.path = "Whole", asks.path = "Asks", has.path = "Has";
        asks.graph = has.graph = graphOf(kSum);
        for (uint32_t id : {1u, 2u, 3u, 4u, 5u, 6u, 7u}) has.graph.remove(id);
        for (uint32_t id : {10u, 11u, 12u}) asks.graph.remove(id);
        whole.uses = {"Has"};
        if (run) {
            whole.graph = graphOf("node 1 event.match_start 0 0\nnode 2 flow.run_rune 0 0 Asks\nflow 1 out 2\n");
            asks.graph.disconnectOutput(1, 0, true);
            const uint32_t entry = asks.graph.add("event.run", 0, 0);
            check(entry && asks.graph.connect({.from = entry, .to = 2, .exec = true}).empty(), "connect the entry");
        } else whole.uses.push_back("Asks");
        project.runes = {asks, has, whole};
        LogicGraph& event = project.runes[1].graph;
        event.setPinText(*event.find(10), "b, at: place, more, a -> there: place, sum");
        project.refreshParts();
        std::vector<LogicError> errors;
        LogicVm                 vm;
        vm.load(compileLogic(project.graphOf(project.runes[2]), {}, errors));
        check(errors.empty(), errors.empty() ? "" : plainText(errors[0].text));
        NoHost host;
        vm.run(LogicEvent::MatchStart, {}, host);
        const LogicProgram::Variable* total = nullptr;
        for (const LogicProgram::Variable& v : vm.program().variables)
            if (v.name.ends_with("total")) total = &v;
        check(total && vm.value(*total) == 107, run ? "a rune that is run follows the event of its caller" : "parts of one rune follow each other");
    }
}

// An event may not come back to itself over the exit of a rune either - but may well use a rune whose exit triggers it
// somewhere else
void overExits() {
    Project project;
    Rune    whole, block;
    whole.path = "Whole", block.path = "Block";
    auto compiled = [&](const char* event, const char* blockGraph) {
        block.graph = graphOf(blockGraph);
        whole.graph = LogicGraph();
        project.runes = {block, whole};
        project.refreshParts();
        LogicGraph&        graph = project.runes[1].graph;
        std::istringstream input(event);
        std::string        line, error;
        while (std::getline(input, line))
            if (!graph.parseLine(splitLine(line), error)) check(false, line + ": " + error);
        project.refreshParts();
        std::vector<LogicError> errors;
        compileLogic(project.graphOf(project.runes[1]), {}, errors);
        return errors.empty() ? std::string() : plainText(errors[0].text);
    };
    // The block runs the event, the event the exit of the block, and there the event is triggered again
    std::string said = compiled(R"(node 1 event.match_start 0 0
node 2 flow.run_rune 0 0 Block
node 3 flow.trigger 0 0 "a"
value 3 "name" "Step"
flow 1 "out" 2
flow 2 "exit:Done" 3
)", R"(node 1 event.run 0 0
node 2 flow.trigger 0 0 "a"
value 2 "name" "Step"
flow 1 "out" 2
node 3 event.custom 0 0 "a"
value 3 "name" "Step"
node 4 flow.run_exit 0 0
value 4 "name" "Done"
flow 3 "out" 4
)");
    check(said.find("triggers itself") != std::string::npos, "back over an exit: " + said);
    // A block with an exit (a button) that triggers the event in one place and is used by the event in another
    said = compiled(R"(node 1 event.match_start 0 0
node 2 flow.run_rune 0 0 Block
node 3 flow.trigger 0 0 "a"
value 3 "name" "Step"
flow 1 "out" 2
flow 2 "exit:Done" 3
node 4 event.custom 0 0 "a"
value 4 "name" "Step"
node 5 flow.run_rune 0 0 Block
flow 4 "out" 5
)", R"(node 1 event.run 0 0
node 2 flow.run_exit 0 0
value 2 "name" "Done"
flow 1 "out" 2
)");
    check(said.empty(), "the same block used in the event is no way back: " + said);
}

void limits() {
    Run endless(graphOf(R"(node 1 event.match_start 0 0
node 2 flow.trigger 0 0
value 2 "name" "Around"
flow 1 "out" 2
node 3 event.custom 0 0
value 3 "name" "Around"
node 4 flow.repeat 0 0
value 4 "count" 1000000
flow 3 "out" 4
)"));
    std::string said = plainText(endless.vm.abortText());
    check(endless.vm.stats().aborted == 1 && said.find("endless loop") != std::string::npos &&
              said.find("\"Around\"") != std::string::npos && said.find("New match begins") != std::string::npos, "endless: " + said);
    Run deep(graphOf(R"(node 1 event.custom 0 0
value 1 "name" "Down"
node 2 flow.trigger 0 0
value 2 "name" "Down"
flow 1 "out" 2
node 3 event.match_start 0 0
flow 3 "out" 2
)"));
    said = plainText(deep.vm.abortText());
    check(deep.vm.stats().aborted == 1 && said.find("... > \"Down\"") != std::string::npos, "too deep: " + said);

    // A long row of sequences (one picture drawn after the other) does not nest
    std::string row = "variable n number 0\nnode 1 event.match_start 0 0\n";
    for (int i = 0; i < 300; ++i) {
        const int at = 2 + i * 2;
        row += "node " + std::to_string(at) + " flow.sequence 0 0\nnode " + std::to_string(at + 1) + " variable.change 0 0 n\n";
        row += "flow " + std::to_string(i ? at - 2 : 1) + (i ? " then2 " : " out ") + std::to_string(at) + "\n";
        row += "flow " + std::to_string(at) + " then1 " + std::to_string(at + 1) + "\n";
    }
    const Run flat(graphOf(row));
    check(flat.errors.empty() && flat.vm.stats().aborted == 0 && flat.value("n") == 300, "300 sequences in a row");
}

// --- Areas of a screen rune (logic/ScreenLayout.h) ---
struct Picture : LogicHost { // draws nothing: notes where the boxes of a graph would stand
    ScreenLayout                 layout;
    ScreenLayout::Pointer        pointer;
    ScreenLayout::Widgets        widgets; // every box is one
    LogicVm                      vm;
    std::vector<LayoutBox>       boxes;
    std::vector<int>             cells; // the numbers of the boxes (input "opacity")
    std::optional<ScreenLayout::Bar> bar;
    float                        scale = 1;
    bool                         barred = false; // the pointer was on a bar over the last box

    explicit Picture(const std::string& graph) {
        std::vector<LogicError> errors;
        vm.load(compileLogic(graphOf(graph), {}, errors, {}, NodeDomain::Screen));
        check(errors.empty(), errors.empty() ? "" : plainText(errors[0].text));
    }
    void draw(bool goesOn = true) {
        boxes.clear(), cells.clear(), bar.reset();
        widgets.count = 0;
        layout.begin({.width = 1000 * scale, .height = 800 * scale, .scale = scale}, pointer, goesOn);
        vm.run(LogicEvent::ScreenFrame, {}, *this);
        pointer.wheel = 0, pointer.clicked = false;
    }
    void logicFlowBegins() override { layout.restart(); }
    void logicCall(LogicFn fn, const double* in, double* out, std::span<const std::string>) override {
        const LayoutArea& a = layout.area();
        switch (fn) {
        case LogicFn::ScreenArea:
        case LogicFn::ScreenStrip:
        case LogicFn::ScreenGrid: layout.open(fn, in, out, vm.callPlace(), widgets); break;
        case LogicFn::ScreenLayoutNext:
            out[0] = layout.next(widgets);
            if (auto b = layout.takeBar()) bar = b;
            break;
        case LogicFn::ScreenAreaSize: out[0] = a.width / a.scale, out[1] = a.height / a.scale; break;
        case LogicFn::ScreenBox:
            boxes.push_back(a.place(in[4], (float)in[0], (float)in[1], (float)in[2] * a.scale, (float)in[3] * a.scale));
            cells.push_back((int)in[6]);
            barred = a.barred;
            ++widgets.count;
            break;
        default: break;
        }
    }
};

bool at(const LayoutBox& b, float x, float y, float w, float h) {
    return std::abs(b.x - x) < 0.01f && std::abs(b.y - y) < 0.01f && std::abs(b.w - w) < 0.01f && std::abs(b.h - h) < 0.01f;
}

const std::string kBox = R"(
node 9 screen.box 900 0
value 9 "x" 0
value 9 "y" 0
value 9 "width" 10
value 9 "height" 10
)";

void areas() {
    // A frame of 500 x 400 in the middle, twice as large, 10 free inside; in it an event draws a box as large as the inside
    Picture card(R"(node 1 screen.frame 0 0
node 2 screen.area 200 0
value 2 "width" 500
value 2 "height" 400
value 2 "scale" 2
value 2 "fit" 1
value 2 "padding" 10
flow 1 "out" 2
node 3 flow.trigger 400 0
value 3 "name" "Fill"
flow 2 "inside" 3
node 4 event.custom 0 400
value 4 "name" "Fill"
node 5 screen.box 200 400
value 5 "x" 0
value 5 "y" 0
flow 4 "out" 5
node 6 screen.area_size 0 600
data 6 "width" 5 "width"
data 6 "height" 5 "height"
node 7 screen.box 600 0
value 7 "x" 5
value 7 "y" 5
value 7 "width" 10
value 7 "height" 10
flow 2 "done" 7
)");
    card.draw();
    check(card.boxes.size() == 2 && at(card.boxes[0], 20, 20, 960, 760), "the inside of an area, twice as large");
    check(at(card.boxes[1], 5, 5, 10, 10), "after it the screen again");
    card.scale = 0.5f; // (the same in a small window)
    card.draw();
    check(at(card.boxes[0], 10, 10, 480, 380), "at half the scale");

    // A head and a column at the right, then a box in what is left
    Picture strips(kBox + R"(node 1 screen.frame 0 0
node 2 screen.strip 200 0
value 2 "side" 8
value 2 "size" 100
value 2 "gap" 20
node 3 screen.strip 400 0
value 3 "side" 6
value 3 "size" 200
node 4 screen.box 300 200
value 4 "x" 0
value 4 "y" 0
value 4 "width" 10
value 4 "height" 10
value 4 "anchor" 3
flow 1 "out" 2
flow 2 "done" 3
flow 3 "inside" 4
flow 3 "done" 9
)");
    strips.draw();
    check(at(strips.boxes[0], 990, 790, 10, 10) && at(strips.boxes[1], 0, 120, 10, 10), "strips leave the rest");
}

std::string grid(const std::string& values) {
    return kBox + "node 1 screen.frame 0 0\nnode 2 screen.grid 200 0\n" + values +
           "flow 1 \"out\" 2\nflow 2 \"inside\" 9\n" + "data 2 \"number\" 9 \"opacity\"\n";
}

void grids() {
    Picture row(grid("value 2 \"count\" 7\nvalue 2 \"columns\" 4\nvalue 2 \"cell_width\" 100\nvalue 2 \"cell_height\" 50\n"
                     "value 2 \"gap\" 10\nvalue 2 \"align\" 5\n"));
    row.draw();
    check(row.boxes.size() == 7 && row.boxes[0].x == 285 && row.boxes[4].x == 340, "each row stands in the middle by itself");
    check(row.boxes[0].y == 345 && row.boxes[4].y == 405, "and all of them");
    Picture fits(grid("value 2 \"count\" 30\nvalue 2 \"columns\" 0\nvalue 2 \"cell_width\" 100\nvalue 2 \"cell_height\" 50\nvalue 2 \"gap\" 0\n"));
    fits.draw();
    check(fits.boxes[9].x == 900 && fits.boxes[10].x == 0, "as many columns as fit");
    Picture shares(grid("value 2 \"count\" 4\nvalue 2 \"columns\" 2\nvalue 2 \"gap\" 20\n"));
    shares.draw();
    check(shares.boxes[3].x == 510 && shares.boxes[3].y == 410, "cells share the area");
    Picture none(grid("value 2 \"count\" 0\nvalue 2 \"scroll\" 1\n"));
    none.draw();
    check(none.boxes.empty() && !none.bar, "nothing in it");
}

void lists() {
    // 100 rows of 50 in 800: 16 in sight
    Picture list(grid("value 2 \"count\" 100\nvalue 2 \"cell_height\" 40\nvalue 2 \"gap\" 10\nvalue 2 \"scroll\" 1\n"));
    list.pointer = {.x = 500, .y = 400, .seconds = 0.2f};
    list.draw();
    check(list.cells.front() == 1 && list.cells.back() <= 19 && list.bar && list.bar->thumb.y == 0, "only what is in sight");
    list.pointer.wheel = -3;
    for (int i = 0; i < 20; ++i) list.draw();
    check(list.cells.front() == 3 && list.boxes[1].y == 0, "three notches: three rows");
    // The bar: taken in its middle and dragged to the end
    list.pointer.x = 997, list.pointer.y = list.bar->thumb.y + list.bar->thumb.h / 2;
    list.pointer.clicked = list.pointer.down = true;
    list.draw();
    check(list.boxes[1].y == 0, "taking the thumb moves nothing");
    list.pointer.y = 5000;
    list.draw();
    check(list.cells.back() == 100 && at(list.boxes.back(), 0, 760, 10, 10), "dragged to the last row");
    list.pointer.down = false;
    list.pointer.y = 0;
    list.draw();
    check(list.cells.back() == 100, "let go: it stays");
    // The keys: on the button of row 100, up to one out of sight
    list.widgets.focus = list.widgets.count - 1;
    list.widgets.byKeys = true;
    list.draw();
    for (int i = 0; i < 30; ++i) {
        --list.widgets.focus; // (Ui::end: to the widget above)
        for (int k = 0; k < 20; ++k) list.draw();
        check(list.cells[(size_t)list.widgets.focus] == 99 - i, "the focus goes from row to row");
        const LayoutBox& b = list.boxes[(size_t)list.widgets.focus];
        check(b.y >= -0.01f && b.y + 40 <= 800.01f, "and its row is in sight");
    }
    // Scrolled away with the wheel, the focus is on a row in sight
    list.widgets.byKeys = false;
    list.pointer = {.x = 500, .y = 400, .wheel = 100, .seconds = 0.2f};
    for (int i = 0; i < 40; ++i) list.draw();
    const int seen = list.cells[(size_t)list.widgets.focus];
    check(list.cells.front() == 1 && seen >= 1 && seen <= 16, "the focus does not stay out of sight");
    list.pointer.wheel = -100;
    for (int i = 0; i < 40; ++i) list.draw();
    list.draw(false);
    check(list.cells.front() == 1, "opened again it begins at the top");
    // Exactly as long as its box, but for a rounding error (a large interface): no bar and no room for one
    for (const float scale : {1.0f, 1.1f, 1.3f, 1.7333333f, 2.6f}) {
        Picture exact(grid("value 2 \"height\" 146\nvalue 2 \"count\" 5\nvalue 2 \"cell_height\" 26\nvalue 2 \"gap\" 4\nvalue 2 \"scroll\" 1\n"));
        exact.scale = scale;
        exact.draw();
        check(!exact.bar && exact.cells.size() == 5, "a list as long as its box does not scroll");
    }
    // Rows higher than the list, and a list one row high: the keys go from row to row, the wheel leaves no gap in them
    for (const int height : {100, 40, 30}) {
        Picture low(grid(std::format("value 2 \"height\" {}\nvalue 2 \"count\" 6\nvalue 2 \"cell_height\" {}\nvalue 2 \"gap\" 8\n"
                                     "value 2 \"scroll\" 1\n", height, height == 100 ? 160 : 40)));
        low.pointer = {.x = 500, .y = 400, .seconds = 0.02f};
        low.widgets = {.focus = 0, .byKeys = true};
        low.draw();
        for (int row = 2; row <= 6; ++row) {
            ++low.widgets.focus;
            for (int k = 0; k < 40; ++k) low.draw();
            check(low.cells[(size_t)low.widgets.focus] == row, "a low list: the keys reach the next row");
        }
        low.widgets.byKeys = false;
        low.pointer.wheel = 2;
        for (int k = 0; k < 40; ++k) {
            low.draw();
            check(low.widgets.focus >= 0 && low.widgets.focus < low.widgets.count, "the focus stays on a row while it glides");
        }
    }
    // The same list drawn twice in a picture (an event triggered twice): each has its own position
    Picture twice(kBox + R"(node 1 screen.frame 0 0
node 2 screen.strip 200 0
value 2 "side" 4
value 2 "size" 400
node 3 flow.trigger 400 0
value 3 "name" "List"
node 4 flow.trigger 600 0
value 4 "name" "List"
flow 1 "out" 2
flow 2 "inside" 3
flow 2 "done" 4
node 5 event.custom 0 400
value 5 "name" "List"
node 6 screen.grid 200 400
value 6 "count" 50
value 6 "cell_height" 40
value 6 "gap" 10
value 6 "scroll" 1
flow 5 "out" 6
flow 6 "inside" 9
data 6 "number" 9 "opacity"
)");
    twice.pointer = {.x = 700, .y = 400, .seconds = 0.2f};
    twice.draw();
    twice.pointer.wheel = -10;
    for (int i = 0; i < 20; ++i) twice.draw();
    check(twice.cells.front() == 1 && std::ranges::find(twice.cells, 10) != twice.cells.end() &&
              twice.boxes.back().x > 300 && twice.cells.back() >= 26, "only the list under the pointer scrolls");
    // A list in every cell of a list: the keys go through all of them, down and up again
    Picture nested(kBox + R"(node 1 screen.frame 0 0
node 2 screen.grid 200 0
value 2 "count" 6
value 2 "cell_height" 300
value 2 "gap" 10
value 2 "scroll" 1
node 3 screen.grid 400 0
value 3 "count" 8
value 3 "cell_height" 40
value 3 "gap" 10
value 3 "height" 190
value 3 "scroll" 1
node 4 math.mul 400 300
value 4 "b" 100
data 2 "number" 4 "a"
node 5 math.add 600 300
data 4 "result" 5 "a"
data 3 "number" 5 "b"
data 5 "result" 9 "opacity"
flow 1 "out" 2
flow 2 "inside" 3
flow 3 "inside" 9
)");
    nested.pointer = {.x = -1, .y = -1, .seconds = 0.2f};
    nested.widgets = {.focus = 0, .byKeys = true};
    nested.draw();
    const auto on = [&] { return nested.cells[(size_t)nested.widgets.focus]; };
    for (int step = 1; step < 48; ++step) {
        ++nested.widgets.focus;
        for (int k = 0; k < 20; ++k) nested.draw();
        check(on() == (step / 8 + 1) * 100 + step % 8 + 1, "lists in a list, downwards");
    }
    for (int step = 46; step >= 0; --step) {
        --nested.widgets.focus;
        for (int k = 0; k < 20; ++k) nested.draw();
        check(on() == (step / 8 + 1) * 100 + step % 8 + 1, "and upwards again");
    }
    // The bar lies over cells of a fixed width: the pointer on it is on none of them
    Picture bar(grid("value 2 \"count\" 100\nvalue 2 \"cell_width\" 1000\nvalue 2 \"cell_height\" 40\nvalue 2 \"scroll\" 1\n"));
    bar.pointer = {.x = 998, .y = 20};
    bar.draw();
    check(bar.barred, "on the bar");
    bar.pointer.x = 900;
    bar.draw();
    check(!bar.barred, "beside it");
    // A cell to show
    Picture show(grid("value 2 \"count\" 100\nvalue 2 \"cell_height\" 40\nvalue 2 \"gap\" 10\nvalue 2 \"scroll\" 1\nvalue 2 \"show\" 60\n"));
    show.draw();
    check(std::ranges::find(show.cells, 60) != show.cells.end() && show.boxes.back().y + 40 <= 900, "the shown cell at once");
    show.pointer = {.x = 500, .y = 400, .wheel = 100, .seconds = 0.2f};
    for (int i = 0; i < 40; ++i) show.draw();
    check(show.cells.front() == 1, "and it scrolls from there");
}
} // namespace

// The values of the templates a graph brings along: fixed in the node, chosen while running, and what is not there
void templates() {
    LogicGraph graph = graphOf(R"(variable fixed number 0
variable second number 0
variable beyond number 0
variable count number 0
variable place number 0
variable missing number 0

node 1 event.match_start 0 0
node 2 template.property 0 100
value 2 "template" "Ball"
value 2 "property" "radius"
node 3 variable.set 200 0 fixed
data 2 "value" 3 "value"
node 4 template.number 0 200
value 4 "type" "weapon"
value 4 "place" 2
node 5 template.property 200 200
data 4 "template" 5 "template"
value 5 "property" "radius"
node 6 variable.set 400 0 second
data 5 "value" 6 "value"
node 7 template.number 0 300
value 7 "type" "weapon"
value 7 "place" 9
node 8 template.property 200 300
data 7 "template" 8 "template"
value 8 "property" "radius"
node 9 variable.set 600 0 beyond
data 8 "value" 9 "value"
node 10 template.count 0 400
value 10 "type" "weapon"
node 11 variable.set 800 0 count
data 10 "count" 11 "value"
node 12 template.place 200 400
data 4 "template" 12 "template"
node 13 variable.set 1000 0 place
data 12 "place" 13 "value"
node 14 template.property 0 500
value 14 "template" "Ball"
value 14 "property" "wheels"
node 15 variable.set 1200 0 missing
data 14 "value" 15 "value"
flow 1 "out" 3
flow 3 "out" 6
flow 6 "out" 9
flow 9 "out" 11
flow 11 "out" 13
flow 13 "out" 15
)");
    std::vector<AssetTemplate> all;
    std::string                error;
    check(Project::parseTemplates(R"(type weapon "Weapon"
field radius number 2 0 20 "m" "Radius" "How far it reaches"
field hint text 0 0 0 "" "Hint" ""
field next template 0 0 0 "" "Next" ""
option weapon "Weapon"
template "Wolf" enemy
template "Ball" weapon
property "radius" 3.5
property "next" "Drill"
template "Drill" weapon
property "radius" 1.25
)", all, error), "templates: " + error);
    graph.templates = Project::templateTableOf(all);
    const Run run(graph); // (as the screen, a camera and a character are compiled: without the names of the project)
    check(run.errors.empty(), run.error());
    check(run.value("fixed") == 3.5 && run.value("second") == 1.25, "values of a fixed template and of one by its place");
    check(run.value("beyond") == 0 && run.value("missing") == 0, "no such template or property: 0");
    const LogicGraph chained = graphOf(R"(variable radius number 0
variable end number 5
node 1 event.match_start 0 0
node 2 template.link 0 100
value 2 "template" "Ball"
value 2 "property" "next"
node 3 template.property 200 100
data 2 "other" 3 "template"
value 3 "property" "radius"
node 4 variable.set 400 0 radius
data 3 "value" 4 "value"
node 5 template.link 200 200
data 2 "other" 5 "template"
value 5 "property" "next"
node 6 template.property 400 200
data 5 "other" 6 "template"
value 6 "property" "radius"
node 7 variable.set 600 0 end
data 6 "value" 7 "value"
flow 1 "out" 4
flow 4 "out" 7
)");
    LogicGraph follow = chained;
    follow.templates = graph.templates;
    const Run linked(follow);
    check(linked.errors.empty(), linked.error());
    check(linked.value("radius") == 1.25 && linked.value("end") == 0, "the template another one names, and none after it");

    // A text, also that of a template there is not: empty, not some other text of the rune
    std::vector<LogicError> errors;
    const LogicGraph texts = graphOf(R"(node 1 event.match_start 0 0
node 2 template.number 0 100
value 2 "type" "weapon"
value 2 "place" 1
node 3 template.text 100 100
data 2 "template" 3 "template"
node 4 match.log 200 0
data 3 "text" 4 "text"
node 5 template.number 0 200
value 5 "type" "weapon"
value 5 "place" 7
node 6 template.text 100 200
data 5 "template" 6 "template"
node 7 match.log 400 0
data 6 "text" 7 "text"
flow 1 "out" 4
flow 4 "out" 7
)");
    LogicGraph said = texts;
    said.templates = graph.templates;
    LogicVm vm;
    vm.load(compileLogic(said, {}, errors));
    check(errors.empty(), errors.empty() ? "" : plainText(errors[0].text));
    struct Listener : LogicHost {
        std::vector<std::string> lines;
        void logicCall(LogicFn, const double* in, double*, std::span<const std::string> all) override {
            lines.push_back(all[(size_t)in[0]]);
        }
    } host;
    vm.run(LogicEvent::MatchStart, {}, host);
    check(host.lines == std::vector<std::string>{"Ball", ""}, "the name of a template, and nothing for none");
    check(run.value("count") == 2 && run.value("place") == 2, "count and place are those of the type alone");

    // Values that change while the rules run: the next read has them, a new match too, and a new text gets a number
    std::vector<AssetTemplate> later = all;
    applyTemplateChanges(later, std::vector<TemplateChange>{{"Ball", "radius", 7, ""}, {"Drill", "radius", 9, ""}, {"Drill", "next", 0, "Ball"}, {"Drill", "hint", 0, "new"}});
    const auto now = Project::templateTableOf(later);
    NoHost nobody;
    auto changed = [&](const LogicGraph& rune) {
        Run r(rune);
        std::vector<std::string> names = r.vm.program().texts;
        const size_t before = names.size();
        addTemplateTexts(*now, names);
        check(std::find(names.begin() + (ptrdiff_t)before, names.end(), "new") != names.end(), "a text no program knew stands behind the others");
        r.vm.setTemplates(now, names);
        r.vm.run(LogicEvent::MatchStart, {}, nobody);
        return r;
    };
    const Run after = changed(graph);
    check(after.value("fixed") == 7 && after.value("second") == 9 && after.value("count") == 2, "changed values while the rules run");
    Run followed = changed(follow);
    check(followed.value("radius") == 9 && followed.value("end") == 7, "a link that names another template now");
    followed.vm.resetVariables();
    followed.vm.run(LogicEvent::MatchStart, {}, nobody);
    check(followed.value("radius") == 9 && followed.value("end") == 7, "a match that begins anew keeps them");
}

int main() {
    templates();
    values();
    withoutGivingBack();
    parse();
    olderNames();
    mistakes();
    follow();
    siblings();
    overExits();
    limits();
    areas();
    grids();
    lists();
    std::puts("Rune language OK");
}
