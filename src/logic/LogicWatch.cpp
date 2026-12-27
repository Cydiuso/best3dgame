#include "logic/LogicWatch.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>

namespace {
std::mutex                                      watchMutex;
std::atomic<bool>                               watching{false};
std::unordered_map<std::string, LogicWatchRune> watched; // by the path of the rune
std::chrono::steady_clock::time_point           watchStart = std::chrono::steady_clock::now();
std::vector<LogicWatchProblem>                  problemsSeen;
std::atomic<uint64_t>                           problemCount{0}; // never goes back: a new match is news too
} // namespace

void LogicWatch::begin() {
    const std::lock_guard lock(watchMutex);
    watched.clear();
    problemsSeen.clear();
    ++problemCount;
    watchStart = std::chrono::steady_clock::now();
    watching = true;
}

void LogicWatch::end() { watching = false; }

bool LogicWatch::active() { return watching; }

double LogicWatch::now() {
    const std::lock_guard lock(watchMutex);
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - watchStart).count();
}

void LogicWatch::note(std::string_view path, std::span<const uint32_t> nodes, std::vector<std::pair<std::string, double>> variables) {
    if (!watching) return;
    const std::lock_guard lock(watchMutex);
    const double at = std::chrono::duration<double>(std::chrono::steady_clock::now() - watchStart).count();
    LogicWatchRune& rune = watched[std::string(path)];
    ++rune.events;
    for (uint32_t id : nodes) {
        LogicWatchRune::Node& node = rune.nodes[id];
        ++node.runs;
        node.lastRun = at;
    }
    rune.variables = std::move(variables);
}

void LogicWatch::problem(LogicWatchProblem what) {
    if (!watching) return;
    const std::lock_guard lock(watchMutex);
    const auto known = std::ranges::find_if(problemsSeen, [&](const LogicWatchProblem& p) {
        return p.path == what.path && p.line == what.line && p.text == what.text && p.event == what.event;
    });
    if (known != problemsSeen.end()) ++known->times;
    else if (problemsSeen.size() < kProblems) problemsSeen.push_back(std::move(what));
    else return;
    ++problemCount;
}

bool LogicWatch::problems(uint64_t& seen, std::vector<LogicWatchProblem>& out) {
    if (problemCount == seen) return false;
    const std::lock_guard lock(watchMutex);
    seen = problemCount;
    out = problemsSeen;
    return true;
}

void LogicWatch::forgetProblems(std::string_view path) {
    const std::lock_guard lock(watchMutex);
    if (std::erase_if(problemsSeen, [&](const LogicWatchProblem& p) { return p.path == path; }) > 0) ++problemCount;
}

bool LogicWatch::read(std::string_view path, LogicWatchRune& out) {
    const std::lock_guard lock(watchMutex);
    const auto found = watched.find(std::string(path));
    if (found == watched.end()) return false;
    out = found->second;
    return true;
}
