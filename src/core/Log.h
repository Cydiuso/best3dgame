#pragma once

#include <format>
#include <string>
#include <string_view>
#include <utility>

// Errors only on stderr instead of a MessageBox (for automated test runs)
void setHeadless(bool headless);
bool isHeadless();
// Linux: dialog for fatal errors (the game sets it, the server does not). Windows always uses a MessageBox.
void setFatalDialog(void (*show)(const char* message));

void logMessage(std::string_view message);
std::string recentLog(); // the last lines of this program (for a report of the player), newest last
[[noreturn]] void fatalMessage(std::string_view message);

// logInfo("GPU: {}", name)
template <class... Args>
void logInfo(std::format_string<Args...> fmt, Args&&... args) {
    logMessage(std::format(fmt, std::forward<Args>(args)...));
}

// Shows the error and exits the program.
template <class... Args>
[[noreturn]] void fatal(std::format_string<Args...> fmt, Args&&... args) {
    fatalMessage(std::format(fmt, std::forward<Args>(args)...));
}
