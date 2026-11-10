#include "core/System.h"

#include <cstdio>
#include <cstdlib>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
#include <pwd.h>
#include <time.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

#ifdef _WIN32

namespace {
std::string toUtf8(const wchar_t* wide) {
    int bytes = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    if (bytes <= 1) return {};
    std::string s((size_t)bytes - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, s.data(), bytes, nullptr, nullptr);
    return s;
}
} // namespace

LocalTime localTime() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    return {t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond};
}

void sleepMilliseconds(int ms) { Sleep((DWORD)ms); }

std::string systemUserName() {
    wchar_t name[256] = {};
    DWORD size = 256;
    if (!GetUserNameW(name, &size)) return {};
    return toUtf8(name);
}

fs::path userConfigDir() {
    wchar_t buffer[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, MAX_PATH);
    return (n > 0 && n < MAX_PATH) ? fs::path(buffer) : fs::path(".");
}

fs::path userDataDir() { return userConfigDir(); }

fs::path executableDir() {
    std::wstring buffer(MAX_PATH, L'\0');
    for (;;) {
        DWORD n = GetModuleFileNameW(nullptr, buffer.data(), (DWORD)buffer.size());
        if (n < buffer.size()) {
            buffer.resize(n);
            break;
        }
        buffer.resize(buffer.size() * 2);
    }
    return fs::path(buffer).parent_path();
}

void exitImmediately(int code) {
    fflush(stdout);
    fflush(stderr);
    ExitProcess((UINT)code);
}

#else

LocalTime localTime() {
    time_t now = time(nullptr);
    tm t{};
    localtime_r(&now, &t);
    return {t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec};
}

void sleepMilliseconds(int ms) {
    timespec ts{.tv_sec = ms / 1000, .tv_nsec = (long)(ms % 1000) * 1000000L};
    while (nanosleep(&ts, &ts) != 0) {
    }
}

std::string systemUserName() {
    if (const passwd* pw = getpwuid(getuid()); pw && pw->pw_name) return pw->pw_name;
    if (const char* user = getenv("USER")) return user;
    return {};
}

fs::path userConfigDir() {
    if (const char* xdg = getenv("XDG_CONFIG_HOME"); xdg && *xdg == '/') return fs::path(xdg);
    if (const char* home = getenv("HOME"); home && *home) return fs::path(home) / ".config";
    if (const passwd* pw = getpwuid(getuid()); pw && pw->pw_dir) return fs::path(pw->pw_dir) / ".config";
    return fs::path(".");
}

fs::path userDataDir() {
    if (const char* xdg = getenv("XDG_DATA_HOME"); xdg && *xdg == '/') return fs::path(xdg);
    if (const char* home = getenv("HOME"); home && *home) return fs::path(home) / ".local" / "share";
    if (const passwd* pw = getpwuid(getuid()); pw && pw->pw_dir) return fs::path(pw->pw_dir) / ".local" / "share";
    return fs::path(".");
}

fs::path executableDir() {
    std::error_code ec;
    fs::path exe = fs::read_symlink("/proc/self/exe", ec);
    return ec ? fs::current_path(ec) : exe.parent_path();
}

void exitImmediately(int code) {
    fflush(stdout);
    fflush(stderr);
    _exit(code);
}

#endif
