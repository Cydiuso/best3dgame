#include "core/Text.h"
#include "server/AiRunner.h"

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
    // Extension "Claude Code" of VS Code and relatives: newest version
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
    for (fs::path dir = exe; !dir.empty() && dir != dir.root_path(); dir = dir.parent_path()) // in the source tree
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

bool AiRunner::start(uint16_t port, const fs::path& logFile, std::string& error) {
    if (running()) return true;
    const fs::path claude = findClaude();
    if (claude.empty()) {
        error = trKey("AI: Claude Code not found (install it or set B3D_CLAUDE).");
        return false;
    }
    const fs::path node = findProgram("node");
    if (node.empty()) {
        error = trKey("AI: Node.js (node) not found – the MCP server needs it.");
        return false;
    }
    const fs::path script = findScript();
    if (script.empty()) {
        error = trKey("AI: MCP server (mcp/server.mjs) not found.");
        return false;
    }
    // Only the game's MCP server, no built-in tools (files, shell): Claude can only control the game
    const std::string config = std::format(
        "{{\"mcpServers\":{{\"best3dgame\":{{\"command\":{},\"args\":[{}],\"env\":{{\"B3D_PORT\":\"{}\"}}}}}}}}",
        jsonString(pathToUtf8(node)), jsonString(pathToUtf8(script)), port);
    const std::string prompt =
        "In the game best3dgame chat requests to you are waiting (\"/ki ...\"). Call wait_for_ai_message with "
        "timeout_seconds 3, carry out every request with the tools (if one is missing: server_commands and "
        "server_command) and answer every player briefly in the language of their message with chat_reply. Repeat "
        "that until wait_for_ai_message returns no more messages; then you are done.";
    std::vector<std::string> args = {"-p", prompt, "--mcp-config", config, "--strict-mcp-config", "--tools", "",
                                     "--allowedTools", "mcp__best3dgame", "--no-session-persistence"};
    if (const char* model = std::getenv("B3D_CLAUDE_MODEL"); model && *model) {
        args.push_back("--model");
        args.push_back(model);
    }
    return startProcess(claude, args, logFile, process_, error);
}
