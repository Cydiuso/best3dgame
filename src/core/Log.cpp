#include "core/Log.h"

#ifdef _WIN32
#include <windows.h>
#endif
#ifdef __ANDROID__
#include <android/log.h> // Android hat keine Konsole: Ausgaben ins Systemprotokoll (adb logcat -s best3dgame)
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
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_INFO, "best3dgame", "%.*s", (int)message.size(), message.data());
#else
    fprintf(stderr, "%.*s\n", (int)message.size(), message.data());
#endif
}

void fatalMessage(std::string_view message) {
    const std::string text(message); // nullterminiert für die Betriebssystem-Aufrufe
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_ERROR, "best3dgame", "FEHLER: %s", text.c_str());
#else
    fprintf(stderr, "FEHLER: %s\n", text.c_str());
#endif
    if (!g_headless) {
#ifdef _WIN32
        MessageBoxA(nullptr, text.c_str(), "best3dgame - Fehler", MB_ICONERROR | MB_OK);
#else
        if (g_fatalDialog) g_fatalDialog(text.c_str());
#endif
    }
    exitImmediately(1);
}
