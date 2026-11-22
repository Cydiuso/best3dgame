// best3dgame_server – dedizierter Server für best3dgame.
//
// Aufruf: best3dgame_server[.exe] [--world NAME] [--port 8172] [--seed 1337] [--max-players 16] [--name "Mein Server"] [--ki]
//
// Eine Welt ist ein Ordner mit Seed und Spielständen (Ausrüstung, Tasche, Position). Ohne Pfadangabe liegt
// sie unter worlds/NAME neben dem Programm; gibt es sie noch nicht, wird sie mit --seed angelegt.
// Im Spiel unter "Mit Server verbinden" die Adresse dieses Rechners eintragen (z. B. 192.168.0.10:8172).
// Konsolenbefehle: status, save, kick <id|name>, quit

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

constexpr uint32_t kDefaultSeed = 1337; // wie im lokalen Spiel
constexpr const char* kDefaultWorld = "standard";

Server* g_server = nullptr;

#ifdef _WIN32
BOOL WINAPI onConsoleCtrl(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        if (g_server) g_server->requestStop();
        if (type == CTRL_CLOSE_EVENT) Sleep(1500); // dem Server Zeit zum Speichern und Abmelden geben
        return TRUE;
    }
    return FALSE;
}
#else
// Strg+C, kill, Terminal geschlossen: sauber speichern und beenden (requestStop setzt nur ein Flag)
void onSignal(int) {
    if (g_server) g_server->requestStop();
}
#endif

fs::path worldsDir() { return executableDir() / "worlds"; }

// Name -> worlds/Name neben dem Programm; Pfade (mit \ oder /) gelten so, wie sie dastehen
fs::path worldPath(const std::string& world) {
    if (world.find_first_of("\\/:") != std::string::npos) return pathFromUtf8(world);
    return worldsDir() / pathFromUtf8(world);
}

void printUsage() {
    logInfo("Aufruf: best3dgame_server [--world NAME] [--port N] [--seed N] [--max-players N] [--name TEXT]");
    logInfo("  --world        Welt laden oder anlegen: Name (unter {}) oder Pfad (Standard \"{}\")",
            pathToUtf8(worldsDir()), kDefaultWorld);
    logInfo("  --seed         Seed für eine neue Welt (Standard {})", kDefaultSeed);
    logInfo("  Einstellungen einer neuen Welt, Stufe 0..3 bzw. Minuten (Standard in Klammern):");
    logInfo("  --mountains    Berge: Hügelland, Mittelgebirge, (Gebirge), Hochgebirge");
    logInfo("  --valley-mountains  Berge im Tal: (keine), Hügel, einzelne Berge, viele Berge");
    logInfo("  --lakes        Seen: (keine), wenige, einige, viele");
    logInfo("  --rivers       Flüsse: (keine), Bäche, Bäche und Flüsse, dazu ein großer Strom");
    logInfo("  --trees        Wald: licht, (normal), dicht, Urwald");
    logInfo("  --weather      Wetter: (wechselhaft), meist sonnig, meist trüb, stürmisch");
    logInfo("  --day MIN      Tageslänge in Minuten, 5..720 in 5er-Schritten (15)");
    logInfo("  --night MIN    Nachtlänge in Minuten, ebenso (5)");
    logInfo("  --mode         Spielmodus: (0 freies Spiel), 1 Verteidigung (docs/KONZEPT.md); dazu Stufen 0..3:");
    logInfo("  --projekt      Projekt mit den Regeln der Partie (Editor, Bereich Logik); Standard: das Beispiel Verteidigung");
    logInfo("  --rounds       Runden: 5, (10), 15, 20      --difficulty  leicht, (normal), schwer, sehr schwer");
    logInfo("  --area         Gebiet: klein, (mittel), groß, riesig   --prepare  Vorbereitung 2, (3), 4, 5 min");
    logInfo("  --port         UDP-Port (Standard {})", kDefaultPort);
    logInfo("  --max-players  1..{} (Standard 16)", kMaxPlayers);
    logInfo("  --name         Name des Servers");
    logInfo("  --ki           KI im Chat: \"/ki ...\" startet Claude Code dieses Rechners (tools/mcp; Konsole: ki an|aus)");
    logInfo("  --list-worlds  vorhandene Welten anzeigen");
}

void listWorlds() {
    std::vector<WorldInfo> worlds = WorldStore::list(worldsDir());
    if (worlds.empty()) {
        logInfo("Keine Welten in {}.", pathToUtf8(worldsDir()));
        return;
    }
    logInfo("Welten in {}:", pathToUtf8(worldsDir()));
    for (const WorldInfo& w : worlds)
        logInfo("  {:<20} Seed {:<11} {} Spieler   angelegt {}   zuletzt gespielt {}   {}, {}, Wald {}, {}",
                pathToUtf8(w.dir.filename()), w.seed, w.players, w.created, w.lastPlayed.empty() ? "nie" : w.lastPlayed,
                mountainsName(w.settings.mountains), std::string("Seen ") + lakesName(w.settings.lakes),
                treesName(w.settings.trees),
                w.settings.defense() ? std::format("{}, Verteidigung {}, {}", weatherName(w.settings.weather),
                                                   roundsName(w.settings.rounds), difficultyName(w.settings.difficulty))
                                     : std::string(weatherName(w.settings.weather)));
}

} // namespace

int main() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    setHeadless(true); // Fehler nur in der Konsole, keine MessageBox

    ServerConfig config;
    std::string world = kDefaultWorld;
    std::optional<uint32_t> seed;
    WorldSettings settings;
    bool settingsGiven = false;
    const std::pair<const char*, uint8_t*> settingOptions[] = {
        {"--mountains", &settings.mountains}, {"--valley-mountains", &settings.valleyMountains},
        {"--lakes", &settings.lakes},         {"--rivers", &settings.rivers},
        {"--trees", &settings.trees},         {"--weather", &settings.weather},
        {"--mode", &settings.mode},           {"--rounds", &settings.rounds},
        {"--difficulty", &settings.difficulty}, {"--area", &settings.area},
        {"--prepare", &settings.prepare}};
    const std::vector<std::string> args = utf8Arguments();
    const int argc = (int)args.size();
    auto arg = [&](int i) { return i < argc ? args[i].c_str() : ""; };
    std::string project; // --projekt NAME: neue Welten bekommen dieses Projekt (Spielmodus als Graph)
    for (int i = 1; i < argc; ++i) {
        const char* a = args[i].c_str();
        if (strcmp(a, "--port") == 0) {
            int port = atoi(arg(++i));
            if (port <= 0 || port > 65535) {
                logInfo("Ungültiger Port.");
                return 1;
            }
            config.port = (uint16_t)port;
        } else if (strcmp(a, "--world") == 0) {
            world = arg(++i);
            if (world.empty()) {
                logInfo("--world braucht einen Namen oder Pfad.");
                return 1;
            }
        } else if (strcmp(a, "--seed") == 0) {
            seed = (uint32_t)strtoul(arg(++i), nullptr, 10);
        } else if (auto o = std::ranges::find_if(settingOptions, [&](const auto& s) { return strcmp(a, s.first) == 0; });
                   o != std::end(settingOptions)) {
            const int level = atoi(arg(++i));
            if (level < 0 || level >= WorldSettings::kLevels) {
                logInfo("{} braucht eine Stufe 0..{}.", a, WorldSettings::kLevels - 1);
                return 1;
            }
            *o->second = (uint8_t)level;
            settingsGiven = true;
        } else if (strcmp(a, "--day") == 0 || strcmp(a, "--night") == 0) {
            const int minutes = atoi(arg(++i));
            if (minutes < WorldSettings::kMinMinutes || minutes > WorldSettings::kMaxMinutes ||
                minutes % WorldSettings::kMinuteStep != 0) {
                logInfo("{} braucht Minuten von {} bis {} in {}er-Schritten.", a, WorldSettings::kMinMinutes,
                        WorldSettings::kMaxMinutes, WorldSettings::kMinuteStep);
                return 1;
            }
            (strcmp(a, "--day") == 0 ? settings.dayMinutes : settings.nightMinutes) = (uint16_t)minutes;
            settingsGiven = true;
        } else if (strcmp(a, "--max-players") == 0) {
            config.maxPlayers = atoi(arg(++i));
        } else if (strcmp(a, "--projekt") == 0) {
            project = arg(++i);
        } else if (strcmp(a, "--ki") == 0) {
            config.ki = true;
        } else if (strcmp(a, "--name") == 0) {
            config.name = arg(++i);
        } else if (strcmp(a, "--list-worlds") == 0) {
            listWorlds();
            return 0;
        } else if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0 || strcmp(a, "/?") == 0) {
            printUsage();
            return 0;
        } else {
            logInfo("Unbekannte Option {}", a);
            printUsage();
            return 1;
        }
    }

    WorldStore store;
    std::string error;
    if (!store.open(worldPath(world), seed.value_or(kDefaultSeed), settings, error, project)) {
        logInfo("FEHLER: {}", error);
        return 1;
    }
    if (store.isNew()) {
        logInfo("Neue Welt \"{}\" angelegt (Seed {}).", world, store.seed());
    } else {
        logInfo("Welt \"{}\" geladen (Seed {}, angelegt {}, {} Spieler).", world, store.seed(), store.info().created,
                store.info().players);
        if (settingsGiven && !(settings == store.settings()))
            logInfo("Hinweis: die Welteinstellungen gelten nur für neue Welten, \"{}\" behält ihre gespeicherten.", world);
        if (seed && *seed != store.seed())
            logInfo("Hinweis: --seed {} wird ignoriert, die Welt hat bereits Seed {}. Für eine neue Welt einen "
                    "anderen Namen mit --world angeben.",
                    *seed, store.seed());
    }

    NetSystem net;
    logInfo("Erzeuge Gelände ...");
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

    // Konsoleneingaben in einem eigenen Thread lesen, die Hauptschleife darf nicht blockieren
    std::thread([&server] {
        std::string line;
        while (std::getline(std::cin, line)) server.queueConsoleLine(line);
    }).detach();

    int result = server.run();
    g_server = nullptr;
    // Direkt beenden: der Eingabe-Thread hängt noch in getline und hält eine Referenz auf den Server.
    // Gespeichert ist bereits alles; server.lock freigeben, dann hart beenden.
    store.close();
    exitImmediately(result);
}
