#pragma once

#include <cstdint>
#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Operating system helpers for game and server (Windows and Linux)

struct LocalTime {
    int year = 0, month = 0, day = 0;
    int hour = 0, minute = 0, second = 0;
};
LocalTime localTime();

// Once at the start of a program: waiting (sleepMilliseconds, a socket, a thread) then ends about on time. Without it Windows
// wakes a waiting thread only every 15.6 ms: a frame limit of 60 gave 48 pictures a second, every third one twice as long, and
// the ticks of a server came in pairs. Nothing to do on Linux.
void usePreciseWaiting();

void sleepMilliseconds(int ms);
// Waits this long, about half a millisecond too long at most (sleepMilliseconds(1) may take two)
void sleepPrecisely(std::chrono::nanoseconds time);

// Seconds the calling thread has computed so far, without the time it waited for a free core (steps of about 16 ms on Windows).
// Tells what is slow by itself from what only stood still because the machine was busy
double threadSeconds();

// Login name of the user (UTF-8), empty if unknown
std::string systemUserName();
// Language the user has set in the system as a two-letter code ("de", "en", ...), empty if unknown
std::string systemLanguage();

// A whole file in one read (a stream read character by character takes a second for 100 MB). Empty optional: cannot be read
std::optional<std::vector<uint8_t>> readFileBytes(const std::filesystem::path& path);

// What this program is called where a player reads it (its window, a message of the system): "best3dgame", or the name of
// a finished game (logic/FinishedGame.h). `folder` is the name of its own folder for settings and data: a finished game
// neither reads nor touches those of the engine or of another game. Once at the start, before anything asks for a folder
void               setProgramName(const std::string& name, const std::string& folder);
const std::string& programName();

// Folder for this user's settings: %LOCALAPPDATA% or $XDG_CONFIG_HOME or ~/.config - of a finished game its own folder in there
std::filesystem::path userConfigDir();

// Folder for this user's data (e.g. hosted worlds): %LOCALAPPDATA% or $XDG_DATA_HOME or ~/.local/share (likewise)
std::filesystem::path userDataDir();

// Where in them the settings, worlds, reports ... lie: the folder "best3dgame", or right in the own folder of a finished game
std::filesystem::path programConfigDir();
std::filesystem::path programDataDir();

// The file of the running program, and the folder it lives in (the game looks for textures/, models/, sounds/ there)
std::filesystem::path executableFile();
std::filesystem::path executableDir();
// Report this folder instead – Android: the program is a library inside the app, the game files are unpacked from the
// APK into the app storage at startup (main.cpp)
void setExecutableDir(const std::filesystem::path& dir);

// Home folder of the user ($HOME or %USERPROFILE%), empty if unknown
std::filesystem::path homeDir();

// Find a program in the search path (PATH); on Windows also with .exe/.cmd. Empty if there is none
std::filesystem::path findProgram(std::string_view name);

// Child process without a window (e.g. Claude Code for the AI in the chat): output and errors go to outputFile, no
// input. handle: process ID or Windows HANDLE, 0 = none
struct ChildProcess {
    intptr_t handle = 0;
};
bool startProcess(const std::filesystem::path& program, const std::vector<std::string>& args,
                  const std::filesystem::path& outputFile, ChildProcess& out, std::string& error);
// Still running? A finished one is cleaned up (handle = 0)
bool processRunning(ChildProcess& process);
void stopProcess(ChildProcess& process);

// Exits immediately, without destructors of static objects (threads may still block)
[[noreturn]] void exitImmediately(int code);
