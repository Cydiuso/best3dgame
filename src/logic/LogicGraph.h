#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "logic/LogicNodes.h"

// Graph der visuellen Logik, wie ihn der Editor bearbeitet und die Projektdatei speichert: Knoten (Art aus dem
// Katalog, Lage auf der Arbeitsfläche, feste Werte der unverbundenen Eingänge), Verbindungen und Variablen.
// Im Spiel läuft nicht dieser Graph, sondern das daraus übersetzte Programm (LogicProgram.h).

// Fester Wert eines Eingangs: Zahl/Wahrheit in number, alles Benannte (Text, Vorlage, Phase, Gegenstand) in text
struct PinValue {
    double      number = 0;
    std::string text;
};

struct LogicNode {
    uint32_t              id = 0;   // fest, > 0
    std::string           type;     // NodeDef::key
    float                 x = 0, y = 0; // Lage auf der Arbeitsfläche (Einheiten der Oberfläche)
    std::string           param;    // Variablen-Knoten: Name der Variablen
    std::vector<PinValue> values;   // je Eingang (Index wie LogicGraph::inputs)
};

// Verbindung von einem Ausgang zu einem Eingang. exec: Ablauf (fromPin = Index in nodeExecOutputs, toPin = 0),
// sonst Daten (Indizes in outputs() bzw. inputs())
struct LogicLink {
    uint32_t from = 0, to = 0;
    uint8_t  fromPin = 0, toPin = 0;
    bool     exec = false;
};

// Variable des Spielmodus (für alle Regeln sichtbar)
struct LogicVariable {
    enum class Show : uint8_t { None, Round, Rounds }; // Anzeige im HUD: laufende Runde bzw. Runden der Partie
    std::string name;
    PinType     type = PinType::Number; // Zahl oder Wahrheit
    double      value = 0;              // Startwert
    bool        saved = false;          // mit der Partie gespeichert
    Show        show = Show::None;
};

struct LogicGraph {
    std::vector<LogicNode>     nodes;
    std::vector<LogicLink>     links;
    std::vector<LogicVariable> variables;

    LogicNode*           find(uint32_t id);
    const LogicNode*     find(uint32_t id) const;
    const LogicVariable* variable(std::string_view name) const;

    // Daten-Anschlüsse eines Knotens (Variablen-Knoten: nach der Art ihrer Variablen)
    std::vector<PinDef> inputs(const LogicNode& node) const;
    std::vector<PinDef> outputs(const LogicNode& node) const;

    // Neuer Knoten mit den Vorgabewerten seiner Art; liefert seine Nummer (0: unbekannte Art)
    uint32_t add(std::string_view type, float x, float y, std::string_view param = {});
    void     remove(uint32_t id); // mit allen Verbindungen
    // Verbinden. Liefert leer oder den Grund, warum es nicht geht. Ein Daten-Eingang und ein Ablauf-Ausgang haben
    // höchstens eine Verbindung – eine alte wird ersetzt.
    std::string connect(const LogicLink& link);
    void        disconnectInput(uint32_t node, uint8_t pin, bool exec);  // alles, was dort ankommt
    void        disconnectOutput(uint32_t node, uint8_t pin, bool exec); // alles, was dort abgeht
    const LogicLink* inputLink(uint32_t node, uint8_t pin) const;        // Daten-Verbindung an diesem Eingang

    // Text der Projektdatei: Zeilen "variable ...", "knoten ...", "wert ...", "ablauf ...", "daten ..."
    void appendText(std::string& out) const;
    // Eine Zeile (schon in Wörter zerlegt, siehe splitLine) übernehmen; false + error bei einem Fehler
    bool parseLine(const std::vector<std::string>& words, std::string& error);
};

// Zeile in Wörter zerlegen: durch Leerzeichen getrennt, "in Anführungszeichen" bleiben zusammen (\" und \\ darin)
std::vector<std::string> splitLine(std::string_view line);
// Wort für die Datei: in Anführungszeichen
std::string quoteText(std::string_view text);
// Zahl kurz und genau (ohne überflüssige Nachkommastellen)
std::string numberText(double value);
std::string colorText(double value); // Farbe 0xRRGGBB als "#RRGGBB" (parseNumberText liest das ebenso)
bool        parseNumberText(std::string_view text, double& value);
