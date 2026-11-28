#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

// Watching the rules of a match from the editor ("play in the editor"): the server notes which nodes of a rune ran
// and what its variables hold, the editor shows it on the canvas of that rune (nodes light up, a number counts how
// often they ran, the variables show their values).
//
// Like Project::setInMemory this is a handoff inside one process: the editor turns it on before it starts the game,
// the server (in its own thread) writes, the editor reads – everything behind one lock. While no one watches – always
// on a dedicated server and in the game itself – nothing is noted: LogicVm only collects the nodes of an event when
// its owner asked for it (LogicVm::setWatched), which costs one branch per instruction otherwise.

// What was noted for one rune (object runes: all objects with this rune together, the variables of the one that ran last)
struct LogicWatchRune {
    struct Node {
        uint64_t runs = 0;       // events in which the node ran
        double   lastRun = -1e9; // LogicWatch::now() of the last one (s)
    };
    std::unordered_map<uint32_t, Node>          nodes;     // by the number of the node in the graph
    std::vector<std::pair<std::string, double>> variables; // name and value after the last event
    uint64_t                                    events = 0;
};

namespace LogicWatch {
void begin();  // start watching: forgets what was noted before
void end();    // stop: what was noted stays to be read (until the next begin)
bool active(); // someone watches (cheap: asked by the server when it loads its runes)
double now();  // seconds since begin
// Server: the rune `path` ran for an event – these nodes, and its variables hold these values now
void note(std::string_view path, std::span<const uint32_t> nodes, std::vector<std::pair<std::string, double>> variables);
// Editor: what was noted for this rune (false: nothing yet)
bool read(std::string_view path, LogicWatchRune& out);
} // namespace LogicWatch
