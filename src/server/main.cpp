// best3dgame_server – dedicated server for best3dgame.
//
// Usage: best3dgame_server[.exe] [--world NAME] [--port 8172] [--seed 1337] [--max-players 16] [--name "My server"]
// [--ai]
//
// A world is a folder with seed and save states (equipment, bag, position). Without a path it lies under worlds/NAME
// next to the program; if it does not exist yet, it is created with --seed.
// In the game, enter the address of this machine under "Mit Server verbinden" (e.g. 192.168.0.10:8172).
// Console commands: status, save, kick <id|name>, quit

#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#endif

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "core/CommandLine.h"
#include "core/Log.h"
#include "core/System.h"
#include "net/Socket.h"
#include "server/Server.h"
#include "server/WorldStore.h"

namespace fs = std::filesystem;

namespace {

constexpr uint32_t kDefaultSeed = 1337; // as in the local game
constexpr const char* kDefaultWorld = "standard";

Server* g_server = nullptr;

#ifdef _WIN32
BOOL WINAPI onConsoleCtrl(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        if (g_server) g_server->requestStop();
        if (type == CTRL_CLOSE_EVENT) Sleep(1500); // give the server time to save and sign off
        return TRUE;
    }
    return FALSE;
}
#else
// Ctrl+C, kill, terminal closed: save cleanly and exit (requestStop only sets a flag)
void onSignal(int) {
    if (g_server) g_server->requestStop();
}
#endif

fs::path worldsDir() { return executableDir() / "worlds"; }

// Name -> worlds/Name next to the program; paths (with \ or /) apply as they stand
fs::path worldPath(const std::string& world) {
    if (world.find_first_of("\\/:") != std::string::npos) return pathFromUtf8(world);
    return worldsDir() / pathFromUtf8(world);
}

void printUsage() {
    logInfo("Usage: best3dgame_server [--world NAME] [--port N] [--seed N] [--max-players N] [--name TEXT]");
    logInfo("  --world        load or create a world: name (under {}) or path (default \"{}\")",
            pathToUtf8(worldsDir()), kDefaultWorld);
    logInfo("  --seed         seed for a new world (default {})", kDefaultSeed);
    logInfo("  Settings of a new world, level 0..3 or minutes (default in parentheses):");
    logInfo("  --mountains    mountains: hill country, low mountains, (mountains), high mountains");
    logInfo("  --valley-mountains  mountains in the valley: (none), hills, single mountains, many mountains");
    logInfo("  --lakes        lakes: (none), few, some, many");
    logInfo("  --rivers       rivers: (none), brooks, brooks and rivers, plus a large stream");
    logInfo("  --trees        forest: sparse, (normal), dense, primeval");
    logInfo("  --weather      weather: (changeable), mostly sunny, mostly overcast, stormy");
    logInfo("  --day MIN      day length in minutes, 5..720 in steps of 5 (15)");
    logInfo("  --night MIN    night length in minutes, likewise (5)");
    logInfo("  --mode         game mode: 0 no project (the bare valley), 1 a match of a project; plus:");
    logInfo("  --project      project with the rules of the match (editor, area logic); default: the example Verteidigung");
    logInfo("  --setting NAME=NUMBER  a setting of the project for this world, e.g. --setting Runden=15 (several: one");
    logInfo("                 option each; without: the standard of the project; later: server API command setting)");
    logInfo("  --port         UDP port (default {})", kDefaultPort);
    logInfo("  --max-players  1..{} (default 16)", kMaxPlayers);
    logInfo("  --name         name of the server");
    logInfo("  --ai           AI in the chat: \"/ki ...\" starts Claude Code on this machine (tools/mcp; console: ai on|off)");
    logInfo("  --random N     tests: the rules draw the same random numbers in every run");
    logInfo("  --net-trouble DELAY_MS JITTER_MS LOSS_PERCENT   tests: what the server sends arrives late or not at all");
    logInfo("  --list-worlds  list the existing worlds");
}

void listWorlds() {
    std::vector<WorldInfo> worlds = WorldStore::list(worldsDir());
    if (worlds.empty()) {
        logInfo("No worlds in {}.", pathToUtf8(worldsDir()));
        return;
    }
    logInfo("Worlds in {}:", pathToUtf8(worldsDir()));
    // (what was chosen for the settings of its project: " (Runden 15, Schwierigkeit 1.3)")
    auto chosen = [](const WorldInfo& w) {
        std::string list;
        for (const MatchSetting& m : w.settings.match)
            if (!m.name.starts_with("old:")) list += std::format("{}{} {}", list.empty() ? " (" : ", ", m.name, m.value);
        return list.empty() ? list : list + ")";
    };
    for (const WorldInfo& w : worlds)
        logInfo("  {:<20} seed {:<11} {} players   created {}   last played {}   {}, {}, forest {}, {}",
                pathToUtf8(w.dir.filename()), w.seed, w.players, w.created, w.lastPlayed.empty() ? "never" : w.lastPlayed,
                mountainsName(w.settings.mountains), std::string("lakes ") + lakesName(w.settings.lakes),
                treesName(w.settings.trees),
                w.settings.isMatch() ? std::format("{}, project {}{}", weatherName(w.settings.weather), w.project, chosen(w))
                                     : std::string(weatherName(w.settings.weather)));
}

} // namespace

int main() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    setHeadless(true); // errors only in the console, no MessageBox

    ServerConfig config;
    std::string world = kDefaultWorld;
    std::optional<uint32_t> seed;
    WorldSettings settings;
    bool settingsGiven = false;
    const std::pair<const char*, uint8_t*> settingOptions[] = {
        {"--mountains", &settings.mountains}, {"--valley-mountains", &settings.valleyMountains},
        {"--lakes", &settings.lakes},         {"--rivers", &settings.rivers},
        {"--trees", &settings.trees},         {"--weather", &settings.weather},
        {"--mode", &settings.mode}};
    const std::vector<std::string> args = utf8Arguments();
    const int argc = (int)args.size();
    auto arg = [&](int i) { return i < argc ? args[i].c_str() : ""; };
    std::string project; // --project NAME: new worlds get this project (game mode as a graph)
    for (int i = 1; i < argc; ++i) {
        const char* a = args[i].c_str();
        if (strcmp(a, "--port") == 0) {
            int port = atoi(arg(++i));
            if (port <= 0 || port > 65535) {
                logInfo("Invalid port.");
                return 1;
            }
            config.port = (uint16_t)port;
        } else if (strcmp(a, "--world") == 0) {
            world = arg(++i);
            if (world.empty()) {
                logInfo("--world needs a name or path.");
                return 1;
            }
        } else if (strcmp(a, "--random") == 0) {
            config.random = strtoull(arg(++i), nullptr, 10);
        } else if (strcmp(a, "--net-trouble") == 0) { // DELAY_MS JITTER_MS LOSS_PERCENT
            NetTrouble trouble;
            trouble.delayMs = std::clamp(atoi(arg(++i)), 0, 5000);
            trouble.jitterMs = std::clamp(atoi(arg(++i)), 0, 5000);
            trouble.loss = std::clamp((float)atof(arg(++i)) / 100.0f, 0.0f, 0.95f);
            setNetTrouble(trouble);
        } else if (strcmp(a, "--seed") == 0) {
            seed = (uint32_t)strtoul(arg(++i), nullptr, 10);
        } else if (auto o = std::ranges::find_if(settingOptions, [&](const auto& s) { return strcmp(a, s.first) == 0; });
                   o != std::end(settingOptions)) {
            const int level = atoi(arg(++i));
            if (level < 0 || level >= WorldSettings::kLevels) {
                logInfo("{} needs a level 0..{}.", a, WorldSettings::kLevels - 1);
                return 1;
            }
            *o->second = (uint8_t)level;
            settingsGiven = true;
        } else if (strcmp(a, "--day") == 0 || strcmp(a, "--night") == 0) {
            const int minutes = atoi(arg(++i));
            if (minutes < WorldSettings::kMinMinutes || minutes > WorldSettings::kMaxMinutes ||
                minutes % WorldSettings::kMinuteStep != 0) {
                logInfo("{} needs minutes from {} to {} in steps of {}.", a, WorldSettings::kMinMinutes,
                        WorldSettings::kMaxMinutes, WorldSettings::kMinuteStep);
                return 1;
            }
            (strcmp(a, "--day") == 0 ? settings.dayMinutes : settings.nightMinutes) = (uint16_t)minutes;
            settingsGiven = true;
        } else if (strcmp(a, "--setting") == 0) { // --setting NAME=NUMBER: a setting of the project for a new world
            const std::string text = arg(++i);
            const size_t equals = text.rfind('=');
            char* end = nullptr;
            const double value = equals == std::string::npos ? 0.0 : strtod(text.c_str() + equals + 1, &end);
            if (equals == std::string::npos || equals == 0 || end == text.c_str() + equals + 1 || *end != 0) {
                logInfo("--setting needs NAME=NUMBER, e.g. --setting Runden=15.");
                return 1;
            }
            std::erase_if(settings.match, [&](const MatchSetting& m) { return m.name == text.substr(0, equals); });
            settings.match.push_back({text.substr(0, equals), value});
            settingsGiven = true;
        } else if (strcmp(a, "--rounds") == 0 || strcmp(a, "--difficulty") == 0 || strcmp(a, "--prepare") == 0 ||
                   strcmp(a, "--area") == 0) {
            logInfo("{} is gone: rounds, difficulty, preparation time and the size of the area are settings of a project "
                    "now - --setting NAME=NUMBER (e.g. --setting Runden=15 --setting Schwierigkeit=1.3 --setting "
                    "Vorbereitung=240 --setting Gebiet=400).", a);
            return 1;
        } else if (strcmp(a, "--max-players") == 0) {
            config.maxPlayers = atoi(arg(++i));
        } else if (strcmp(a, "--project") == 0) {
            project = arg(++i);
        } else if (strcmp(a, "--ai") == 0) {
            config.ai = true;
        } else if (strcmp(a, "--exit-when-empty") == 0) { // end when the last player has left (editor: online test)
            config.exitWhenEmpty = true;
        } else if (strcmp(a, "--name") == 0) {
            config.name = arg(++i);
        } else if (strcmp(a, "--list-worlds") == 0) {
            listWorlds();
            return 0;
        } else if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0 || strcmp(a, "/?") == 0) {
            printUsage();
            return 0;
        } else {
            logInfo("Unknown option {}", a);
            printUsage();
            return 1;
        }
    }

    WorldStore store;
    std::string error;
    if (!store.open(worldPath(world), seed.value_or(kDefaultSeed), settings, error, project)) {
        logInfo("ERROR: {}", plainText(error));
        return 1;
    }
    if (store.isNew()) {
        logInfo("New world \"{}\" created (seed {}).", world, store.seed());
    } else {
        logInfo("World \"{}\" loaded (seed {}, created {}, {} players).", world, store.seed(), store.info().created,
                store.info().players);
        if (settingsGiven && !(settings == store.settings()))
            logInfo("Note: the world settings only apply to new worlds, \"{}\" keeps its saved ones.", world);
        if (seed && *seed != store.seed())
            logInfo("Note: --seed {} is ignored, the world already has seed {}. For a new world specify a "
                    "different name with --world.",
                    *seed, store.seed());
    }

    NetSystem net;
    Server server(config, store);
    g_server = &server;
#ifdef _WIN32
    SetConsoleCtrlHandler(onConsoleCtrl, TRUE);
#else
    struct sigaction sa{};
    sa.sa_handler = &onSignal;
    sigemptyset(&sa.sa_mask);
    for (int sig : {SIGINT, SIGTERM, SIGHUP}) sigaction(sig, &sa, nullptr);
    signal(SIGPIPE, SIG_IGN);
#endif

    // Read console input in its own thread, the main loop must not block
    std::thread([&server] {
        std::string line;
        while (std::getline(std::cin, line)) server.queueConsoleLine(line);
    }).detach();

    int result = server.run();
    g_server = nullptr;
    // Exit directly: the input thread still hangs in getline and holds a reference to the server.
    // Everything is already saved; release server.lock, then exit hard.
    store.close();
    exitImmediately(result);
}
