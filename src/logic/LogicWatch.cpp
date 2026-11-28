#include "logic/LogicWatch.h"

#include <atomic>
#include <chrono>
#include <mutex>

namespace {
std::mutex                                      watchMutex;
std::atomic<bool>                               watching{false};
std::unordered_map<std::string, LogicWatchRune> watched; // by the path of the rune
std::chrono::steady_clock::time_point           watchStart = std::chrono::steady_clock::now();
} // namespace

void LogicWatch::begin() {
    const std::lock_guard lock(watchMutex);
    watched.clear();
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

bool LogicWatch::read(std::string_view path, LogicWatchRune& out) {
    const std::lock_guard lock(watchMutex);
    const auto found = watched.find(std::string(path));
    if (found == watched.end()) return false;
    out = found->second;
    return true;
}
