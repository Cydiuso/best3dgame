// best3dgame_server – dedizierter Server für best3dgame.
//
// Aufruf: best3dgame_server.exe [--world NAME] [--port 27015] [--seed 1337] [--max-players 16] [--name "Mein Server"]
//
// Eine Welt ist ein Ordner mit Seed und Spielständen (Ausrüstung, Tasche, Position). Ohne Pfadangabe liegt
// sie unter worlds\NAME neben dieser .exe; gibt es sie noch nicht, wird sie mit --seed angelegt.
// Im Spiel unter "Mit Server verbinden" die Adresse dieses Rechners eintragen (z. B. 192.168.0.10:27015).
// Konsolenbefehle: status, save, kick <id|name>, quit

#include <windows.h>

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
#include "net/Socket.h"
#include "server/Server.h"
#include "server/WorldStore.h"

namespace fs = std::filesystem;

namespace {

constexpr uint32_t kDefaultSeed = 1337; // wie im lokalen Spiel
constexpr const char* kDefaultWorld = "standard";

Server* g_server = nullptr;

BOOL WINAPI onConsoleCtrl(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        if (g_server) g_server->requestStop();
        if (type == CTRL_CLOSE_EVENT) Sleep(1500); // dem Server Zeit zum Speichern und Abmelden geben
        return TRUE;
    }
    return FALSE;
}

// Ordner, in dem die .exe liegt
fs::path exeDir() {
    std::wstring buffer(MAX_PATH, L'\0');
    for (;;) {
        DWORD n = GetModuleFileNameW(nullptr, buffer.data(), (DWORD)buffer.size());
        if (n < buffer.size()) {
            buffer.resize(n);
            break;
        }
        buffer.resize(buffer.size() * 2);
    }
    return fs::path(buffer).parent_path();
}

fs::path worldsDir() { return exeDir() / "worlds"; }

// Name -> worlds\Name neben der .exe; Pfade (mit \ oder /) gelten so, wie sie dastehen
fs::path worldPath(const std::string& world) {
    if (world.find_first_of("\\/:") != std::string::npos) return pathFromUtf8(world);
    return worldsDir() / pathFromUtf8(world);
}

void printUsage() {
    logInfo("Aufruf: best3dgame_server [--world NAME] [--port N] [--seed N] [--max-players N] [--name TEXT]");
    logInfo("  --world        Welt laden oder anlegen: Name (unter {}) oder Pfad (Standard \"{}\")",
            pathToUtf8(worldsDir()), kDefaultWorld);
    logInfo("  --seed         Seed für eine neue Welt (Standard {}, wie im lokalen Spiel)", kDefaultSeed);
    logInfo("  --port         UDP-Port (Standard {})", kDefaultPort);
    logInfo("  --max-players  1..{} (Standard 16)", kMaxPlayers);
    logInfo("  --name         Name des Servers");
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
        logInfo("  {:<20} Seed {:<11} {} Spieler   angelegt {}", pathToUtf8(w.dir.filename()), w.seed, w.players,
                w.created);
}

} // namespace

int main() {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    setHeadless(true); // Fehler nur in der Konsole, keine MessageBox

    ServerConfig config;
    std::string world = kDefaultWorld;
    std::optional<uint32_t> seed;
    const std::vector<std::string> args = utf8Arguments();
    const int argc = (int)args.size();
    auto arg = [&](int i) { return i < argc ? args[i].c_str() : ""; };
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
        } else if (strcmp(a, "--max-players") == 0) {
            config.maxPlayers = atoi(arg(++i));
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
    if (!store.open(worldPath(world), seed.value_or(kDefaultSeed), error)) {
        logInfo("FEHLER: {}", error);
        return 1;
    }
    if (store.isNew()) {
        logInfo("Neue Welt \"{}\" angelegt (Seed {}).", world, store.seed());
    } else {
        logInfo("Welt \"{}\" geladen (Seed {}, angelegt {}, {} Spieler).", world, store.seed(), store.info().created,
                store.info().players);
        if (seed && *seed != store.seed())
            logInfo("Hinweis: --seed {} wird ignoriert, die Welt hat bereits Seed {}. Für eine neue Welt einen "
                    "anderen Namen mit --world angeben.",
                    *seed, store.seed());
    }

    NetSystem net;
    logInfo("Erzeuge Gelände ...");
    Server server(config, store);
    g_server = &server;
    SetConsoleCtrlHandler(onConsoleCtrl, TRUE);

    // Konsoleneingaben in einem eigenen Thread lesen, die Hauptschleife darf nicht blockieren
    std::thread([&server] {
        std::string line;
        while (std::getline(std::cin, line)) server.queueConsoleLine(line);
    }).detach();

    int result = server.run();
    g_server = nullptr;
    // Direkt beenden: der Eingabe-Thread hängt noch in getline und hält eine Referenz auf den Server.
    // Gespeichert ist bereits alles; server.lock verschwindet, wenn Windows das Handle beim Beenden schließt.
    fflush(stderr);
    ExitProcess((UINT)result);
}
