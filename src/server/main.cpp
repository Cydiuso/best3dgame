// best3dgame_server – dedizierter Server für best3dgame.
//
// Aufruf: best3dgame_server.exe [--port 27015] [--seed 1337] [--max-players 16] [--name "Mein Server"]
//
// Im Spiel unter "Mit Server verbinden" die Adresse dieses Rechners eintragen (z. B. 192.168.0.10:27015).
// Konsolenbefehle: status, kick <id|name>, quit

#include <windows.h>

#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include "core/CommandLine.h"
#include "core/Log.h"
#include "net/Socket.h"
#include "server/Server.h"

namespace {

Server* g_server = nullptr;

BOOL WINAPI onConsoleCtrl(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        if (g_server) g_server->requestStop();
        if (type == CTRL_CLOSE_EVENT) Sleep(500); // dem Server Zeit zum Abmelden der Clients geben
        return TRUE;
    }
    return FALSE;
}

void printUsage() {
    logInfo("Aufruf: best3dgame_server [--port N] [--seed N] [--max-players N] [--name TEXT]");
    logInfo("  --port         UDP-Port (Standard {})", kDefaultPort);
    logInfo("  --seed         Seed der Welt (Standard 1337, wie im lokalen Spiel)");
    logInfo("  --max-players  1..{} (Standard 16)", kMaxPlayers);
    logInfo("  --name         Name des Servers");
}

} // namespace

int main() {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    setHeadless(true); // Fehler nur in der Konsole, keine MessageBox

    ServerConfig config;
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
        } else if (strcmp(a, "--seed") == 0) {
            config.seed = (uint32_t)strtoul(arg(++i), nullptr, 10);
        } else if (strcmp(a, "--max-players") == 0) {
            config.maxPlayers = atoi(arg(++i));
        } else if (strcmp(a, "--name") == 0) {
            config.name = arg(++i);
        } else if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0 || strcmp(a, "/?") == 0) {
            printUsage();
            return 0;
        } else {
            logInfo("Unbekannte Option {}", a);
            printUsage();
            return 1;
        }
    }

    NetSystem net;
    logInfo("Erzeuge Welt (Seed {}) ...", config.seed);
    Server server(config);
    g_server = &server;
    SetConsoleCtrlHandler(onConsoleCtrl, TRUE);

    // Konsoleneingaben in einem eigenen Thread lesen, die Hauptschleife darf nicht blockieren
    std::thread([&server] {
        std::string line;
        while (std::getline(std::cin, line)) server.queueConsoleLine(line);
    }).detach();

    int result = server.run();
    g_server = nullptr;
    // Direkt beenden: der Eingabe-Thread hängt noch in getline und hält eine Referenz auf den Server
    fflush(stderr);
    ExitProcess((UINT)result);
}
