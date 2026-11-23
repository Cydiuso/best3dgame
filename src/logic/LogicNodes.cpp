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
    case LogicOp::Div: out[0] = in[1] != 0 ? in[0] / in[1] : 0; break; // never carry infinity into the rules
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
    case LogicOp::Offset: // direction like the view direction of the figures: 0 = north (-z), clockwise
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

std::span<const char* const> nodeExecOutputKeys(NodeKind kind) {
    static const char* const kOne[] = {"out"};
    static const char* const kBranch[] = {"true", "false"};
    static const char* const kSequence[] = {"then1", "then2", "then3"};
    static const char* const kLoop[] = {"loop", "done"};
    switch (kind) {
    case NodeKind::Pure:
    case NodeKind::GetVariable: return std::span<const char* const>(kOne, 0);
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
    const PinDef a{"a", "A", T::Number}, b{"b", "B", T::Number};
    const PinDef result{"result", "Ergebnis", T::Number}, truth{"result", "Ergebnis", T::Bool};
    return {
        // ------------------------------------------------------------------------------------------- Events
        event("event.match_start", "Neue Partie beginnt", LogicEvent::MatchStart, {}, {},
              "Neue Welt oder Partie neu gestartet. Hier die Startwerte setzen und die erste Phase wählen."),
        event("event.phase_begin", "Phase beginnt", LogicEvent::PhaseBegin, {{"phase", "Phase", T::Phase}},
              {{"phase", "Phase", T::Phase}}, "Die Partie wechselt in diese Phase (leer = jede)."),
        event("event.phase_time_up", "Zeit der Phase ist um", LogicEvent::PhaseTimeUp, {{"phase", "Phase", T::Phase}},
              {{"phase", "Phase", T::Phase}}, "Die Dauer der Phase ist abgelaufen (leer = jede Phase)."),
        event("event.all_ready", "Alle Spieler sind bereit", LogicEvent::AllReady, {}, {},
              "Alle haben in einer Phase der Art Aufbau oder Vorbereitung \"bereit\" gestimmt."),
        event("event.player_joined", "Spieler ist beigetreten", LogicEvent::PlayerJoined, {},
              {{"player", "Spieler", T::Player}}, "Ein Spieler ist neu in der Partie."),
        event("event.player_defeated", "Spieler wurde besiegt", LogicEvent::PlayerDefeated, {},
              {{"player", "Spieler", T::Player}}, "Ein Spieler hat kein Leben mehr."),
        event("event.enemy_defeated", "Gegner wurde besiegt", LogicEvent::EnemyDefeated, {{"template", "Vorlage", T::Template}},
              {{"enemy", "Gegner", T::Enemy}, {"player", "Spieler", T::Player}, {"template", "Vorlage", T::Template}},
              "Ein Spieler hat einen Gegner besiegt (Vorlage leer = jeder Gegner)."),
        event("event.wave_defeated", "Alle Gegner sind besiegt", LogicEvent::WaveDefeated, {}, {},
              "Von einer gestarteten Welle lebt keiner mehr und es kommt keiner mehr nach."),
        event("event.nexus_hit", "Nexus wird getroffen", LogicEvent::NexusHit, {}, {{"health", "Leben", T::Number}},
              "Ein Gegner hat den Nexus getroffen; Leben = was ihm bleibt."),
        event("event.nexus_destroyed", "Nexus ist zerstört", LogicEvent::NexusDestroyed, {}, {},
              "Der Nexus hat kein Leben mehr."),
        event("event.timer", "Zeitgeber läuft ab", LogicEvent::Timer, {{"name", "Name", T::Text}}, {{"name", "Name", T::Text}},
              "Ein mit \"Zeitgeber starten\" gestellter Zeitgeber ist abgelaufen."),
        event("event.player_fell", "Spieler ist abgestürzt", LogicEvent::PlayerFell, {},
              {{"player", "Spieler", T::Player}},
              "Seitenansicht: ein Spieler ist unter die Höhe \"Abgrund\" der Spielart gefallen."),
        event("event.goal_reached", "Spieler erreicht den Nexus", LogicEvent::GoalReached, {},
              {{"player", "Spieler", T::Player}}, "Seitenansicht: ein Spieler ist am Nexus angekommen (Ziel des Levels)."),
        event("event.picked_up", "Spieler sammelt etwas auf", LogicEvent::PickedUp, {},
              {{"player", "Spieler", T::Player}, {"kind", "Art", T::Number}},
              "Ein Spieler hat Aufsammelbares der Karte berührt (Art 0 = Sprungfeder). Es kommt nach 20 s wieder."),
        flow("event.custom", "Eigenes Ereignis", "Ereignisse", K::CustomEvent, {{"name", "Name", T::Text}}, {},
             "Beginn eines eigenen Ablaufs; \"Eigenes Ereignis auslösen\" mit demselben Namen startet ihn."),

        // ----------------------------------------------------------------------------------------------- Flow
        flow("flow.branch", "Verzweigung", "Ablauf", K::Branch, {{"condition", "Bedingung", T::Bool}}, {},
             "Weiter bei Wahr oder bei Falsch."),
        flow("flow.sequence", "Reihenfolge", "Ablauf", K::Sequence, {}, {},
             "Führt Dann 1, Dann 2 und Dann 3 nacheinander aus."),
        flow("flow.for_each_player", "Für jeden Spieler", "Ablauf", K::ForEachPlayer, {}, {{"player", "Spieler", T::Player}},
             "Führt \"Schleife\" einmal je Spieler aus, danach \"Fertig\"."),
        flow("flow.repeat", "Wiederholen", "Ablauf", K::Repeat, {{"count", "Anzahl", T::Number, 3}},
             {{"index", "Nummer", T::Number}}, "Führt \"Schleife\" so oft aus (Nummer zählt ab 1), danach \"Fertig\"."),
        flow("flow.trigger", "Eigenes Ereignis auslösen", "Ablauf", K::Trigger, {{"name", "Name", T::Text}}, {},
             "Startet alle Knoten \"Eigenes Ereignis\" mit diesem Namen und macht danach hier weiter."),
        action("flow.start_timer", "Zeitgeber starten", "Ablauf", LogicFn::StartTimer,
               {{"name", "Name", T::Text}, {"seconds", "Sekunden", T::Number, 10}, {"repeat", "Wiederholen", T::Bool}}, {},
               "Nach so vielen Sekunden kommt das Ereignis \"Zeitgeber läuft ab\" (mit Wiederholen immer wieder)."),
        action("flow.stop_timer", "Zeitgeber stoppen", "Ablauf", LogicFn::StopTimer, {{"name", "Name", T::Text}}, {},
               "Der Zeitgeber läuft nicht mehr ab."),

        // -------------------------------------------------------------------------------------------- Variables
        flow("variable.get", "Variable", "Variablen", K::GetVariable, {}, {}, "Wert einer Variablen des Spielmodus."),
        flow("variable.set", "Variable setzen", "Variablen", K::SetVariable, {}, {}, "Gibt der Variablen einen Wert."),
        flow("variable.change", "Variable ändern", "Variablen", K::ChangeVariable, {}, {},
             "Zählt einen Betrag zur Variablen dazu (negativ: zieht ab)."),

        // ----------------------------------------------------------------------------------------------- Match
        action("match.set_phase", "Phase wechseln", "Partie", LogicFn::SetPhase,
               {{"phase", "Phase", T::Phase}, {"duration", "Dauer", T::Number, -1}}, {},
               "Wechselt die Phase. Dauer in Sekunden, -1 = ohne Zeitlimit. Die Bereit-Stimmen beginnen neu."),
        value("match.phase", "Aktuelle Phase", "Partie", LogicFn::CurrentPhase, {}, {{"phase", "Phase", T::Phase}}, ""),
        math("match.phase_is", "Phase ist", "Partie", LogicOp::Equal, {{"phase", "Phase", T::Phase}, {"is", "Ist", T::Phase}},
             {truth}, "Wahr, wenn beide Phasen gleich sind (z. B. Aktuelle Phase und Angriff)."),
        value("match.seconds_left", "Restzeit der Phase", "Partie", LogicFn::PhaseSecondsLeft, {}, {{"seconds", "Sekunden", T::Number}},
              "Sekunden bis zum Ende der Phase, -1 = ohne Zeitlimit."),
        action("match.announce", "Meldung an alle", "Partie", LogicFn::Announce, {{"text", "Text", T::Text}, {"number", "Zahl", T::Number}},
               {}, "Zeile im Chat aller Spieler. {} im Text wird durch die Zahl ersetzt."),
        action("match.log", "Ins Serverprotokoll", "Partie", LogicFn::LogLine,
               {{"text", "Text", T::Text}, {"number", "Zahl", T::Number}}, {}, "Zeile in der Ausgabe des Servers. {} = die Zahl."),
        value("match.setting_rounds", "Einstellung: Runden", "Partie", LogicFn::SettingRounds, {},
              {{"rounds", "Runden", T::Number}}, "Rundenzahl aus den Welteinstellungen (5, 10, 15, 20)."),
        value("match.setting_difficulty", "Einstellung: Schwierigkeit", "Partie", LogicFn::SettingDifficulty, {},
              {{"factor", "Faktor", T::Number}}, "Faktor aus den Welteinstellungen (0,75 / 1 / 1,3 / 1,6)."),
        value("match.setting_prepare", "Einstellung: Vorbereitungszeit", "Partie",
              LogicFn::SettingPrepareSeconds, {}, {{"seconds", "Sekunden", T::Number}}, "Aus den Welteinstellungen (120..300 s)."),

        // ---------------------------------------------------------------------------------------------- Player
        value("player.count", "Anzahl Spieler", "Spieler", LogicFn::PlayerCount, {}, {{"count", "Anzahl", T::Number}}, ""),
        action("player.heal_all", "Alle Spieler heilen", "Spieler", LogicFn::HealAllPlayers,
               {{"defeated_too", "Auch Besiegte", T::Bool, 1}}, {}, "Volles Leben; mit \"Auch Besiegte\" stehen diese sofort wieder auf."),
        action("player.all_to_beds", "Alle Spieler zu ihren Betten", "Spieler", LogicFn::AllPlayersToBeds, {}, {},
               "Stellt alle lebenden Spieler an ihr Bett (ohne Bett an den Nexus)."),
        action("player.heal", "Spieler heilen", "Spieler", LogicFn::HealPlayer, {{"player", "Spieler", T::Player}}, {}, ""),
        action("player.give", "Gegenstand geben", "Spieler", LogicFn::GiveItem,
               {{"player", "Spieler", T::Player}, {"item", "Gegenstand", T::Item, 0, "Gold"}, {"count", "Anzahl", T::Number, 1}}, {}, ""),
        action("player.give_all", "Allen Gegenstand geben", "Spieler", LogicFn::GiveItemToAll,
               {{"item", "Gegenstand", T::Item, 0, "Gold"}, {"count", "Anzahl", T::Number, 1}}, {}, ""),
        value("player.health", "Leben des Spielers", "Spieler", LogicFn::PlayerHealth, {{"player", "Spieler", T::Player}},
              {{"health", "Leben", T::Number}}, ""),
        value("player.place", "Ort des Spielers", "Spieler", LogicFn::PlayerPlace, {{"player", "Spieler", T::Player}},
              {{"place", "Ort", T::Place}}, ""),

        // ----------------------------------------------------------------------------------------------- Enemies
        action("enemy.start_wave", "Welle starten", "Gegner", LogicFn::StartWave,
               {{"template", "Vorlage", T::Template}, {"count", "Anzahl", T::Number, 3}, {"spacing", "Abstand", T::Number, 1.5}, {"health", "Leben", T::Number},
                {"damage", "Schaden", T::Number}, {"nexus_damage", "Schaden am Nexus", T::Number}, {"speed", "Tempo", T::Number}},
               {},
               "So viele Gegner ziehen nacheinander (Abstand in s) aus dem Gegnerdorf zum Nexus. Leben, Schaden und "
               "Tempo: 0 = wie in der Vorlage."),
        action("enemy.place_village", "Gegnerdorf aufstellen", "Gegner", LogicFn::PlaceVillage,
               {{"index", "Nummer", T::Number, 1}}, {{"place", "Ort", T::Place}},
               "Legt das Dorf hinter die Grenze des Spielergebiets; die Richtung folgt aus Welt und Nummer."),
        action("enemy.spawn", "Gegner erscheinen lassen", "Gegner", LogicFn::SpawnEnemy,
               {{"template", "Vorlage", T::Template}, {"place", "Ort", T::Place}}, {{"enemy", "Gegner", T::Enemy}},
               "Ein Gegner mit den Werten seiner Vorlage an diesem Ort."),
        action("enemy.remove_all", "Alle Gegner entfernen", "Gegner", LogicFn::RemoveAllEnemies, {}, {},
               "Alle Gegner verschwinden (ohne Belohnung), auch die einer Welle, die noch kommen. Wachen der Karte "
               "bleiben stehen."),
        value("enemy.count", "Anzahl Gegner", "Gegner", LogicFn::EnemyCount, {}, {{"count", "Anzahl", T::Number}},
              "Lebende Gegner und die, die von der Welle noch kommen (ohne die Wachen der Karte)."),
        value("enemy.guards", "Anzahl Wachen", "Gegner", LogicFn::GuardCount, {}, {{"count", "Anzahl", T::Number}},
              "Lebende Wachen: Gegner, die die Karte an feste Plätze stellt. Sie zählen nicht zur Welle."),
        action("enemy.reset_guards", "Wachen neu aufstellen", "Gegner", LogicFn::ResetGuards, {}, {},
               "Stellt alle Wachen der Karte wieder an ihre Plätze, auch die besiegten (z. B. zu Beginn jeder Runde)."),
        value("enemy.place", "Ort des Gegners", "Gegner", LogicFn::EnemyPlace, {{"enemy", "Gegner", T::Enemy}}, {{"place", "Ort", T::Place}},
              ""),
        action("player.to_start", "Spieler an den Start setzen", "Spieler", LogicFn::SendPlayerToStart,
               {{"player", "Spieler", T::Player}}, {},
               "Setzt den Spieler mit vollem Leben an den Startpunkt der Karte (ohne Bett) - auch einen besiegten."),
        action("player.give_power", "Fähigkeit geben", "Spieler", LogicFn::GivePower,
               {{"player", "Spieler", T::Player}, {"power", "Fähigkeit", T::Number, 1}, {"seconds", "Sekunden", T::Number}}, {},
               "Seitenansicht: Fähigkeit 1 = Doppelsprung (ein zweiter Sprung in der Luft). Sekunden 0 = bis sie "
               "genommen wird."),
        action("player.take_powers", "Fähigkeiten nehmen", "Spieler", LogicFn::TakePowers,
               {{"player", "Spieler", T::Player}}, {}, "Der Spieler verliert alle Fähigkeiten."),
        action("player.hurt", "Spieler Schaden zufügen", "Spieler", LogicFn::HurtPlayer,
               {{"player", "Spieler", T::Player}, {"damage", "Schaden", T::Number, 10}}, {},
               "Zieht dem Spieler Leben ab (Rüstung zählt nicht); bei 0 ist er besiegt."),
        value("template.property", "Eigenschaft der Vorlage", "Gegner", LogicFn::TemplateProperty,
              {{"template", "Vorlage", T::Template}, {"property", "Eigenschaft", T::Text, 0, "Leben"}}, {{"value", "Wert", T::Number}},
              "Wert einer Eigenschaft (auch eigener) aus der Vorlage, z. B. Leben oder Gold."),

        // ------------------------------------------------------------------------------------------------ Nexus
        value("nexus.health", "Leben des Nexus", "Nexus", LogicFn::NexusHealth, {}, {{"health", "Leben", T::Number}}, ""),
        action("nexus.set_health", "Leben des Nexus setzen", "Nexus", LogicFn::SetNexusHealth,
               {{"health", "Leben", T::Number, 100}}, {}, "0..100."),
        action("nexus.movable", "Nexus versetzbar", "Nexus", LogicFn::SetNexusMovable, {{"allowed", "Erlaubt", T::Bool, 1}}, {},
               "Ob die Spieler den Nexus (einmal je Partie) versetzen dürfen."),
        value("nexus.place", "Ort des Nexus", "Nexus", LogicFn::NexusPlace, {}, {{"place", "Ort", T::Place}}, ""),

        // ---------------------------------------------------------------------------------------------- Math
        math("math.add", "A + B", "Rechnen", LogicOp::Add, {a, b}, {result}, ""),
        math("math.sub", "A - B", "Rechnen", LogicOp::Sub, {a, b}, {result}, ""),
        math("math.mul", "A x B", "Rechnen", LogicOp::Mul, {a, {"b", "B", T::Number, 1}}, {result}, ""),
        math("math.div", "A / B", "Rechnen", LogicOp::Div, {a, {"b", "B", T::Number, 1}}, {result},
             "Geteilt durch 0 ergibt 0."),
        math("math.pow", "A hoch B", "Rechnen", LogicOp::Pow, {a, {"b", "B", T::Number, 2}}, {result}, ""),
        math("math.min", "Kleinere von A und B", "Rechnen", LogicOp::Min, {a, b}, {result}, ""),
        math("math.max", "Größere von A und B", "Rechnen", LogicOp::Max, {a, b}, {result}, ""),
        math("math.round", "Runden", "Rechnen", LogicOp::Round, {{"number", "Zahl", T::Number}}, {result}, "Auf die nächste ganze Zahl."),
        math("math.floor", "Abrunden", "Rechnen", LogicOp::Floor, {{"number", "Zahl", T::Number}}, {result}, ""),
        math("math.ceil", "Aufrunden", "Rechnen", LogicOp::Ceil, {{"number", "Zahl", T::Number}}, {result}, ""),
        math("math.clamp", "Begrenzen", "Rechnen", LogicOp::Clamp,
             {{"number", "Zahl", T::Number}, {"from", "Von", T::Number}, {"to", "Bis", T::Number, 1}}, {result}, "Hält die Zahl zwischen Von und Bis."),
        value("math.random", "Zufallszahl", "Rechnen", LogicFn::Random, {{"from", "Von", T::Number}, {"to", "Bis", T::Number, 1}},
              {result}, "Jedes Mal eine andere Zahl zwischen Von und Bis."),
        math("math.select", "Wähle", "Rechnen", LogicOp::Select,
             {{"condition", "Bedingung", T::Bool}, {"if_true", "Wenn wahr", T::Number, 1}, {"otherwise", "Sonst", T::Number}}, {result}, ""),

        // -------------------------------------------------------------------------------------------- Comparison
        math("compare.greater", "A > B", "Vergleich", LogicOp::Greater, {a, b}, {truth}, ""),
        math("compare.less", "A < B", "Vergleich", LogicOp::Less, {a, b}, {truth}, ""),
        math("compare.greater_equal", "A >= B", "Vergleich", LogicOp::GreaterEqual, {a, b}, {truth}, ""),
        math("compare.less_equal", "A <= B", "Vergleich", LogicOp::LessEqual, {a, b}, {truth}, ""),
        math("compare.equal", "A = B", "Vergleich", LogicOp::Equal, {a, b}, {truth}, ""),
        math("compare.not_equal", "A ungleich B", "Vergleich", LogicOp::NotEqual, {a, b}, {truth}, ""),
        math("compare.and", "Und", "Vergleich", LogicOp::And, {{"a", "A", T::Bool}, {"b", "B", T::Bool}}, {truth}, ""),
        math("compare.or", "Oder", "Vergleich", LogicOp::Or, {{"a", "A", T::Bool}, {"b", "B", T::Bool}}, {truth}, ""),
        math("compare.not", "Nicht", "Vergleich", LogicOp::Not, {{"a", "A", T::Bool}}, {truth}, ""),

        // ------------------------------------------------------------------------------------------------- Places
        math("place.distance", "Abstand", "Orte", LogicOp::Distance, {{"a", "A", T::Place}, {"b", "B", T::Place}},
             {{"meters", "Meter", T::Number}}, ""),
        math("place.offset", "Ort versetzen", "Orte", LogicOp::Offset,
             {{"place", "Ort", T::Place}, {"direction", "Richtung", T::Number}, {"distance", "Entfernung", T::Number, 5}}, {{"place", "Ort", T::Place}},
             "Richtung in Grad: 0 = Norden, 90 = Osten."),
        math("place.from_xz", "Ort aus x und z", "Orte", LogicOp::MakePlace, {{"x", "x", T::Number}, {"z", "z", T::Number}},
             {{"place", "Ort", T::Place}}, "Fester Ort auf der Karte (m)."),
        math("place.x", "x eines Orts", "Orte", LogicOp::PlaceX, {{"place", "Ort", T::Place}}, {{"x", "x", T::Number}}, ""),
        math("place.z", "z eines Orts", "Orte", LogicOp::PlaceZ, {{"place", "Ort", T::Place}}, {{"z", "z", T::Number}}, ""),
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
