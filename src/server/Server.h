#pragma once

#include <atomic>
#include <deque>
#include <span>
#include <map>
#include <cstdint>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "logic/Project.h"
#include "rules/Combat.h"
#include "rules/Building.h"
#include "rules/Crafting.h"
#include "rules/Pathing.h"
#include "rules/Defense.h"
#include "rules/Resources.h"
#include "rules/Equipment.h"
#include "rules/Faction.h"
#include "rules/NpcAi.h"
#include "rules/PlayerMovement.h"
#include "world/LogPhysics.h"
#include "world/World.h"
#include "math/Random.h"
#include "net/Protocol.h"
#include "net/Socket.h"
#include "scene/Scene.h"
#include "server/KiRunner.h"
#include "server/WorldStore.h"

struct ServerConfig {
    uint16_t    port = kDefaultPort;
    int         maxPlayers = 16;
    std::string name = "best3dgame Server";
    // Grund, den die Spieler sehen, wenn der Server beendet wird
    std::string shutdownMessage = "Der Server wurde beendet.";
    bool        consoleHelp = true; // Konsolenbefehle beim Start anzeigen (nicht im Spiel gehostet)
    bool        ki = false;         // KI im Chat: bei "/ki" Claude Code selbst starten (KiRunner); Konsole "ki an|aus"
};

// Dedizierter Server: nimmt Verbindungen an, simuliert alle Spieler autoritativ mit 60 Hz
// und verteilt Snapshots an alle Clients. Die Welt (Seed) und die Spielstände kommen aus dem WorldStore;
// gespeichert wird beim Verlassen eines Spielers, jede Minute und beim Beenden.
// Solange Spieler da sind, läuft ein NPC-Gegner mit: er belegt einen freien Spielerplatz (Client::npc) und ist
// für die Clients ein Spieler wie jeder andere, nur ohne Verbindung und Spielstand.
class Server : private LogicHost {
public:
    Server(const ServerConfig& config, WorldStore& store);

    // Öffnet den UDP-Port. Optional vor run(), um Fehler (Port belegt) sofort zu erfahren.
    bool open(std::string& error);

    // Läuft, bis requestStop() aufgerufen oder "quit" eingegeben wird. Liefert den Exit-Code.
    // Öffnet den Port selbst, falls open() noch nicht aufgerufen wurde.
    int run();

    // Thread-sicher (z. B. aus dem Strg+C-Handler)
    void requestStop() { stop_ = true; }

    // Thread-sicher: Zeile von der Konsole, wird im nächsten Tick ausgeführt
    void queueConsoleLine(std::string line);

private:
    struct Client {
        bool        active = false;
        bool        npc = false;        // computergesteuert: keine Verbindung, kein Spielstand
        NpcBrain    brain;              // nur NPC
        NetAddress  address;
        NetAddress  localAddress;       // eigene Adresse, an die der Client schreibt (Absender der Antworten)
        uint32_t    nonce = 0;
        std::string name;
        uint8_t     color = 0;
        Race        race = Race::Human; // aus dem Spielstand, sonst wie gewünscht (ConnectMsg)
        Faction     faction = Faction::Grove; // wie im Menü gewählt (ConnectMsg)
        PlayerState state;
        Vec3        knock;              // nur NPC: Rückstoß nach einem Treffer (m/s, klingt ab)
        uint32_t    lastSequence = 0;   // zuletzt simulierter Befehl
        float       credit = 0;         // wie viele Befehle gerade simuliert werden dürfen (gegen Speedhacks)
        uint32_t    lastClientTimeMs = 0;
        double      lastClientTimeAt = 0;
        double      lastHeard = 0;      // Zeitpunkt des letzten Pakets
        double      joinedAt = 0;
        Inventory   inventory;
        uint32_t    lastAction = 0;     // zuletzt verarbeitete Aktion
        uint32_t    lastChatSeq = 0;    // zuletzt angekommene Chatzeile
        uint32_t    inventoryRevision = 0;
        uint32_t    inventoryGrants = 0; // Änderungen durch den Server (Holz)
        bool        inventoryDirty = false; // Inventory-Nachricht im nächsten Tick schicken
        float       swingCredit = 2;    // Hiebe (Baum oder Gegner) auf Vorrat, gegen zu schnelles Zuschlagen
        uint8_t     chops = 0;          // zählt die Hiebe, geht mit dem Snapshot raus (Animation)
        // Kampf (siehe Combat.h)
        Vitality    life;
        // Spielstand
        std::string key;                // Spielerschlüssel (Dateiname des Spielstands)
        bool        returning = false;  // Spielstand wurde geladen
        double      earlierPlaySeconds = 0;
        std::string firstSeen;
        bool        ready = false;      // Verteidigung: bereit für die nächste Runde
        // Seitenansicht (ServerDefense.cpp updateSideGame): Ereignisse nur einmal melden; Ablauf der Fähigkeiten
        bool        fell = false, atGoal = false;
        double      powersUntil = 0;    // > 0: dann verfallen die Fähigkeiten (PlayerState::powers)
    };

    // Verteidigung: ein Gegner (keine Verbindung, kein Spielerplatz). Bewegt sich mit simulatePlayer, entscheidet mit
    // thinkNpc (Ziel: Spieler in der Nähe, sonst der Nexus)
    struct Monster {
        uint16_t    id = 0;
        MonsterKind kind = MonsterKind::Treant;
        PlayerState state;
        Vitality    life;
        int         maxHealth = 1, damage = 1, nexusDamage = 1;
        float       speed = 1;      // Faktor aufs Gehtempo (Wave::speed)
        float       stuckFor = 0;   // s ohne Fortschritt zum Ziel (dann das nächste Bauteil angreifen)
        float       progressRef = 1e9f; // Abstand bzw. Wegkosten zum Ziel beim letzten Fortschritt
        NpcBrain    brain;
        uint8_t     swings = 0;     // zählt die Hiebe (Animation bei den Clients)
        double      removeAt = 0;   // besiegt: dann verschwinden (Sterbeanimation bei den Clients)
        bool        moving = false;
        Vec3        knock;          // Rückstoß nach einem Treffer (m/s, klingt ab)
        // Laufender Hieb (kMonsterStrikeAt): Ziel und Richtung stehen beim Ausholen fest, getroffen wird am Ende
        float       strikeIn = -1;  // s bis zum Treffer, < 0: kein Hieb
        float       strikeYaw = 0;  // Bogenmaß, Richtung des Hiebs
        int         strikePlayer = -1;
        uint16_t    strikePiece = 0;
        bool        strikeNexus = false;
        bool        missed = false; // letzter Hieb ging ins Leere (Clients: Arm schwingt durch)
        // Wache (rules/Defense.h): von der Karte an einen Platz gestellt, bewacht ihn statt zum Nexus zu ziehen
        bool        guard = false;
        uint32_t    entity = 0;     // ihr Objekt in der Szene (Spielstand: besiegte Wachen)
        Vec3        home;           // ihr Platz
        float       homeYaw = 0;    // Bogenmaß, Blick an ihrem Platz
        // Seitenansicht: läuft Streife
        float       patrolDir = -1; // -1 nach links, +1 nach rechts
        int         turnWait = 0;   // Ticks, in denen er nicht schon wieder umkehrt
    };
    void finishStrike(Monster& m, double now); // Hieb trifft (oder geht ins Leere)
    const MonsterDef& defOf(const Monster& m) const { // Werte seiner Vorlage
        return monsterDefs_[std::min((size_t)m.kind, monsterDefs_.size() - 1)];
    }
    static constexpr float kMonsterGap = 0.35f; // m Luft zwischen zwei Gegnern (zum Körperradius dazu)
    bool nearBox(const Vec3& p, float distance) const;
    void spawnMonsterAt(float x, float z, double now); // mit den Werten von wave_

    // --- Logik des Spielmodus (ServerLogic.cpp): der Ablauf der Partie kommt als Graph aus dem Projekt ---
    // Werte, mit denen Gegner gerade erscheinen (Knoten "Welle starten"; sonst die der Vorlage)
    struct WaveValues {
        uint8_t kind = 0;        // Vorlage
        int     health = 55, damage = 7, nexusDamage = 3;
        float   speed = 0.45f;   // Faktor aufs Gehtempo der Spieler
        float   interval = 1.5f; // s zwischen zwei Gegnern aus dem Dorf
    };
    struct PendingEvent {
        LogicEvent event = LogicEvent::Count;
        uint8_t    count = 0;
        double     args[3] = {};
    };
    struct LogicTimer {
        int    name = 0;     // Index des Namens in LogicProgram::texts
        double at = 0;       // Serverzeit, zu der er abläuft
        float  interval = 0; // > 0: wiederholt sich
    };
    void        loadProject();                 // Projekt der Welt laden und seinen Graphen übersetzen
    WaveValues  templateWave(int kind) const;  // Werte einer Vorlage
    void        fireLogic(LogicEvent event, std::initializer_list<double> args = {}); // Ereignis vormerken
    void        runLogic(double now);          // vorgemerkte Ereignisse ausführen (nie in der Schleife über Gegner)
    void        logicCall(LogicFn fn, const double* in, double* out, std::span<const std::string> texts) override;
    void        enterPhase(int phase, float seconds, bool announce); // announce: Ereignis "Phase beginnt", speichern
    std::string skipPhase(double now);         // Debug/API: als wären alle bereit bzw. die Zeit um; Name der neuen Phase
    void        updateLogicTimers(double now);
    void        syncShownVariables();          // Variablen mit Anzeige -> DefenseState (Runde, Runden)
    // Inhalte für die Clients (net/Content.h): Vorlagen des Projekts und die Karte, einmal gepackt
    void        buildContent();
    void        sendContent(const Client& client, const ContentRequestMsg& request) const;
    std::vector<uint8_t>      content_;
    uint32_t                  contentHash_ = 0;
    Project                   project_;
    LogicVm                   logic_;
    std::vector<MonsterDef>   monsterDefs_;    // je Vorlage (Index = MonsterKind)
    std::vector<PendingEvent> logicQueue_;
    std::vector<LogicTimer>   timers_;
    double                    logicNow_ = 0;   // Zeit des laufenden Ticks (für die Knoten)
    int                       phaseIndex_ = 0; // Phase des Projekts (ModePhase)
    int                       resumePhase_ = 0; // damit geht es nach dem Laden weiter (ein Kampf wird nicht gespeichert)
    float                     resumeSeconds_ = -1;
    bool                      allReady_ = false;    // "alle bereit" schon gemeldet
    bool                      timeUpFired_ = false; // "Zeit um" schon gemeldet
    bool                      waveActive_ = false;  // eine Welle läuft ("alle Gegner besiegt" steht noch aus)
    bool                      nexusAllowed_ = true; // Logik erlaubt das Versetzen des Nexus
    bool                      defenseSave_ = false; // nach den Regeln speichern

    // Chat und KI (ServerChat.cpp): Zeilen der Spieler an alle; "/ki TEXT" kommt zusätzlich in kiQueue_, die der
    // MCP-Server des Hosts (tools/mcp) über Admin-Pakete abholt. Admin-Pakete beginnen mit "B3DKI " und werden nur von
    // diesem Rechner angenommen (127.0.0.1 bzw. ::1) – andere Spieler können so keine Befehle schicken
    struct KiRequest {
        uint32_t    id;
        uint8_t     player;
        std::string name, text;
    };
    void handleChat(Client& client, const ChatSendMsg& msg, double now);
    void addChatLine(ChatLine::Kind kind, std::string from, std::string text, double now);
    void sendChat(double now);
    bool handleAdminPacket(const NetAddress& from, const NetAddress& local, std::span<const uint8_t> packet, double now);
    std::string adminCommand(const std::string& command, std::string args, double now);
    struct AdminCommand; // Server-API (ServerChat.cpp): Name, Argumente, Beschreibung, Ausführung
    static const std::vector<AdminCommand>& adminCommands();
    std::string kiSay(std::string text, bool goesOn, double now);
    std::string playerJson(const Client& c, double now) const;
    std::string adminStateJson() const;
    Client*     clientById(int id);
    std::vector<ChatLine>  chat_;              // die letzten Zeilen
    uint32_t               nextChatId_ = 1;
    double                 chatActiveUntil_ = 0; // bis dahin wird der Chat wiederholt verschickt
    bool                   chatDirty_ = false;
    std::deque<KiRequest>  kiQueue_;
    uint32_t               nextKiId_ = 1;
    double                 kiThinkingUntil_ = 0; // die KI arbeitet an einem Wunsch ("KI überlegt" im Chat)
    bool                   kiThinkingSent_ = false;
    double                 kiPolledAt_ = -100;
    void                   updateKi(double now); // Claude Code starten, wenn Wünsche warten (KiRunner)
    KiRunner               kiRunner_;
    bool                   kiAuto_ = false;      // ServerConfig::ki, umschaltbar mit "ki an|aus"
    bool                   kiWasRunning_ = false;
    double                 kiStartedAt_ = -100, kiRetryAt_ = 0;  // zuletzt hat der MCP-Server nachgefragt (sonst: Hinweis im Chat) // ein Bauteil näher als distance (waagrecht)
    Vec3 spreadOut(const Monster& m, const Vec3& next, double now) const; // Gruppe verteilen (Wegziel anpassen)

    void receivePackets(double now);
    void handleConnect(const NetAddress& from, const NetAddress& local, const ConnectMsg& msg, double now);
    void handleInput(Client& client, const InputMsg& msg, double now);
    void handleInventoryActions(Client& client, const std::vector<InventoryAction>& actions, double now);
    void handlePickBillet(Client& client, int tree, int index);
    void handleChop(Client& client, int tree, double now);
    void handleAttack(Client& attacker, int target, double now);
    void updateLife(Client& client, double now); // Heilung und Wiederbelebung
    void updateNpc(double now);                   // NPC anlegen/entfernen und einen Tick lang steuern
    Client* spawnNpc(Faction faction, double now);
    // Hindernisse für die Bewegung von self: die anderen lebenden Figuren und die liegenden Stämme
    MoveObstacles obstaclesFor(const Client& self);
    // Startpunkt im Lager der Fraktion (zufällig verteilt, damit nicht alle aufeinander stehen)
    PlayerState campSpawn(Faction faction);
    void sendForest(double now);
    void loadForest(double now);
    bool saveForest(double now);
    bool saveClock();
    void tick(double now);
    void sendSnapshots(double now);
    void sendPlayerList();
    void sendInventory(Client& client);
    void dropClient(Client& client, const std::string& reason, bool notify);
    bool savePlayer(const Client& client, double now);
    int  saveAll(double now); // liefert die Anzahl gespeicherter Spieler
    void executeConsoleCommands();

    // --- Verteidigung (ServerDefense.cpp) ---
    bool        defenseMode() const { return world_.settings().defense(); }
    void        loadDefense();
    void        saveDefense();
    void        resetDefense(double now);        // neue Partie: Runde 1, Nexus heil
    void        updateDefense(double now);       // ein Tick: Abstimmung, Phasen, Gegner
    void        updateMonsters(double now);
    void        spawnMonster(double now);
    void        placeGuards();                   // Wachen der Karte aufstellen (alle bis auf die besiegten)
    void        restGuard(Monster& m);           // Wache ruht an ihrem Platz (nichts zu simulieren)
    void        defeatMonster(Monster& m, double now); // besiegt: liegt noch kCorpseSeconds da; Wachen merken
    int         waveMonsters() const;            // lebende Gegner ohne die Wachen (was zur Welle zählt)
    int         guardCount() const;              // lebende Wachen
    // --- Spielart Seitenansicht (rules/SideScroller.h; Regeln des Projekts, sonst nullptr) ---
    const SideRules* sideRules() const { return defenseMode() && project_.play.sideView ? &project_.play.side : nullptr; }
    void        updateSideGame(double now);      // Absturz, Ziel, Aufsammelbares, Berührung mit Gegnern
    void        updateSideMonster(Monster& m, double now); // Streife
    float       sideStandHeight(float x, float maxY) const; // Oberkante der Blöcke bei x (für Start, Gegner, Ziel)
    void        handleVote(Client& client, bool ready);
    void        handleHitMonster(Client& client, int id, double now);
    void        handleDebugDefense(Client& client, int what, double now);
    void        sendDefense();
    void        sendMonsters();
    PlayerState nexusSpawn();                    // Start und Wiederbelebung am Nexus (ohne Bett)
    PlayerState bedSpawn(const Client& client);  // am eigenen Bett, ohne Bett am Nexus
    void        handlePlaceBed(Client& client, float x, float z, float yaw);
    void        handleLieDown(Client& client);   // ins eigene Bett legen (aufstehen: Bewegung, simulatePlayer)
    void        bedsChanged();                   // Kollision der Betten neu (bedBoxes_)
    void        wakeUp(Client& client);          // liegt im Bett: aufstehen (Treffer, Bett versetzt)
    void        handleMoveNexus(Client& client, float x, float z);
    void        handleGather(Client& client, int node, bool mine, double now); // Hand bzw. Spitzhacke
    void        handleCraft(Client& client, int recipe);
    bool        nearWorkbench(const Client& client) const;
    void        sendResources(double now);
    void        handleBuild(Client& client, PieceKind kind, int i, int j, int dir);
    void        handleRemovePiece(Client& client, int id);
    void        buildingsChanged();              // Kollision neu, verschicken, speichern
    void        sendBuildings();
    void        rebuildFlow();                   // Flussfeld neu (Bauteile oder Nexus geändert)
    bool        hitPiece(uint16_t id, int damage); // Gegner schlägt ein Bauteil; true, wenn es dabei zerfällt
    std::vector<BedView> bedViews() const;       // Betten mit den IDs ihrer Besitzer (wer nicht da ist: 255)
    int         readyCount() const;

    Client*     findClient(const NetAddress& address);
    int         activeCount() const;
    std::string uniqueName(std::string wanted) const;
    uint8_t     freeColor() const;
    WelcomeMsg  welcomeFor(const Client& client, uint8_t id) const;

    void send(const NetAddress& to, const NetAddress& local, const ServerMessage& message) const;
    void send(const Client& client, const ServerMessage& message) const;
    void sendToAll(const ServerMessage& message) const;
    void sendLogs(bool all, double now); // Lage der Stämme: bewegte bzw. alle liegenden (LogsMsg)

    ServerConfig        config_;
    WorldStore&         store_;
    // Karte der Welt: die Szene, die das Projekt der Welt nennt (Project::map, nur Verteidigung); leer = das Tal aus
    // Seed und Einstellungen. Steht vor world_, die daraus gebaut wird
    std::optional<Scene> scene_;
    World               world_;
    UdpSocket           socket_;
    std::vector<Client> clients_; // Index = Spieler-ID
    uint32_t            tick_ = 0;
    bool                playerListDirty_ = false;
    Forest              forest_;
    bool                forestDirty_ = true;
    Random              rng_;
    bool                npcsPaused_ = true; // Debug-Schalter der Spieler: NPC steht still (anfangs an, F9)
    WorldClock          clock_;             // Tageszeit und Mondphase (gespeichert in sky.txt)
    std::vector<LogCollider> logs_;          // liegende Stämme, einmal pro Tick aus forest_ (dazu die Felsen)
    std::vector<LogCollider> rocks_;         // Felsen und Erzadern (Kapseln), einmal pro Tick
    LogPhysics          logPhysics_;         // Physik gefällter Stämme (Jolt)
    std::vector<uint16_t> knocked_;          // nur geleert: umgestoßene Bäume gehen als Fall in der ForestMsg raus
    std::vector<uint16_t> logScratch_;
    std::vector<Vec3>   otherPlayers_;       // Zwischenspeicher für obstaclesFor
    // Verteidigung
    DefenseState         defense_;
    bool                 nexusMoved_ = false;
    struct Bed {
        float x = 0, z = 0, yaw = 0;
    };
    std::map<std::string, Bed> beds_; // je Spielerschlüssel
    std::vector<TurnedBox> bedBoxes_; // Kollision der Betten (nur für Spieler; Richtung wie im Netz, bedYawStep)
    bool                 defenseDirty_ = true;
    std::vector<Monster> monsters_;
    uint16_t             nextMonsterId_ = 1;
    int                  monstersToSpawn_ = 0;
    double               nextSpawnAt_ = 0;
    WaveValues           wave_{};
    bool                 monstersShown_ = false; // zuletzt geschickte MonstersMsg war nicht leer
    bool                 monstersQuiet_ = false; // alle Gegner sind ruhende Wachen: MonstersMsg nur zweimal je s
    std::vector<PlacedEnemy> mapGuards_;         // Gegner, die die Karte aufstellt (höchstens kMaxGuards)
    std::set<uint32_t>   guardsDefeated_;        // davon besiegt (Objektnummern), gespeichert in defense.txt
    std::vector<BoxCollider> blockBoxes_;        // Blöcke der Karte (fest; stehen mit in boxes_)
    std::vector<ScenePickup> pickups_;           // Aufsammelbares der Karte
    std::vector<double>  pickupBackAt_;          // je Nummer: 0 = liegt da, sonst Zeit, zu der es wiederkommt
    std::vector<ResourceNode> resources_;        // Sammelstellen (aus der Welt)
    ResourceField        resourceField_;
    bool                 resourcesDirty_ = true;
    std::vector<Piece>   pieces_;                // Bauteile
    std::vector<BoxCollider> boxes_;             // ihre Kästen (Bewegung)
    uint16_t             nextPieceId_ = 1;
    uint32_t             buildingsRevision_ = 1;
    bool                 buildingsDirty_ = true;
    bool                 buildingsSave_ = false;  // Haltbarkeit geändert: beim nächsten Speichern mitschreiben
    FlowField            flow_;                   // Wege der Gegner zum Nexus (um die Bauteile herum)

    std::atomic<bool>        stop_{false};
    std::mutex               consoleMutex_;
    std::vector<std::string> consoleLines_;
};
