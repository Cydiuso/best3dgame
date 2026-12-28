#include "core/Log.h"

#ifdef _WIN32
#include <windows.h>
#endif
#ifdef __ANDROID__
#include <android/log.h> // Android has no console: output goes to the system log (adb logcat -s best3dgame)
#endif

#include <cstdio>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>

#include "core/System.h"

static bool g_headless = false;
static void (*g_fatalDialog)(const char*) = nullptr;

void setHeadless(bool headless) { g_headless = headless; }
bool isHeadless() { return g_headless; }
void setFatalDialog(void (*show)(const char* message)) { g_fatalDialog = show; }

namespace {
constexpr size_t kKeptLines = 4000;
// (the server of a hosted game logs from its own thread; never destroyed: something may still log while exiting)
struct Kept {
    std::mutex              mutex;
    std::deque<std::string> lines;
};
Kept& kept() {
    static Kept& all = *new Kept;
    return all;
}
} // namespace

std::string recentLog() {
    const std::lock_guard lock(kept().mutex);
    std::string text;
    for (const std::string& line : kept().lines) text += line + "\n";
    return text;
}

void logMessage(std::string_view message) {
    {
        const std::lock_guard lock(kept().mutex);
        if (kept().lines.size() >= kKeptLines) kept().lines.pop_front();
        kept().lines.emplace_back(message);
    }
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_INFO, "best3dgame", "%.*s", (int)message.size(), message.data());
#else
    fprintf(stderr, "%.*s\n", (int)message.size(), message.data());
#endif
}

void fatalMessage(std::string_view message) {
    const std::string text(message); // null-terminated for the operating system calls
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_ERROR, "best3dgame", "ERROR: %s", text.c_str());
#else
    fprintf(stderr, "ERROR: %s\n", text.c_str());
#endif
    if (!g_headless) {
#ifdef _WIN32
        const auto wide = [](const std::string& utf8) {
            return std::filesystem::path(std::u8string(utf8.begin(), utf8.end())).wstring();
        };
        MessageBoxW(nullptr, wide(text).c_str(), wide(programName()).c_str(), MB_ICONERROR | MB_OK);
#else
        if (g_fatalDialog) g_fatalDialog(text.c_str());
#endif
    }
    exitImmediately(1);
}
