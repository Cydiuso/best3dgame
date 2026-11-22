#include "logic/LogicNodes.h"

#include <algorithm>
#include <cmath>

const char* pinTypeName(PinType type) {
    switch (type) {
    case PinType::Exec: return "Ablauf";
    case PinType::Number: return "Zahl";
    case PinType::Bool: return "Wahrheit";
    case PinType::Text: return "Text";
    case PinType::Player: return "Spieler";
    case PinType::Enemy: return "Gegner";
    case PinType::Template: return "Vorlage";
    case PinType::Phase: return "Phase";
    case PinType::Item: return "Gegenstand";
    case PinType::Place: return "Ort";
    }
    return "";
}

void evalLogicOp(LogicOp op, const double* in, double* out) {
    constexpr double kDegrees = 3.14159265358979323846 / 180.0;
    switch (op) {
    case LogicOp::Move: out[0] = in[0]; break;
    case LogicOp::Add: out[0] = in[0] + in[1]; break;
    case LogicOp::Sub: out[0] = in[0] - in[1]; break;
    case LogicOp::Mul: out[0] = in[0] * in[1]; break;
    case LogicOp::Div: out[0] = in[1] != 0 ? in[0] / in[1] : 0; break; // nie Unendlich in die Regeln tragen
    case LogicOp::Pow: {
        const double p = std::pow(in[0], in[1]);
        out[0] = std::isfinite(p) ? p : 0;
        break;
    }
    case LogicOp::Min: out[0] = std::min(in[0], in[1]); break;
    case LogicOp::Max: out[0] = std::max(in[0], in[1]); break;
    case LogicOp::Round: out[0] = std::round(in[0]); break;
    case LogicOp::Floor: out[0] = std::floor(in[0]); break;
    case LogicOp::Ceil: out[0] = std::ceil(in[0]); break;
    case LogicOp::Clamp: out[0] = std::min(std::max(in[0], in[1]), std::max(in[1], in[2])); break;
    case LogicOp::Greater: out[0] = in[0] > in[1]; break;
    case LogicOp::Less: out[0] = in[0] < in[1]; break;
    case LogicOp::GreaterEqual: out[0] = in[0] >= in[1]; break;
    case LogicOp::LessEqual: out[0] = in[0] <= in[1]; break;
    case LogicOp::Equal: out[0] = in[0] == in[1]; break;
    case LogicOp::NotEqual: out[0] = in[0] != in[1]; break;
    case LogicOp::And: out[0] = in[0] != 0 && in[1] != 0; break;
    case LogicOp::Or: out[0] = in[0] != 0 || in[1] != 0; break;
    case LogicOp::Not: out[0] = in[0] == 0; break;
    case LogicOp::Select: out[0] = in[0] != 0 ? in[1] : in[2]; break;
    case LogicOp::Distance: out[0] = std::hypot(in[0] - in[2], in[1] - in[3]); break;
    case LogicOp::Offset: // Richtung wie die Blickrichtung der Figuren: 0 = Norden (-z), im Uhrzeigersinn
        out[0] = in[0] + std::sin(in[2] * kDegrees) * in[3];
        out[1] = in[1] - std::cos(in[2] * kDegrees) * in[3];
        break;
    case LogicOp::MakePlace:
        out[0] = in[0];
        out[1] = in[1];
        break;
    case LogicOp::PlaceX: out[0] = in[0]; break;
    case LogicOp::PlaceZ: out[0] = in[1]; break;
    default: out[0] = 0; break;
    }
}

std::span<const char* const> nodeExecOutputs(NodeKind kind) {
    static const char* const kNone[] = {""};
    static const char* const kOne[] = {"Aus"};
    static const char* const kBranch[] = {"Wahr", "Falsch"};
    static const char* const kSequence[] = {"Dann 1", "Dann 2", "Dann 3"};
    static const char* const kLoop[] = {"Schleife", "Fertig"};
    switch (kind) {
    case NodeKind::Pure:
    case NodeKind::GetVariable: return std::span<const char* const>(kNone, 0);
    case NodeKind::Branch: return kBranch;
    case NodeKind::Sequence: return kSequence;
    case NodeKind::ForEachPlayer:
    case NodeKind::Repeat: return kLoop;
    default: return kOne;
    }
}

namespace {
using T = PinType;
using K = NodeKind;

NodeDef event(const char* key, const char* name, LogicEvent e, std::vector<PinDef> filters, std::vector<PinDef> out,
              const char* help) {
    return {key, name, "Ereignisse", K::Event, (uint16_t)e, false, std::move(filters), std::move(out), help};
}
NodeDef action(const char* key, const char* name, const char* category, LogicFn fn, std::vector<PinDef> in,
               std::vector<PinDef> out, const char* help) {
    return {key, name, category, K::Action, (uint16_t)fn, true, std::move(in), std::move(out), help};
}
NodeDef value(const char* key, const char* name, const char* category, LogicFn fn, std::vector<PinDef> in,
              std::vector<PinDef> out, const char* help) {
    return {key, name, category, K::Pure, (uint16_t)fn, true, std::move(in), std::move(out), help};
}
NodeDef math(const char* key, const char* name, const char* category, LogicOp op, std::vector<PinDef> in,
             std::vector<PinDef> out, const char* help) {
    return {key, name, category, K::Pure, (uint16_t)op, false, std::move(in), std::move(out), help};
}
NodeDef flow(const char* key, const char* name, const char* category, NodeKind kind, std::vector<PinDef> in,
             std::vector<PinDef> out, const char* help) {
    return {key, name, category, kind, 0, false, std::move(in), std::move(out), help};
}

std::vector<NodeDef> buildCatalog() {
    const PinDef a{"A", T::Number}, b{"B", T::Number}, result{"Ergebnis", T::Number}, truth{"Ergebnis", T::Bool};
    return {
        // ------------------------------------------------------------------------------------------- Ereignisse
        event("ereignis.partie_beginnt", "Neue Partie beginnt", LogicEvent::MatchStart, {}, {},
              "Neue Welt oder Partie neu gestartet. Hier die Startwerte setzen und die erste Phase wählen."),
        event("ereignis.phase_beginnt", "Phase beginnt", LogicEvent::PhaseBegin, {{"Phase", T::Phase}},
              {{"Phase", T::Phase}}, "Die Partie wechselt in diese Phase (leer = jede)."),
        event("ereignis.phase_zeit_um", "Zeit der Phase ist um", LogicEvent::PhaseTimeUp, {{"Phase", T::Phase}},
              {{"Phase", T::Phase}}, "Die Dauer der Phase ist abgelaufen (leer = jede Phase)."),
        event("ereignis.alle_bereit", "Alle Spieler sind bereit", LogicEvent::AllReady, {}, {},
              "Alle haben in einer Phase der Art Aufbau oder Vorbereitung \"bereit\" gestimmt."),
        event("ereignis.spieler_beigetreten", "Spieler ist beigetreten", LogicEvent::PlayerJoined, {},
              {{"Spieler", T::Player}}, "Ein Spieler ist neu in der Partie."),
        event("ereignis.spieler_besiegt", "Spieler wurde besiegt", LogicEvent::PlayerDefeated, {},
              {{"Spieler", T::Player}}, "Ein Spieler hat kein Leben mehr."),
        event("ereignis.gegner_besiegt", "Gegner wurde besiegt", LogicEvent::EnemyDefeated, {{"Vorlage", T::Template}},
              {{"Gegner", T::Enemy}, {"Spieler", T::Player}, {"Vorlage", T::Template}},
              "Ein Spieler hat einen Gegner besiegt (Vorlage leer = jeder Gegner)."),
        event("ereignis.welle_besiegt", "Alle Gegner sind besiegt", LogicEvent::WaveDefeated, {}, {},
              "Von einer gestarteten Welle lebt keiner mehr und es kommt keiner mehr nach."),
        event("ereignis.nexus_getroffen", "Nexus wird getroffen", LogicEvent::NexusHit, {}, {{"Leben", T::Number}},
              "Ein Gegner hat den Nexus getroffen; Leben = was ihm bleibt."),
        event("ereignis.nexus_zerstoert", "Nexus ist zerstört", LogicEvent::NexusDestroyed, {}, {},
              "Der Nexus hat kein Leben mehr."),
        event("ereignis.zeitgeber", "Zeitgeber läuft ab", LogicEvent::Timer, {{"Name", T::Text}}, {{"Name", T::Text}},
              "Ein mit \"Zeitgeber starten\" gestellter Zeitgeber ist abgelaufen."),
        event("ereignis.spieler_abgestuerzt", "Spieler ist abgestürzt", LogicEvent::PlayerFell, {},
              {{"Spieler", T::Player}},
              "Seitenansicht: ein Spieler ist unter die Höhe \"Abgrund\" der Spielart gefallen."),
        event("ereignis.nexus_erreicht", "Spieler erreicht den Nexus", LogicEvent::GoalReached, {},
              {{"Spieler", T::Player}}, "Seitenansicht: ein Spieler ist am Nexus angekommen (Ziel des Levels)."),
        event("ereignis.aufgesammelt", "Spieler sammelt etwas auf", LogicEvent::PickedUp, {},
              {{"Spieler", T::Player}, {"Art", T::Number}},
              "Ein Spieler hat Aufsammelbares der Karte berührt (Art 0 = Sprungfeder). Es kommt nach 20 s wieder."),
        flow("ereignis.eigenes", "Eigenes Ereignis", "Ereignisse", K::CustomEvent, {{"Name", T::Text}}, {},
             "Beginn eines eigenen Ablaufs; \"Eigenes Ereignis auslösen\" mit demselben Namen startet ihn."),

        // ----------------------------------------------------------------------------------------------- Ablauf
        flow("ablauf.verzweigung", "Verzweigung", "Ablauf", K::Branch, {{"Bedingung", T::Bool}}, {},
             "Weiter bei Wahr oder bei Falsch."),
        flow("ablauf.reihenfolge", "Reihenfolge", "Ablauf", K::Sequence, {}, {},
             "Führt Dann 1, Dann 2 und Dann 3 nacheinander aus."),
        flow("ablauf.fuer_jeden_spieler", "Für jeden Spieler", "Ablauf", K::ForEachPlayer, {}, {{"Spieler", T::Player}},
             "Führt \"Schleife\" einmal je Spieler aus, danach \"Fertig\"."),
        flow("ablauf.wiederholen", "Wiederholen", "Ablauf", K::Repeat, {{"Anzahl", T::Number, 3}},
             {{"Nummer", T::Number}}, "Führt \"Schleife\" so oft aus (Nummer zählt ab 1), danach \"Fertig\"."),
        flow("ablauf.ausloesen", "Eigenes Ereignis auslösen", "Ablauf", K::Trigger, {{"Name", T::Text}}, {},
             "Startet alle Knoten \"Eigenes Ereignis\" mit diesem Namen und macht danach hier weiter."),
        action("ablauf.zeitgeber_starten", "Zeitgeber starten", "Ablauf", LogicFn::StartTimer,
               {{"Name", T::Text}, {"Sekunden", T::Number, 10}, {"Wiederholen", T::Bool}}, {},
               "Nach so vielen Sekunden kommt das Ereignis \"Zeitgeber läuft ab\" (mit Wiederholen immer wieder)."),
        action("ablauf.zeitgeber_stoppen", "Zeitgeber stoppen", "Ablauf", LogicFn::StopTimer, {{"Name", T::Text}}, {},
               "Der Zeitgeber läuft nicht mehr ab."),

        // -------------------------------------------------------------------------------------------- Variablen
        flow("variable.lesen", "Variable", "Variablen", K::GetVariable, {}, {}, "Wert einer Variablen des Spielmodus."),
        flow("variable.setzen", "Variable setzen", "Variablen", K::SetVariable, {}, {}, "Gibt der Variablen einen Wert."),
        flow("variable.aendern", "Variable ändern", "Variablen", K::ChangeVariable, {}, {},
             "Zählt einen Betrag zur Variablen dazu (negativ: zieht ab)."),

        // ----------------------------------------------------------------------------------------------- Partie
        action("partie.phase_wechseln", "Phase wechseln", "Partie", LogicFn::SetPhase,
               {{"Phase", T::Phase}, {"Dauer", T::Number, -1}}, {},
               "Wechselt die Phase. Dauer in Sekunden, -1 = ohne Zeitlimit. Die Bereit-Stimmen beginnen neu."),
        value("partie.phase", "Aktuelle Phase", "Partie", LogicFn::CurrentPhase, {}, {{"Phase", T::Phase}}, ""),
        math("partie.phase_gleich", "Phase ist", "Partie", LogicOp::Equal, {{"Phase", T::Phase}, {"Ist", T::Phase}},
             {truth}, "Wahr, wenn beide Phasen gleich sind (z. B. Aktuelle Phase und Angriff)."),
        value("partie.restzeit", "Restzeit der Phase", "Partie", LogicFn::PhaseSecondsLeft, {}, {{"Sekunden", T::Number}},
              "Sekunden bis zum Ende der Phase, -1 = ohne Zeitlimit."),
        action("partie.meldung", "Meldung an alle", "Partie", LogicFn::Announce, {{"Text", T::Text}, {"Zahl", T::Number}},
               {}, "Zeile im Chat aller Spieler. {} im Text wird durch die Zahl ersetzt."),
        action("partie.protokoll", "Ins Serverprotokoll", "Partie", LogicFn::LogLine,
               {{"Text", T::Text}, {"Zahl", T::Number}}, {}, "Zeile in der Ausgabe des Servers. {} = die Zahl."),
        value("partie.einstellung_runden", "Einstellung: Runden", "Partie", LogicFn::SettingRounds, {},
              {{"Runden", T::Number}}, "Rundenzahl aus den Welteinstellungen (5, 10, 15, 20)."),
        value("partie.einstellung_schwierigkeit", "Einstellung: Schwierigkeit", "Partie", LogicFn::SettingDifficulty, {},
              {{"Faktor", T::Number}}, "Faktor aus den Welteinstellungen (0,75 / 1 / 1,3 / 1,6)."),
        value("partie.einstellung_vorbereitung", "Einstellung: Vorbereitungszeit", "Partie",
              LogicFn::SettingPrepareSeconds, {}, {{"Sekunden", T::Number}}, "Aus den Welteinstellungen (120..300 s)."),

        // ---------------------------------------------------------------------------------------------- Spieler
        value("spieler.anzahl", "Anzahl Spieler", "Spieler", LogicFn::PlayerCount, {}, {{"Anzahl", T::Number}}, ""),
        action("spieler.alle_heilen", "Alle Spieler heilen", "Spieler", LogicFn::HealAllPlayers,
               {{"Auch Besiegte", T::Bool, 1}}, {}, "Volles Leben; mit \"Auch Besiegte\" stehen diese sofort wieder auf."),
        action("spieler.alle_zum_bett", "Alle Spieler zu ihren Betten", "Spieler", LogicFn::AllPlayersToBeds, {}, {},
               "Stellt alle lebenden Spieler an ihr Bett (ohne Bett an den Nexus)."),
        action("spieler.heilen", "Spieler heilen", "Spieler", LogicFn::HealPlayer, {{"Spieler", T::Player}}, {}, ""),
        action("spieler.geben", "Gegenstand geben", "Spieler", LogicFn::GiveItem,
               {{"Spieler", T::Player}, {"Gegenstand", T::Item, 0, "Gold"}, {"Anzahl", T::Number, 1}}, {}, ""),
        action("spieler.allen_geben", "Allen Gegenstand geben", "Spieler", LogicFn::GiveItemToAll,
               {{"Gegenstand", T::Item, 0, "Gold"}, {"Anzahl", T::Number, 1}}, {}, ""),
        value("spieler.leben", "Leben des Spielers", "Spieler", LogicFn::PlayerHealth, {{"Spieler", T::Player}},
              {{"Leben", T::Number}}, ""),
        value("spieler.ort", "Ort des Spielers", "Spieler", LogicFn::PlayerPlace, {{"Spieler", T::Player}},
              {{"Ort", T::Place}}, ""),

        // ----------------------------------------------------------------------------------------------- Gegner
        action("gegner.welle_starten", "Welle starten", "Gegner", LogicFn::StartWave,
               {{"Vorlage", T::Template}, {"Anzahl", T::Number, 3}, {"Abstand", T::Number, 1.5}, {"Leben", T::Number},
                {"Schaden", T::Number}, {"Schaden am Nexus", T::Number}, {"Tempo", T::Number}},
               {},
               "So viele Gegner ziehen nacheinander (Abstand in s) aus dem Gegnerdorf zum Nexus. Leben, Schaden und "
               "Tempo: 0 = wie in der Vorlage."),
        action("gegner.dorf_aufstellen", "Gegnerdorf aufstellen", "Gegner", LogicFn::PlaceVillage,
               {{"Nummer", T::Number, 1}}, {{"Ort", T::Place}},
               "Legt das Dorf hinter die Grenze des Spielergebiets; die Richtung folgt aus Welt und Nummer."),
        action("gegner.erscheinen", "Gegner erscheinen lassen", "Gegner", LogicFn::SpawnEnemy,
               {{"Vorlage", T::Template}, {"Ort", T::Place}}, {{"Gegner", T::Enemy}},
               "Ein Gegner mit den Werten seiner Vorlage an diesem Ort."),
        action("gegner.alle_entfernen", "Alle Gegner entfernen", "Gegner", LogicFn::RemoveAllEnemies, {}, {},
               "Alle Gegner verschwinden (ohne Belohnung), auch die einer Welle, die noch kommen. Wachen der Karte "
               "bleiben stehen."),
        value("gegner.anzahl", "Anzahl Gegner", "Gegner", LogicFn::EnemyCount, {}, {{"Anzahl", T::Number}},
              "Lebende Gegner und die, die von der Welle noch kommen (ohne die Wachen der Karte)."),
        value("gegner.wachen", "Anzahl Wachen", "Gegner", LogicFn::GuardCount, {}, {{"Anzahl", T::Number}},
              "Lebende Wachen: Gegner, die die Karte an feste Plätze stellt. Sie zählen nicht zur Welle."),
        action("gegner.wachen_aufstellen", "Wachen neu aufstellen", "Gegner", LogicFn::ResetGuards, {}, {},
               "Stellt alle Wachen der Karte wieder an ihre Plätze, auch die besiegten (z. B. zu Beginn jeder Runde)."),
        value("gegner.ort", "Ort des Gegners", "Gegner", LogicFn::EnemyPlace, {{"Gegner", T::Enemy}}, {{"Ort", T::Place}},
              ""),
        action("spieler.zum_start", "Spieler an den Start setzen", "Spieler", LogicFn::SendPlayerToStart,
               {{"Spieler", T::Player}}, {},
               "Setzt den Spieler mit vollem Leben an den Startpunkt der Karte (ohne Bett) - auch einen besiegten."),
        action("spieler.faehigkeit_geben", "Fähigkeit geben", "Spieler", LogicFn::GivePower,
               {{"Spieler", T::Player}, {"Fähigkeit", T::Number, 1}, {"Sekunden", T::Number}}, {},
               "Seitenansicht: Fähigkeit 1 = Doppelsprung (ein zweiter Sprung in der Luft). Sekunden 0 = bis sie "
               "genommen wird."),
        action("spieler.faehigkeiten_nehmen", "Fähigkeiten nehmen", "Spieler", LogicFn::TakePowers,
               {{"Spieler", T::Player}}, {}, "Der Spieler verliert alle Fähigkeiten."),
        action("spieler.schaden", "Spieler Schaden zufügen", "Spieler", LogicFn::HurtPlayer,
               {{"Spieler", T::Player}, {"Schaden", T::Number, 10}}, {},
               "Zieht dem Spieler Leben ab (Rüstung zählt nicht); bei 0 ist er besiegt."),
        value("vorlage.eigenschaft", "Eigenschaft der Vorlage", "Gegner", LogicFn::TemplateProperty,
              {{"Vorlage", T::Template}, {"Eigenschaft", T::Text, 0, "Leben"}}, {{"Wert", T::Number}},
              "Wert einer Eigenschaft (auch eigener) aus der Vorlage, z. B. Leben oder Gold."),

        // ------------------------------------------------------------------------------------------------ Nexus
        value("nexus.leben", "Leben des Nexus", "Nexus", LogicFn::NexusHealth, {}, {{"Leben", T::Number}}, ""),
        action("nexus.leben_setzen", "Leben des Nexus setzen", "Nexus", LogicFn::SetNexusHealth,
               {{"Leben", T::Number, 100}}, {}, "0..100."),
        action("nexus.versetzbar", "Nexus versetzbar", "Nexus", LogicFn::SetNexusMovable, {{"Erlaubt", T::Bool, 1}}, {},
               "Ob die Spieler den Nexus (einmal je Partie) versetzen dürfen."),
        value("nexus.ort", "Ort des Nexus", "Nexus", LogicFn::NexusPlace, {}, {{"Ort", T::Place}}, ""),

        // ---------------------------------------------------------------------------------------------- Rechnen
        math("rechnen.plus", "A + B", "Rechnen", LogicOp::Add, {a, b}, {result}, ""),
        math("rechnen.minus", "A - B", "Rechnen", LogicOp::Sub, {a, b}, {result}, ""),
        math("rechnen.mal", "A x B", "Rechnen", LogicOp::Mul, {a, {"B", T::Number, 1}}, {result}, ""),
        math("rechnen.geteilt", "A / B", "Rechnen", LogicOp::Div, {a, {"B", T::Number, 1}}, {result},
             "Geteilt durch 0 ergibt 0."),
        math("rechnen.hoch", "A hoch B", "Rechnen", LogicOp::Pow, {a, {"B", T::Number, 2}}, {result}, ""),
        math("rechnen.kleinste", "Kleinere von A und B", "Rechnen", LogicOp::Min, {a, b}, {result}, ""),
        math("rechnen.groesste", "Größere von A und B", "Rechnen", LogicOp::Max, {a, b}, {result}, ""),
        math("rechnen.runden", "Runden", "Rechnen", LogicOp::Round, {{"Zahl", T::Number}}, {result}, "Auf die nächste ganze Zahl."),
        math("rechnen.abrunden", "Abrunden", "Rechnen", LogicOp::Floor, {{"Zahl", T::Number}}, {result}, ""),
        math("rechnen.aufrunden", "Aufrunden", "Rechnen", LogicOp::Ceil, {{"Zahl", T::Number}}, {result}, ""),
        math("rechnen.begrenzen", "Begrenzen", "Rechnen", LogicOp::Clamp,
             {{"Zahl", T::Number}, {"Von", T::Number}, {"Bis", T::Number, 1}}, {result}, "Hält die Zahl zwischen Von und Bis."),
        value("rechnen.zufall", "Zufallszahl", "Rechnen", LogicFn::Random, {{"Von", T::Number}, {"Bis", T::Number, 1}},
              {result}, "Jedes Mal eine andere Zahl zwischen Von und Bis."),
        math("rechnen.wahl", "Wähle", "Rechnen", LogicOp::Select,
             {{"Bedingung", T::Bool}, {"Wenn wahr", T::Number, 1}, {"Sonst", T::Number}}, {result}, ""),

        // -------------------------------------------------------------------------------------------- Vergleich
        math("vergleich.groesser", "A > B", "Vergleich", LogicOp::Greater, {a, b}, {truth}, ""),
        math("vergleich.kleiner", "A < B", "Vergleich", LogicOp::Less, {a, b}, {truth}, ""),
        math("vergleich.mindestens", "A >= B", "Vergleich", LogicOp::GreaterEqual, {a, b}, {truth}, ""),
        math("vergleich.hoechstens", "A <= B", "Vergleich", LogicOp::LessEqual, {a, b}, {truth}, ""),
        math("vergleich.gleich", "A = B", "Vergleich", LogicOp::Equal, {a, b}, {truth}, ""),
        math("vergleich.ungleich", "A ungleich B", "Vergleich", LogicOp::NotEqual, {a, b}, {truth}, ""),
        math("vergleich.und", "Und", "Vergleich", LogicOp::And, {{"A", T::Bool}, {"B", T::Bool}}, {truth}, ""),
        math("vergleich.oder", "Oder", "Vergleich", LogicOp::Or, {{"A", T::Bool}, {"B", T::Bool}}, {truth}, ""),
        math("vergleich.nicht", "Nicht", "Vergleich", LogicOp::Not, {{"A", T::Bool}}, {truth}, ""),

        // ------------------------------------------------------------------------------------------------- Orte
        math("ort.abstand", "Abstand", "Orte", LogicOp::Distance, {{"A", T::Place}, {"B", T::Place}},
             {{"Meter", T::Number}}, ""),
        math("ort.versetzen", "Ort versetzen", "Orte", LogicOp::Offset,
             {{"Ort", T::Place}, {"Richtung", T::Number}, {"Entfernung", T::Number, 5}}, {{"Ort", T::Place}},
             "Richtung in Grad: 0 = Norden, 90 = Osten."),
        math("ort.aus_zahlen", "Ort aus x und z", "Orte", LogicOp::MakePlace, {{"x", T::Number}, {"z", T::Number}},
             {{"Ort", T::Place}}, "Fester Ort auf der Karte (m)."),
        math("ort.x", "x eines Orts", "Orte", LogicOp::PlaceX, {{"Ort", T::Place}}, {{"x", T::Number}}, ""),
        math("ort.z", "z eines Orts", "Orte", LogicOp::PlaceZ, {{"Ort", T::Place}}, {{"z", T::Number}}, ""),
    };
}
} // namespace

std::span<const NodeDef> nodeCatalog() {
    static const std::vector<NodeDef> catalog = buildCatalog();
    return catalog;
}

const NodeDef* findNodeDef(std::string_view key) {
    for (const NodeDef& def : nodeCatalog())
        if (key == def.key) return &def;
    return nullptr;
}
