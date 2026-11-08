#include "core/Log.h"

#include <windows.h>

#include <cstdio>
#include <string>

static bool g_headless = false;

void setHeadless(bool headless) { g_headless = headless; }
bool isHeadless() { return g_headless; }

void logMessage(std::string_view message) {
    fprintf(stderr, "%.*s\n", (int)message.size(), message.data());
}

void fatalMessage(std::string_view message) {
    const std::string text(message); // nullterminiert für die WinAPI
    fprintf(stderr, "FEHLER: %s\n", text.c_str());
    if (!g_headless) MessageBoxA(nullptr, text.c_str(), "best3dgame - Fehler", MB_ICONERROR | MB_OK);
    ExitProcess(1);
}
