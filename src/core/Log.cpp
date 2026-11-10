#include "core/Log.h"

#ifdef _WIN32
#include <windows.h>
#endif

#include <cstdio>
#include <string>

#include "core/System.h"

static bool g_headless = false;
static void (*g_fatalDialog)(const char*) = nullptr;

void setHeadless(bool headless) { g_headless = headless; }
bool isHeadless() { return g_headless; }
void setFatalDialog(void (*show)(const char* message)) { g_fatalDialog = show; }

void logMessage(std::string_view message) {
    fprintf(stderr, "%.*s\n", (int)message.size(), message.data());
}

void fatalMessage(std::string_view message) {
    const std::string text(message); // nullterminiert für die Betriebssystem-Aufrufe
    fprintf(stderr, "FEHLER: %s\n", text.c_str());
    if (!g_headless) {
#ifdef _WIN32
        MessageBoxA(nullptr, text.c_str(), "best3dgame - Fehler", MB_ICONERROR | MB_OK);
#else
        if (g_fatalDialog) g_fatalDialog(text.c_str());
#endif
    }
    exitImmediately(1);
}
