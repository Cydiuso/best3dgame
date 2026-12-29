// Scripts (logic/Script.h) without a game: what they declare, the events they hear, the functions of the engine (a fake
// host notes the calls), the sandbox and its limits, errors with their lines, a project with a script on disk, and
// runes and scripts that call each other. At the end what an event costs as a rune and as a script
#include "core/Text.h"
#include "logic/LogicProgram.h"
#include "core/Files.h"
#include "logic/Project.h"
#include "logic/Script.h"
#include "logic/ScriptIndex.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <sstream>
#include <thread>

namespace {
void check(bool ok, const std::string& message) {
    if (ok) return;
    std::fprintf(stderr, "FAILED: %s\n", message.c_str());
    std::exit(1);
}
bool has(std::string_view text, std::string_view part) { return text.find(part) != std::string_view::npos; }

// Notes what the rules do in the "game"; the scripts of the match by their path
struct FakeHost : LogicHost {
    std::vector<std::string>        said;
    std::vector<LogicFn>            functions;
    std::map<std::string, LogicVm*> scripts;
    int                             open = 0;
    double                          random = 0.5;
    void logicCall(LogicFn fn, const double* in, double* out, std::span<const std::string> texts) override {
        functions.push_back(fn);
        auto text = [&](double index) { return index >= 0 && index < (double)texts.size() ? texts[(size_t)index] : "?"; };
        switch (fn) {
        case LogicFn::StampGround: std::this_thread::sleep_for(std::chrono::milliseconds(20)); break;
        case LogicFn::Announce: said.push_back(std::format("{} {}", text(in[0]), in[1])); break;
        case LogicFn::StartTimer: said.push_back(std::format("timer {} {} {}", text(in[0]), in[1], in[2])); break;
        case LogicFn::SetPhase: said.push_back(std::format("phase {} {}", in[0], in[1])); break;
        case LogicFn::CurrentPhase: out[0] = 1; break;
        case LogicFn::NextPlayer: out[0] = in[0] + 1 < 3 ? in[0] + 1 : -1; break;
        case LogicFn::PlayerPlace: out[0] = 10 + in[0], out[1] = -5; break;
        case LogicFn::Random: out[0] = in[0] + (in[1] - in[0]) * random; break;
        default: break;
        }
    }
    LogicVm* beginScript(std::string_view path) override {
        const auto it = scripts.find(std::string(path));
        return it == scripts.end() ? nullptr : (++open, it->second);
    }
    void endScript() override { --open; }
};

const LogicContext kContext{.phases = {"Build", "Attack"}, .templates = {"Goblin", "Wall"}, .items = {{"Wood", 3}}, .settings = {"Rounds"}};

ScriptSet alone(std::string_view source) { return {.scripts = {{"Rules/Test", std::string(source)}}, .main = "Rules/Test"}; }

struct Script {
    std::vector<LogicError> errors;
    LogicVm                 vm;
    FakeHost                host;
    explicit Script(std::string_view source, bool runs = true) {
        vm.load(compileScript(alone(source), {}, kContext, errors));
        if (runs) check(errors.empty(), "compiles: " + error());
    }
    std::string error() const { return errors.empty() ? std::string() : plainText(errors[0].text); }
    void        run(LogicEvent event = LogicEvent::MatchStart, std::vector<double> args = {}) { vm.run(event, args, host); }
    double      value(const char* name) const {
        const auto [v, entry] = vm.program().value(name);
        check(v != nullptr, std::string("variable ") + name);
        return vm.value(*v, entry);
    }
    std::string aborted() const { return plainText(vm.abortText()); }
    void well(const char* what) const { check(vm.stats().aborted == 0, std::string(what) + ": " + aborted()); }
};

void fails(std::string_view source, int line, std::string_view part) {
    const Script script(source, false);
    check(!script.errors.empty(), std::format("an error is expected ({}): {}", part, source));
    check(script.errors[0].line == line && has(script.error(), part) && has(script.error(), std::format("Line {}:", line)),
          std::format("line {} \"{}\", but it says line {}: {}", line, part, script.errors[0].line, script.error()));
}

// An event that ends early, and why
void aborts(const std::string& body, std::string_view part, int line = 3) {
    Script script("var \"After\"\non(\"match_start\", function()\n" + body + "\nAfter = 1\nend)\non(\"wave_defeated\", function() After = 2 end)");
    script.run();
    check(script.vm.stats().aborted == 1 && has(script.aborted(), part), std::format("aborted ({}): {}", part, script.aborted()));
    check(line == 0 || has(script.aborted(), std::format("line {}", line)), std::format("line {}: {}", line, script.aborted()));
    check(script.value("After") == 0, "nothing after the abort: " + body);
    script.run(LogicEvent::WaveDefeated); // the match goes on
    check(script.vm.stats().aborted == 1 && script.value("After") == 2, "the next event runs: " + script.aborted());
}

void variables() {
    Script script(R"(
var "Power"
var "Health" { size = 64, value = 100, saved = true, show = "players" }
var "Table" { values = { 5, 6, 7 }, kept = true }
var "Open" { value = true }
var "Mood" { value = "calm" }
var "Who" { type = "player" }
var "Goal" { type = "place", value = vector.create(3, 0, 4) }
var "Way" { value = vector.create(1, 2, 3) }
var "Sum"
var "Length"
local start = Health[2]
on("match_start", function()
    Power = Power + 1
    Power += 2
    Health[3] -= 10
    Health[0], Health[65] = 7, 8
    Health[64] = Health[65] + Health[-1] + start
    Open = not Open
    if Mood == "calm" then Mood = "angry" end
    if Who == -1 then Who = 2 end
    Goal += vector.create(1, 0, 1)
    Way = vector.create(Way.x, Way.y * 2, #Health)
    for i, entry in Table do Sum += i * entry end
    Length = #Table
end)
)");
    const LogicProgram& program = script.vm.program();
    const LogicProgram::Variable* health = program.variable("Health");
    check(health && health->size == 64 && health->saved && !health->kept && health->show == LogicVariable::Show::Screen, "options of a variable");
    check(program.variable("Table")->kept && program.variable("Open")->type == PinType::Bool && program.variable("Mood")->type == PinType::Text &&
          program.variable("Goal")->type == PinType::Place && program.variable("Way")->type == PinType::Vector, "kinds");
    check(script.value("Health[1]") == 100 && script.value("Table[2]") == 6 && script.value("Open") == 1 && script.value("Who") == -1 &&
          script.value("Goal.z") == 4 && script.value("Way.y") == 2, "start values");
    check(script.vm.takeVariablesChanged(), "loading counts as a change");
    script.run();
    script.well("variables");
    check(script.vm.takeVariablesChanged() && !script.vm.takeVariablesChanged(), "a change is noticed once");
    check(script.value("Power") == 3 && script.value("Health[3]") == 90 && script.value("Health[64]") == 100, "numbers and entries");
    check(script.value("Open") == 0 && program.texts[(size_t)script.value("Mood")] == "angry" && script.value("Who") == 2, "truth, text, player");
    check(script.value("Goal.x") == 4 && script.value("Goal.z") == 5 && script.value("Way.y") == 4 && script.value("Way.z") == 64, "places");
    check(script.value("Sum") == 5 + 12 + 21 && script.value("Length") == 3, "over a list");
    // From outside, as saving and the server API do it - the script sees it at once
    script.vm.setValue(*program.variable("Power"), 40);
    script.run();
    check(script.value("Power") == 43, "a value set from outside");
    script.vm.resetVariables();
    check(script.value("Power") == 0 && script.value("Health[3]") == 100, "back to the start");
    // A moment of the match (Server::Moment): what is saved comes back, the kept ones only with the present, the rest stays
    script.run();
    const std::vector<double> moment = script.vm.storedValues(false);
    script.vm.setValue(*program.variable("Table"), 9, 0);
    script.run();
    const std::vector<double> present = script.vm.storedValues(true);
    check(moment.size() == 64 && present.size() == 67 && script.value("Health[3]") == 80, "what a moment holds");
    script.vm.setStoredValues(moment, false);
    check(script.value("Health[3]") == 90 && script.value("Table[1]") == 9 && script.value("Power") == 6, "a moment is back");
    script.vm.setValue(*program.variable("Table"), 1, 0);
    script.vm.setStoredValues(present, true);
    check(script.value("Health[3]") == 80 && script.value("Table[1]") == 9, "and the present again");
}

void locals() {
    Script script("var \"Seen\"\nlocal count = 0\non(\"match_start\", function() count += 1 Seen = count end)");
    script.run();
    script.run();
    check(script.value("Seen") == 2, "a local lasts between events");
    LogicVm copy = script.vm; // (as the server copies the program of a rune for each object)
    copy.run(LogicEvent::MatchStart, {}, script.host);
    check(copy.value(*copy.program().variable("Seen")) == 1, "a copy begins with new locals");
    LogicVm moved = std::move(script.vm);
    moved.run(LogicEvent::MatchStart, {}, script.host);
    check(moved.value(*moved.program().variable("Seen")) == 3, "moved it goes on");
    moved.resetVariables();
    moved.run(LogicEvent::MatchStart, {}, script.host);
    check(moved.value(*moved.program().variable("Seen")) == 1, "a new match forgets the locals");
}

void events() {
    Script script(R"(
var "All" var "Goblins" var "Order" var "Timers"
on("enemy_defeated", function(enemy, player, template)
    All += enemy * 100 + player * 10 + (if template == "Goblin" then 1 else 0)
    Order = Order * 10 + 1
end)
on("enemy_defeated", { template = "Goblin" }, function() Goblins += 1 Order = Order * 10 + 2 end)
on("timer", { name = "Round" }, function(name) if name == "Round" then Timers += 1 end end)
on("structure_destroyed", function(name, place) All = place.x + place.z end)
)");
    script.run(LogicEvent::EnemyDefeated, {7, 2, 0});
    check(script.value("All") == 721 && script.value("Goblins") == 1 && script.value("Order") == 12, "details, filter, order");
    script.run(LogicEvent::EnemyDefeated, {1, 0, 1});
    check(script.value("All") == 821 && script.value("Goblins") == 1, "the filter keeps others out");
    const auto& texts = script.vm.program().texts;
    const double round = (double)(std::ranges::find(texts, "Round") - texts.begin());
    script.run(LogicEvent::Timer, {round});
    script.run(LogicEvent::Timer, {round + 1});
    check(script.value("Timers") == 1, "a text as a filter");
    script.run(LogicEvent::StructureDestroyed, {round, 30, 12});
    check(script.value("All") == 42, "a place is a vector");
    script.well("events");
    check(std::ranges::is_sorted(script.vm.program().entries, {}, &LogicProgram::Entry::event), "entries by event");
}

// A script that draws the screen ("--!screen"): events, values by name, areas, buttons told apart by their calls
void screens() {
    struct Screen : LogicHost {
        struct Drawn {
            LogicFn             fn;
            std::vector<double> in;
            std::string         text;
            uint32_t            place;
        };
        LogicVm            vm;
        std::vector<Drawn> drawn;
        int                cells = 0;
        int                slowOnce = 0, slowEach = 0; // ms the engine takes for the tenth thing drawn, for every one
        bool               waits = false;             // ... only standing still, as on a busy machine, instead of computing
        void logicCall(LogicFn fn, const double* in, double* out, std::span<const std::string> texts) override {
            if (fn == LogicFn::ScreenLayoutNext) {
                out[0] = cells > 0 ? cells-- : 0;
                return;
            }
            if (fn == LogicFn::ScreenGrid) cells = (int)in[5], out[1] = 50, out[2] = 20;
            if (fn == LogicFn::ScreenArea) cells = 1, out[0] = 300, out[1] = 200;
            drawn.push_back({fn, {in, in + 8}, in[0] >= 0 && in[0] < (double)texts.size() ? texts[(size_t)in[0]] : "", vm.callPlace()});
            const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(drawn.size() == 10 ? slowOnce : slowEach);
            if (waits) std::this_thread::sleep_until(until);
            while (std::chrono::steady_clock::now() < until) {}
        }
        void run(const std::string& source) {
            std::vector<LogicError> errors;
            const ScriptSet         set{.scripts = {{"Hud", source}}, .main = "Hud"};
            drawn.clear();
            vm = {};
            vm.load(compileScript(set, {}, {}, errors, {}, NodeDomain::Screen));
            for (const LogicError& e : errors) said = plainText(e.text);
            const double args[2] = {0.1, 5};
            vm.run(LogicEvent::ScreenFrame, args, *this);
            if (errors.empty()) said = plainText(vm.abortText());
        }
        std::string said;
    } screen;
    screen.run(R"(--!screen
local function press(name, n) screen.button({ name = name, number = n }) end
on("screen.frame", function(delta, time)
    screen.box({ y = time, x = 3 })
    screen.box(3, 5)
    for i = 1, 2 do press("Go", i) end
    press("Stop", 1)
    screen.grid({ count = 2 }, function(number, width, height) screen.box({ x = number, y = width + height }) end)
    pcall(function() screen.area({}, function() error("inside") end) end)
    screen.area({}, function(width, height) screen.box({ x = width, y = height }) end)
end))");
    check(screen.said.empty(), "a screen runs: " + screen.said);
    if (screen.drawn.size() == 11) {
        const auto& d = screen.drawn;
        check(d[0].in == d[1].in && d[0].in[0] == 3 && d[0].in[1] == 5, "values by name and in their order");
        check(d[2].text == "Go" && d[2].place == d[3].place && d[2].place != d[4].place, "a button is told by its call, not by its helper");
        check(d[6].in[0] == 2 && d[7].in[0] == 1 && d[6].in[1] == 70, "a grid runs its function per cell");
        check(d[10].in[0] == 300 && d[10].in[1] == 200, "an area gives its size");
    } else {
        check(false, std::format("{} calls instead of 11", screen.drawn.size()));
    }
    screen.run("--!screen\non(\"screen.frame\", function() screen.box({ widht = 3 }) end)");
    check(screen.said.find("\"screen.box\" has no value \"widht\"") != std::string::npos, "a wrong name: " + screen.said);
    screen.run("--!screen\nlocal n = template.count({ type = \"weapon\" })");
    check(screen.said.find("in their order") != std::string::npos, "templates by name: " + screen.said);
    screen.run("--!screen\non(\"screen.frame\", function() local w = screen.value(\"A\", 2) end)");
    check(screen.said.find("takes 1 values at most") != std::string::npos, "too many values: " + screen.said);
    screen.run("--!screen\non(\"screen.frame\", function() for who in players() do end end)");
    check(screen.said.find("players") != std::string::npos, "functions of the rules are missing: " + screen.said);
    const char* boxes = "--!screen\non(\"screen.frame\", function() for i = 1, 100 do screen.box(i, 1) end end)";
    screen.slowOnce = 250;
    screen.run(boxes);
    check(screen.said.empty() && screen.drawn.size() == 100, "the engine may load something once: " + screen.said);
    screen.slowOnce = screen.slowEach = 5;
    screen.run(boxes);
    check(screen.said.find("took too long") != std::string::npos && screen.drawn.size() < 100, "a screen that is slow all along ends");
    screen.waits = true;
    screen.run(boxes);
    check(screen.said.empty() && screen.drawn.size() == 100, "waiting for a busy machine is not the fault of a screen: " + screen.said);
    check(scriptHead("--!screen pointer\nlocal a").pointer && !scriptHead("-- !screen").screen, "the first line of a script");
}

// What drawing costs as a script and as a rune: 400 images with ten values each
void drawing() {
    struct Null : LogicHost {
        int  count = 0;
        void logicCall(LogicFn, const double*, double*, std::span<const std::string>) override { ++count; }
    } host;
    std::vector<LogicError> errors;
    LogicVm                 named, ordered;
    const std::string       loop = "--!screen\non(\"screen.frame\", function(d, t) for i = 1, 400 do ";
    named.load(compileScript({.scripts = {{"A", loop + "screen.image({ image = \"A.png\", x = i, y = t, width = 5, height = 6, anchor = 5, color = "
                                                      "\"ff0000\", opacity = .5, columns = 4, frame = 2 }) end end)"}}, .main = "A"}, {}, {}, errors, {}, NodeDomain::Screen));
    ordered.load(compileScript({.scripts = {{"A", loop + "screen.image(\"A.png\", i, t, 5, 6, 5, \"ff0000\", .5) end end)"}}, .main = "A"}, {}, {}, errors, {}, NodeDomain::Screen));
    check(errors.empty(), "drawing: " + (errors.empty() ? "" : plainText(errors[0].text)));
    auto measure = [&](LogicVm& vm) {
        double best = 1e9;
        const double args[2] = {0, 1};
        for (int round = 0; round < 50; ++round) {
            const auto start = std::chrono::steady_clock::now();
            vm.run(LogicEvent::ScreenFrame, args, host);
            best = std::min(best, std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count());
        }
        return best / 400;
    };
    const double byName = measure(named), inOrder = measure(ordered);
    check(host.count == 40000, "every image was drawn: " + plainText(named.abortText()) + plainText(ordered.abortText()));
    std::printf("An image drawn by a script: values by name %.2f us, in their order %.2f us\n", byName, inOrder);
}

void functions() {
    Script script(R"(
var "X" var "Z" var "Players" var "Random" var "Whole" var "Far"
on("match_start", function()
    match.announce("Round {}", 3)
    match.announce("Only a text")
    flow.start_timer("Round", 5, true)
    flow.start_timer("Round")
    match.set_phase("Attack", 60)
    if match.phase() == "Attack" then match.announce("in the attack") end
    local at = player.place(2)
    X, Z = at.x, at.z
    for p in players() do Players = Players * 10 + p + 1 end
    Random = math.random()
    Whole = math.random(1, 6)
    Far = place.distance(vector.create(0, 9, 0), vector.create(3, 0, 4))
    print("a line", 1, nil, at)
end)
)");
    script.run();
    script.well("functions");
    const std::vector<std::string> expected{"Round {} 3", "Only a text 0", "timer Round 5 1", "timer Round 10 0", "phase 1 60", "in the attack 0"};
    std::string all;
    for (const std::string& s : script.host.said) all += s + "; ";
    check(script.host.said == expected, "calls in the order of the pins, with their defaults: " + all);
    check(script.value("X") == 12 && script.value("Z") == -5 && script.value("Players") == 123, "results");
    check(script.value("Random") == 0.5 && script.value("Whole") == 4 && script.value("Far") == 5, "random numbers of the host, computing nodes");
}

void mistakes() {
    fails("var \"A\"\nlocal x = \n", 3, "Expected");
    fails("var \"A\"\non(\"match_start\", function()\nB = 1 end)", 3, "no variable \"B\"");
    fails("on(\"match_start\", function()\nlocal a = Bee + 1 end)", 2, "no \"Bee\"");
    fails("\nfunction tool() end", 2, "local tool");
    fails("\nsound = 1", 2, "belongs to the engine");
    fails("on(\"match_start\", function()\nsound.plya(\"hit\") end)", 2, "\"sound.plya\"");
    fails("on(\"match_start\", function()\n\nenemy.spawn(\"Gobblin\") end)", 3, "\"Gobblin\" does not exist");
    fails("\non(\"match_begin\", function() end)", 2, "no event \"match_begin\"");
    fails("on(\"timer\", { nam = \"a\" }, function() end)", 1, "filtered by \"nam\"");
    fails("var \"A\"\nvar \"A\"", 2, "exists twice");
    fails("var \"A\" { sized = 3 }", 1, "no \"sized\"");
    fails("\nvar \"A\" { value = \"text\", saved = true }", 2, "can be saved");
    fails("var \"math\"", 1, "name of a function");
    fails("var \"two words\"", 1, "no name for a variable");
    fails("var \"A\"\nA = 3", 2, "only be set while an event runs");
    fails("\nmatch.announce(\"a\")", 2, "only while an event runs");
    fails("var \"L\" { size = 4 }\non(\"match_start\", function()\nL = 3 end)", 3, "is a list");
    fails("\nwhile true do end", 2, "endless loop");
    fails("\non(\"match_start\", function() on(\"timer\", function() end) end)\ncall(\"Nowhere\")", 3, "\"Nowhere\" does not exist");

    aborts("After = \"text\"", "a number is expected, not a string");
    aborts("local t = nil\nlocal a = t.x", "nil", 4);
    aborts("match.announce(5)", "value 1 (text): a text is expected");
    aborts("match.announce(\"a\" .. 5)", "put together");
    aborts("player.heal()", "is missing");
    aborts("match.set_phase(tostring(5))", "does not exist");
    aborts("match.announce(\"a\", 0/0)", "not finite");
    aborts("match.phase(table.unpack({ 1 }))", "at most"); // (written out it is a mistake already when the project loads: screens)
    aborts("error(\"my own\")", "my own");
    aborts("error({})", "without a text");
    aborts("on(\"timer\", function() end)", "top of the script");
}

void sandbox() {
    for (const char* name : {"os", "io", "debug", "loadstring", "getfenv", "setfenv", "newproxy", "collectgarbage", "gcinfo", "require",
                             "coroutine", "_G", "dofile", "load"})
        fails(std::format("\nlocal a = {}", name), 2, std::format("no \"{}\"", name));
    fails("local a = math.randomseed", 1, "math.randomseed");
    // What there is cannot be changed
    aborts("local s = string\ns.format = nil", "readonly", 4);
    aborts("getmetatable(\"\").__index = nil", "readonly");
    aborts("setmetatable(math, {})", "readonly");
    Script script(R"(
var "Good" var "L" { size = 3 }
on("match_start", function()
    local t = { 3, 1, 2 }
    table.sort(t)
    local b = buffer.create(4)
    buffer.writeu8(b, 0, 7)
    local text = string.format("%d%s", bit32.band(7, 3), utf8.char(65))
    if t[1] == 1 and buffer.readu8(b, 0) == 7 and text == "3A" and math.floor(2.5) == 2 and vector.magnitude(vector.create(3, 4, 0)) == 5
        and getmetatable(L) == "locked" then Good = 1 end
end)
)");
    script.run();
    script.well("libraries");
    check(script.value("Good") == 1, "the libraries that are there");
}

void limits() {
    aborts("while true do end", "endless loop");
    Script builder("on(\"match_start\", function() for i = 1, 80 do match.stamp_ground(i, 1) end end)");
    builder.run();
    builder.well("building a large map may take long");
    aborts("repeat until pcall(function() while true do end end) and false", "endless loop");
    aborts("pcall(function() while true do end end)", "endless loop");
    aborts("xpcall(function() while true do end end, function() while true do end end)", "endless loop");
    aborts("pcall(function() while true do pcall(function() while true do end end) end end) After = 5 match.announce(\"a\")", "endless loop");
    aborts("local function f() return f() + 1 end f()", "stack overflow");
    aborts("local t = {} for i = 1, 90000 do t[i] = string.rep(\"x\", 10000) .. i end", "not enough memory", 0);
    aborts("local s = string.rep(\"x\", 1e9)", "", 0);
    aborts("string.rep(\"a\", 100000):find(string.rep(\"a?\", 100000) .. \"b\")", "", 0);
    aborts("local s = string.rep(\"a\", 8e6) string.find(s, string.rep(\"a\", 4e6) .. \"b\", 1, true)", "too long");
    aborts("local s = string.rep(\"a\", 1e6) s:gsub(\"a\", \"b\")", "too long");
    aborts("while true do string.rep(\"a\", 60000):find(string.rep(\"a\", 250) .. \"b\", 1, true) end", "", 0);
    aborts("string.rep(\"a\", 30):match(string.rep(\"a?\", 30) .. string.rep(\"a\", 30) .. \"b\")", "", 0);
    aborts("local t = table.create(200000, 1) while true do table.concat(t) end", "took too long");
    {   // What a caught mistake leaves of a variable, and texts without end at the top
        Script half("pcall(var \"X\", { type = \"vector\", value = 1 })\npcall(var \"L\", { size = 48, value = \"a\", type = \"number\" })\nlocal y = X", false);
        const LogicProgram::Variable* x = half.vm.program().variable("X");
        check(half.errors.empty() == (x != nullptr) && (!x || (x->type == PinType::Number && x->size == 1)), "nothing half declared");
        Script texts("local f = var \"T\"\nlocal big = string.rep(\"a\", 1e5)\nfor i = 1, 1e5 do f({ value = big .. i }) end", false);
        check(!texts.errors.empty(), "texts at the top have a limit");
    }
    // The same number of steps every time
    auto rounds = [] {
        Script script("var \"N\"\non(\"match_start\", function() while true do N += 1 end end)");
        script.run();
        check(script.vm.stats().instructions == kLogicBudget, "the steps are counted");
        return script.value("N");
    };
    const double first = rounds();
    check(first > kLogicBudget / 4 && first <= kLogicBudget + 1 && first == rounds() && first == rounds(), std::format("reproducible: {} {}", first, rounds()));
    Script caught("var \"Ok\"\non(\"match_start\", function() local good, why = pcall(error, \"mine\") if not good and why == \"mine\" then Ok = 1 end end)");
    caught.run();
    caught.well("pcall");
    check(caught.value("Ok") == 1, "an error of its own can be caught");
}

const char* const kRune = R"(rune 1 logic
variable "a" number 1 in
variable "who" player 0 in
variable "twice" number 0 out
variable "Calls" number 0
node 1 event.run 0 0
node 2 variable.set 0 0 "twice"
node 3 math.add 0 0
node 4 variable.get 0 0 "a"
node 5 variable.change 0 0 "Calls"
data 4 "value" 3 "a"
data 4 "value" 3 "b"
data 3 "result" 2 "value"
flow 1 "out" 2
flow 2 "out" 5
)";
const char* const kCaller = R"(rune 1 logic
variable "Got" number 0
variable "Way" place 0
node 1 event.match_start 0 0
node 2 flow.call_script 0 0 "Rules/Score#Add"
node 3 variable.set 0 0 "Got"
node 4 variable.set 0 0 "Way"
node 5 event.wave_defeated 0 0
node 6 flow.call_script 0 0 "Rules/Score#Bad"
node 7 variable.set 0 0 "Got"
value 2 "points" 20
flow 1 "out" 2
flow 2 "out" 3
flow 3 "out" 4
data 2 "total" 3 "value"
data 2 "at" 4 "value"
flow 5 "out" 6
flow 6 "out" 7
)";
const char* const kScore = R"(-- the score, kept over a save
var "Score" { value = 5, saved = true }
var "Double"

export("Add", "points, who: player -> total, at: place", function(points, who)
    Score += points
    return Score, vector.create(who, 0, 8)
end)
export("Bad", function() error("broken") end)

on("match_start", function()
    Double = call("Parts/Twice", { a = 21, who = 1 })
end)
)";

// What the templates of the project say
void templates() {
    auto table = std::make_shared<TemplateTable>();
    auto add = [&](const char* name, const char* type, double damage, const char* sound) {
        table->templates.push_back({.name = name, .type = type, .values = {{.key = "damage", .name = "Damage", .number = damage}}});
        if (*sound) table->templates.back().values.push_back({.key = "sound1", .name = "Sound", .text = sound});
    };
    add("Goblin", "enemy", 4, "");
    add("Drill", "weapon", 30, "drill.wav");
    add("Mortar", "weapon", 55, "mortar.wav");
    table->templates[0].values.push_back({.key = "carries", .name = "Carries", .link = 2});
    const LogicContext context{.phases = {"Build"}, .templates = {"Goblin", "Drill", "Mortar"}};
    auto compile = [&](std::string_view source, std::vector<LogicError>& errors) {
        LogicGraph graph;
        graph.templates = table;
        return compileScript(alone(source), std::move(graph), context, errors);
    };
    std::vector<LogicError> errors;
    LogicVm                 vm;
    vm.load(compile(R"(var "Damage" {} var "Count" {} var "Place" {} var "Beyond" { value = false } var "None" { value = 5 }
on("match_start", function()
    local which = template.number("weapon", 2)
    Damage = template.property(which, "damage")
    Count = template.count("weapon")
    Place = template.place("Mortar")
    Beyond = template.number("weapon", 3) == nil
    None = template.property("Goblin", "sound1")
    match.announce(template.text(which, "sound" .. 1), 2)
    match.announce(template.text("Drill"), 3)
    match.announce(template.text(template.link("Goblin", "carries")), 4)
    if template.link("Drill", "carries") then error("no link") end
end))", errors));
    check(errors.empty(), "templates compile: " + (errors.empty() ? "" : plainText(errors[0].text)));
    FakeHost host;
    vm.run(LogicEvent::MatchStart, {}, host);
    check(vm.stats().aborted == 0, "templates: " + plainText(vm.abortText()));
    auto value = [&](const char* name) {
        const auto [v, entry] = vm.program().value(name);
        return v ? vm.value(*v, entry) : -1;
    };
    check(value("Damage") == 55 && value("Count") == 2 && value("Place") == 2 && value("Beyond") == 1 && value("None") == 0, "values of templates");
    check(host.said == std::vector<std::string>{"mortar.wav 2", "Drill 3", "Mortar 4"}, "a text of a template goes on to a function");
    auto line3 = [](const char* body) { return std::format("on(\"match_start\", function()\n\n{}\nend)", body); };
    compile(line3("local a = template.property(\"Drill\", \"damge\")"), errors);
    check(errors.size() == 1 && errors[0].line == 3 && has(plainText(errors[0].text), "no template has a property"), "a misspelt property");
    compile(line3("local a = template.property(\"Dril\", \"damage\")"), errors);
    check(errors.size() == 1 && errors[0].line == 3, "a misspelt template");
    LogicVm late;
    late.load(compile(line3("local name = \"dam\" .. \"ge\" local a = template.property(\"Drill\", name)"), errors));
    late.run(LogicEvent::MatchStart, {}, host);
    check(errors.empty() && late.stats().aborted == 1 && has(plainText(late.abortText()), "no template has a property"), "misspelt while running");

    // A value changes while the match runs: read again it is the new one, a copy at the top is not - unless the
    // script reads it again in the event
    LogicVm live;
    live.load(compile(R"(var "Read" {} var "Copy" {} var "Own" {} var "Told" {}
local copy, own = template.property("Drill", "damage"), template.property("Drill", "damage")
on("templates_changed", function()
    own = template.property("Drill", "damage")
    Told += 1
end)
on("match_start", function()
    Read, Copy, Own = template.property("Drill", "damage"), copy, own
    match.announce(template.text("Drill", "sound1"), 1)
end))", errors));
    check(errors.empty(), "templates at the top compile: " + (errors.empty() ? "" : plainText(errors[0].text)));
    table = std::make_shared<TemplateTable>(*table);
    table->templates[1].values[0].number = 31;
    table->templates[1].values[1].text = "louder.wav";
    std::vector<std::string> texts = live.program().texts;
    addTemplateTexts(*table, texts);
    live.setTemplates(table, texts);
    live.run(LogicEvent::TemplatesChanged, {}, host);
    live.run(LogicEvent::MatchStart, {}, host);
    check(live.stats().aborted == 0, "changed templates: " + plainText(live.abortText()));
    auto now = [&](const char* name) {
        const auto [v, entry] = live.program().value(name);
        return v ? live.value(*v, entry) : -1;
    };
    check(now("Read") == 31 && now("Copy") == 30 && now("Own") == 31 && now("Told") == 1, "a changed value, a copy and the event");
    check(host.said.back() == "louder.wav 1", "a changed text goes on to a function");
    live.resetVariables();
    live.run(LogicEvent::MatchStart, {}, host);
    check(now("Copy") == 31, "a match that begins anew reads the top again");
}

void write(const std::filesystem::path& file, std::string_view text) {
    std::filesystem::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}
std::string readText(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

void projects() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / std::format("b3d-test-script-{}", std::chrono::steady_clock::now().time_since_epoch().count());
    write(dir / "project.txt", "name \"Test\"\nmode \"Test\"\nfeatures\nphase \"Match\" attack\nrune \"Rules/Score\"\nrune \"Caller\"\nassets 1\n");
    write(dir / "templates.txt", "");
    write(dir / "runes/Rules/Score.luau", kScore);
    write(dir / "runes/Caller.rune", kCaller);
    write(dir / "runes/Parts/Twice.rune", kRune);
    std::string error;
    std::optional<Project> project = Project::load(dir, error);
    check(project.has_value(), "loads: " + error);
    Rune* score = project->findRune("Rules/Score");
    check(score && score->isScript() && score->script == kScore && score->kind == RuneKind::Logic && score->graph.nodes.empty(), "a script is a rune");
    check(project->projectRunes.size() == 2 && project->findRune("Caller")->graph.links.size() == 7, "the links to the pins of its functions");
    check(std::ranges::count(project->usableRunes(RuneKind::Logic, ""), std::string("Rules/Score")) == 0, "a script is no building block for a graph");

    // Runes and scripts of one match call each other
    std::vector<LogicError> errors;
    LogicProgram            script = project->compileRune(*score, errors);
    check(errors.empty(), "the script compiles: " + (errors.empty() ? "" : plainText(errors[0].text)));
    LogicProgram rune = project->compileRune(*project->findRune("Caller"), errors, script.texts);
    check(errors.empty(), "the rune compiles: " + (errors.empty() ? "" : plainText(errors[0].text)));
    script.texts = rune.texts; // (as the server does it)
    LogicVm scriptVm, runeVm;
    scriptVm.load(script);
    runeVm.load(rune);
    FakeHost host;
    scriptVm.run(LogicEvent::MatchStart, {}, host);
    auto value = [](const LogicVm& vm, const char* name) {
        const auto [v, entry] = vm.program().value(name);
        check(v != nullptr, name);
        return vm.value(*v, entry);
    };
    check(value(scriptVm, "Double") == 42 && value(scriptVm, "Calls") == 1, "a script runs a rune: " + plainText(scriptVm.abortText()));
    runeVm.run(LogicEvent::MatchStart, {}, host);
    check(runeVm.stats().aborted == 1 && has(plainText(runeVm.abortText()), "does not run in this match"), "the script is missing");
    host.scripts["Rules/Score"] = &scriptVm;
    scriptVm.takeVariablesChanged();
    runeVm.run(LogicEvent::MatchStart, {}, host);
    check(value(runeVm, "Got") == 25 && value(runeVm, "Way.x") == -1 && value(runeVm, "Way.z") == 8, "a rune calls a script: " + plainText(runeVm.abortText()));
    check(value(scriptVm, "Score") == 25 && scriptVm.takeVariablesChanged(), "in the script that runs");
    runeVm.run(LogicEvent::WaveDefeated, {}, host);
    check(runeVm.stats().aborted == 2 && has(plainText(runeVm.abortText()), "broken") && value(runeVm, "Got") == 25 && host.open == 0, "its error ends the rune");

    // Saved as it was, renamed without leftovers, deleted
    check(project->save(dir, error), error);
    check(readText(dir / "runes/Rules/Score.luau") == kScore && !fs::exists(dir / "runes/Rules/Score.rune"), "the file stays as it is");
    const std::string before = project->text();
    project = Project::load(dir, error);
    check(project && project->text() == before && has(before, "script Rules/Score"), "the same again");
    // A script with an error keeps the nodes that call it whole
    project->findRune("Rules/Score")->script = "export(";
    project->refreshParts();
    check(project->findRune("Caller")->graph.links.size() == 7, "links stay while the script has an error");
    check(project->save(dir, error), error);
    project = Project::load(dir, error);
    check(project.has_value() && project->save(dir, error), error);
    write(dir / "runes/Rules/Score.luau", kScore);
    project = Project::load(dir, error);
    check(project && project->text() == before, "and in the file");
    project->findRune("Rules/Score")->path = "Rules/Points";
    check(project->save(dir, error), error);
    check(fs::exists(dir / "runes/Rules/Points.luau") && !fs::exists(dir / "runes/Rules/Score.luau"), "renamed");
    std::erase_if(project->runes, [](const Rune& r) { return r.isScript(); });
    check(project->save(dir, error) && !fs::exists(dir / "runes/Rules/Points.luau"), "deleted");
    write(dir / "runes/Caller.luau", "");
    check(!Project::load(dir, error) && has(error, "\"Caller\" is a rune and a script"), "two of one name: " + error);
    fs::remove_all(dir);
}

// A rune and two scripts as one program: shared variables, custom events both ways, a table of helpers
const char* const kWhole = R"(rune 1 logic
use "Rules/Points"
variable "Points" number 7 saved
variable "Hits" number 0 list=4
variable "Sum" number 0
variable "players" number 0 list=3
variable "Got" number 0
node 1 event.match_start 0 0
node 2 flow.trigger 0 0 "points, who: player -> total"
value 2 "name" "Give"
value 2 "points" 3
node 3 variable.set 0 0 "Got"
flow 1 "out" 2
flow 2 "out" 3
data 2 "total" 3 "value"
node 10 event.custom 0 400 "a, b, at: place -> sum, there: place"
value 10 "name" "Add"
node 11 math.add 200 400
node 12 flow.give_back 400 400 "a, b, at: place -> sum, there: place"
value 12 "name" "Add"
data 10 "a" 11 "a"
data 10 "b" 11 "b"
flow 10 "out" 12
data 11 "result" 12 "sum"
data 10 "at" 12 "there"
node 20 event.custom 0 800
value 20 "name" "Note"
node 21 variable.change 0 0 "Sum"
flow 20 "out" 21
node 22 event.custom 0 800
value 22 "name" "Note"
node 23 variable.change 0 0 "Sum"
flow 22 "out" 23
)";
const char* const kTools = R"(var "Used"
local Tools = {}
function Tools.twice(value) Used += 1 return value * 2 end
return Tools
)";
const char* const kPoints = R"(use "Whole"
local Tools = use "Rules/Tools"
local again = use("Rules/Tools")
var "Points"
var "Own" { value = 4 }
export("Give", "points, who: player -> total", function(points, who)
    for one in players() do Own += one end
    if who ~= -1 or again ~= Tools then error("nobody") end
    Points += Tools.twice(points)
    Hits[2] = Points
    trigger("Note")
    return Points
end)
on("timer", function()
    local sum, there = trigger("Add", 2, 5, vector.create(3, 0, 4))
    Own = sum + there.z + trigger("Give", 1, -1)
    local none, place = trigger("Add")
    if none ~= 0 or place.x ~= 0 then error("left out") end
end)
)";

// A script of the rules is none for the screen, except it says "--!shared": then each side has its own copy
void sharedByBoth() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / std::format("b3d-test-shared-{}", std::chrono::steady_clock::now().time_since_epoch().count());
    write(dir / "project.txt", "name \"Test\"\nmode \"Test\"\nfeatures\nphase \"Match\" attack\nrune \"Rules\"\nscreen \"Hud\"\nassets 1\n");
    write(dir / "templates.txt", "");
    write(dir / "runes/Numbers.luau", "--!shared\nreturn { lives = 3 }\n");
    write(dir / "runes/Own.luau", "return { lives = 4 }\n");
    write(dir / "runes/Rules.luau", "local Numbers = use \"Numbers\"\nvar \"Lives\" { value = 0 }\non(\"match_start\", function() Lives = Numbers.lives end)\n");
    write(dir / "runes/Hud.luau", "--!screen\nlocal Numbers = use \"Numbers\"\non(\"screen.frame\", function() screen.box(Numbers.lives, 1) end)\n");
    write(dir / "runes/Wrong.luau", "--!screen\nlocal Own = use \"Own\"\n");
    std::string error;
    std::optional<Project> project = Project::load(dir, error);
    check(project.has_value(), "loads: " + error);
    for (const char* path : {"Rules", "Hud"}) {
        std::vector<LogicError> errors;
        project->compileRune(*project->findRune(path), errors);
        check(errors.empty(), std::string("shared, ") + path + ": " + (errors.empty() ? "" : plainText(errors[0].text)));
    }
    std::vector<LogicError> errors;
    project->compileRune(*project->findRune("Wrong"), errors);
    check(!errors.empty(), "a script of the rules is not for the screen");
    std::error_code ec;
    fs::remove_all(dir, ec);
}

void together() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / std::format("b3d-test-together-{}", std::chrono::steady_clock::now().time_since_epoch().count());
    write(dir / "project.txt", "name \"Test\"\nmode \"Test\"\nfeatures\nphase \"Match\" attack\nrune \"Whole\"\nassets 1\n");
    write(dir / "templates.txt", "");
    write(dir / "runes/Whole.rune", kWhole);
    write(dir / "runes/Rules/Points.luau", kPoints);
    write(dir / "runes/Rules/Tools.luau", kTools);
    std::string error;
    std::optional<Project> project = Project::load(dir, error);
    check(project.has_value(), "loads: " + error);
    std::vector<LogicError> errors;
    const auto compiled = [&](const char* path) {
        LogicVm vm;
        vm.load(project->compileRune(*project->findRune(path), errors));
        return vm;
    };
    const auto value = [](const LogicVm& vm, const char* name) {
        const auto [v, entry] = vm.program().value(name);
        check(v != nullptr, std::string("variable ") + name);
        return vm.value(*v, entry);
    };
    for (const char* main : {"Whole", "Rules/Points"}) { // (whichever of them is asked: the same program)
        LogicVm vm = compiled(main);
        check(errors.empty(), std::string(main) + ": " + (errors.empty() ? "" : plainText(errors[0].text)));
        FakeHost host;
        vm.run(LogicEvent::MatchStart, {}, host);
        check(vm.stats().aborted == 0, "together: " + plainText(vm.abortText()));
        check(value(vm, "Points") == 13 && value(vm, "Got") == 13 && value(vm, "Hits[2]") == 13 && value(vm, "Used") == 1, "shared variables");
        check(value(vm, "Sum") == 2 && value(vm, "Own") == 4 + 3, "both custom events of one name run");
        vm.run(LogicEvent::Timer, std::vector<double>{0}, host);
        check(vm.stats().aborted == 0, "trigger: " + plainText(vm.abortText()));
        check(value(vm, "Own") == 7 + 4 + 15 && value(vm, "Points") == 15 && host.open == 0, "an event of a rune gives back");
        check(vm.program().variable("Points")->saved, "a variable stays what the rune says about it");
    }
    // Mistakes name the script they are in unless it is the one asked for
    std::string text = kPoints;
    check(renameInScript(text, "Rules/Tools", "Tools") && has(text, "use \"Tools\"\nlocal again = use(\"Tools\")"), "names in a script: " + text);
    const auto mistake = [&](const char* path, std::string_view text, const char* main, int line, std::string_view part) {
        Rune&             rune = *project->findRune(path);
        const std::string before = std::exchange(rune.script, std::string(text));
        const LogicVm     vm = compiled(main);
        const std::string said = errors.empty() ? "nothing" : plainText(errors[0].text);
        check(!errors.empty() && errors[0].line == line && has(said, part), std::format("{}: {}", part, said));
        rune.script = before;
    };
    mistake("Rules/Tools", "var \"Used\"\nlocal x = Pionts", "Rules/Tools", 2, "Line 2: there is no \"Pionts\"");
    mistake("Rules/Tools", "\nlocal x = Pionts", "Whole", 0, "Script \"Rules/Tools\", line 2: there is no \"Pionts\"");
    mistake("Rules/Tools", "use \"Whole\"\nlocal x = Sum", "Rules/Tools", 2, "belongs to a rune");
    mistake("Rules/Tools", "use \"Rules/Points\"", "Rules/Tools", 0, "in a circle");
    mistake("Rules/Tools", "use \"Whole\"\nuse \"Rules/None\"", "Rules/Tools", 2, "does not exist");
    mistake("Rules/Tools", "use \"Whole\"\non(\"timer\", function()\ntrigger(\"Gvie\") end)", "Rules/Tools", 3, "no custom event \"Gvie\"");
    mistake("Rules/Tools", "use \"Whole\"\nexport(\"Note\", function() end)", "Rules/Tools", 1, "a rune has a custom event");
    mistake("Rules/Tools", "use \"Whole\"\nvar \"Hits\" { size = 3 }", "Whole", 0, "without options");
    mistake("Rules/Tools", "local name = \"A\"\nexport(name, function() end)", "Rules/Tools", 2, "written here");
    // An error while running names the script it is in, and only that event ends
    Rune& tools = *project->findRune("Rules/Tools");
    tools.script = "var \"Used\"\nreturn { twice = function(value)\n    return value + nil end }";
    LogicVm  vm = compiled("Whole");
    FakeHost host;
    vm.run(LogicEvent::MatchStart, {}, host);
    check(vm.stats().aborted == 1 && has(plainText(vm.abortText()), "\"Rules/Tools\", line 3"), "the place of an error: " + plainText(vm.abortText()));
    tools.script = "return { twice = function(value) trigger(\"Give\", 1, -1) end }"; // (without end)
    vm = compiled("Whole");
    vm.run(LogicEvent::MatchStart, {}, host);
    check(vm.stats().aborted == 1, "scripts that trigger each other without end are stopped");
    fs::remove_all(dir);
}

// The same rule both ways: over 64 entries, those above 0 lose 1 and are added up
void timing() {
    LogicGraph         graph;
    std::istringstream input(R"(variable H number 1000000 list=64
variable S number 0
node 1 event.match_start 0 0
node 2 flow.repeat 0 0
value 2 "count" 64
node 3 list.get 0 0 "H"
node 4 compare.greater 0 0
node 5 flow.branch 0 0
node 6 list.set 0 0 "H"
node 7 math.sub 0 0
value 7 "b" 1
node 8 variable.change 0 0 "S"
data 2 "index" 3 "index"
data 3 "value" 4 "a"
data 4 "result" 5 "condition"
data 3 "value" 7 "a"
data 7 "result" 6 "value"
data 2 "index" 6 "index"
data 3 "value" 8 "by"
flow 1 "out" 2
flow 2 "loop" 5
flow 5 "true" 6
flow 6 "out" 8
)");
    std::string line, error;
    while (std::getline(input, line)) check(graph.parseLine(splitLine(line), error), line + ": " + error);
    std::vector<LogicError> errors;
    LogicVm                 rune;
    rune.load(compileLogic(graph, {}, errors));
    check(errors.empty(), "the rune to compare with");
    Script script(R"(
var "H" { size = 64, value = 1000000 }
var "S"
on("match_start", function()
    for i = 1, 64 do
        local h = H[i]
        if h > 0 then
            H[i] = h - 1
            S += H[i]
        end
    end
end)
)");
    Script loaded("var \"S\"\non(\"match_start\", function() local s = 0 for i = 1, 64 do s += i end S = s end)");
    FakeHost host;
    auto measure = [&](LogicVm& vm) {
        double best = 1e9;
        for (int round = 0; round < 7; ++round) {
            const auto start = std::chrono::steady_clock::now();
            for (int i = 0; i < 2000; ++i) vm.run(LogicEvent::MatchStart, {}, host);
            best = std::min(best, std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count() / 2000);
        }
        check(vm.stats().aborted == 0, "timing: " + plainText(vm.abortText()));
        return best;
    };
    const double asRune = measure(rune), asScript = measure(script.vm), plain = measure(loaded.vm);
    check(rune.value(*rune.program().variable("S")) == script.value("S"), "both compute the same");
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 100; ++i) LogicVm(script.vm).run(LogicEvent::WaveDefeated, {}, host), script.vm.resetVariables();
    const double begin = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count() / 100;
    std::printf("An event over 64 entries: rune %.2f us, script %.2f us; a loop over 64 locals %.2f us; to start a script %.0f us\n",
                asRune, asScript, plain, begin);
}

// What the editor knows about the sources (logic/ScriptIndex.h). A "|" in a source is the caret
void index() {
    const std::string common = "local Common = { TEAMS = 4 }\n"
                               "local now = { status = 0, -- what happens\n turn = 1 }\n"
                               "Common.now = now\n"
                               "-- The number of a ball\n-- in its team\n"
                               "function Common.member(team, k)\n    return team * k\nend\n"
                               "now.late = true\n"
                               "return Common\n";
    const std::string state = "var \"Health\" { size = 64 }\nvar \"Turn\" -- counts up\n";
    ScriptIndex       all;
    std::string       own;
    size_t            caret = 0;
    ScriptSurroundings around{.variables = {"OfRune"}, .events = {{"Spend", "coins"}}, .paths = {"Rules/Common", "Rules/State"}};
    around.names = [](const NodeDef* def, size_t pin, const std::string&) -> std::vector<std::string> {
        if (!def) return {"images/sun.png"};
        return std::string_view(def->in[pin].key) == "sound" ? std::vector<std::string>{"Horn", "Drum"} : std::vector<std::string>{std::string(def->key) + ":" + def->in[pin].key};
    };
    auto write = [&](std::string text) {
        caret = text.find('|');
        text.erase(caret, 1);
        own = text;
        const ScriptIndex::Source sources[] = {{"Rules/Common", common}, {"Rules/State", state}, {"Rules/Own", own}, {"Screen", "--!screen\nvar \"Page\"", true}};
        all.update(sources);
    };
    auto choices = [&](std::string text, bool wanted = false) {
        write(std::move(text));
        return all.choices("Rules/Own", scriptPlace(own, caret), caret, wanted, around);
    };
    auto offers = [&](std::string text, std::string_view first, std::string_view insert = {}) {
        const std::string before = text;
        const auto        list = choices(std::move(text));
        check(!list.empty() && list[0].label == first && (insert.empty() || list[0].insert == insert),
              std::format("\"{}\" offers {} - it offers {} ({})", before, first, list.empty() ? "nothing" : list[0].label, list.empty() ? "" : list[0].insert));
        return list[0];
    };
    auto hides = [&](std::string text, std::string_view label) {
        const std::string before = text;
        check(std::ranges::none_of(choices(std::move(text)), [&](const ScriptChoice& c) { return c.label == label; }), std::format("\"{}\" does not offer {}", before, label));
    };
    const std::string use = "local Common = use \"Rules/Common\"\nuse \"Rules/State\"\n";
    // Names of this source: only where they are known
    offers("local health = 3\nlocal x = hea|", "health");
    hides("do local health = 3 end\nlocal x = hea|", "health");
    hides("local health = hea|", "health");
    offers("local function win(player, points)\n    return poi|\nend", "points");
    check(offers("-- Ends it\nlocal function win(player) end\nwi|", "win", "win()").help == "Ends it", "the comment above a function");
    check(offers("-- --- Ends ---\nlocal function win(player) end\nwi|", "win").help.empty(), "a headline is no comment");
    offers("on('enemy_def|')", "enemy_defeated");
    offers("local function win(player) end\nwi|(1)", "win", "win");
    hides("local hea|", "health");
    hides("-- hea|", "health");
    // Of other scripts: the fields of what they return, also through names that stand for others
    check(offers(use + "Common.me|", "member", "member()").help == "The number of a ball in its team", "the comment of a function elsewhere");
    offers(use + "Common.|\nlocal later = 1", "member");
    offers(use + "local now = Common.now\nif now.st|", "status");
    offers(use + "local now = Common.now\nif now.la|", "late");
    offers(use + "local member = Common.member\nmem|", "member", "member()");
    offers(use + "Hea|", "Health");
    offers("OfR|", "OfRune");
    hides(use + "Pag|", "Page");
    // The engine: libraries, functions, the values of one by their names, names of the project in texts
    offers("sou|", "sound");
    offers("sound.pl|", "play");
    offers("local s = sound\ns.pla|", "play");
    offers("math.fl|", "floor", "floor()");
    offers("sound.play(who, \"Ho|\")", "Horn");
    offers("sound.play({ sound = \"Dr|\" })", "Drum");
    offers("sound.play({ sou|", "sound", "sound = ");
    offers("local play = sound.play\nplay(who, \"|\")", "Drum");
    offers("draw(\"ima|\")", "images/sun.png");
    offers("on(\"enemy_def|\")", "enemy_defeated");
    check(choices("on(\"enemy_defeated\", { |").size() >= 1, "the filters of an event");
    offers("local C = use \"Rules/Co|", "Rules/Common");
    offers("trigger(\"Sp|", "Spend");
    check(choices("local a = 1\n|").empty() && !choices("local a = 1\n|", true).empty(), "nothing typed: only when asked for");
    check(choices("local n = 12|").empty(), "a number is no name");
    // Which call the caret stands in
    auto call = [&](std::string text) {
        write(std::move(text));
        return scriptPlace(own, caret).call;
    };
    check(call("f(a, g(1, 2), |").callee == "f" && call("f(a, g(1, 2), |").value == 2, "the third value");
    check(call("f(a, (1 + |").callee == "f" && call("f(a, (1 + |").value == 1, "inside brackets of arithmetic");
    check(call("f(function() if a then b() end end, |").value == 1, "behind a function");
    check(call("f(function() local x = |").callee.empty(), "inside a function");
    check(call("Draw.box({ x = 1, y = |").byName && call("Draw.box({ x = 1, y = |").key == "y", "a value by its name");
    // Where a name was made
    auto made = [&](std::string text) {
        write(std::move(text));
        const ScriptIndex::Found f = all.findAt("Rules/Own", caret);
        return f.engine.empty() ? std::format("{}:{}", f.path, f.symbol ? f.symbol->line + 1 : 0) : f.engine;
    };
    check(made("local a = 1\nprint(|a)") == "Rules/Own:1", "a local");
    check(made(use + "Common.mem|ber(1, 2)") == "Rules/Common:7", "a function of another script: " + made(use + "Common.mem|ber(1, 2)"));
    check(made(use + "local member = Common.member\nmem|ber(1, 2)") == "Rules/Common:7", "... under another name");
    check(made(use + "Tu|rn += 1") == "Rules/State:2", "a variable");
    check(made("use \"Rules/St|ate\"") == "Rules/State:0", "a script");
    check(made("sound.pl|ay(who, \"Horn\")") == "sound.play", "the engine");
    const auto hits = all.search({.what = "MEMBER", .words = true}, 10);
    check(hits.size() == 1 && hits[0].path == "Rules/Common" && hits[0].line == 6 && hits[0].column == 16, "searching");
    check(placesOf("aa AA a_a", {.what = "a"}).size() == 6 && placesOf("aa AA", {.what = "aa", .matchCase = true}) == std::vector<size_t>{0},
          "places of a text: none over another, case");
    check(placesOf("\xC3\x9C" "ber \xC3\xBC" "ber", {.what = "\xC3\xBC" "ber"}).size() == 2 &&
              placesOf("\xC3\x9C" "ber \xC3\xBC" "ber", {.what = "\xC3\xBC" "ber", .matchCase = true}).size() == 1 &&
              placesOf("2\xC3\x97", {.what = "\xC3\xB7"}).empty(), "letters with dots too");
    check(placesOf("ball.b, b, b_2, ball", {.what = "b", .words = true}) == std::vector<size_t>{5, 8}, "... as a whole name");
    // Every basic word is there when a script runs
    std::string every = "local _\n";
    for (const ScriptBasic& b : scriptBasics())
        if (std::string_view(b.key) != "players") every += std::format("_ = {}\n", b.key);
    Script(every + "on(\"match_start\", function() end)");
}

// A script without its comments (an exported game): the same code on the same lines
bool sameWithout(const std::string& path, const std::string& source) {
    const std::string       stripped = withoutComments(source);
    std::vector<LogicError> errors, later;
    const NodeDomain        side = scriptHead(source).screen ? NodeDomain::Screen : NodeDomain::Match;
    const LogicProgram      before = compileScript({.scripts = {{path, source}}, .main = path}, {}, kContext, errors, {}, side);
    const LogicProgram      after = compileScript({.scripts = {{path, stripped}}, .main = path}, {}, kContext, later, {}, side);
    if (!before.script || !after.script || before.script->chunks.empty() || after.script->chunks.empty()) return false;
    return before.script->chunks[0].bytecode == after.script->chunks[0].bytecode && std::ranges::count(source, '\n') == std::ranges::count(stripped, '\n') &&
           scriptTexts(source) == scriptTexts(stripped) && withoutComments(stripped) == stripped && stripped.size() <= source.size();
}
void comments() {
    const std::string source = "--!shared\n-- what this is\nlocal a = 1 -- one\n--[[ long\n  and longer ]] local b = 2\n"
                               "local text = \"-- none\" --[==[ x ]==] .. [[\n-- none either\n]]\n\tlocal c = a--[[]]-b\nreturn { a, text, c } -- end";
    check(withoutComments(source) == "--!shared\n\nlocal a = 1\n\n local b = 2\nlocal text = \"-- none\"  .. [[\n-- none either\n]]\n"
                                     "\tlocal c = a -b\nreturn { a, text, c }", "comments go, texts stay: " + withoutComments(source));
    check(sameWithout("A", source), "the same code");
    check(withoutComments("local = -- broken") == "local = -- broken" && withoutComments("").empty(), "a source with errors stays");
}
// ... every script of a project (the arguments --comments PROJECT PACK: its folder, game.pak of its export): what the
// finished game runs is what the editor runs
int commentsOf(const std::filesystem::path& folder, const std::filesystem::path& pack) {
    const std::filesystem::path at = std::filesystem::absolute("nowhere");
    std::string                 error;
    const std::optional<Project> own = Project::load(folder, error);
    check(own.has_value() && mountPack(pack, at), "the project and the pack: " + error);
    const std::optional<Project> packed = Project::load(at / "game", error);
    check(packed.has_value() && packed->runes.size() == own->runes.size(), "the project in the pack: " + error);
    int    bad = 0, all = 0;
    size_t with = 0, without = 0;
    for (size_t i = 0; i < own->runes.size(); ++i) {
        std::vector<LogicError> errors, later;
        const LogicProgram      a = own->compileRune(own->runes[i], errors), b = packed->compileRune(packed->runes[i], later);
        bool                    same = own->runes[i].path == packed->runes[i].path && errors.size() == later.size() && !a.script == !b.script;
        if (same && a.script) {
            same = std::ranges::equal(a.script->chunks, b.script->chunks, [](const auto& x, const auto& y) { return x.bytecode == y.bytecode && x.path == y.path; });
            ++all, with += own->runes[i].script.size(), without += packed->runes[i].script.size();
        }
        if (!same) std::printf("differs: %s\n", own->runes[i].path.c_str()), ++bad;
    }
    std::printf("%d scripts (%zu KB, packed %zu KB), %d differ\n", all, with / 1024, without / 1024, bad);
    return bad > 0 || all == 0;
}

// The names of a large project: what a key press costs (a folder with scripts as the argument --index)
void indexTiming(const std::filesystem::path& folder) {
    std::vector<std::pair<std::string, std::string>> files;
    for (const auto& file : std::filesystem::recursive_directory_iterator(folder)) {
        if (file.path().extension() != ".luau") continue;
        std::stringstream text;
        text << std::ifstream(file.path(), std::ios::binary).rdbuf();
        std::string path = std::filesystem::relative(file.path(), folder).replace_extension().generic_string(), all = text.str();
        std::erase(all, '\r');
        files.emplace_back(std::move(path), std::move(all));
    }
    auto ms = [](auto&& what) {
        const auto start = std::chrono::steady_clock::now();
        what();
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    };
    ScriptIndex                      all;
    std::vector<ScriptIndex::Source> sources;
    size_t                           lines = 0;
    for (const auto& [path, text] : files) sources.push_back({path, text, scriptHead(text).screen}), lines += (size_t)std::ranges::count(text, '\n');
    const double read = ms([&] { all.update(sources); }), again = ms([&] { all.update(sources); });
    const auto&  longest = *std::ranges::max_element(files, {}, [](const auto& f) { return f.second.size(); });
    std::string  text = longest.second;
    double       typed = 0, offered = 0, signature = 0;
    size_t       most = 0;
    for (int i = 0; i < 100; ++i) {
        const size_t at = text.find('\n', text.size() * (size_t)i / 100);
        std::string  changed = text;
        changed.insert(at, " Common.m");
        const size_t caret = at + 9;
        typed = std::max(typed, ms([&] { all.update(longest.first, changed); }));
        ScriptPlace place;
        signature = std::max(signature, ms([&] { place = scriptPlace(changed, caret); }));
        offered = std::max(offered, ms([&] { most = std::max(most, all.choices(longest.first, place, caret, false, {}).size()); }));
        changed.insert(at, " e");
        all.update(longest.first, changed);
        place = scriptPlace(changed, at + 2);
        offered = std::max(offered, ms([&] { most = std::max(most, all.choices(longest.first, place, at + 2, false, {}).size()); }));
    }
    const double searched = ms([&] { all.search({.what = "function", .words = true}, 10000); });
    std::printf("%zu scripts, %zu lines: read in %.1f ms, looked through in %.2f ms, searched in %.1f ms; a key in \"%s\" (%zu bytes) at most "
                "%.2f ms to read, %.2f ms for its place, %.2f ms for up to %zu suggestions\n",
                files.size(), lines, read, again, searched, longest.first.c_str(), text.size(), typed, signature, offered, most);
}
} // namespace

int main(int count, char** arguments) {
    if (count > 1 && std::string_view(arguments[1]) == "--functions") { // (the list docs/scripts.md speaks of)
        std::fputs(scriptReference().c_str(), stdout);
        std::printf("\n--!screen\n%s", scriptReference(NodeDomain::Screen).c_str());
        return 0;
    }
    if (count > 2 && std::string_view(arguments[1]) == "--index") { // --index FOLDER: how long the editor needs for these scripts
        indexTiming(arguments[2]);
        return 0;
    }
    if (count > 3 && std::string_view(arguments[1]) == "--comments") return commentsOf(arguments[2], arguments[3]);
    variables();
    comments();
    locals();
    events();
    functions();
    screens();
    mistakes();
    sandbox();
    limits();
    templates();
    projects();
    together();
    sharedByBoth();
    timing();
    drawing();
    index();
    std::puts("Scripts OK");
}
