#include "core/System.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <thread>

#ifdef _WIN32
#include <cwctype>
#include <windows.h>
#include <timeapi.h> // (after windows.h)
#else
#include <fcntl.h>
#include <pwd.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
extern char** environ;
#endif

namespace fs = std::filesystem;

namespace {
fs::path executableDirOverride; // setExecutableDir; empty = where the program lives
constexpr const char* kEngineName = "best3dgame";
std::string ownName = kEngineName;
fs::path    ownFolder; // setProgramName: the folder of a finished game; empty = the engine
} // namespace

void setProgramName(const std::string& name, const std::string& folder) {
    ownName = name;
    ownFolder = fs::path(std::u8string(folder.begin(), folder.end()));
}
const std::string& programName() { return ownName; }

void setExecutableDir(const fs::path& dir) { executableDirOverride = dir; }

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

void usePreciseWaiting() {
    timeBeginPeriod(1); // (Windows takes it back when the program ends)
#ifdef PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION
    // Windows 11 forgets it for a program whose windows are minimized: a host would send its ticks in pairs again
    PROCESS_POWER_THROTTLING_STATE state{.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION,
                                         .ControlMask = PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION, .StateMask = 0};
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &state, sizeof state);
#endif
}

void sleepMilliseconds(int ms) { Sleep((DWORD)ms); }

void sleepPrecisely(std::chrono::nanoseconds time) {
#ifdef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
    struct Timer {
        HANDLE handle = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        ~Timer() { if (handle) CloseHandle(handle); }
    };
    thread_local Timer timer;
    LARGE_INTEGER      due;
    due.QuadPart = -std::max<LONGLONG>(time.count() / 100, 1); // steps of 100 ns, negative: from now on
    if (timer.handle && SetWaitableTimer(timer.handle, &due, 0, nullptr, nullptr, FALSE)) {
        WaitForSingleObject(timer.handle, INFINITE);
        return;
    }
#endif
    Sleep((DWORD)std::max<long long>(time.count() / 1'000'000, 1)); // (before Windows 10 1803)
}

double threadSeconds() {
    FILETIME created, ended, kernel, user;
    if (!GetThreadTimes(GetCurrentThread(), &created, &ended, &kernel, &user)) return 0;
    const auto steps = [](const FILETIME& t) { return (double)(((uint64_t)t.dwHighDateTime << 32) | t.dwLowDateTime); };
    return (steps(kernel) + steps(user)) * 1e-7; // steps of 100 ns
}

std::string systemUserName() {
    wchar_t name[256] = {};
    DWORD size = 256;
    if (!GetUserNameW(name, &size)) return {};
    return toUtf8(name);
}

std::string systemLanguage() {
    wchar_t locale[LOCALE_NAME_MAX_LENGTH] = {}; // e.g. "de-DE"
    if (!GetUserDefaultLocaleName(locale, LOCALE_NAME_MAX_LENGTH)) return {};
    std::string code;
    for (const wchar_t* c = locale; *c && *c != L'-' && *c < 128; ++c) code += (char)towlower(*c);
    return code;
}

namespace {
fs::path configRoot() {
    wchar_t buffer[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, MAX_PATH);
    return (n > 0 && n < MAX_PATH) ? fs::path(buffer) : fs::path(".");
}
fs::path dataRoot() { return configRoot(); }
} // namespace

fs::path executableFile() {
    std::wstring buffer(MAX_PATH, L'\0');
    for (;;) {
        DWORD n = GetModuleFileNameW(nullptr, buffer.data(), (DWORD)buffer.size());
        if (n < buffer.size()) {
            buffer.resize(n);
            break;
        }
        buffer.resize(buffer.size() * 2);
    }
    return fs::path(buffer);
}

void exitImmediately(int code) {
    fflush(stdout);
    fflush(stderr);
    ExitProcess((UINT)code);
}

fs::path homeDir() {
    wchar_t buffer[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"USERPROFILE", buffer, MAX_PATH);
    return (n > 0 && n < MAX_PATH) ? fs::path(buffer) : fs::path();
}

fs::path findProgram(std::string_view name) {
    std::vector<wchar_t> buffer(32768);
    const DWORD n = GetEnvironmentVariableW(L"PATH", buffer.data(), (DWORD)buffer.size());
    if (n == 0 || n >= buffer.size()) return {};
    std::wstring path(buffer.data(), n);
    const fs::path base = fs::path(std::u8string(reinterpret_cast<const char8_t*>(name.data()), name.size()));
    for (size_t start = 0; start <= path.size();) {
        size_t end = path.find(L';', start);
        if (end == std::wstring::npos) end = path.size();
        if (end > start) {
            const fs::path dir(path.substr(start, end - start));
            for (const wchar_t* ext : {L".exe", L".cmd", L""}) {
                fs::path candidate = dir / base;
                candidate += ext;
                std::error_code ec;
                if (fs::is_regular_file(candidate, ec)) return candidate;
            }
        }
        start = end + 1;
    }
    return {};
}

namespace {
// One argument for the Windows command line (rules of CommandLineToArgvW): in quotes, backslashes before quotes doubled
void appendArgument(std::wstring& line, const std::wstring& arg) {
    if (!line.empty()) line += L' ';
    line += L'"';
    size_t backslashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            ++backslashes;
            continue;
        }
        line.append(c == L'"' ? backslashes * 2 + 1 : backslashes, L'\\');
        backslashes = 0;
        line += c;
    }
    line.append(backslashes * 2, L'\\');
    line += L'"';
}
std::wstring widen(const std::string& utf8) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size())).wstring();
}
} // namespace

bool startProcess(const fs::path& program, const std::vector<std::string>& args, const fs::path& outputFile,
                  ChildProcess& out, std::string& error) {
    SECURITY_ATTRIBUTES inherit{.nLength = sizeof(SECURITY_ATTRIBUTES), .lpSecurityDescriptor = nullptr,
                                .bInheritHandle = TRUE};
    HANDLE output = CreateFileW(outputFile.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE input = CreateFileW(L"NUL", GENERIC_READ, 0, &inherit, OPEN_EXISTING, 0, nullptr);
    if (output == INVALID_HANDLE_VALUE || input == INVALID_HANDLE_VALUE) {
        if (output != INVALID_HANDLE_VALUE) CloseHandle(output);
        if (input != INVALID_HANDLE_VALUE) CloseHandle(input);
        error = "Could not create the output file.";
        return false;
    }
    // .cmd/.bat (e.g. from npm) only run through cmd.exe
    std::wstring line;
    const std::wstring ext = program.extension().wstring();
    const bool script = _wcsicmp(ext.c_str(), L".cmd") == 0 || _wcsicmp(ext.c_str(), L".bat") == 0;
    if (script) line = L"cmd.exe /d /s /c \"";
    appendArgument(line, program.wstring());
    for (const std::string& a : args) appendArgument(line, widen(a));
    if (script) line += L'"';
    STARTUPINFOW startup{.cb = sizeof(STARTUPINFOW)};
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = input;
    startup.hStdOutput = output;
    startup.hStdError = output;
    PROCESS_INFORMATION info{};
    const BOOL ok = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr,
                                   &startup, &info);
    CloseHandle(output);
    CloseHandle(input);
    if (!ok) {
        error = std::string("Could not start the program (error ") + std::to_string(GetLastError()) + ").";
        return false;
    }
    CloseHandle(info.hThread);
    out.handle = (intptr_t)info.hProcess;
    return true;
}

bool processRunning(ChildProcess& process) {
    if (process.handle == 0) return false;
    if (WaitForSingleObject((HANDLE)process.handle, 0) == WAIT_TIMEOUT) return true;
    CloseHandle((HANDLE)process.handle);
    process.handle = 0;
    return false;
}

void stopProcess(ChildProcess& process) {
    if (process.handle == 0) return;
    TerminateProcess((HANDLE)process.handle, 1);
    WaitForSingleObject((HANDLE)process.handle, 2000);
    CloseHandle((HANDLE)process.handle);
    process.handle = 0;
}

#else

LocalTime localTime() {
    time_t now = time(nullptr);
    tm t{};
    localtime_r(&now, &t);
    return {t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec};
}

void usePreciseWaiting() {}

void sleepPrecisely(std::chrono::nanoseconds time) { std::this_thread::sleep_for(time); }

double threadSeconds() {
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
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

std::string systemLanguage() {
    // The first of these that is set decides, e.g. "de_DE.UTF-8"; "C" and "POSIX" name no language
    for (const char* variable : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        const char* value = getenv(variable);
        if (!value || !*value) continue;
        std::string code;
        for (const char* c = value; *c && *c != '_' && *c != '.' && *c != '@'; ++c)
            code += (char)(*c >= 'A' && *c <= 'Z' ? *c + 32 : *c);
        if (code == "c" || code == "posix") return {};
        return code;
    }
    return {};
}

namespace {
fs::path configRoot() {
    if (const char* xdg = getenv("XDG_CONFIG_HOME"); xdg && *xdg == '/') return fs::path(xdg);
    if (const char* home = getenv("HOME"); home && *home) return fs::path(home) / ".config";
    if (const passwd* pw = getpwuid(getuid()); pw && pw->pw_dir) return fs::path(pw->pw_dir) / ".config";
    return fs::path(".");
}

fs::path dataRoot() {
    if (const char* xdg = getenv("XDG_DATA_HOME"); xdg && *xdg == '/') return fs::path(xdg);
    if (const char* home = getenv("HOME"); home && *home) return fs::path(home) / ".local" / "share";
    if (const passwd* pw = getpwuid(getuid()); pw && pw->pw_dir) return fs::path(pw->pw_dir) / ".local" / "share";
    return fs::path(".");
}
} // namespace

fs::path executableFile() {
    std::error_code ec;
    const fs::path exe = fs::read_symlink("/proc/self/exe", ec);
    return ec ? fs::current_path(ec) / kEngineName : exe;
}

void exitImmediately(int code) {
    fflush(stdout);
    fflush(stderr);
    _exit(code);
}

fs::path homeDir() {
    if (const char* home = getenv("HOME"); home && *home) return fs::path(home);
    if (const passwd* pw = getpwuid(getuid()); pw && pw->pw_dir) return fs::path(pw->pw_dir);
    return {};
}

fs::path findProgram(std::string_view name) {
    const char* path = getenv("PATH");
    if (!path) return {};
    const std::string list = path;
    for (size_t start = 0; start <= list.size();) {
        size_t end = list.find(':', start);
        if (end == std::string::npos) end = list.size();
        if (end > start) {
            const fs::path candidate = fs::path(list.substr(start, end - start)) / std::string(name);
            if (access(candidate.c_str(), X_OK) == 0 && !fs::is_directory(candidate)) return candidate;
        }
        start = end + 1;
    }
    return {};
}

bool startProcess(const fs::path& program, const std::vector<std::string>& args, const fs::path& outputFile,
                  ChildProcess& out, std::string& error) {
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&actions, 1, outputFile.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    posix_spawn_file_actions_adddup2(&actions, 1, 2);
    std::vector<char*> argv;
    std::string programName = program.string();
    argv.push_back(programName.data());
    std::vector<std::string> copies = args; // posix_spawn wants char*, not const
    for (std::string& a : copies) argv.push_back(a.data());
    argv.push_back(nullptr);
    pid_t pid = 0;
    const int result = posix_spawn(&pid, programName.c_str(), &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    if (result != 0) {
        error = std::string("Could not start the program (error ") + std::to_string(result) + ").";
        return false;
    }
    out.handle = pid;
    return true;
}

bool processRunning(ChildProcess& process) {
    if (process.handle == 0) return false;
    int status = 0;
    if (waitpid((pid_t)process.handle, &status, WNOHANG) == 0) return true;
    process.handle = 0;
    return false;
}

void stopProcess(ChildProcess& process) {
    if (process.handle == 0) return;
    kill((pid_t)process.handle, SIGTERM);
    int status = 0;
    for (int i = 0; i < 20 && waitpid((pid_t)process.handle, &status, WNOHANG) == 0; ++i) sleepMilliseconds(50);
    if (waitpid((pid_t)process.handle, &status, WNOHANG) == 0) {
        kill((pid_t)process.handle, SIGKILL);
        waitpid((pid_t)process.handle, &status, 0);
    }
    process.handle = 0;
}

#endif

// --- The same everywhere ---
fs::path executableDir() { return executableDirOverride.empty() ? executableFile().parent_path() : executableDirOverride; }

fs::path userConfigDir() { return ownFolder.empty() ? configRoot() : configRoot() / ownFolder; }
fs::path userDataDir() { return ownFolder.empty() ? dataRoot() : dataRoot() / ownFolder; }
fs::path programConfigDir() { return ownFolder.empty() ? configRoot() / kEngineName : userConfigDir(); }
fs::path programDataDir() { return ownFolder.empty() ? dataRoot() / kEngineName : userDataDir(); }

std::optional<std::vector<uint8_t>> readFileBytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return std::nullopt;
    const std::streamoff size = in.tellg();
    if (size < 0) return std::nullopt; // (a folder on Linux opens, but has no size)
    std::vector<uint8_t> bytes((size_t)size);
    in.seekg(0);
    in.read((char*)bytes.data(), size);
    bytes.resize((size_t)std::max<std::streamsize>(in.gcount(), 0)); // (it became shorter meanwhile)
    return bytes;
}
