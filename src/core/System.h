#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// Betriebssystem-Hilfen für Spiel und Server (Windows und Linux)

struct LocalTime {
    int year = 0, month = 0, day = 0;
    int hour = 0, minute = 0, second = 0;
};
LocalTime localTime();

void sleepMilliseconds(int ms);

// Anmeldename des Benutzers (UTF-8), leer wenn unbekannt
std::string systemUserName();

// Ordner für Einstellungen dieses Benutzers: %LOCALAPPDATA% bzw. $XDG_CONFIG_HOME oder ~/.config
std::filesystem::path userConfigDir();

// Ordner für Daten dieses Benutzers (z. B. gehostete Welten): %LOCALAPPDATA% bzw. $XDG_DATA_HOME oder
// ~/.local/share
std::filesystem::path userDataDir();

// Ordner, in dem das laufende Programm liegt (dort sucht das Spiel textures/, models/, sounds/)
std::filesystem::path executableDir();
// Stattdessen diesen Ordner melden – Android: das Programm ist eine Bibliothek in der App, die Spieldateien werden
// beim Start aus der APK in den App-Speicher ausgepackt (main.cpp)
void setExecutableDir(const std::filesystem::path& dir);

// Heimatordner des Benutzers ($HOME bzw. %USERPROFILE%), leer wenn unbekannt
std::filesystem::path homeDir();

// Programm im Suchpfad (PATH) finden; unter Windows auch mit .exe/.cmd. Leer, wenn es keins gibt
std::filesystem::path findProgram(std::string_view name);

// Kindprozess ohne Fenster (z. B. Claude Code für die KI im Chat): Ausgabe und Fehler gehen in outputFile, keine
// Eingabe. handle: Prozess-ID bzw. Windows-HANDLE, 0 = keiner
struct ChildProcess {
    intptr_t handle = 0;
};
bool startProcess(const std::filesystem::path& program, const std::vector<std::string>& args,
                  const std::filesystem::path& outputFile, ChildProcess& out, std::string& error);
// Läuft er noch? Ein beendeter wird dabei aufgeräumt (handle = 0)
bool processRunning(ChildProcess& process);
void stopProcess(ChildProcess& process);

// Beendet sofort, ohne Destruktoren statischer Objekte (Threads können noch blockieren)
[[noreturn]] void exitImmediately(int code);
