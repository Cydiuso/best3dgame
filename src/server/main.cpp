// best3dgame_server – dedicated server for best3dgame.
//
// Usage: best3dgame_server[.exe] [--world NAME] [--port 8172] [--seed 1337] [--max-players 16] [--name "My server"]
// [--ai]
//
// A world is a folder with seed and save states (equipment, bag, position). Without a path it lies under worlds/NAME
// next to the program; if it does not exist yet, it is created with --seed.
// In the game, enter the address of this machine under "Mit Server verbinden" (e.g. 192.168.0.10:8172).
// The server of a finished game (exported by the editor, logic/FinishedGame.h) is this program under another name: every
// new world plays the project of that game.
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
#include "logic/FinishedGame.h"
#include "logic/Project.h"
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
    logInfo("  --project      a new world plays this project: its name, or the path of its folder. It says what the world is made");
    logInfo("                 of (map or landscape, weather, rules); without: a flat bare ground without rules");
    logInfo("  --setting NAME=NUMBER  a setting of the project for this world, e.g. --setting Runden=15 (several: one");
    logInfo("                 option each; without: the standard of the project; later: server API command setting). A name like");
    logInfo("                 TEMPLATE.field puts the number into this field of a template, e.g. \"Tal.mountains=3\"");
    logInfo("  --mode         0 no project, 1 the project (as --project; without a name: the example Verteidigung)");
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
        logInfo("  {:<20} seed {:<11} {} players   created {}   last played {}   {}", pathToUtf8(w.dir.filename()), w.seed,
                w.players, w.created, w.lastPlayed.empty() ? "never" : w.lastPlayed,
                w.settings.isMatch() ? std::format("project {}{}", w.project, chosen(w)) : std::string("no project"));
}

} // namespace

int main() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    setHeadless(true); // errors only in the console, no MessageBox
    if (std::string problem; !startFinishedGame(problem)) {
        logInfo("{}", problem);
        return 1;
    }
    usePreciseWaiting();

    ServerConfig config;
    std::string world = kDefaultWorld;
    std::optional<uint32_t> seed;
    WorldSettings settings;
    bool settingsGiven = false;
    const std::vector<std::string> args = utf8Arguments();
    const int argc = (int)args.size();
    auto arg = [&](int i) { return i < argc ? args[i].c_str() : ""; };
    std::string project; // --project NAME or PATH: new worlds get this project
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
        } else if (strcmp(a, "--mode") == 0) {
            settings.mode = atoi(arg(++i)) != 0 ? 1 : 0;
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
        } else if (std::ranges::any_of(std::initializer_list<const char*>{"--mountains", "--valley-mountains", "--lakes", "--rivers",
                                       "--trees", "--weather", "--day", "--night"}, [&](const char* old) { return strcmp(a, old) == 0; })) {
            logInfo("{} is gone: what a world is made of is said by the landscape template of its project - and by its settings, "
                    "--setting NAME=NUMBER (e.g. --setting Berge=3), or --setting TEMPLATE.field=NUMBER.", a);
            return 1;
        } else if (strcmp(a, "--max-players") == 0) {
            config.maxPlayers = atoi(arg(++i));
        } else if (strcmp(a, "--project") == 0) {
            project = projectFromArgument(arg(++i));
            settings.mode = 1;
            settingsGiven = true;
        } else if (strcmp(a, "--ai") == 0) {
            config.ai = true;
        } else if (strcmp(a, "--try-scene") == 0) { // the rules begin with this scene of the project (editor)
            config.tryScene = arg(++i);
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

    if (const FinishedGame* game = finishedGame()) {
        project = game->project;
        settings.mode = 1;
        if (config.name == ServerConfig{}.name) config.name = game->name + " Server";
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
