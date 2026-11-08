#pragma once

#include <memory>
#include <string>
#include <vector>

#include "game/FpsCounter.h"
#include "game/Player.h"
#include "game/RemotePlayers.h"
#include "game/Ui.h"
#include "game/World.h"
#include "net/NetClient.h"
#include "net/Socket.h"
#include "platform/Window.h"
#include "renderer/Overlay.h"
#include "renderer/Renderer.h"

struct GameOptions {
    int         maxFrames = 0;    // > 0: nach so vielen Frames beenden (Testmodus)
    std::string screenshotPath;   // Bild des letzten Frames speichern (nur mit maxFrames)
    bool        hasSpawn = false; // --pos angegeben
    float       spawnX = 0, spawnZ = 0;
    float       yawDegrees = 0, pitchDegrees = 0; // Blickrichtung beim Start
    std::string connectAddress;   // --connect: direkt mit diesem Server verbinden
    std::string playerName;       // --name
    bool        showMenu = false; // --menu: im Testmodus im Hauptmenü bleiben
    bool        bot = false;      // --bot: Figur läuft selbstständig (Netzwerktests)
};

// Hauptschleife: Eingabe -> Netzwerk -> Update -> Rendern.
// Bildschirme: Hauptmenü (lokal spielen / mit Server verbinden), Verbindungsaufbau, Spiel (mit Pausemenü).
class Game {
public:
    // Liefert den Exit-Code des Programms
    int run(const GameOptions& options);

private:
    enum class Screen { MainMenu, Connecting, Playing };
    enum class Mode { Local, Online };

    struct Notice {
        std::string text;
        float       until; // time_
        uint32_t    color;
    };

    // Sitzungen
    void loadWorld(uint32_t seed);
    void startLocal();
    void startOnline();
    void leaveSession(std::string message, bool isError);
    void updateNetwork(double now);
    void updatePlaying(float dt, double now);
    void notify(std::string text, uint32_t color = UiColor::kText);

    // Oberfläche (GameUi.cpp)
    float  uiScale() const;
    Camera menuCamera() const;
    void   drawMainMenu();
    void   drawConnecting();
    void   drawPauseMenu();
    void   drawHud(const Camera& camera);
    void   drawNameTags(const Camera& camera);
    void   drawPlayerList();
    void   drawNotices();

    void loadSettings();
    void saveSettings() const;

    NetSystem              netSystem_; // Winsock, vor allen Sockets
    Window                 window_;
    Renderer               renderer_;
    std::unique_ptr<World> world_;
    uint32_t               worldSeed_ = 0;
    Player                 player_;
    RemotePlayers          remotes_;
    NetClient              net_;
    FpsCounter             fps_;
    Overlay                overlay_;
    Ui                     ui_;
    MeshData               dynamicObjects_;
    GameOptions            options_;

    Screen              screen_ = Screen::MainMenu;
    Screen              uiScreen_ = Screen::Playing; // für welchen Bildschirm der UI-Fokus gilt
    Mode                mode_ = Mode::Local;
    double              now_ = 0;  // Sekunden seit Start, ungekürzt (Zeitbasis fürs Netzwerk)
    float               time_ = 0; // Spielzeit (Animationen, Oberfläche)
    float               playingSince_ = 0;
    bool                pauseShown_ = false;
    std::string         addressInput_ = "127.0.0.1";
    std::string         nameInput_;
    std::string         menuMessage_;
    bool                menuMessageIsError_ = false;
    std::string         serverName_;
    std::vector<Notice> notices_;
};
