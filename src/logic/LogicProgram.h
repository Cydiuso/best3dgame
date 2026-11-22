#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "logic/LogicGraph.h"

// Übersetzte Logik: aus dem Graphen wird beim Laden ein flaches Programm, das im Spiel ohne Knoten, Namen und
// Speicheranforderungen läuft (Vorbild: Blueprint-Compiler der Unreal Engine – Graph -> Anweisungen -> Bytecode –
// mit Registern statt Stapel wie Lua 5).
//
// Aufbau: alle Werte liegen in einem festen Feld aus Registern (double): Variablen, die Ausgänge jedes Knotens und
// die festen Werte unverbundener Eingänge (Konstanten). Der Code ist eine Folge von 32-Bit-Wörtern, je Anweisung
// ein Kopf (Schritt | Anzahl Operanden << 8 | Zielregister << 16) und die Operanden (Register bzw. Sprungziele).
// Jede Regel beginnt an einem Ereignis-Knoten (Einsprung je Ereignis, Filter als erste Anweisungen) und endet mit
// Return. Reine Rechenknoten ohne veränderliche Eingänge rechnet schon der Übersetzer aus.
//
// Kosten zur Laufzeit: ein Ereignis sucht seine Einsprünge (kurze sortierte Liste) und führt ein paar Dutzend
// Anweisungen aus – Mikrosekunden, und nur wenn etwas passiert (LogicVm::stats() zählt mit, der Server nennt die
// Summe beim Beenden). Ein Ereignis darf höchstens kLogicBudget Anweisungen laufen (Schutz vor Endlosschleifen).

constexpr int kLogicBudget = 20000;

// Was der Übersetzer über das Projekt wissen muss, um Namen in Zahlen zu wandeln
struct LogicContext {
    std::vector<std::string> phases;    // Phasen des Spielmodus (Index = Wert)
    std::vector<std::string> templates; // Vorlagen des Projekts (Index = Wert)
    std::vector<std::pair<std::string, int>> items; // Gegenstände: Name und Nummer (rules/Equipment.h)
};

struct LogicError {
    uint32_t    node = 0; // 0 = betrifft keinen einzelnen Knoten
    std::string text;
};

struct LogicProgram {
    struct Entry { // Einsprung einer Regel
        uint8_t  event = 0;    // LogicEvent
        uint8_t  argCount = 0; // Register der Angaben des Ereignisses
        uint16_t argBase = 0;
        uint32_t pc = 0;
    };
    struct Variable {
        std::string         name;
        PinType             type = PinType::Number;
        uint16_t            reg = 0;
        bool                saved = false;
        LogicVariable::Show show = LogicVariable::Show::None;
    };
    std::vector<uint32_t>    code;
    std::vector<double>      registers; // Startwerte
    std::vector<Entry>       entries;   // nach Ereignis sortiert
    std::vector<Variable>    variables;
    std::vector<std::string> texts;     // Texte der Knoten (Index = Wert eines Text-Anschlusses)
    int                      nodeCount = 0;

    const Variable* variable(std::string_view name) const;
};

// Übersetzt den Graphen. Bei Fehlern (errors nicht leer) ist das Programm leer – es läuft dann keine Regel.
LogicProgram compileLogic(const LogicGraph& graph, const LogicContext& context, std::vector<LogicError>& errors);

// Die Spielwelt, wie sie die Logik sieht: führt die Knoten aus, die etwas im Spiel tun oder abfragen
class LogicHost {
public:
    virtual ~LogicHost() = default;
    // in: Eingänge des Knotens (Ort = zwei Werte), out: seine Ausgänge. texts: LogicProgram::texts
    virtual void logicCall(LogicFn fn, const double* in, double* out, std::span<const std::string> texts) = 0;
};

class LogicVm {
public:
    struct Stats {
        uint64_t events = 0, instructions = 0;
        double   seconds = 0;
        int      aborted = 0; // Ereignisse, die am Budget endeten
    };

    void load(LogicProgram program);
    void resetVariables(); // alle Register auf die Startwerte
    // Führt alle Regeln zu diesem Ereignis aus
    void run(LogicEvent event, std::span<const double> args, LogicHost& host);

    const LogicProgram& program() const { return program_; }
    double value(const LogicProgram::Variable& v) const { return registers_[v.reg]; }
    void   setValue(const LogicProgram::Variable& v, double value) { registers_[v.reg] = value; }
    // Seit dem letzten Aufruf wurde eine Variable gesetzt (für Anzeige und Speichern)
    bool takeVariablesChanged() { return std::exchange(variablesChanged_, false); }
    const Stats& stats() const { return stats_; }

private:
    bool execute(uint32_t pc, LogicHost& host);

    LogicProgram        program_;
    std::vector<double> registers_;
    uint16_t            firstVariable_ = 0, endVariable_ = 0;
    bool                variablesChanged_ = false;
    Stats               stats_;
};
