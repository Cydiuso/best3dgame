#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

#include "core/System.h"

// Startet die KI des Hosts für den Spiel-Chat: Claude Code ohne Fenster ("claude -p"), nur mit dem MCP-Server des
// Spiels (tools/mcp/server.mjs) als Werkzeug. Claude holt die "/ki"-Wünsche ab, führt sie aus, antwortet im Chat und
// beendet sich, wenn nichts mehr ansteht. Es arbeitet die Anmeldung des Hosts (kein API-Schlüssel, keine Zusatzkosten).
//
// Gesucht werden: $B3D_CLAUDE, "claude" im PATH, ~/.local/bin, ~/.claude/local und die Claude-Code-Erweiterung von
// VS Code (bzw. VSCodium/Cursor); dazu "node" im PATH und das Skript neben dem Programm (mcp/server.mjs, CMake kopiert es)
// bzw. im Quellbaum (tools/mcp/server.mjs).
class KiRunner {
public:
    ~KiRunner() { stopProcess(process_); }

    // Startet Claude für den Spielserver auf port; Ausgabe nach logFile. false + Grund (für den Chat)
    bool start(uint16_t port, const std::filesystem::path& logFile, std::string& error);
    bool running() { return processRunning(process_); }
    void stop() { stopProcess(process_); }

private:
    ChildProcess process_;
};
