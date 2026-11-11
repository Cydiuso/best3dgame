#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "game/CharacterScreen.h"
#include "game/Forest.h"
#include "game/FpsCounter.h"
#include "game/Player.h"
#include "game/PlayerInventory.h"
#include "game/RemotePlayers.h"
#include "game/TreeEffects.h"
#include "game/Ui.h"
#include "game/World.h"
#include "net/NetClient.h"
#include "net/Socket.h"
#include "platform/Window.h"
#include "renderer/Overlay.h"
#include "renderer/Renderer.h"
#include "server/HostedServer.h"

struct GameOptions {
    int         maxFrames = 0;    // > 0: nach so vielen Frames beenden (Testmodus)
    std::string screenshotPath;   // Bild des letzten Frames speichern (nur mit maxFrames)
    bool        hasSpawn = false; // --pos angegeben
    float       spawnX = 0, spawnZ = 0;
    float       yawDegrees = 0, pitchDegrees = 0; // Blickrichtung beim Start
    std::string connectAddress;   // --connect: direkt mit diesem Server verbinden
    bool        host = false;     // --host: direkt ein Spiel hosten
    std::string hostWorld;        // --world: diese Welt hosten (Name oder Pfad), leer = "gehostet"
    std::optional<uint32_t> seed; // --seed: Seed, falls die Welt neu angelegt wird
    bool        hostMenu = false; // --host-menu: im Testmodus die Weltauswahl zeigen
    std::string playerName;       // --name
    std::string playerKey;        // --key: Spielerschlüssel statt des gespeicherten (Tests mit mehreren Clients)
    bool        showMenu = false; // --menu: im Testmodus im Hauptmenü bleiben
    bool        bot = false;      // --bot: Figur läuft selbstständig und tauscht Ausrüstung (Netzwerktests)
    bool        character = false; // --character: mit offener Charakteransicht starten
    std::vector<int> equip;        // --equip: diese Gegenstände (IDs) lokal gleich anlegen
    int         msaa = 0;          // --aa 1|2|4: Kantenglättung statt der gespeicherten (0 = gespeicherte)
    int         shadows = -1;      // --shadows 0|1: Raytracing-Schatten statt der gespeicherten Einstellung
    bool        vsync = true;      // --novsync: Bildrate nicht begrenzen (Leistung messen)
    bool        autoChop = false;  // --chop: ständig mit der Axt zuschlagen (Tests)
    std::optional<Race> race;      // --race: Rasse für neue Charaktere statt der gespeicherten
};

// Hauptschleife: Eingabe -> Netzwerk -> Update -> Rendern.
// Bildschirme: Hauptmenü (lokal spielen / Spiel hosten / mit Server verbinden), Weltauswahl fürs Hosten,
// Verbindungsaufbau, Spiel (mit Pausemenü und Charakteransicht).
class Game {
public:
    // Liefert den Exit-Code des Programms
    int run(const GameOptions& options);

private:
    enum class Screen { MainMenu, HostWorlds, Connecting, Playing };
    enum class Mode { Local, Online };

    struct Notice {
        std::string text;
        float       until; // time_
        uint32_t    color;
    };

    // Sitzungen
    void loadWorld(uint32_t seed);
    void startLocal();
    void startOnline(const std::string& address);
    void openHostMenu(); // Weltauswahl zeigen (liest die gespeicherten Welten)
    void hostNewWorld(); // Welt aus den Eingabefeldern der Weltauswahl anlegen und hosten
    // Server im Spiel mit dieser Welt starten (legt sie mit seedIfNew an, falls neu) und selbst beitreten
    void startHosting(const std::filesystem::path& worldDir, uint32_t seedIfNew);
    void leaveSession(std::string message, bool isError);
    void updateNetwork(double now);
    void updatePlaying(float dt, double now);
    void notify(std::string text, uint32_t color = UiColor::kText);
    void openCharacter();
    void closeCharacter();
    void updateBotInventory();
    // Bäumefällen: Linksklick (gehalten: immer wieder) schwingt die Axt
    void updateChopping(float dt);
    void startSwing();
    void onChopImpact();
    void onForest(const ForestMsg& msg);
    void woodNotice(const Tree& tree, int added, int wood);
    uint8_t  ownColorIndex() const; // Index in kPlayerColors

    // Oberfläche (GameUi.cpp)
    float  uiScale() const;
    Camera menuCamera() const;
    void   drawMainMenu();
    void   drawHostMenu();
    void   drawConnecting();
    void   drawPauseMenu();
    void   drawCharacterScreen();
    void   appendOwnModel(const Camera& firstPerson, float frameTime);
    void   drawHud(const Camera& camera);
    void   drawChopTarget(float s);
    void   drawNameTags(const Camera& camera);
    void   drawPlayerList();
    void   drawNotices();

    void cycleMsaa(); // Kantenglättung: aus -> 2x -> 4x -> aus (soweit die GPU es kann)
    std::string msaaLabel() const;
    void toggleShadows();
    std::string shadowsLabel() const;
    void cycleRace(); // Mensch -> Elf -> Orc -> Mensch (für neue Charaktere)
    std::string raceLabel() const;

    void loadSettings();
    void saveSettings() const;

    NetSystem              netSystem_; // Winsock, vor allen Sockets
    HostedServer           host_;      // läuft nur, solange dieser Spieler hostet
    LocalAddresses         hostAddresses_; // Adressen, mit denen sich Freunde verbinden (beim Hosten)
    Window                 window_;
    Renderer               renderer_;
    std::unique_ptr<World> world_;
    uint32_t               worldSeed_ = 0;
    Player                 player_;
    PlayerInventory        inventory_;
    CharacterScreen        character_;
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
    PlayerAnimation     ownAnimation_; // eigene Figur (nur in der Charakteransicht zu sehen)
    size_t              shadowIndices_ = SIZE_MAX; // so viele Indizes von dynamicObjects_ werfen Schatten
    // Bäumefällen
    Forest              forest_;      // lokal die Autorität, online eine Kopie vom Server
    TreeEffects         treeFx_;
    uint32_t            forestShown_ = 0; // forest_.revision(), mit dem treeFx_ zuletzt abgeglichen wurde
    float               swing_ = -1;  // s seit Beginn des eigenen Axthiebs, < 0: keiner
    int                 swingTarget_ = -1;
    bool                chopHeld_ = false; // Linksklick im Spiel gedrückt und noch gehalten
    int                 lastChopTree_ = -1; // online: zuletzt angeschlagener Baum (für "gefällt"-Meldung)
    double              lastChopAt_ = -100;
    int                 treesFelled_ = 0;
    float               nextBotMove_ = 0;
    std::string         addressInput_ = "127.0.0.1";
    std::string         nameInput_;
    std::string         playerKey_; // erkennt diesen Spieler auf Servern wieder (Spielstand)
    int                 msaa_ = 4;  // gewünschte Kantenglättung (Abtastpunkte pro Pixel: 1, 2, 4)
    bool                shadows_ = true; // Raytracing-Schatten gewünscht (wirkt nur mit passender GPU)
    // Rasse für neue Charaktere: lokal immer diese, online nur in Welten, in denen der Spieler neu ist
    // (sonst die aus dem Spielstand, siehe player_.race())
    Race                race_ = Race::Human;
    // Weltauswahl beim Hosten
    std::vector<WorldInfo> hostWorlds_; // zuletzt gespielte zuerst
    int                 hostWorldsPage_ = 0;
    std::string         newWorldName_;
    std::string         newWorldSeed_; // leer = zufällig
    std::string         menuMessage_;
    bool                menuMessageIsError_ = false;
    std::string         serverName_;
    std::vector<Notice> notices_;
};
