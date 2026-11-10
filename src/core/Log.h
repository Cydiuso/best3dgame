#pragma once

#include <format>
#include <string_view>
#include <utility>

// Fehler nur auf stderr statt MessageBox (für automatische Testläufe)
void setHeadless(bool headless);
bool isHeadless();
// Linux: Dialog für fatale Fehler (das Spiel setzt ihn, der Server nicht). Windows nimmt immer eine MessageBox.
void setFatalDialog(void (*show)(const char* message));

void logMessage(std::string_view message);
[[noreturn]] void fatalMessage(std::string_view message);

// logInfo("GPU: {}", name)
template <class... Args>
void logInfo(std::format_string<Args...> fmt, Args&&... args) {
    logMessage(std::format(fmt, std::forward<Args>(args)...));
}

// Zeigt den Fehler an und beendet das Programm.
template <class... Args>
[[noreturn]] void fatal(std::format_string<Args...> fmt, Args&&... args) {
    fatalMessage(std::format(fmt, std::forward<Args>(args)...));
}
