#pragma once

#include <chrono>

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "logic/Project.h"
#include "world/DayCycle.h"
#include "ui/CharacterScreen.h"
#include "rules/Combat.h"
#include "effects/CombatEffects.h"
#include "rules/Faction.h"
#include "world/Forest.h"
#include "world/LogPhysics.h"
#include "game/DefenseView.h"
#include "rules/Building.h"
#include "rules/Resources.h"
#include "rules/SideScroller.h"
#include "game/FpsCounter.h"
#include "game/GameAudio.h"
#include "rules/NpcAi.h"
#include "effects/GrassTrail.h"
#include "game/Player.h"
#include "game/TouchControls.h"
#include "game/PlayerInventory.h"
#include "game/RemotePlayers.h"
#include "effects/TreeEffects.h"
#include "effects/Ambience.h"
#include "effects/TorchFire.h"
#include "world/Wind.h"
#include "game/GrassField.h"
#include "platform/Clock.h"
#include "scene/Scene.h"
#include "game/ModelViewer.h"
#include "ui/Ui.h"
#include "world/World.h"
#include "math/Random.h"
#include "net/NetClient.h"
#include "net/Socket.h"
#include "platform/Window.h"
#include "renderer/overlay/Overlay.h"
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
    std::string worldCode;        // --welt: Welt aus Seed + Einstellungen (worldCode), lokal ohne Spielstand
    std::string sceneName;        // --szene: Szene aus dem Editor spielen (userDataDir()/szenen/NAME), lokal
    std::optional<uint32_t> seed; // --seed: Seed, falls die Welt neu angelegt wird
    bool        hostMenu = false; // --host-menu: im Testmodus die Weltauswahl zeigen
    std::string playerName;       // --name
    std::string playerKey;        // --key: Spielerschlüssel statt des gespeicherten (Tests mit mehreren Clients)
    bool        showMenu = false; // --menu: im Testmodus im Hauptmenü bleiben
    std::string uiScript;         // --ui: Menü per Skript bedienen (Testläufe, siehe runUiScript)
    std::string menuPage;         // --page: diese Hauptmenü-Seite öffnen (mehrspieler, charakter, optionen) bzw.
                                  // lokal spielen mit offenem Pausemenü (pause, pause-optionen)
    bool        bot = false;      // --bot: Figur läuft selbstständig und tauscht Ausrüstung (Netzwerktests)
    bool        character = false; // --character: mit offener Charakteransicht starten
    std::vector<int> equip;        // --equip: diese Gegenstände (IDs) lokal gleich anlegen
    int         msaa = 0;          // --aa 1|2|4: Kantenglättung statt der gespeicherten (0 = gespeicherte)
    int         shadows = -1;      // --shadows 0|1|2|3: aus/Raytracing/Shadow Maps/Shadow Maps niedrig statt gespeichert
    int         reflections = -1;  // --reflections 0|1|2: Wasserspiegelung aus/einfach/hoch statt der gespeicherten
    int         cloudQuality = -1; // --cloud-quality 0|1|2: Wolken niedrig/mittel/hoch statt der gespeicherten
    int         shafts = -1;       // --shafts 0|1|2: Lichtstrahlen aus/einfach/hoch statt der gespeicherten
    bool        fullscreen = false; // --fullscreen: Testlauf im randlosen Vollbild (Leistung in Bildschirmauflösung)
    std::string drawSkip;          // --skip sky,trees,...: Objektarten nicht zeichnen (GPU-Anteil messen, Renderer)
    int         mobilePath = -1;   // --mobile 0|1: schlanker Handy-Ablauf aus/an statt nach GPU (Test am PC)
    int         compactHdr = -1;   // --hdr32 0|1: Szene in 64/32 Bit je Pixel statt nach GPU (Handy-GPU: 32)
    int         coarse = -1;       // --vrs 0|1: Schattierung je 2x2 Pixel aus/an statt nach GPU (Handy-GPU: an)
    int         prepass = -1;      // --prepass 0|1: Tiefen-Vorabdurchgang fürs Laub aus/an (Messen; sonst an)
    int         shading = -1;      // --shading 0|1: Shaderdetail einfach/voll statt des gespeicherten
    int         renderScale = -1;  // --render-scale PROZENT: Renderauflösung 40..100, 0 = automatisch (-1 = gespeicherte)
    int         bloom = -1;        // --bloom 0|1: Bloom aus/an statt der gespeicherten Einstellung
    int         ssao = -1;         // --ssao 0|1: Umgebungsverdeckung aus/an statt der gespeicherten
    int         grading = -1;      // --grading 0|1: Farbabstimmung aus/an statt der gespeicherten
    int         postView = 0;      // --post-view 0|1|2: Bild normal / nur Umgebungsverdeckung / nur Bloom
    std::string gradingExport;     // --grading-export ORDNER: Farbtabellen je Stimmung als Streifen speichern
    bool        vsync = true;      // --novsync: Bildrate nicht begrenzen (Leistung messen)
    bool        realTime = false;  // --echtzeit: auch mit --screenshot echte Zeit je Frame statt fester 1/60 s (online
                                   // rechnet der Server in Echtzeit: Bewegung dort nur so prüfen)
    bool        autoChop = false;  // --chop: ständig mit der Axt zuschlagen (Tests)
    bool        autoAttack = false; // --attack: Gegner in Reichweite ständig angreifen (Tests)
    int         testLights = 0;     // --lights N: N Testfackeln auf Pfählen rund um die Figur (Leistung messen)
    int         npcs = -1;          // --stop-npcs (1) / --run-npcs (0): Debug-Schalter "NPC anhalten" zu Beginn so
                                    // setzen; -1 = wie er ist (Standard: angehalten)
    bool        collision = false;  // --collision: Kollisionsformen zeigen (Debug-Leiste "Kollision zeigen")
    bool        ambience = true;    // --no-ambience: Atmosphäre aus (Debug-Leiste "Ambiente")
    int         waterView = 0;      // --water-view 0..3: Wasser normal / Fresnel / Normalen / nur Spiegelung
    bool        grass = true;       // --no-grass: kein Gras (Bodentexturen prüfen)
    bool        walk = false;       // --walk: stur geradeaus laufen (Kollisionstests)
    bool        fly = false;        // --fly: schwebend beginnen (F4)
    bool        defense = false;    // --verteidigung: neue Welten im Spielmodus Verteidigung
    std::string project;            // --projekt NAME: neue Welten mit diesem Projekt (logic/Project.h) statt des Beispiels
    bool        ready = false;      // --ready: in der Verteidigung gleich "bereit" stimmen
    bool        rest = false;       // --rest: ins eigene Bett legen, sobald es in Reichweite ist (Tests)
    std::vector<int> debugDefense;  // --debug-defense N[,N...]: diese Debug-Befehle der Reihe nach an den Server
    bool        gather = false;     // --gather: alle Sammelstellen in Reichweite aufheben (Tests)
    std::string chat;               // --chat TEXT: diese Chatzeile nach dem Verbinden schicken (Tests, z. B. "/ki ...")
    int         craft = -1;         // --craft N: Rezept N herstellen, sobald es geht (Tests)
    int         build = -1;         // --build N: einmal Bauteil N vor die Figur setzen (Tests)
    std::optional<Race> race;      // --race: Rasse für neue Charaktere statt der gespeicherten
    int         figure = -1;       // --figur: Seitenansicht, gleich mit dieser Figur los (0..4, rules/SideScroller.h)
    std::optional<Faction> faction; // --faction: Fraktion statt der gespeicherten
    bool        sound = false;      // --sound: auch im Testmodus Ton ausgeben (sonst stumm)
    std::string audioOut;           // --audio-out: Ton nicht ausgeben, sondern als WAV-Datei aufnehmen (Tests)
    bool        testWorld = false;  // --testwelt: lokal Bäume an festen Stellen (placeTestTrees) statt Zufallswald
    std::optional<Camera> freeCamera; // --cam: im Spiel von hier aus zeichnen statt aus Sicht der Figur (Tests)
    float       cameraTurn = 0;    // --cam-turn: die freie Kamera dreht sich so schnell (Bogenmaß pro s)
    float       timeHours = -1;    // --time: lokal mit dieser Uhrzeit beginnen (Stunden, z. B. 22.5)
    float       moonPhase = -1;    // --moon: Mondphase 0..1 (0 Neumond, 0.5 Vollmond)
    float       clouds = -2;       // --clouds: Bewölkung 0..1 fest, -1 = Wetter wechselt; -2 = nicht angegeben
    float       cirrus = -2;       // --cirrus: Schleierwolken 0..1 fest, -1 = wechseln von selbst; -2 = nicht angegeben
    float       wind = -2;         // --wind: Windstärke 0..1 fest, -1 = wechselt mit dem Wetter; -2 = nicht angegeben
    std::optional<std::string> viewer; // --viewer [MODELL]: mit dem Modellbetrachter starten (leer = wie zuletzt)
    std::string animation;          // --anim: Animation im Modellbetrachter (stehen, gehen, rennen, ...)
    bool        studio = false;     // --studio: Modellbetrachter vor weißem Hintergrund, ohne Bedienleisten
    float       zoom = 0;           // --zoom: Abstand im Modellbetrachter (Faktor, < 1 näher); 0 = Standard
};

// Hauptschleife: Eingabe -> Netzwerk -> Update -> Rendern.
// Bildschirme: Hauptmenü (lokal spielen / Spiel hosten / mit Server verbinden), Weltauswahl fürs Hosten,
// Verbindungsaufbau, Spiel (mit Pausemenü und Charakteransicht).
class Game {
public:
    // Liefert den Exit-Code des Programms
    int run(const GameOptions& options);

private:
    enum class Screen { MainMenu, Worlds, NewWorld, Connecting, Playing, Viewer };
    // Wofür die Weltauswahl gerade gezeigt wird: Einzelspieler (lokal mit Spielstand) oder Spiel hosten. Beide nutzen
    // dieselben Welten (hostedWorldsDir in Game.cpp) – eine Einzelspieler-Welt lässt sich also auch hosten.
    enum class WorldsPurpose { Singleplayer, Host };
    enum class Mode { Local, Online };
    // Seite rechts neben der Leiste im Hauptmenü
    enum class MenuPage { None, Multiplayer, Character, Options };
    // Was in der Leiste des Hauptmenüs ausgelöst wurde
    enum class MenuCommand { None, Singleplayer, Multiplayer, Character, Options, Models, Quit };
    struct MenuArea {
        float x, y, w, h; // Bereich für die Seite (Pixel)
    };

    // Lokales Spiel: das Spiel selbst ist die Autorität für Kampf und NPC – wie online der Server. Es erzeugt
    // dieselben Snapshots, sodass Anzeige, Tod und Wiederbelebung denselben Weg nehmen wie online.
    struct LocalFighter {
        PlayerState state; // nur NPC (die eigene Figur simuliert player_)
        Faction     faction = Faction::Grove;
        Race        race = Race::Human;
        EquipmentIds equipment{};
        Vitality    life;
        uint8_t     chops = 0;       // zählt die Hiebe (Animation)
        float       swingCredit = 2; // Hiebe auf Vorrat, wie auf dem Server
        NpcBrain    brain;
        Vec3        knock;           // nur NPC: Rückstoß nach einem Treffer (m/s)
    };
    static constexpr uint8_t kLocalSelfId = 0, kLocalNpcId = 1;

    struct Notice {
        std::string text;
        float       until; // time_
        uint32_t    color;
    };

    // Sitzungen
    // testLayout: Testwelt (nur lokal, --testwelt)
    void loadWorld(uint32_t seed, const WorldSettings& settings = {}, bool testLayout = false);
    // Szene aus dem Editor (--szene): Gelände (eigene Karte oder Seed-Tal), Bäume, Objekte darin
    // match: Einstellungen der Partie, wenn die Szene die Karte einer Welt auf dem Server ist (sonst allein gespielt)
    void loadScene(Scene scene, const WorldSettings& match = {});
    void uploadBuildingMesh(); // Unbewegtes der Szene und die Bauteile der Verteidigung als ein festes Mesh
    // Eigene Modelle der Vorlagen aus den Inhalten des Servers laden (.glb) und den Gegnerarten zuordnen
    // (MonsterStyle::modelIndex)
    void loadProjectModels(const struct ContentPack& pack);
    size_t projectModelCount_ = 0; // so viele Projektmodelle sind gerade hochgeladen
    void finishWorldLoad(Clock& loadClock, const char* label); // gemeinsamer Rest: hochladen, Gras, Effekte
    // Lokal spielen: mit worldDir in dieser gespeicherten Welt (legt sie mit seedIfNew/settings an, falls neu; lädt
    // und speichert Wald, Uhr und die eigene Figur), ohne in einer Welt ohne Spielstand (Testläufe)
    void startLocal(const std::filesystem::path* worldDir = nullptr, uint32_t seedIfNew = 0,
                    const WorldSettings& settings = {});
    void saveLocal(); // Spielstand der lokalen Welt schreiben (nichts ohne Spielstand)
    void applyClockOptions(WorldClock& clock) const; // --time, --moon, --clouds, --cirrus, --wind
    void startOnline(const std::string& address);
    void openWorlds(WorldsPurpose purpose); // Weltauswahl zeigen (liest die gespeicherten Welten)
    void openNewWorld();                    // Seite "Neue Welt" mit Standardwerten
    void playWorld(const WorldInfo& world); // gewählte Welt spielen bzw. hosten (je nach worldsPurpose_)
    void createWorld();                     // Welt aus den Eingaben von "Neue Welt" anlegen und spielen/hosten
    // Server im Spiel mit dieser Welt starten (legt sie mit seedIfNew und settings an, falls neu) und selbst beitreten
    // solo: Einzelspiel im Verteidigungsmodus (der Modus läuft nur auf dem Server; ohne Hinweise aufs Hosten)
    void startHosting(const std::filesystem::path& worldDir, uint32_t seedIfNew, const WorldSettings& settings = {},
                      bool solo = false);
    void leaveSession(std::string message, bool isError);
    void updateNetwork(double now);
    void updatePlaying(float dt, double now);
    void notify(std::string text, uint32_t color = UiColor::kText);
    void openCharacter();
    void closeCharacter();
    void updateBotInventory();
    // Linksklick (gehalten: immer wieder) schwingt die Waffe: gegen einen Gegner in Reichweite, sonst gegen
    // einen Baum (nur mit der Holzfälleraxt)
    void updateChopping(float dt);
    void startSwing();
    void onChopImpact();
    int  findEnemy() const; // Spieler-ID des Gegners vor einem in Reichweite, -1 wenn keiner
    int  findMonster() const; // Verteidigung: ID des Waldwesens vor einem in Reichweite, -1 wenn keins
    void updateDefense(float dt); // Verteidigung: Abstimmung (V), Gegner, Effekte
    void drawDefenseHud(float s, const Camera& camera);
    bool nearOwnBed() const; // Verteidigung: eigenes Bett in Reichweite (kBedReach), man könnte sich hineinlegen
    void drawMinimap(float s);
    // Chat (GameChat.cpp)
    struct ChatEntry {
        ChatLine::Kind kind;
        std::string    from, text;
        float          at; // time_ beim Eintreffen (Ausblenden)
    };
    void openChat();
    void closeChat();
    void resetChat();
    bool updateChat(); // true: Esc ging an den Chat
    void onChat(const ChatMsg& msg);
    void addChatLocal(ChatLine::Kind kind, std::string from, std::string text);
    void drawChat(float s, float bottom);
    bool                                        chatOpen_ = false;
    std::string                                 chatInput_;
    std::vector<ChatEntry>                      chatLines_;
    std::vector<std::pair<uint32_t, std::string>> chatPending_; // unbestätigt (Nummer, Text)
    uint32_t                                    chatSeq_ = 0, lastChatId_ = 0;
    float                                       chatSentAt_ = -100;
    bool                                        kiThinking_ = false;
    float drawMaterials(float s);                   // Rohstoffbeutel unten rechts; liefert seine linke Kante
    void drawActionBar(float s, float rightEdge);   // Verteidigung: Aktionen mit Symbol und Taste
    void drawCrafting(float s); // Verteidigung: Rezepte links neben der Charakteransicht
    void onBuildings(const BuildingsMsg& msg);
    void updateBuilding();       // Baumodus: Teil wählen, drehen, bauen, abreißen
    Piece buildCandidate() const; // Teil an der Stelle, auf die man schaut
    std::string buildProblem(const Piece& piece) const; // leer = darf gebaut werden (wie der Server prüft)
    void drawBuildHud(float s);
    // Schnellleiste: Taste 1..6 legt den Gegenstand aus der obersten Taschenreihe an (bzw. tauscht ihn)
    void useHotbar(int index);
    // Leben, Tod und Wiederbelebung aus dem Snapshot (eigene Figur und Meldungen über besiegte Spieler)
    void onCombatSnapshot(const SnapshotMsg& snapshot);
    uint8_t ownId() const { return mode_ == Mode::Online ? net_.playerId() : kLocalSelfId; }
    // Lokales Spiel: NPC und Kampf mit festem Takt (kTickRate) simulieren
    void startLocalNpc();
    void updateLocalWorld(float dt);
    void tickLocalWorld();
    void localHit(LocalFighter& attacker, uint8_t attackerId, LocalFighter& target, uint8_t targetId);
    void updateLocalLife(LocalFighter& fighter, bool self);
    PlayerState campStart(Faction faction) const; // Startpunkt im Lager, Blick zur Weltmitte
    void sendLocalPlayerList(); // Spielerliste (ich + NPC) an RemotePlayers, wie sie online der Server schickt
    // Debug-Schalter: NPC anhalten bzw. weiterlaufen lassen (online für alle, über den Server)
    void toggleNpcs();
    void toggleCameraInfo(); // F3: Kamera als --cam-Befehl zeigen, kopieren, ausgeben
    // Debug: Uhrzeit (s im Durchlauf) bzw. Mondphase setzen – lokal sofort, online beim Server (gilt für alle)
    void setClockTime(float time);
    void setMoonPhase(float phase);
    void setClouds(float clouds); // 0..1 fest, < 0 = Wetter wechselt (online: beim Server)
    void setCirrus(float cirrus); // Schleierwolken 0..1 fest, < 0 = wechseln von selbst (online: beim Server)
    void setWind(float wind);     // Windstärke 0..1 fest, < 0 = wechselt mit dem Wetter (online: beim Server)
    void toggleClockStopped();
    void sendClockDebug(); // gesammelte Änderungen der Schieberegler an den Server (höchstens 10/s)
    // F3: Kamera als Testbefehl (--cam X Y Z YAW PITCH), damit sich eine Stelle exakt nachstellen lässt
    std::string cameraCommand() const;
    // F4: schweben (Debug, Noclip). Die Figur selbst fliegt (simulatePlayer mit kButtonFly) – online sehen es alle,
    // und beim Ausschalten steht man dort, wo man hingeschwebt ist (fällt zum Boden).
    void   toggleFlying();
    bool   flying() const { return player_.flying(); }
    Camera viewCamera() const { return player_.camera(); }
    bool    ownDead() const { return ownHealth_ <= 0; }
    // Spielansicht ohne Menü davor (headless lässt sich die Maus nicht fangen: Testläufe ohne --menu zählen dazu)
    bool    inGameView() const {
        return !character_.isOpen() &&
               (window_.input().isMouseCaptured() || (options_.maxFrames > 0 && !options_.showMenu));
    }
    int     ownMaxHealth() const;
    Faction ownFaction() const { return mode_ == Mode::Online ? onlineFaction_ : faction_; }
    std::string playerName(uint8_t id) const;
    int         humanCount() const; // Spieler ohne NPCs
    void buildCamps(); // Lagerbanner der Fraktionen (einmal pro Welt)
    void onForest(const ForestMsg& msg);
    void onLogs(const LogsMsg& msg); // Lage der Stämme vom Server (Physik)
    void updateBillets();
    void woodNotice(const Tree& tree, int added, int wood);
    uint8_t  ownColorIndex() const; // Index in kPlayerColors

    // Oberfläche (GameUi.cpp)
    float  uiScale() const;
    float  hudScale() const; // kleiner als uiScale: HUD beim Spielen
    Camera menuCamera() const;
    void   pickMenuSpot();   // zufälliger Ort im Tal für den Menühintergrund
    void   updateMenuSpot(); // wechselt den Ort von Zeit zu Zeit, mit Abblende
    // Hauptmenü wie üblich in Spielen: Leiste links (Titel, Hauptpunkte), rechts die gewählte Seite
    MenuArea drawMenuFrame(MenuCommand& command);
    void     handleMenuCommand(MenuCommand command);
    void     drawMainMenu();
    void     drawMultiplayerPage(const MenuArea& area);
    void     drawCharacterPage(const MenuArea& area);
    void     drawOptionsPage(const MenuArea& area);
    void     openViewer();
    void     drawViewer(); // Bedienleiste des Modellbetrachters (rechts)
    MenuArea viewerPanel() const;     // rechts: Modell und seine Einstellungen
    MenuArea viewerViewPanel() const; // unten links: Uhrzeit, Kamera, Gras, Zurück
    void     setViewerGrass(bool on);
    void     drawWorldsMenu();   // Weltauswahl (Einzelspieler bzw. "Spiel hosten" unter "Mehrspieler")
    void     drawNewWorldMenu(); // Neue Welt: Name, Seed und Welteinstellungen
    void     drawMenuMessage(const MenuArea& area);
    void   drawConnecting();
    void   drawPauseMenu();
    void   drawDebugPanel(); // schmale Debug-Leiste am rechten Rand (F2), das Spiel bleibt sichtbar
    void   toggleDebugPanel();
    void   drawCharacterScreen();
    void   appendOwnModel(const Camera& firstPerson, float frameTime);
    void   addTestTorches(); // --lights: Fackeln auf Pfählen in einem Raster um den Startpunkt
    void   applyEquipOption(); // --equip
    void   drawHud(const Camera& camera);
    void   connectSwing(float stopSeconds, float kick);
    Vec3   axeImpactPoint(float depth) const;
    void   chooseSwingTarget();
    void   drawChopTarget(float s);
    // Leben, Ausdauer und Schnellleiste unten in der Mitte; liefert die Oberkante (für Meldungen darüber)
    float  drawVitalsAndHotbar(float s);
    void   drawDeathScreen(float s);
    void   drawHurtFlash();
    void   drawDamageNumbers(const Camera& camera);
    // Bildschirmwackeln: verschiebt die Ich-Kamera um ein paar Millimeter bzw. Zehntelgrad (Stärke shake_)
    void   applyShake(Camera& camera) const;
    void   drawNameTags(const Camera& camera);
    void   drawPlayerList();
    void   drawNotices(float bottom); // Meldungen links, die unterste endet über bottom

    // Stufe einer Option für die Punkte unter der Auswahlzeile (Ui::choice): index von count, aufsteigend
public:
    struct Steps {
        int index = -1, count = 0;
    };
private:
    enum class Option { Msaa, Shadows, Reflections, Clouds, Shafts, RenderScale, Shading, Display, BackgroundFps, UiScale,
                        Volume };
    Steps optionSteps(Option option) const;
    std::vector<int>        msaaSteps() const;   // 1, 2, 4 (soweit die GPU es kann)
    // Stufen der Schatten (ShadowLevel in Game.cpp): aus, Shadow Maps niedrig, Shadow Maps, Raytracing (falls die GPU
    // es kann); shadowLevel = die gerade gültige
    std::vector<int> shadowSteps() const;
    int              shadowLevel() const;
    void cycleMsaa(int step = 1); // Kantenglättung: aus -> 2x -> 4x (soweit die GPU es kann)
    std::string msaaValue() const;
    void cycleShadows(int step = 1); // Schatten: aus -> Shadow Maps -> Raytracing (falls die GPU es kann)
    std::string shadowsValue() const;
    void cycleReflections(int step = 1); // Wasserspiegelung: aus -> einfach -> hoch
    std::string reflectionsValue() const;
    void cycleCloudQuality(int step = 1); // Wolken: niedrig -> mittel -> hoch
    std::string cloudQualityValue() const;
    void cycleLightShafts(int step = 1); // Lichtstrahlen: aus -> einfach -> hoch
    void cycleRenderScale(int step = 1); // Renderauflösung in festen Stufen (kRenderScaleSteps)
    void cycleShading(int step = 1);     // Shaderdetail: einfach -> voll
    // Erster Start auf einer integrierten GPU (keine Grafik-Einstellungen gespeichert): sparsame Stufen wählen
    void chooseIntegratedGpuPreset();
    // Handy-GPU, einmalig (auch wenn schon Stufen gespeichert sind: Marke "mobilepreset" in den Einstellungen): der
    // schlanke Ablauf – ohne Umgebungsverdeckung und Lichtstrahlen (je ein bildfüllender Durchgang mehr), sonst wie
    // die sparsamen Stufen integrierter GPUs, aber in voller Auflösung
    void chooseMobileGpuPreset();
    // Anzeige: Fenster -> randlos -> Vollbild; VSync; Bildrate-Grenzen (im Vordergrund und ohne Fokus)
    void        cycleDisplayMode(int step = 1);
    std::string displayModeValue() const;
    void        toggleVsync();
    // Bloom, Umgebungsverdeckung oder Farbabstimmung (setting = bloom_ usw.) umschalten, an den Renderer geben, speichern
    void        togglePostEffect(bool& setting);
    void        setMaxFps(int fps); // 0 = unbegrenzt
    void        cycleUiScale(int step); // Oberflächengröße in 10-%-Schritten
    void        cycleBackgroundFps(int step = 1);
    // Wartet am Ende eines Frames, bis die Bildrate-Grenze erreicht ist (frameStart = Beginn des Frames)
    void        limitFrameRate(std::chrono::steady_clock::time_point frameStart);
    // --ui: Menü per Skript bedienen. Schritte mit ";" getrennt, je einer alle paar Frames:
    //   click BESCHRIFTUNG | next BESCHRIFTUNG | prev BESCHRIFTUNG (Pfeile ">"/"<" einer Auswahlzeile) |
    //   type TEXT | clear (Textfeld leeren) | key left/right/up/down/enter/esc/tab | wait FRAMES
    // Beschriftung wie angezeigt (sonst der erste Eintrag, der so beginnt). Am Ende stehen alle Werte im Log.
    void        runUiScript(int frame);
    void        logUiWidgets() const;
    std::string lightShaftsValue() const;
    void chooseRace(Race race); // Rasse für neue Charaktere
    void chooseFaction(Faction faction);
    void toggleScreenShake();
    void cycleVolume(int step = 1); // Lautstärke in Zehnerschritten 0..100 %

    void loadSettings();
    void saveSettings() const;

    NetSystem              netSystem_; // Winsock, vor allen Sockets
    HostedServer           host_;      // läuft nur, solange dieser Spieler hostet
    bool                   hostSolo_ = false; // host_ ist das Einzelspiel einer Verteidigungswelt
    DefenseView            defense_;   // Verteidigung: Partie und Gegner vom Server
    // Gegnerarten aus den Vorlagen des Projekts (logic/Project.h; Index = MonsterKind). Vorerst liest der Client das
    // Projekt selbst von der Platte – beim Hosten und im Einzelspiel dasselbe wie der Server
    std::vector<MonsterDef> monsterDefs_{MonsterDef{}};
    const MonsterDef& monsterDefOf(MonsterKind kind) const {
        return monsterDefs_[std::min((size_t)kind, monsterDefs_.size() - 1)];
    }
    std::vector<ResourceNode> resources_; // Verteidigung: Sammelstellen (aus der Welt, wie beim Server)
    ResourceField          resourceField_; // ... und welche gerade genommen sind (vom Server)
    int                    swingResource_ = -1; // Sammelstelle, gegen die der laufende Hieb geht
    // Bausystem (Verteidigung): Stand vom Server (BuildingsMsg, ggf. in Teilen), Kollision, Baumodus (G)
    std::vector<Piece>       pieces_;
    std::vector<BoxCollider> pieceBoxes_;
    uint32_t                 piecesRevision_ = 0;
    std::vector<Piece>       piecesIncoming_;      // Teile einer neuen revision, bis alle da sind
    uint32_t                 incomingRevision_ = 0, incomingParts_ = 0;
    bool                     buildMode_ = false;
    int                      buildKind_ = (int)PieceKind::WoodWall;
    int                      buildRotation_ = 0;
    bool                   ready_ = false; // Verteidigung: selbst "bereit" gestimmt
    bool                   defenseOptionsSent_ = false; // --ready / --debug-defense schon geschickt
    float                  nexusConfirmAt_ = -100;      // time_ des ersten N (Nexus versetzen braucht ein zweites)
    float                  lastAutoGather_ = -100;      // --gather: höchstens alle 0,3 s
    LocalAddresses         hostAddresses_; // Adressen, mit denen sich Freunde verbinden (beim Hosten)
    Window                 window_;
    Renderer               renderer_;
    std::unique_ptr<World> world_;
    uint32_t               worldSeed_ = 0;
    WorldSettings          worldSettings_;
    WindModel              wind_;      // Wind aus Serverzeit und Seed (Wind.h)
    bool                   worldIsTest_ = false;
    // Spielart des Projekts der Welt (kommt mit den Inhalten vom Server): Seitenansicht = Jump-and-Run mit eigener
    // Bewegung (rules/SideScroller.h), Kamera von der Seite, eigene Figur im Bild, anderes HUD
    PlayRules              playRules_;
    bool                   sideView() const { return playRules_.sideView; }
    Camera                 sideCamera(const Camera& firstPerson, float dt);
    void                   drawSideHud(float s);
    // Figurenwahl der Seitenansicht: beim Betreten (und mit C) stehen die vier Figuren am Start nebeneinander, A/D
    // bzw. Pfeile oder 1-4 wählen, Leertaste (bzw. W, Pfeil hoch) bestätigt. Solange steht die eigene Figur still
    bool                   choosing_ = false;
    int                    choice_ = 0;           // Figur (rules/SideScroller.h), die gerade gezeigt wird
    float                  choiceSince_ = 0;      // time_ beim letzten Wechsel (kleiner Hüpfer der gewählten)
    bool                   choicePending_ = false; // gewählt, die Aktion wartet noch auf den Serverzustand
    void                   updateCharacterChoice();
    Vec3                   choiceSpot(int index) const; // Fußpunkt der Figur index in der Reihe
    Camera                 choiceCamera() const;
    void                   appendChoiceModels();
    void                   drawCharacterChoice(float s, const Camera& camera);
    float                  sideLead_ = 0, sideCamY_ = 0; // Vorausblick (m, weich) und Höhe, der die Kamera folgt
    bool                   sideCamValid_ = false;
    std::vector<BoxCollider> sceneBlocks_;  // Blöcke der Szene (Kollision; stehen mit in pieceBoxes_)
    std::vector<ScenePickup> scenePickups_; // Aufsammelbares der Szene (Nummer = Bit in DefenseState::pickupsTaken)
    std::optional<Scene>   scene_; // gespielte Szene (--szene) bzw. Karte der Welt vom Server, sonst leer
    bool                   sceneMatch_ = false; // die Szene ist die Karte einer Partie auf dem Server: Nexus,
                                                // Sammelstellen und Bauteile kommen von dort
    MeshData               sceneStatic_;        // Unbewegtes der Szene (bleibt, wenn sich die Bauteile ändern)
    Player                 player_;
    PlayerInventory        inventory_;
    CharacterScreen        character_;
    TouchControls          touch_; // Handy: Stick links, Kamera rechts, Knöpfe (wird zu Tasten und Maus)
    ModelViewer            viewer_;
    bool                   viewerGrass_ = true; // Gras im Modellbetrachter (aus: Füße und Schuhe frei sichtbar)
    RemotePlayers          remotes_;
    NetClient              net_;
    FpsCounter             fps_;
    Overlay                overlay_;
    Ui                     ui_;
    GameAudio              audio_;
    MeshData               dynamicObjects_;
    MeshData               toonObjects_; // Figuren im Anime-Stil (toon.frag), nur im Modellbetrachter
    std::vector<ModelInstance> modelInstances_; // Modelle aus Dateien in diesem Frame (Betten), jedes Frame neu
    GameOptions            options_;

    Screen              screen_ = Screen::MainMenu;
    Screen              uiScreen_ = Screen::Playing; // für welchen Bildschirm der UI-Fokus gilt
    Mode                mode_ = Mode::Local;
    MenuPage            menuPage_ = MenuPage::None;
    double              now_ = 0;  // Sekunden seit Start, ungekürzt (Zeitbasis fürs Netzwerk)
    float               time_ = 0; // Spielzeit (Animationen, Oberfläche)
    float               playingSince_ = 0;
    // Menühintergrund: stillstehende Kamera an zufälligem Ort; außer in Testläufen bei jedem Start andere Orte
    Camera              menuSpot_;
    float               menuSpotSince_ = 0;          // time_ des letzten Ortswechsels
    const World*        menuSpotWorld_ = nullptr;    // für welche Welt der Ort gewählt wurde
    Random              menuRandom_{1};
    bool                pauseShown_ = false;
    bool                pauseOptions_ = false; // im Pausemenü ist die Seite "Optionen" offen
    bool                debugPanel_ = false;   // Debug-Leiste offen (Maus frei, kein Pausemenü)
    // Tag und Nacht: clock_ ist die angezeigte Uhr (läuft jedes Frame weiter, online vom Snapshot gestellt),
    // localClock_ führt im lokalen Spiel die Zeit (wie online der Server)
    WorldClock          clock_;
    WorldClock          localClock_;
    double              clockHoldUntil_ = 0; // bis dahin Snapshots die Uhr nicht stellen lassen (Schieberegler)
    float               pendingTime_ = -1, pendingMoon_ = -1; // noch nicht gesendete Debug-Werte
    float               pendingClouds_ = -2;                  // < -1: nichts zu senden
    float               pendingCirrus_ = -2;                  // ebenso
    float               pendingWind_ = -2;                    // ebenso
    int                 pendingStop_ = -1;                     // ... Zeit anhalten (1) / laufen lassen (0)
    double              lastClockSend_ = 0;
    bool                clockPending_ = false; // --time/--moon online noch an den Server schicken
    bool                openPauseOptions_ = false; // --page pause-optionen: beim ersten Pausemenü gleich öffnen
    bool                openDebugPanel_ = false;   // --page debug
    PlayerAnimation     ownAnimation_; // eigene Figur (nur in der Charakteransicht zu sehen)
    size_t              shadowIndices_ = SIZE_MAX; // so viele Indizes von dynamicObjects_ werfen Schatten
    // Bäumefällen
    Forest              forest_;      // lokal die Autorität, online eine Kopie vom Server
    LogPhysics          logPhysics_;  // nur lokal: Physik gefällter Stämme (online rechnet der Server)
    float               logPhysicsTime_ = 0; // s, noch nicht gerechnete Zeit (feste Schritte kTickDt)
    TreeEffects         treeFx_;
    GrassField          grassField_;             // Gras um die Kamera (wird nachgeladen)
    Ambience            ambience_;               // Nebel, Laub, Vögel, Insekten (reine Optik, Ambience.h)
    std::vector<ParticleInstance> particles_;    // Teilchen dieses Frames
    bool                          equipApplied_ = false; // --equip schon angewendet (online nach der ersten Tasche)
    GrassTrail                    grassTrail_;   // Gras weicht Figuren aus (rein optisch)
    std::vector<GrassTrail::Walker> walkers_;    // Figuren dieses Frames für grassTrail_
    std::vector<TorchFlame>       torchFlames_;  // Fackeln dieses Frames (eigene, andere Spieler, Testfackeln)
    std::vector<PointLight>       lights_;       // Punktlichter dieses Frames (aus den Fackeln)
    bool                showAmbience_ = true;     // Debug-Leiste: Atmosphäre zeigen
    bool                showCollision_ = false;   // Debug-Leiste: Kollisionsformen zeigen (game/CollisionDebug)
    int                 waterView_ = 0;           // Debug-Leiste "Wasser": Ansicht (Renderer::setWaterView)
    int                 postView_ = 0;            // Debug-Leiste "Bild": normal / Verdeckung / Bloom (setPostView)
    uint32_t            forestShown_ = 0; // forest_.revision(), mit dem treeFx_ zuletzt abgeglichen wurde
    float               swing_ = -1;  // s seit Beginn des eigenen Axthiebs, < 0: keiner
    int                 swingTarget_ = -1;
    int                 swingLog_ = -1;
    bool                billetTaken_ = false; // in diesem Frame ein Scheit aufgehoben (E nicht noch fürs Sammeln)      // liegender Stamm, den der Hieb trifft (Index des Baums)
    bool                chopHeld_ = false; // Linksklick im Spiel gedrückt und noch gehalten
    int                 lastChopTree_ = -1; // online: zuletzt angeschlagener Baum (für "gefällt"-Meldung)
    double              lastChopAt_ = -100;
    int                 treesFelled_ = 0;
    float               nextBotMove_ = 0;
    std::string         addressInput_ = "127.0.0.1";
    std::string         nameInput_;
    std::string         playerKey_; // erkennt diesen Spieler auf Servern wieder (Spielstand)
    int                 msaa_ = 4;  // gewünschte Kantenglättung (Abtastpunkte pro Pixel: 1, 2, 4)
    ShadowMode          shadows_ = ShadowMode::Ray; // gewünscht; ohne Raytracing-GPU werden es Shadow Maps
    bool                shadowsLow_ = false;        // Shadow Maps auf "niedrig" (kleinere Kaskaden)
    Reflections         reflections_ = Reflections::High; // gewünschte Stufe der Wasserspiegelung
    CloudQuality        cloudQuality_ = CloudQuality::Medium; // Detailstufe der Wolken
    LightShafts         shafts_ = LightShafts::Simple;        // Lichtstrahlen durch Bäume und Wolken
    int                 renderScale_ = 100;   // Renderauflösung: Szene in Prozent der Fenstergröße
    bool                simpleShading_ = false; // Shaderdetail "einfach" (Renderer::setSimpleShading)
    bool                mobilePresetSaved_ = false; // Einstellungsdatei: Handy-Voreinstellung schon angewandt
    bool                shadingSaved_ = false;  // Einstellungsdatei enthielt schon das Shaderdetail
    bool                graphicsSaved_ = false; // Einstellungsdatei enthielt schon Grafikstufen (kein erster Start)
    bool                bloom_ = true;            // Nachbearbeitung: Helles leuchtet über
    bool                ambientOcclusion_ = true; // Umgebungsverdeckung (SSAO)
    bool                colorGrading_ = true;     // Farbabstimmung (LUT)
    DisplayMode         displayMode_ = DisplayMode::Windowed;
    std::string         monitor_;                 // Monitor, auf dem das Spiel zuletzt lief (Window::monitorName)
    bool                vsync_ = true;
    int                 maxFps_ = 0;          // 0 = unbegrenzt
    int                 optionsTab_ = 0;      // Optionen: 0 Grafik, 1 Anzeige, 2 Ton, 3 Steuerung
    static constexpr int kMinUiScale = 50, kMaxUiScale = 130; // %; mehr passt nicht (uiScale)
    int                 uiScalePercent_ = 100; // Oberflächengröße (Einstellung), mal der Größe aus der Fensterhöhe
    std::string         maxFpsInput_;          // Eingabefeld "Max. FPS" (frei eintippen)
    std::vector<std::string> uiSteps_;         // --ui, noch auszuführende Schritte
    int                 uiNextStepFrame_ = 10; // erst, wenn Welt und Menü stehen
    bool                uiReleaseCtrl_ = false;
    int                 backgroundFps_ = 30;  // ohne Fokus (im Hintergrund); 0 = wie im Vordergrund
    float               limiterWait_ = 0;     // s, im letzten Frame von limitFrameRate gewartet (nicht CPU-Arbeit)
    // Rasse für neue Charaktere: lokal immer diese, online nur in Welten, in denen der Spieler neu ist
    // (sonst die aus dem Spielstand, siehe player_.race())
    Race                race_ = Race::Human;
    Faction             faction_ = Faction::Grove; // im Menü gewählt; online bestätigt sie der Server
    Faction             onlineFaction_ = Faction::Grove;
    // Kampf
    int                 ownHealth_ = kBaseHealth;
    uint8_t             ownLives_ = 0;
    bool                hasCombatState_ = false; // schon ein Snapshot mit der eigenen Figur gekommen
    float               deadSince_ = 0;          // time_ beim Tod
    std::string         killedBy_;
    float               hurtAt_ = -100;          // time_ des letzten Treffers (roter Rand)
    float               hitAt_ = -100;           // time_ des letzten eigenen Treffers (Trefferzeichen)
    std::map<uint8_t, int> lastHealth_;          // Leben aller Spieler im letzten Snapshot (für "besiegt")
    float               swingDuration_ = kChopInterval; // s, Dauer des laufenden Hiebs
    int                 swingVictim_ = -1;       // Spieler-ID, die der laufende Hieb treffen soll
    // Treffer-Gefühl (Ich-Perspektive): beim Auftreffen hält die Axt kurz an (Hitstop), die Kamera ruckt in
    // Schlagrichtung; Aufleuchten, Ton und Blut kommen im selben Moment (vorhergesagt, der Server bestätigt nur)
    bool                swingConnected_ = false; // der laufende Hieb hat getroffen (Axt prallt ab)
    float               hitStop_ = 0;            // s, so lange steht der Hieb noch still
    float               viewKick_ = 0;           // 0..1, Kameraruck nach einem Treffer (klingt schnell ab)
    int                 predictedVictim_ = -1;   // wie swingVictim_: zuletzt vorhergesagter Treffer
    float               predictedAt_ = -100;     // time_ dazu
    MeshData            camps_;                  // Lagerbanner, werden jedes Frame zu dynamicObjects_ kopiert
    bool                npcsPaused_ = true;      // Debug-Schalter, anfangs an (online: Stand vom Server)
    bool                showCamera_ = true;      // F3: Kamera-Koordinaten oben links zeigen (vorerst immer an,
                                                 // damit Screenshots die Stelle gleich mitliefern)
    CombatEffects       combatFx_;               // Blut und Schadenszahlen
    float               shake_ = 0;              // Wackeln 0..1, klingt ab
    bool                screenShake_ = true;     // Einstellung (manche vertragen es nicht)
    bool                minimapTurns_ = false;
    bool                kiChat_ = true;          // Einstellung: beim Hosten startet "/ki" im Chat Claude Code (KiRunner)   // Einstellung: Minimap dreht sich mit (sonst Norden oben)
    int                 volume_ = 70;            // Gesamtlautstärke in Prozent
    int                 npcsPending_ = -1; // --stop-npcs/--run-npcs: Schalter so setzen, sobald es geht
    LocalFighter        localSelf_, localNpc_;   // nur im lokalen Spiel
    float               localAccumulator_ = 0;   // noch nicht simulierte Zeit (s)
    uint32_t            localTick_ = 0;
    // Weltauswahl (Einzelspieler und Hosten) und neue Welt
    WorldsPurpose       worldsPurpose_ = WorldsPurpose::Singleplayer;
    std::vector<WorldInfo> worlds_; // zuletzt gespielte zuerst
    int                 worldsPage_ = 0;
    std::string         newWorldName_;
    std::string         newWorldSeed_; // leer = zufällig
    WorldSettings       newWorldSettings_;
    // Projekt für neue Welten (logic/Project.h; --projekt bzw. Auswahl unter "Neue Welt"), leer = das Beispiel
    std::string              newWorldProject_;
    std::vector<std::string> projectChoices_;
    std::vector<std::string> projectMaps_; // je Projekt seine Karte (Szene), leer = Tal aus Seed und Einstellungen
    // Spielstand der lokalen Welt (nur Einzelspieler in einer gespeicherten Welt; sperrt sie für Server)
    std::unique_ptr<WorldStore> localStore_;
    double              localEarlierPlay_ = 0;  // s Spielzeit aus früheren Sitzungen
    std::string         localFirstSeen_;
    float               localSavedAt_ = 0;      // time_ des letzten Speicherns (alle kAutosaveSeconds)
    std::string         menuMessage_;
    bool                menuMessageIsError_ = false;
    std::string         serverName_;
    std::vector<Notice> notices_;
};
