// best3dgame – First Person durch eine Graslandschaft mit Bäumen und Teich, allein oder im Mehrspieler.
// Win32 + Vulkan 1.3 (Dynamic Rendering, Synchronization2), keine weiteren Abhängigkeiten.
//
// Hauptmenü: "Lokal spielen" oder Serveradresse + Name eingeben und "Verbinden".
// Der dedizierte Server ist ein eigenes Programm: best3dgame_server.exe (siehe src/server/main.cpp).
//
// Steuerung: WASD = laufen, Maus = umsehen, Shift = sprinten, Leertaste = springen,
//            Tab = Spielerliste (online), Esc = Pausemenü. Oben links: FPS und Verbindung.
//
// Optionen:
//   --connect HOST[:PORT] direkt mit einem Server verbinden
//   --name NAME           Spielername
//
// Entwickler-Optionen:
//   --frames N            N Frames rendern und beenden, Fehler auf stderr (startet ohne --menu lokal)
//   --menu                im Testmodus Menüs zeigen (Hauptmenü bzw. Pausemenü)
//   --bot                 Figur läuft selbstständig im Kreis (Netzwerktests)
//   --screenshot DATEI    letzten Frame als BMP speichern (zusammen mit --frames)
//   --pos X Z             Startposition in Metern (online: Wunsch an den Server)
//   --view YAW PITCH      Blickrichtung beim Start in Grad

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "core/CommandLine.h"
#include "core/Log.h"
#include "game/Game.h"

int main() {
    GameOptions options;
    const std::vector<std::string> args = utf8Arguments();
    const int argc = (int)args.size();
    auto arg = [&](int i) { return i < argc ? args[i].c_str() : ""; };
    for (int i = 1; i < argc; ++i) {
        const char* a = args[i].c_str();
        if (strcmp(a, "--frames") == 0) {
            options.maxFrames = atoi(arg(++i));
            setHeadless(true);
        } else if (strcmp(a, "--screenshot") == 0) {
            options.screenshotPath = arg(++i);
        } else if (strcmp(a, "--bot") == 0) {
            options.bot = true;
        } else if (strcmp(a, "--menu") == 0) {
            options.showMenu = true;
        } else if (strcmp(a, "--pos") == 0) {
            options.hasSpawn = true;
            options.spawnX = (float)atof(arg(++i));
            options.spawnZ = (float)atof(arg(++i));
        } else if (strcmp(a, "--view") == 0) {
            options.yawDegrees = (float)atof(arg(++i));
            options.pitchDegrees = (float)atof(arg(++i));
        } else if (strcmp(a, "--connect") == 0) {
            options.connectAddress = arg(++i);
        } else if (strcmp(a, "--name") == 0) {
            options.playerName = arg(++i);
        }
    }

    Game game;
    return game.run(options);
}
