#pragma once

#include <cstdint>
#include <cstring>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "rules/Combat.h"
#include "rules/Building.h"
#include "rules/Defense.h"
#include "rules/Resources.h"
#include "world/DayCycle.h"
#include "rules/Equipment.h"
#include "rules/Faction.h"
#include "world/Forest.h"
#include "rules/PlayerMovement.h"
#include "rules/Race.h"

// Netzwerkprotokoll zwischen best3dgame (Client) und best3dgame_server über UDP.
//
// Ablauf:  Client --Connect--> Server --Welcome--> Client
//          Client --Input (Befehle, ~60/s)--> Server --Snapshot (~30/s)--> alle Clients
//          Server --PlayerList (1/s und bei Änderungen, mit angelegter Ausrüstung)--> alle Clients
//          Server --Inventory (1/s und nach jeder Änderung)--> nur der Besitzer
//          Server --Forest (1/s und nach jeder Änderung: gefällte und angeschlagene Bäume)--> alle Clients
//
// Der Server ist autoritativ: er simuliert jeden Befehl mit simulatePlayer(). Der Client sagt seine
// eigene Bewegung mit demselben Code voraus und gleicht sie mit jedem Snapshot ab.
// Unzuverlässige Nachrichten werden einfach regelmäßig wiederholt (Input enthält alle noch nicht
// bestätigten Befehle, PlayerList kommt jede Sekunde), daher braucht es keine eigene Zuverlässigkeitsschicht.
// Aktionen genauso: der Client hängt alle unbestätigten Aktionen (Gegenstand verschieben, Axthieb, Angriff)
// an jeden Input, der Server bestätigt sie in der Inventory-Nachricht (ackAction) und schickt dabei den
// vollständigen Inhalt des Inventars.
// Inhalte (net/Content.h: Vorlagen des Projekts, Karte aus dem Editor): das Welcome nennt Größe und Prüfsumme des
// Blocks. Ist er nicht leer, lädt ihn der Client, bevor er die Welt betritt: er fordert Stücke an (ContentRequest,
// mehrere auf einmal, fehlende nach kurzer Zeit erneut), der Server antwortet je Stück mit einer ContentMsg – nur
// bekannten Clients und nie mehr als angefordert. Der NetClient reicht das Welcome erst weiter, wenn alles da ist.
// Kampf: Leben, Tod und Wiederbelebung entscheidet nur der Server. Der Snapshot trägt je Spieler das Leben,
// einen Zähler der Wiederbelebungen (springt die Figur dann ins Lager, wird nicht interpoliert) und wer zuletzt
// getroffen hat – so erkennt jeder Client Tode und Sieger aus dem Zustand, ohne zuverlässige Ereignisse.

constexpr uint32_t kProtocolMagic = 0x47443342; // "B3DG"
constexpr uint16_t kProtocolVersion = 41; // 41: Figurenwahl der Seitenansicht (Aktion ChooseFigure, PlayerState::figure); 40: Spielart Seitenansicht (PlayerState: airTicks, jumpBuffer, sideFlags, powers; Inhalte mit Spielart; DefenseState::pickupsTaken); 39: Inhalte mit Modelldateien, Aussehen der Gegner in den Vorlagen (Farben, Größe, Modell); 38: Inhalte vom Server (Welcome: Größe und Prüfsumme; ContentRequest, Content – Karte und Vorlagen des Projekts); 37: Projekt der Welt im Welcome (Spielmodus als Graph, Vorlagen der Gegner); 36: Flüsse folgen einer groben Route um Berge herum (anderes Gelände); 35: Bäume fällen Bäume (Fall::hang: Stamm hängt an einem Baum); 34: Holzscheite mit Physik (Lagen in LogsMsg, 10 je Baum: Krone zerfällt), krumme Stämme; 33: Physik gefällter Stämme (LogsMsg, Scheite mit Ursprung in ForestMsg); 32: im Bett liegen (Aktion LieDown = 21, PlayerState::lying); 31: Holzscheite (ForestMsg::billets, Aktion PickBillet); 30: Hieb eines Gegners ging ins Leere (MonsterView::missed); 29: Chat (ChatSend, Chat); 28: Rohstoffbeutel im Inventar (InventoryMsg); 27: Bausystem (BuildingsMsg, Aktionen Build/RemovePiece); 26: Rohstoffe und Herstellen (ResourcesMsg, Aktionen Gather/Mine/Craft, neue Werkzeuge); 25: Betten, Nexus versetzen (Aktionen mit Lage, Betten in DefenseMsg); 24: Verteidigung (Welcome: Spielmodus; DefenseMsg, MonstersMsg, Aktionen Vote/HitMonster); 23: Quellen (Quelltopf, Felsquelle, Bergsee, Wasserfall); 22: Flüsse am Hang (Falllinie, Becken und Stufen); 21: Flüsse münden in nahe Seen (anderes Gelände); 20: Schweben (kButtonFly, kButtonDown im Befehl); 19: Seen, Flüsse, Berge im Tal (Welcome); 18: Tages-/Nachtlänge in Minuten (u16); 17: Welteinstellungen (Welcome: Berge, Wasser, Wald, ...; Uhr: Wetterart, Tages-/Nachtlänge); 16: neue Bergformen (Heightmap: Kollision weit draußen anders); 15: Gegenstand Fackel (ID 28); vorher 14: Windstärke und Wolkenverschiebung in der Uhr (Snapshot), DebugWind
constexpr int      kMaxPacketSize = 1400;       // unter der üblichen MTU
constexpr int      kMaxPlayers = 32;
constexpr int      kMaxNameBytes = 20;          // UTF-8
constexpr int      kMaxCommandsPerPacket = 32;
constexpr int      kSnapshotInterval = 2;       // Server-Ticks zwischen Snapshots (60/2 = 30 Hz)
constexpr int      kMaxInventoryActions = 8;    // unbestätigte Aktionen pro Client
constexpr int      kMaxForestTrees = 65535;     // Baum-Nummern sind uint16
constexpr int      kForestFelledPerMsg = 340;   // gefällte Bäume je ForestMsg (mehr: auf mehrere Nachrichten verteilt)
constexpr int      kForestDamagedPerMsg = 40, kForestFallsPerMsg = 40, kForestBilletsPerMsg = 40;
constexpr int      kLogsPerMsg = 36;            // Stämme je LogsMsg (17 B je Stamm)
constexpr int      kBilletsPerMsg = 40;         // Scheite je LogsMsg (18 B je Scheit)
constexpr int      kMonstersPerMsg = 64;        // Gegner je MonstersMsg (mehr gibt es ohnehin nicht, kMaxMonsters)
constexpr int      kMonsterInterval = 3;        // Server-Ticks zwischen MonstersMsg (20 Hz)
constexpr int      kResourcesTakenPerMsg = 500, kResourcesDamagedPerMsg = 60; // je ResourcesMsg (mehr: aufgeteilt)
constexpr int      kPiecesPerMsg = 140;         // Bauteile je BuildingsMsg (mehr: in Teile aufgeteilt)
constexpr int      kMaxChatBytes = 120;         // UTF-8 je Chatzeile
constexpr int      kChatLinesPerMsg = 6;        // die neuesten Zeilen je ChatMsg
constexpr int      kContentChunk = 1200;        // Bytes je ContentMsg (Stück der Inhalte)
constexpr int      kContentChunksPerRequest = 16; // so viele Stücke fordert eine ContentRequestMsg höchstens an

enum class MessageType : uint8_t {
    // Client -> Server
    Connect = 1,
    Input = 2,
    ClientDisconnect = 3,
    ChatSend = 4,
    ContentRequest = 5,
    // Server -> Client
    Welcome = 10,
    Reject = 11,
    Snapshot = 12,
    PlayerList = 13,
    ServerDisconnect = 14,
    Inventory = 15,
    Forest = 16,
    Defense = 17,
    Monsters = 18,
    Resources = 19,
    Buildings = 20,
    Chat = 21,
    Logs = 22,
    Content = 23,
};

// ---------------------------------------------------------------------------
// Nachrichten
// ---------------------------------------------------------------------------
struct ConnectMsg {
    uint16_t    version = kProtocolVersion;
    uint32_t    nonce = 0; // zufällig pro Verbindungsversuch
    std::string name;
    std::string playerKey;          // 32 Hex-Ziffern, erkennt den Spieler wieder (Spielstand auf dem Server)
    bool        wantsSpawn = false; // Entwickleroption --pos/--view
    float       spawnX = 0, spawnZ = 0, spawnYaw = 0;
    Race        race = Race::Human;     // gewünschte Rasse, falls der Spieler in dieser Welt neu ist
    Faction     faction = Faction::Grove; // gewählte Fraktion (gilt bei jedem Betreten)
};

// Aktion des Spielers, die der Server zuverlässig und der Reihe nach ausführt:
//   Move: Gegenstand von Platz from nach Platz to ziehen (siehe moveItem)
//   Chop: Axthieb gegen Baum tree (Index in World::trees)
//   Attack: Hieb gegen den Spieler mit der ID target
//   DebugNpcs: Debug-Schalter, to = 1 hält alle NPCs an, 0 lässt sie weiterlaufen (gilt für alle Spieler)
//   DebugTime: Uhrzeit setzen, tree = Anteil am Tag-Nacht-Durchlauf in 1/65535 (gilt für alle Spieler)
//   DebugMoon: Mondphase setzen, to = Phase in 1/255
//   DebugClockStop: to = 1 hält die Zeit an, 0 lässt sie weiterlaufen
//   DebugClouds: Bewölkung festlegen, to = 0..254 (0 klar .. 254 bedeckt), 255 = Wetter wechselt von selbst
//   DebugCirrus: Menge der Schleierwolken festlegen, to wie bei DebugClouds
//   DebugWind: Windstärke festlegen, to = 0..254 (0 still .. 254 Sturm), 255 = wechselt mit dem Wetter
//   Vote: Verteidigung, to = 1 bereit für die nächste Runde, 0 nicht mehr
//   HitMonster: Hieb gegen den Gegner tree (MonsterView::id)
//   DebugDefense: Debug, to = 1 nächste Phase sofort, 2 alle Gegner besiegen, 3 Partie neu beginnen, 4 Rohstoffe geben,
//                 5 Nexus einmauern, 6 Gegner heranholen, 7 eigenes Leben halbieren, 8 zehn Gegner sofort (Tests)
//   PlaceBed: eigenes Bett bei posX/posZ aufstellen (bzw. dorthin versetzen), Blickrichtung to (1/256 Umdrehung)
//   MoveNexus: Nexus nach posX/posZ versetzen (nur vor der ersten Runde, einmal)
//   Gather: Sammelstelle tree mit der Hand aufheben (Ast, Stein); Mine: Hieb mit der Spitzhacke gegen Stelle tree
//   PickBillet: Holzscheit target des zerhackten Stamms tree aufheben
//   Craft: Rezept to herstellen (Index in recipes())
//   Build: Bauteil (to: Art in Bits 0-3, Richtung in 4-5) bei Feld posX/posZ; RemovePiece: Teil tree abreißen
//   LieDown: ins eigene Bett legen (in Reichweite; aufstehen über die Bewegung, siehe PlayerState::lying)
//   ChooseFigure: Seitenansicht – mit der Figur to spielen (rules/SideScroller.h, PlayerState::figure)
struct InventoryAction {
    enum class Kind : uint8_t {
        Move = 0, Chop = 1, Attack = 2, DebugNpcs = 3, DebugTime = 4, DebugMoon = 5, DebugClockStop = 6,
        DebugClouds = 7, DebugCirrus = 8, DebugWind = 9, Vote = 10, HitMonster = 11, DebugDefense = 12,
        PlaceBed = 13, MoveNexus = 14, Gather = 15, Mine = 16, Craft = 17, Build = 18, RemovePiece = 19,
        PickBillet = 20, LieDown = 21, ChooseFigure = 22
    };
    static constexpr uint8_t kLastKind = 22;
    uint32_t sequence = 0; // fortlaufend pro Verbindung, ab 1
    Kind     kind = Kind::Move;
    uint8_t  from = 0, to = 0;
    uint16_t tree = 0;
    uint8_t  target = 0;
    int16_t  posX = 0, posZ = 0; // Lage in dm (PlaceBed, MoveNexus)
};

struct InputMsg {
    uint32_t                     clientTimeMs = 0; // kommt im Snapshot zurück -> Ping
    std::vector<PlayerCommand>   commands;         // älteste zuerst
    std::vector<InventoryAction> actions;          // unbestätigte Inventar-Aktionen, älteste zuerst
};

struct ClientDisconnectMsg {};

// Chat: der Client schickt seine Zeile mit fortlaufender Nummer, bis der Server sie bestätigt (ChatMsg::ackSeq).
// "/ki TEXT" geht zusätzlich an die KI des Hosts (MCP-Server, tools/mcp) – sehen können sie trotzdem alle
struct ChatSendMsg {
    uint32_t    seq = 0;
    std::string text;
};

// Inhalte laden (net/Content.h): der Client fordert die Stücke first .. first + count - 1 an
struct ContentRequestMsg {
    uint32_t first = 0;
    uint8_t  count = 1; // höchstens kContentChunksPerRequest
};

struct WelcomeMsg {
    uint8_t     playerId = 0;
    uint32_t    worldSeed = 0;
    WorldSettings world;            // mit dem Seed: daraus erzeugt der Client dieselbe Welt
    uint32_t    serverTick = 0;
    uint8_t     maxPlayers = 0;
    std::string serverName;
    PlayerState spawn;
    bool        returning = false; // Spielstand dieses Spielers wurde geladen
    Race        race = Race::Human; // Rasse in dieser Welt (bei returning die gespeicherte, nicht die gewünschte)
    Faction     faction = Faction::Grove;
    std::string project;            // Name des Projekts der Welt (logic/Project.h), nur zur Anzeige
    uint32_t    contentSize = 0;    // Inhalte (Vorlagen, Karte: net/Content.h) in Bytes; 0 = nichts zu laden
    uint32_t    contentHash = 0;    // ihre Prüfsumme
};

struct RejectMsg {
    std::string reason;
};

struct SnapshotPlayer {
    uint8_t     id = 0;
    PlayerState state;
    uint8_t     chops = 0;    // zählt die Hiebe (Animation bei den anderen)
    uint16_t    health = 0;   // Lebenspunkte, 0 = tot
    uint8_t     lives = 0;    // zählt die Wiederbelebungen (Sprung ins Lager)
    uint8_t     attacker = kNoAttacker; // ID des Spielers, der zuletzt getroffen hat
};

struct SnapshotMsg {
    uint32_t                    serverTick = 0;
    uint32_t                    ackSequence = 0;     // letzter verarbeiteter Befehl dieses Clients
    uint32_t                    echoClientTimeMs = 0;
    WorldClock                  clock;   // Tageszeit, Mondphase, angehalten (die Uhr führt der Server)
    std::vector<SnapshotPlayer> players;
};

struct PlayerInfo {
    uint8_t      id = 0;
    uint8_t      color = 0; // Index in kPlayerColors
    Race         race = Race::Human;
    Faction      faction = Faction::Grove;
    bool         npc = false; // computergesteuerter Gegner (siehe NpcAi.h)
    std::string  name;
    EquipmentIds equipment{}; // angelegte Teile, fürs Aussehen der Figur (und maximales Leben)
};

struct PlayerListMsg {
    std::vector<PlayerInfo> players;
    bool                    npcsPaused = false; // Debug-Schalter "NPC anhalten" ist an
};

struct ServerDisconnectMsg {
    std::string reason;
};

// Vollständiges Inventar des empfangenden Spielers
struct InventoryMsg {
    uint32_t  ackAction = 0; // letzte verarbeitete InventoryAction (auch abgelehnte zählen)
    uint32_t  revision = 0;  // zählt jede Änderung auf dem Server
    uint32_t  grants = 0;    // zählt Änderungen, die nicht vom Spieler kamen (z. B. Holz) – nicht vorhersagbar
    Inventory inventory;
};

// Zustand des Waldes (für alle gleich)
// Zustand des Waldes für die Bäume first..end-1 (vollständig: was dort nicht als gefällt genannt ist, steht). Sind
// viele Bäume gefällt, verteilt der Server den Wald auf mehrere Nachrichten mit aneinandergrenzenden Bereichen.
struct ForestMsg {
    uint32_t                    revision = 0;
    uint16_t                    treeCount = 0;   // Bäume der Welt (zur Kontrolle)
    uint16_t                    first = 0, end = 0;
    std::vector<uint16_t>       felled;  // gefällte Bäume im Bereich, aufsteigend
    std::vector<Forest::Damage> damaged; // angeschlagene Bäume mit Anzahl Hiebe
    std::vector<Forest::Fall>   falls;   // liegende Bäume mit Fallrichtung und Alter (Animation und Kollision)
    std::vector<Forest::BilletPile> billets; // zerhackte Stämme mit den Scheiten, die noch liegen
};

// Lage liegender Stämme (Physik, world/LogPhysics.h): bewegte 20/s, alle liegenden 2/s. Der Client gleitet hin
// (Forest::approachLogPoses). base = Mitte der Schnittfläche gegenüber dem Fußpunkt des Baums in cm, turn = Drehung
// (Quaternion x, y, z, w mal 32767)
struct LogState {
    uint16_t tree = 0;
    int16_t  base[3] = {};
    int16_t  turn[4] = {};
    bool     moving = false;
};
struct BilletState {
    uint16_t tree = 0;
    uint8_t  index = 0; // Scheit des Baums (0..kMaxBillets-1)
    int16_t  base[3] = {}; // Mitte gegenüber dem Fußpunkt des Baums in cm
    int16_t  turn[4] = {};
    bool     moving = false;
};
struct LogsMsg {
    std::vector<LogState>    logs;
    std::vector<BilletState> billets;
};

// Verteidigung: Zustand der Partie (2/s und bei jeder Änderung)
struct DefenseMsg {
    DefenseState         state;
    std::vector<BedView> beds;
};

// Verteidigung: alle Gegner (kMonsterInterval). Wer fehlt, ist besiegt bzw. verschwunden
struct MonstersMsg {
    uint32_t                 serverTick = 0;
    std::vector<MonsterView> monsters;
};

// Verteidigung: Stand der Sammelstellen first..end-1 (vollständig: was dort nicht als genommen genannt ist, ist da).
// Wie der Wald – sind viele genommen, verteilt der Server den Stand auf mehrere Nachrichten
struct ResourcesMsg {
    uint32_t                             revision = 0;
    uint16_t                             nodeCount = 0; // zur Kontrolle (Client erzeugt dieselben Stellen)
    uint16_t                             first = 0, end = 0;
    std::vector<uint16_t>                taken;
    std::vector<ResourceField::Damage>   damaged;
};

// Verteidigung: alle Bauteile (bei jeder Änderung und alle 2 s). Passen sie nicht in ein Paket, kommen parts Teile mit
// derselben revision – der Client übernimmt den Stand, wenn alle da sind
struct BuildingsMsg {
    uint32_t           revision = 0;
    uint8_t            part = 0, parts = 1;
    std::vector<Piece> pieces;
};

// Chat: die neuesten Zeilen (fortlaufende id, der Client zeigt jede einmal) und die zuletzt angekommene eigene Zeile.
// Der Server schickt sie bei jeder neuen Zeile und, solange gerade gechattet wird, wiederholt (Pakete gehen verloren)
struct ChatLine {
    enum class Kind : uint8_t { Player = 0, Ki = 1, System = 2 };
    uint32_t    id = 0;
    Kind        kind = Kind::Player;
    std::string from; // Spielername (bei der KI "KI")
    std::string text;
};
struct ChatMsg {
    uint32_t              ackSeq = 0;
    bool                  kiThinking = false; // die KI arbeitet gerade an einem "/ki"-Wunsch
    std::vector<ChatLine> lines;
};

// Stück index der Inhalte (kContentChunk Bytes, das letzte kürzer)
struct ContentMsg {
    uint32_t             index = 0;
    std::vector<uint8_t> bytes;
};

using ClientMessage = std::variant<ConnectMsg, InputMsg, ClientDisconnectMsg, ChatSendMsg, ContentRequestMsg>;
using ServerMessage = std::variant<WelcomeMsg, RejectMsg, SnapshotMsg, PlayerListMsg, ServerDisconnectMsg, InventoryMsg,
                                   ForestMsg, DefenseMsg, MonstersMsg, ResourcesMsg, BuildingsMsg, ChatMsg, LogsMsg,
                                   ContentMsg>;

std::vector<uint8_t> encode(const ClientMessage& message);
std::vector<uint8_t> encode(const ServerMessage& message);

// nullopt bei fremden oder kaputten Paketen
std::optional<ClientMessage> decodeClientMessage(std::span<const uint8_t> packet);
std::optional<ServerMessage> decodeServerMessage(std::span<const uint8_t> packet);

// Kürzt auf maxBytes, ohne ein UTF-8-Zeichen zu zerschneiden; entfernt Steuerzeichen
std::string sanitizeName(std::string_view name, size_t maxBytes = kMaxNameBytes);

// Trikotfarben der Spieler (sRGB)
constexpr uint32_t kPlayerColors[] = {
    0xE04040, 0x3D7BE0, 0xF0C030, 0x40B860, 0xA050D0, 0xF08030,
    0x30C0C0, 0xE060A0, 0x90C030, 0x8060F0, 0xC08050, 0xF0F0F0,
};
constexpr int kPlayerColorCount = (int)std::size(kPlayerColors);
