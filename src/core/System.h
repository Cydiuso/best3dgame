#pragma once

#include <filesystem>
#include <string>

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

// Ordner, in dem das laufende Programm liegt
std::filesystem::path executableDir();

// Beendet sofort, ohne Destruktoren statischer Objekte (Threads können noch blockieren)
[[noreturn]] void exitImmediately(int code);
