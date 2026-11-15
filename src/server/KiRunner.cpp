#include "server/KiRunner.h"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <vector>

#include "server/WorldStore.h" // pathToUtf8

namespace fs = std::filesystem;

namespace {

#ifdef _WIN32
constexpr const char* kExe = ".exe";
#else
constexpr const char* kExe = "";
#endif

bool isFile(const fs::path& p) {
    std::error_code ec;
    return !p.empty() && fs::is_regular_file(p, ec);
}

fs::path findClaude() {
    if (const char* fixed = std::getenv("B3D_CLAUDE"); fixed && *fixed) return fs::path(reinterpret_cast<const char8_t*>(fixed));
    if (fs::path p = findProgram("claude"); !p.empty()) return p;
    const fs::path home = homeDir();
    if (home.empty()) return {};
    for (const fs::path& p : {home / ".local" / "bin" / (std::string("claude") + kExe),
                              home / ".claude" / "local" / (std::string("claude") + kExe)})
        if (isFile(p)) return p;
    // Erweiterung "Claude Code" von VS Code und Verwandten: neueste Version
    std::vector<fs::path> found;
    for (const char* editor : {".vscode", ".vscode-oss", ".vscode-insiders", ".cursor", ".windsurf"}) {
        std::error_code ec;
        for (const fs::directory_entry& e : fs::directory_iterator(home / editor / "extensions", ec)) {
            const std::string name = e.path().filename().string();
            if (!name.starts_with("anthropic.claude-code-")) continue;
            const fs::path binary = e.path() / "resources" / "native-binary" / (std::string("claude") + kExe);
            if (isFile(binary)) found.push_back(binary);
        }
    }
    std::ranges::sort(found);
    return found.empty() ? fs::path() : found.back();
}

fs::path findScript() {
    const fs::path exe = executableDir();
    if (fs::path p = exe / "mcp" / "server.mjs"; isFile(p)) return p;
    for (fs::path dir = exe; !dir.empty() && dir != dir.root_path(); dir = dir.parent_path()) // im Quellbaum
        if (fs::path p = dir / "tools" / "mcp" / "server.mjs"; isFile(p)) return p;
    return {};
}

std::string jsonString(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + "\"";
}

} // namespace

bool KiRunner::start(uint16_t port, const fs::path& logFile, std::string& error) {
    if (running()) return true;
    const fs::path claude = findClaude();
    if (claude.empty()) {
        error = "Claude Code nicht gefunden (installieren oder B3D_CLAUDE setzen).";
        return false;
    }
    const fs::path node = findProgram("node");
    if (node.empty()) {
        error = "Node.js (node) nicht gefunden – der MCP-Server braucht es.";
        return false;
    }
    const fs::path script = findScript();
    if (script.empty()) {
        error = "MCP-Server (mcp/server.mjs) nicht gefunden.";
        return false;
    }
    // Nur der MCP-Server des Spiels, keine eingebauten Werkzeuge (Dateien, Shell): Claude kann nur das Spiel steuern
    const std::string config = std::format(
        "{{\"mcpServers\":{{\"best3dgame\":{{\"command\":{},\"args\":[{}],\"env\":{{\"B3D_PORT\":\"{}\"}}}}}}}}",
        jsonString(pathToUtf8(node)), jsonString(pathToUtf8(script)), port);
    const std::string prompt =
        "Im Spiel best3dgame warten Chat-Wünsche an dich (\"/ki ...\"). Rufe warte_auf_ki_nachricht mit "
        "timeout_sekunden 3 auf, führe jeden Wunsch mit den Werkzeugen aus (fehlt eins: server_befehle und server_befehl) "
        "und antworte jedem Spieler kurz auf Deutsch "
        "mit chat_antworten. Wiederhole das, bis warte_auf_ki_nachricht keine Nachrichten mehr liefert; dann bist du "
        "fertig.";
    std::vector<std::string> args = {"-p", prompt, "--mcp-config", config, "--strict-mcp-config", "--tools", "",
                                     "--allowedTools", "mcp__best3dgame", "--no-session-persistence"};
    if (const char* model = std::getenv("B3D_CLAUDE_MODEL"); model && *model) {
        args.push_back("--model");
        args.push_back(model);
    }
    return startProcess(claude, args, logFile, process_, error);
}
