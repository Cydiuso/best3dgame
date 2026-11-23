#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

#include "core/System.h"

// Starts the host's AI for the game chat: Claude Code without a window ("claude -p"), only with the game's MCP server
// (tools/mcp/server.mjs) as a tool. Claude fetches the "/ki" requests, carries them out, answers in the chat and exits
// when nothing is pending anymore. It uses the host's login (no API key, no extra cost).
//
// Searched for: $B3D_CLAUDE, "claude" in PATH, ~/.local/bin, ~/.claude/local and the Claude Code extension of VS Code
// (or VSCodium/Cursor); plus "node" in PATH and the script next to the program (mcp/server.mjs, CMake copies it) or in
// the source tree (tools/mcp/server.mjs).
class AiRunner {
public:
    ~AiRunner() { stopProcess(process_); }

    // Starts Claude for the game server on port; output to logFile. false + reason (for the chat)
    bool start(uint16_t port, const std::filesystem::path& logFile, std::string& error);
    bool running() { return processRunning(process_); }
    void stop() { stopProcess(process_); }

private:
    ChildProcess process_;
};
