#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

// Visuelle Logik: Katalog der Knoten ("Nodes"), aus denen man im Editor Spielregeln zusammensteckt.
//
// Leitlinien (damit die Logik im Spiel nichts kostet):
// - Ein Graph wird beim Laden in flachen Bytecode übersetzt (LogicProgram.h) – zur Laufzeit gibt es keine Knoten,
//   keine Namen und keine Speicheranforderungen mehr.
// - Logik läuft nur, wenn etwas passiert (Ereignis-Knoten), nie je Frame, und nur dort, wo die Regeln entschieden
//   werden (auf dem Server; das Einzelspiel hat seinen Server im Spiel). Der Client und der Renderer führen keine
//   Logik aus.
// - Knoten sind große, fertige Bausteine ("Welle starten", "Alle Spieler heilen"). Was je Tick über viele Dinge
//   läuft (Gegner-KI, Wegfindung, Bewegung, Kampf), bleibt C++ und wird vom Graphen nur angestoßen und eingestellt.
//
// Neue Knoten: Eintrag in LogicNodes.cpp; braucht er die Spielwelt, dazu ein LogicFn bzw. LogicEvent und dessen
// Umsetzung in server/ServerLogic.cpp.

// Art eines Anschlusses ("Pin"). Verbinden lassen sich nur gleiche Arten.
enum class PinType : uint8_t {
    Exec,     // Ablauf: in welcher Reihenfolge Aktionen laufen
    Number,   // Zahl
    Bool,     // Wahrheit (wahr/falsch)
    Text,     // Text (nur fest im Knoten, z. B. der Name eines Zeitgebers oder eine Meldung)
    Player,   // ein Spieler
    Enemy,    // ein Gegner
    Template, // Vorlage (Asset mit Eigenschaften, Project.h)
    Phase,    // Phase der Partie
    Item,     // Gegenstand
    Place,    // Ort auf der Karte (x, z in m)
};
const char* pinTypeName(PinType type);
// Register je Wert (Ort: x und z)
constexpr int pinSlots(PinType type) { return type == PinType::Exec ? 0 : type == PinType::Place ? 2 : 1; }
// Wert steht als Text im Knoten (Name), die Zahl dazu ergibt sich erst beim Übersetzen
constexpr bool pinIsNamed(PinType type) {
    return type == PinType::Text || type == PinType::Template || type == PinType::Phase || type == PinType::Item;
}
// Diese Arten kann man nicht fest eintragen: der Anschluss muss verbunden sein
constexpr bool pinNeedsLink(PinType type) {
    return type == PinType::Player || type == PinType::Enemy || type == PinType::Place;
}

enum class NodeKind : uint8_t {
    Event,          // Beginn einer Regel: "wenn das passiert" (Eingänge sind Filter, Ausgänge die Angaben dazu)
    CustomEvent,    // eigenes Ereignis (Name im Knoten), ausgelöst vom Knoten "Eigenes Ereignis auslösen"
    Action,         // tut etwas, dann geht es am Ablauf-Ausgang weiter
    Pure,           // rechnet nur (kein Ablauf): wird ausgewertet, wenn eine Aktion den Wert braucht
    Branch,         // Verzweigung: Wahr / Falsch
    Sequence,       // Reihenfolge: Dann 1, Dann 2, Dann 3 nacheinander
    ForEachPlayer,  // Schleife über alle Spieler
    Repeat,         // Schleife N-mal
    Trigger,        // eigenes Ereignis auslösen
    GetVariable,    // Variable lesen (LogicNode::param = Name)
    SetVariable,    // Variable setzen
    ChangeVariable, // Zahl-Variable um einen Betrag ändern
};

// Schritte des Bytecodes. Ab Add: reine Rechenschritte (evalLogicOp), die auch der Übersetzer ausrechnet, wenn alle
// Eingänge feststehen (Konstanten falten).
enum class LogicOp : uint8_t {
    Return,
    Jump,           // Ziel
    JumpIfNot,      // Register, Ziel
    JumpIfNegative, // Register, Ziel
    Call,           // Ziel (bis Return)
    Native,         // Funktion der Spielwelt (LogicFn)
    Move,
    Add, Sub, Mul, Div, Pow, Min, Max, Round, Floor, Ceil, Clamp,
    Greater, Less, GreaterEqual, LessEqual, Equal, NotEqual, And, Or, Not, Select,
    Distance, // Orte: ax, az, bx, bz
    Offset,   // Ort, Richtung (Grad, 0 = Norden), Entfernung -> Ort
    MakePlace, PlaceX, PlaceZ,
};
// Rechnet einen reinen Schritt (LogicOp ab Add): in = Eingänge, out = Ergebnis (Offset/MakePlace: zwei Werte)
void evalLogicOp(LogicOp op, const double* in, double* out);

// Ereignisse der Spielwelt. Reihenfolge der Angaben = Ausgänge des Ereignis-Knotens
enum class LogicEvent : uint8_t {
    MatchStart,     // neue Partie (neue Welt oder neu gestartet)
    PhaseBegin,     // Phase
    PhaseTimeUp,    // Phase
    AllReady,       // alle Spieler haben "bereit" gestimmt
    PlayerJoined,   // Spieler
    PlayerDefeated, // Spieler
    EnemyDefeated,  // Gegner, Spieler (der ihn besiegt hat), Vorlage
    WaveDefeated,   // kein Gegner lebt mehr und keiner kommt noch
    NexusHit,       // Leben danach
    NexusDestroyed,
    Timer,          // Name
    PlayerFell,     // Spieler (Seitenansicht: unter den Abgrund gefallen)
    GoalReached,    // Spieler (Seitenansicht: am Nexus angekommen)
    PickedUp,       // Spieler, Art (Aufsammelbares der Karte berührt)
    Count,
};

// Funktionen der Spielwelt (server/ServerLogic.cpp). Eingänge und Ergebnisse wie die Anschlüsse des Knotens
enum class LogicFn : uint16_t {
    NextPlayer, // (vorheriger oder -1) -> nächster Spieler oder -1
    StartTimer, StopTimer,
    SetPhase, CurrentPhase, PhaseSecondsLeft,
    Announce, LogLine,
    SettingRounds, SettingDifficulty, SettingPrepareSeconds,
    PlayerCount, HealAllPlayers, AllPlayersToBeds, HealPlayer, GiveItem, GiveItemToAll, PlayerHealth, PlayerPlace,
    StartWave, PlaceVillage, SpawnEnemy, RemoveAllEnemies, EnemyCount, EnemyPlace, GuardCount, ResetGuards,
    SendPlayerToStart, GivePower, TakePowers, HurtPlayer,
    TemplateProperty,
    NexusHealth, SetNexusHealth, SetNexusMovable, NexusPlace,
    Random,
    Count,
};

struct PinDef {
    const char* name;
    PinType     type;
    double      value = 0;      // Vorgabe (Zahl, Wahrheit)
    const char* text = "";      // Vorgabe (Text, Vorlage, Phase, Gegenstand)
};

struct NodeDef {
    const char*         key;      // in der Datei, z. B. "gegner.welle_starten"
    const char*         name;     // angezeigt
    const char*         category; // Reiter in der Knotenliste
    NodeKind            kind;
    uint16_t            code;     // LogicOp (Pure/Action mit Rechenschritt), LogicFn oder LogicEvent
    bool                native;   // code ist ein LogicFn
    std::vector<PinDef> in, out;  // ohne Ablauf-Anschlüsse (die folgen aus kind)
    const char*         help;
};

std::span<const NodeDef> nodeCatalog();
const NodeDef*           findNodeDef(std::string_view key);

// Ablauf-Anschlüsse nach Art des Knotens
constexpr bool nodeHasExecIn(NodeKind kind) {
    return kind != NodeKind::Event && kind != NodeKind::CustomEvent && kind != NodeKind::Pure &&
           kind != NodeKind::GetVariable;
}
std::span<const char* const> nodeExecOutputs(NodeKind kind);
// Eingänge dieses Knotens lassen sich nicht verbinden (Filter eines Ereignisses, Name eines eigenen Ereignisses)
constexpr bool nodeInputsFixed(NodeKind kind) {
    return kind == NodeKind::Event || kind == NodeKind::CustomEvent || kind == NodeKind::Trigger;
}
