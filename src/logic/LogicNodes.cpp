#include "logic/LogicNodes.h"

#include <algorithm>
#include <cmath>

#include "core/Text.h"

const char* pinTypeName(PinType type) {
    switch (type) {
    case PinType::Exec: return trKey("Flow");
    case PinType::Number: return trKey("Number");
    case PinType::Bool: return trKey("Truth");
    case PinType::Text: return trKey("Text");
    case PinType::Player: return trKey("Player");
    case PinType::Enemy: return trKey("Enemy");
    case PinType::Template: return trKey("Template");
    case PinType::Phase: return trKey("Phase");
    case PinType::Item: return trKey("Item");
    case PinType::Setting: return trKey("Setting");
    case PinType::Place: return trKey("Place");
    case PinType::Vector: return trKey("Vector");
    }
    return "";
}

const char* nodeDomainError(NodeDomain side) {
    switch (side) {
    case NodeDomain::Camera: return trKey("This node does not work in the graph of a camera rune");
    case NodeDomain::Character: return trKey("This node does not work in the graph of a character rune");
    case NodeDomain::Screen: return trKey("This node does not work in the graph of a screen rune");
    default: return trKey("This node does not work in the rules of a match");
    }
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
    case LogicOp::Sin: out[0] = std::sin(in[0] * kDegrees); break;
    case LogicOp::Cos: out[0] = std::cos(in[0] * kDegrees); break;
    case LogicOp::Abs: out[0] = std::abs(in[0]); break;
    case LogicOp::Mod: out[0] = in[1] != 0 ? in[0] - std::floor(in[0] / in[1]) * in[1] : 0; break; // never negative
    case LogicOp::Lerp: out[0] = in[0] + (in[1] - in[0]) * in[2]; break;
    case LogicOp::Animation: { // the frame that shows at this time: one after the other, then again or the last one
        const double frames = std::max(1.0, std::floor(in[1]));
        const double step = std::isfinite(in[0] * in[2]) ? std::floor(std::max(0.0, in[0] * in[2])) : 0.0;
        out[0] = 1 + (in[3] != 0 ? step - std::floor(step / frames) * frames : std::min(step, frames - 1));
        break;
    }
    case LogicOp::Noise: { // value noise: random values at the whole numbers, blended softly in between
        auto random = [&](double cell) {
            uint64_t h = (uint64_t)(int64_t)cell * 0x9E3779B97F4A7C15ull + (uint64_t)(int64_t)in[1] * 0xC2B2AE3D27D4EB4Full;
            h ^= h >> 29;
            h *= 0xBF58476D1CE4E5B9ull;
            h ^= h >> 32;
            return (double)(h & 0xFFFFFF) / (double)0x7FFFFF - 1.0; // -1..1
        };
        const double cell = std::floor(in[0]), t = in[0] - cell, soft = t * t * (3.0 - 2.0 * t);
        out[0] = std::isfinite(in[0]) ? random(cell) + (random(cell + 1.0) - random(cell)) * soft : 0;
        break;
    }
    case LogicOp::Approach: // exponential: the same course at every frame rate
        out[0] = in[0] + (in[1] - in[0]) * (1.0 - std::exp(-std::max(in[2], 0.0) * std::max(in[3], 0.0)));
        break;
    case LogicOp::MakeVector: out[0] = in[0], out[1] = in[1], out[2] = in[2]; break;
    case LogicOp::VectorX: out[0] = in[0]; break;
    case LogicOp::VectorY: out[0] = in[1]; break;
    case LogicOp::VectorZ: out[0] = in[2]; break;
    case LogicOp::VectorAdd: out[0] = in[0] + in[3], out[1] = in[1] + in[4], out[2] = in[2] + in[5]; break;
    case LogicOp::VectorSub: out[0] = in[0] - in[3], out[1] = in[1] - in[4], out[2] = in[2] - in[5]; break;
    case LogicOp::VectorScale: out[0] = in[0] * in[3], out[1] = in[1] * in[3], out[2] = in[2] * in[3]; break;
    case LogicOp::VectorLength: out[0] = std::sqrt(in[0] * in[0] + in[1] * in[1] + in[2] * in[2]); break;
    case LogicOp::VectorLerp:
        for (int i = 0; i < 3; ++i) out[i] = in[i] + (in[3 + i] - in[i]) * in[6];
        break;
    case LogicOp::VectorOffset: { // axes as the camera has them (math/Math.h fpsView): forward, right, up
        const double yaw = in[3] * kDegrees, pitch = in[4] * kDegrees;
        const double f[3] = {std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch)};
        const double r[3] = {std::cos(yaw), 0.0, std::sin(yaw)};
        const double u[3] = {r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0]};
        for (int i = 0; i < 3; ++i) out[i] = in[i] + f[i] * in[5] + r[i] * in[6] + u[i] * in[7];
        break;
    }
    case LogicOp::Direction: {
        const double yaw = in[0] * kDegrees, pitch = in[1] * kDegrees;
        out[0] = std::sin(yaw) * std::cos(pitch), out[1] = std::sin(pitch), out[2] = -std::cos(yaw) * std::cos(pitch);
        break;
    }
    case LogicOp::Angles: {
        const double x = in[3] - in[0], y = in[4] - in[1], z = in[5] - in[2], flat = std::hypot(x, z);
        out[0] = flat > 1e-9 ? std::atan2(x, -z) / kDegrees : 0; // 0 = north (-z), clockwise
        out[1] = std::atan2(y, flat) / kDegrees;
        out[2] = std::sqrt(x * x + y * y + z * z);
        break;
    }
    default: out[0] = 0; break;
    }
}

int logicOpOutputs(LogicOp op) {
    switch (op) {
    case LogicOp::Offset:
    case LogicOp::MakePlace: return 2;
    case LogicOp::MakeVector:
    case LogicOp::VectorAdd:
    case LogicOp::VectorSub:
    case LogicOp::VectorScale:
    case LogicOp::VectorLerp:
    case LogicOp::VectorOffset:
    case LogicOp::Direction:
    case LogicOp::Angles: return 3;
    default: return 1;
    }
}

std::span<const char* const> nodeExecOutputs(NodeKind kind) {
    static const char* const kNone[] = {""};
    static const char* const kOne[] = {trKey("Out")};
    static const char* const kBranch[] = {trKey("True"), trKey("False")};
    static const char* const kSequence[] = {trKey("Then 1"), trKey("Then 2"), trKey("Then 3")};
    static const char* const kLoop[] = {trKey("Loop"), trKey("Done")};
    static const char* const kLayout[] = {trKey("Inside"), trKey("Done")};
    switch (kind) {
    case NodeKind::Pure:
    case NodeKind::Table:
    case NodeKind::Formula:
    case NodeKind::GetVariable:
    case NodeKind::GetEntry: return std::span<const char* const>(kNone, 0);
    case NodeKind::Branch: return kBranch;
    case NodeKind::Sequence: return kSequence;
    case NodeKind::ForEachPlayer:
    case NodeKind::Repeat: return kLoop;
    case NodeKind::Layout: return kLayout;
    default: return kOne;
    }
}

std::span<const char* const> nodeExecOutputKeys(NodeKind kind) {
    static const char* const kOne[] = {"out"};
    static const char* const kBranch[] = {"true", "false"};
    static const char* const kSequence[] = {"then1", "then2", "then3"};
    static const char* const kLoop[] = {"loop", "done"};
    static const char* const kLayout[] = {"inside", "done"};
    switch (kind) {
    case NodeKind::Pure:
    case NodeKind::Table:
    case NodeKind::Formula:
    case NodeKind::GetVariable:
    case NodeKind::GetEntry: return std::span<const char* const>(kOne, 0);
    case NodeKind::Branch: return kBranch;
    case NodeKind::Sequence: return kSequence;
    case NodeKind::ForEachPlayer:
    case NodeKind::Repeat: return kLoop;
    case NodeKind::Layout: return kLayout;
    default: return kOne;
    }
}

// The catalog: names of nodes and pins, categories and explanations stand in English and are translated where the
// editor shows them (tr(def.name), core/Text.h). They carry no trKey mark – the table would become unreadable.
// Instead tools/lang.py takes every text between the two "lang-table" lines as a key, except the keys of the file
// format: those consist only of lowercase letters, digits, "." and "_". So: displayed texts here always begin with
// a capital letter or contain a space.
// lang-table-begin
namespace {
using T = PinType;
using K = NodeKind;

NodeDef event(const char* key, const char* name, LogicEvent e, std::vector<PinDef> filters, std::vector<PinDef> out,
              const char* help) {
    return {key, name, "Events", K::Event, (uint16_t)e, false, std::move(filters), std::move(out), help};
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
NodeDef table(const char* key, const char* name, TableRead read, std::vector<PinDef> in, std::vector<PinDef> out, const char* help) {
    return {key, name, "Templates", K::Table, (uint16_t)read, false, std::move(in), std::move(out), help, NodeDomain::Any};
}
NodeDef layout(const char* key, const char* name, LogicFn fn, std::vector<PinDef> in, std::vector<PinDef> out, const char* help) {
    return {key, name, "Screen", K::Layout, (uint16_t)fn, true, std::move(in), std::move(out), help};
}
NodeDef flow(const char* key, const char* name, const char* category, NodeKind kind, std::vector<PinDef> in,
             std::vector<PinDef> out, const char* help) {
    return {key, name, category, kind, 0, false, std::move(in), std::move(out), help};
}

std::vector<NodeDef> buildCatalog() {
    const PinDef a{"a", "A", T::Number}, b{"b", "B", T::Number};
    const PinDef result{"result", "Result", T::Number}, truth{"result", "Result", T::Bool};
    return {
        // ------------------------------------------------------------------------------------------- Events
        event("event.match_start", "New match begins", LogicEvent::MatchStart, {}, {},
              "New world or match restarted. Set the start values here and choose the first phase."),
        event("event.phase_begin", "Phase begins", LogicEvent::PhaseBegin, {{"phase", "Phase", T::Phase}},
              {{"phase", "Phase", T::Phase}}, "The match changes to this phase (empty = any)."),
        event("event.phase_time_up", "Time of the phase is up", LogicEvent::PhaseTimeUp, {{"phase", "Phase", T::Phase}},
              {{"phase", "Phase", T::Phase}}, "The duration of the phase has run out (empty = any phase)."),
        event("event.player_joined", "Player joined", LogicEvent::PlayerJoined, {},
              {{"player", "Player", T::Player}}, "A player is new in the match."),
        event("event.player_defeated", "Player was defeated", LogicEvent::PlayerDefeated, {},
              {{"player", "Player", T::Player}, {"by", "By##player", T::Player}, {"by_player", "By a player", T::Bool}},
              "A player has no health left. By: the player who hurt them last (\"Hurt player by\", a blow), if "
              "another player did - then \"By a player\" is true (a frag)."),
        event("event.enemy_defeated", "Enemy was defeated", LogicEvent::EnemyDefeated, {{"template", "Template", T::Template}},
              {{"enemy", "Enemy", T::Enemy}, {"player", "Player", T::Player}, {"template", "Template", T::Template}},
              "A player defeated an enemy (template empty = any enemy)."),
        event("event.wave_defeated", "All enemies are defeated", LogicEvent::WaveDefeated, {}, {},
              "Of a started wave nobody is alive any more and nobody else follows."),
        event("event.structure_hit", "Structure is hit", LogicEvent::StructureHit, {{"name", "Name", T::Text}},
              {{"name", "Name", T::Text}, {"health", "Health", T::Number}, {"enemy", "Enemy", T::Enemy}},
              "An enemy or a computer player hit a structure (name empty = any); health = what it has left; enemy: "
              "the enemy that struck (none: a computer player)."),
        event("event.structure_destroyed", "Structure is destroyed", LogicEvent::StructureDestroyed, {{"name", "Name", T::Text}},
              {{"name", "Name", T::Text}, {"place", "Place", T::Place}},
              "A structure has no health left (name empty = any). After this rule it disappears - unless the rule "
              "gave it health again."),
        event("event.structure_built", "Player places a structure", LogicEvent::StructureBuilt,
              {{"template", "Template", T::Template}},
              {{"player", "Player", T::Player}, {"template", "Template", T::Template}, {"place", "Place", T::Place}},
              "A player placed a structure of a template players place (template empty = any): in the build mode of "
              "the game or by \"Let the player place a structure\". It is paid for and stands."),
        event("event.structure_torn_down", "Player tears down a structure", LogicEvent::StructureTornDown,
              {{"template", "Template", T::Template}},
              {{"player", "Player", T::Player}, {"template", "Template", T::Template}, {"place", "Place", T::Place}},
              "A player tore down a structure in the build mode (template empty = any). It is gone, the share of its cost its template gives back is back."),
        event("event.timer", "Timer runs out", LogicEvent::Timer, {{"name", "Name", T::Text}}, {{"name", "Name", T::Text}},
              "A timer set with \"Start timer\" has run out."),
        event("event.player_fell", "Player fell off", LogicEvent::PlayerFell, {},
              {{"player", "Player", T::Player}},
              "Side view: a player fell below the height \"Abyss\" of the play style. A map without a ground: a player "
              "fell below the map (they are defeated right after)."),
        event("event.picked_up", "Player picks something up", LogicEvent::PickedUp, {{"kind", "Kind", T::Number, -1}},
              {{"player", "Player", T::Player}, {"kind", "Kind", T::Number}},
              "A player touched a pickup of the map (kind 0 = jump spring, 1 = item box; -1 = any). It is gone for a "
              "while (as long as the character of the player says). What the player gets is up to the rules."),
        event("event.volume_entered", "Player enters a volume", LogicEvent::VolumeEntered, {{"volume", "Volume##box", T::Text}},
              {{"player", "Player", T::Player}, {"volume", "Volume##box", T::Text}},
              "A player walked into a volume of the map (object \"Volume\" in the scene). Volume = the name of that "
              "object, empty = any volume."),
        event("event.volume_left", "Player leaves a volume", LogicEvent::VolumeLeft, {{"volume", "Volume##box", T::Text}},
              {{"player", "Player", T::Player}, {"volume", "Volume##box", T::Text}},
              "A player walked out of a volume of the map (name of the object, empty = any). A defeated player does not "
              "count as leaving."),
        flow("event.custom", "Custom event", "Events", K::CustomEvent, {{"name", "Name", T::Text}}, {},
             "Start of a flow of your own; \"Trigger custom event\" with the same name starts it. It can take values and "
             "give some back, written below: \"x, y, who: player -> hits\" takes two numbers and a player and gives "
             "back a number (kinds: number, bool, text, player, enemy, place, vector). What it takes are outputs here "
             "and inputs where it is triggered; \"Give back\" sets what it gives back. An event with values cannot "
             "trigger itself."),

        // ----------------------------------------------------------------------------------------------- Flow
        flow("flow.branch", "Branch##flow", "Flow", K::Branch, {{"condition", "Condition", T::Bool}}, {},
             "Continues at True or at False."),
        flow("flow.sequence", "Sequence", "Flow", K::Sequence, {}, {},
             "Runs Then 1, Then 2 and Then 3 one after the other."),
        flow("flow.for_each_player", "For every player", "Flow", K::ForEachPlayer, {}, {{"player", "Player", T::Player}},
             "Runs \"Loop\" once per player, then \"Done\"."),
        flow("flow.repeat", "Repeat", "Flow", K::Repeat, {{"count", "Count", T::Number, 3}},
             {{"index", "Index", T::Number}}, "Runs \"Loop\" this many times (the index counts from 1), then \"Done\"."),
        flow("flow.trigger", "Trigger custom event", "Flow", K::Trigger, {{"name", "Name", T::Text}}, {},
             "Starts all nodes \"Custom event\" with this name and then continues here. If the event takes values they "
             "are inputs here, what it gives back are outputs."),
        flow("flow.give_back", "Give back", "Flow", K::GiveBack, {{"name", "Name", T::Text}}, {},
             "Sets what the custom event with this name gives back, then continues. Where the event was triggered the "
             "values can be read once it is through. Without this node they are 0 (or nobody)."),
        flow("flow.run_rune", "Run a rune", "Flow", K::RunRune, {}, {},
             "Runs another rune of this kind as a building block: its inputs are set from the pins here, its flows "
             "\"This rune is run\" run, then its outputs can be read here. Choose the rune below; its pins are the "
             "variables it marks as input or output, and one flow pin per exit it names (node \"Run an exit\"): "
             "what is connected there runs when the rune reaches that exit. So a button with what it does, a page of a menu or a rule is "
             "built once and used with other values wherever it is needed."),
        flow("event.run", "This rune is run", "Events", K::RunEntry, {}, {},
             "Start of a flow for when another rune runs this one (node \"Run a rune\"). What it gets is in the "
             "variables marked as input, what it gives back in those marked as output."),
        flow("flow.run_exit", "Run an exit", "Flow", K::RunExit, {{"name", "Name", T::Text}}, {},
             "For a rune that others run as a building block: runs what the rune that runs this one has connected "
             "at its flow pin with this name, then continues here. Every name becomes a flow pin of \"Run a rune\" - "
             "so a building block says when something happens (a button was clicked) and each user says what."),
        flow("flow.call_script", "Call a function of a script", "Flow", K::CallScript, {}, {},
             "Calls a function that a script of this match offers with export(...). Its values are the pins here. The "
             "script must run in the match itself: its variables are the same for everyone who calls it."),
        action("flow.start_timer", "Start timer", "Flow", LogicFn::StartTimer,
               {{"name", "Name", T::Text}, {"seconds", "Seconds", T::Number, 10}, {"repeat", "Repeat", T::Bool}}, {},
               "After this many seconds the event \"Timer runs out\" comes (with Repeat again and again, at most 60 times a "
               "second)."),
        action("flow.stop_timer", "Stop timer", "Flow", LogicFn::StopTimer, {{"name", "Name", T::Text}}, {},
               "The timer no longer runs out."),

        // -------------------------------------------------------------------------------------------- Variables
        flow("variable.get", "Variable", "Variables", K::GetVariable, {}, {}, "Value of a variable of the game mode."),
        flow("variable.set", "Set variable", "Variables", K::SetVariable, {}, {}, "Gives the variable a value."),
        flow("variable.change", "Change variable", "Variables", K::ChangeVariable, {}, {},
             "Adds an amount to the variable (negative: subtracts)."),
        flow("list.get", "Entry of a list", "Variables", K::GetEntry, {{"index", "Index", T::Number, 1}}, {},
             "An entry of a variable with several entries (a list: \"Entries\" more than 1), counted from 1. Outside "
             "the list: 0. E.g. the fields of a board."),
        flow("list.set", "Set entry of a list", "Variables", K::SetEntry, {{"index", "Index", T::Number, 1}}, {},
             "Gives one entry of the list a value (counted from 1; outside the list nothing happens). \"Set variable\" "
             "gives every entry of a list the same value."),

        // ----------------------------------------------------------------------------------------------- Match
        action("match.set_phase", "Change phase", "Match", LogicFn::SetPhase,
               {{"phase", "Phase", T::Phase}, {"duration", "Duration", T::Number, -1}}, {},
               "Changes the phase. Duration in seconds, -1 = without a time limit."),
        value("match.phase", "Current phase", "Match", LogicFn::CurrentPhase, {}, {{"phase", "Phase", T::Phase}}, ""),
        math("match.phase_is", "Phase is", "Match", LogicOp::Equal, {{"phase", "Phase", T::Phase}, {"is", "Is", T::Phase}},
             {truth}, "True if both phases are the same (e.g. Current phase and attack)."),
        value("match.seconds_left", "Time left of the phase", "Match", LogicFn::PhaseSecondsLeft, {}, {{"seconds", "Seconds", T::Number}},
              "Seconds until the end of the phase, -1 = without a time limit."),
        action("match.end_phase", "End the phase now", "Match", LogicFn::EndPhase, {}, {},
               "As if the time of the phase were up: the rules get \"Time of the phase is up\" and do what they do then "
               "(e.g. a button of a debug page that skips the waiting). Nothing after the match is won or lost."),
        value("match.ground_probe", "Probe pixel ground", "Match", LogicFn::GroundProbe,
              {{"x", "x", T::Number}, {"y", "y", T::Number}, {"radius", "Radius", T::Number, 0.1},
               {"depth", "Depth", T::Number, 64}},
              {{"solid", "Solid", T::Bool}, {"found", "Found", T::Bool}, {"height", "Height", T::Number},
               {"frame", "Frame", T::Number}},
              "Solid if the square around x,y touches solid ground on the current 2D map (radius 0 to 2 m). "
              "Found and Height give the highest solid pixel at or below y across that width, down to Depth (0 to 256 m). "
              "Frame is the brush frame there, or zero for bare ground."),
        value("match.ground_contact", "Contact with pixel ground", "Match", LogicFn::GroundContact,
              {{"x", "x", T::Number}, {"y", "y", T::Number}, {"radius", "Radius", T::Number, 1}},
              {{"touching", "Touching", T::Bool}, {"direction", "Direction", T::Number}, {"depth", "Depth", T::Number}},
              "Where a circle around x,y (radius up to 2 m) lies in solid ground of the current 2D map: a round body "
              "pressed against a wall, a wheel on a slope. Direction: from its middle to that ground in degrees (0 = "
              "right, 90 = up, -90 = down). Depth: how far its rim is in the ground there (m, 0 to the radius)."),
        action("match.step_ground_body", "Move body on pixel ground", "Match", LogicFn::StepGroundBody,
               {{"x", "x", T::Number}, {"y", "y", T::Number}, {"vx", "Velocity X", T::Number},
                {"vy", "Velocity Y", T::Number}, {"half_width", "Half width", T::Number, .5},
                {"height", "Height", T::Number, 1}, {"seconds", "Seconds", T::Number, .1},
                {"gravity", "Gravity", T::Number, 9.81}, {"bounce", "Restitution", T::Number, .2},
                {"friction", "Friction", T::Number, .6}},
               {{"next_x", "x", T::Number}, {"next_y", "y", T::Number}, {"next_vx", "Velocity X", T::Number},
                {"next_vy", "Velocity Y", T::Number}, {"resting", "At rest", T::Bool}},
               "Advance one upright box against the current pixel ground with Jolt for up to 0.1 s. "
               "Use the centre of its feet in metres, velocity in m/s and downward gravity in m/s². "
               "Keep the new position and velocity for the next step. Restitution and friction range from 0 to 1."),
        action("match.step_ground_ball", "Roll ball on pixel ground", "Match", LogicFn::StepGroundBall,
               {{"x", "x", T::Number}, {"y", "y", T::Number}, {"vx", "Velocity X", T::Number},
                {"vy", "Velocity Y", T::Number}, {"radius", "Radius", T::Number, .5}, {"seconds", "Seconds", T::Number, .1},
                {"gravity", "Gravity", T::Number, 9.81}, {"bounce", "Restitution", T::Number, .3},
                {"rolling", "Rolling resistance", T::Number, .1}},
               {{"next_x", "x", T::Number}, {"next_y", "y", T::Number}, {"next_vx", "Velocity X", T::Number},
                {"next_vy", "Velocity Y", T::Number}, {"touching", "Touching", T::Bool}, {"strike", "Strike", T::Number},
                {"turned", "Turned", T::Number}, {"resting", "At rest", T::Bool}},
               "Advance a ball (its middle in metres, radius up to 2 m) against the current pixel ground for up to 0.1 s: it rolls "
               "down slopes, up ramps and over edges. Rolling resistance as a share of its weight: 0 rolls for ever, 0.1 is grass, "
               "0.5 deep snow; it stays lying where the slope is gentler than that. Strike: how hard it hit the ground in this step "
               "(m/s into it). Turned: degrees it rolled, positive to the right."),
        value("player.action_held", "Player holds action", "Players", LogicFn::PlayerActionHeld,
              {{"player", "Player", T::Player}, {"name", "Name", T::Text}}, {{"held", "Held", T::Bool}},
              "Uses the triggering input during a player action event, otherwise the player's last simulated input."),
        action("match.carve_ground", "Dig into the ground", "Match", LogicFn::CarveGround,
               {{"position", "Position", T::Vector}, {"radius", "Radius", T::Number, 1}}, {{"pixels", "Pixels", T::Number}},
               "Digs a round hole into the ground of pixels of the map (radius in m): an explosion, a trap that opens. "
               "Pixels: how many went (0: there was nothing). A new match brings the ground back."),
        action("match.stamp_ground", "Shape pixel ground", "Match", LogicFn::StampGround,
               {{"x", "x", T::Number}, {"y", "y", T::Number}, {"rx", "Horizontal radius", T::Number, 3},
                {"ry", "Vertical radius", T::Number, 2}, {"fill", "Fill", T::Bool, 1},
                {"roughness", "Roughness", T::Number}, {"seed", "Seed", T::Number}},
               {{"pixels", "Pixels", T::Number}},
               "Fill or cut an ellipse in the live terrain. The radii are in metres (up to 128). Roughness varies "
               "the outline by up to 2 m. Set groundfill in the scene to build in empty space. Hard terrain stays intact."),
        action("match.outline_point", "Point of an outline", "Match", LogicFn::OutlinePoint,
               {{"x", "x", T::Number}, {"y", "y", T::Number}, {"corner", "Corner", T::Bool}}, {{"points", "Points", T::Number}},
               "Adds a point to an outline in the ground of pixels, in metres (up to 1024 points). The line swings through its "
               "points in the order they come in and closes by itself; a corner stays pointed. \"Shape ground by outline\" "
               "uses it up."),
        action("match.fill_outline", "Shape ground by outline", "Match", LogicFn::FillOutline,
               {{"fill", "Fill", T::Bool, 1}, {"roughness", "Roughness", T::Number}, {"seed", "Seed", T::Number}},
               {{"pixels", "Pixels", T::Number}},
               "Fills or cuts all the ground inside the points of \"Point of an outline\": cliffs that overhang, horns, caves. "
               "Afterwards a new outline begins. Roughness lets the edge stray by up to 2 m. Set groundfill in the scene to "
               "build in empty space. Hard terrain stays intact."),
        action("match.skin_outline", "Skin of the ground by outline", "Match", LogicFn::SkinOutline,
               {{"skin", "Skin##ground", T::Number, 1}, {"seed", "Seed", T::Number}}, {{"pixels", "Pixels", T::Number}},
               "All solid ground inside the points of \"Point of an outline\" looks like this skin from now on: 1 to 7, 0 = the rock of "
               "the map again. What a skin looks like says the screen with \"Look of a skin of the ground\" - walls of hewn stone, floors "
               "of timber. Only the look: nothing becomes solid or goes. The later of two areas counts. It belongs to the place, "
               "whatever is dug there, which shows as torn open; only \"Shape ground by outline\" cuts cleanly. A loose piece keeps its look. "
               "Outline a floor as you filled it: its boards follow the edges of the area. Seed: one of two arrangements of the stones (even, odd)."),
        action("match.back_outline", "Wall behind the ground by outline", "Match", LogicFn::BackOutline,
               {{"fill", "Fill", T::Bool, 1}, {"skin", "Skin##ground", T::Number, 1}, {"roughness", "Roughness", T::Number}, {"seed", "Seed", T::Number}},
               {{"pixels", "Pixels", T::Number}},
               "Builds a wall behind the ground of pixels inside the points of \"Point of an outline\": the back of a room. It is not "
               "solid, everybody walks in front of it. Fill off cuts a hole into it: a window, an arch. Skin (0 to 7) is how it looks. "
               "Roughness lets its edge stray by up to 2 m. Only \"Break the wall behind\" and a new outline change it; it is part of the match "
               "like what was dug, and only \"Show the ground in depth\" shows it."),
        action("match.carve_back", "Break the wall behind", "Match", LogicFn::CarveBack,
               {{"x", "x", T::Number}, {"y", "y", T::Number}, {"radius", "Radius", T::Number, 1}, {"roughness", "Roughness", T::Number, 0.3}, {"seed", "Seed", T::Number}},
               {{"pixels", "Pixels", T::Number}},
               "Breaks a ragged hole (m) into the wall behind the ground: an explosion in a room. The ground itself stays."),
        value("match.back_probe", "Is there a wall behind", "Match", LogicFn::BackProbe, {{"x", "x", T::Number}, {"y", "y", T::Number}},
              {{"solid", "Solid", T::Bool}}, "Whether the wall behind the ground of pixels stands at this point (not in a window or a hole)."),
        action("match.clear_crumbs", "Clear loose crumbs of ground", "Match", LogicFn::ClearCrumbs, {{"area", "Area", T::Number, 6}},
               {{"pixels", "Pixels", T::Number}},
               "Takes away every piece of the ground of pixels that hangs together with nothing else and is smaller than this "
               "area (m²): what cutting left in the air. Hard terrain stays intact."),
        action("match.anchor_point", "Place that holds the ground", "Match", LogicFn::AnchorPoint,
               {{"x", "x", T::Number}, {"y", "y", T::Number}, {"radius", "Radius", T::Number, 1}}, {{"points", "Points", T::Number}},
               "Adds a circle (m) that holds the ground of pixels it touches for the next \"Loosen the ground\", which uses all of "
               "them up (up to 256): the lower edge of an island, a chain, a pillar."),
        action("match.loosen_ground", "Loosen the ground", "Match", LogicFn::LoosenGround,
               {{"depth", "Depth", T::Number, 1}, {"area", "Area", T::Number, 1}},
               {{"pieces", "Pieces", T::Number}, {"pixels", "Pixels", T::Number}},
               "Everything solid that hangs together neither with solid ground in the lowest \"Depth\" metres of the ground of "
               "pixels nor with a \"Place that holds the ground\" comes out of it. What is smaller than the area (m²) is gone "
               "(Pixels: how much), every larger part becomes a loose piece with a number from 1 to 24 (if there are more, the "
               "smallest stay ground). Hard ground holds too. A loose piece stays where it is until \"Move a loose piece\"."),
        value("match.ground_piece", "Loose piece of the ground", "Match", LogicFn::GroundPiece, {{"piece", "Piece", T::Number, 1}},
              {{"found", "Found", T::Bool}, {"x", "x", T::Number}, {"y", "y", T::Number}, {"left", "Left", T::Number},
               {"right", "Right", T::Number}, {"bottom", "Bottom", T::Number}, {"top", "Top", T::Number}, {"area", "Area", T::Number}},
              "Where the loose piece with this number (1 to 24) is now: its centre of mass and the box around it (m), and how large "
              "it is (m²)."),
        action("match.move_ground_piece", "Move a loose piece", "Match", LogicFn::MoveGroundPiece,
               {{"piece", "Piece", T::Number, 1}, {"dx", "Right", T::Number}, {"dy", "Up", T::Number}},
               {{"moved_x", "Moved right", T::Number}, {"moved_y", "Moved up", T::Number}, {"blocked", "Blocked", T::Bool}},
               "Moves a loose piece of the ground so far (m) as nothing solid is in the way: the ground or another piece. Falling: "
               "in every tick a little, with a speed the rules keep. Moved: how far it came."),
        value("match.piece_contact", "Contact with a loose piece", "Match", LogicFn::PieceContact,
              {{"piece", "Piece", T::Number, 1}, {"x", "x", T::Number}, {"y", "y", T::Number}, {"radius", "Radius", T::Number, 1}},
              {{"touching", "Touching", T::Bool}, {"direction", "Direction", T::Number}, {"depth", "Depth", T::Number}},
              "Where a circle (radius up to 2 m) lies in this loose piece, as \"Contact with pixel ground\" says it of the ground."),
        value("match.piece_probe", "Probe a loose piece", "Match", LogicFn::PieceProbe,
              {{"piece", "Piece", T::Number, 1}, {"x", "x", T::Number}, {"y", "y", T::Number}, {"depth", "Depth", T::Number, 64}},
              {{"found", "Found", T::Bool}, {"top", "Top", T::Number}, {"bottom", "Bottom", T::Number}},
              "The highest top of this loose piece at or below y in the column of x, down to Depth, and the lower side of the rock "
              "there (m)."),
        action("match.set_ground_piece", "End a loose piece", "Match", LogicFn::SetGroundPiece,
               {{"piece", "Piece", T::Number, 1}, {"keep", "Becomes ground", T::Bool, 1}}, {},
               "The loose piece becomes ground again where it is now, or it is gone. Where the map has a material it is that one "
               "again, elsewhere it is that of groundfill in the scene. Put back where it came loose the ground is as before."),
        action("match.stamp_picture", "Stamp terrain picture", "Match", LogicFn::StampPicture,
               {{"x", "x", T::Number}, {"y", "y", T::Number}, {"width", "Width", T::Number, 5},
                {"height", "Height", T::Number, 5}, {"frame", "Frame", T::Number, 1}, {"mirror", "Mirror", T::Bool}},
               {{"pixels", "Pixels", T::Number}},
               "Fill the ground with a frame of the scene brush. Place its bottom centre in metres. "
               "What reaches over the edge of the ground is cut off. Reset ground clears all pictures (up to 80)."),
        action("match.remove_picture", "Take a terrain picture out", "Match", LogicFn::RemovePicture,
               {{"x", "x", T::Number}, {"y", "y", T::Number}}, {{"removed", "Removed", T::Bool}, {"frame", "Frame", T::Number}},
               "Takes the topmost picture of \"Stamp terrain picture\" that is seen at this point (m) out of the ground again: it "
               "is as if it had never been there. What lay below comes out again, holes dug into it stay holes, and what was "
               "filled over it since stays ground. Frame: which picture it was, 0 if there is none."),
        action("match.reset_ground", "Restore pixel ground", "Match", LogicFn::ResetGround, {{"height", "Height", T::Number, 0}}, {},
               "Restore all dug or cracked pixels from the scene without restarting the match. Height: metres the ground "
               "reaches up from its lower edge from now on (up to 2304 pixels), 0 = as high as the map: above the map is air that "
               "rules can fill, a lower ground loses what is on top. A high ground takes more memory and work, so ask for no more "
               "than the match needs."),
        value("match.ground_size", "Size of the pixel ground", "Match", LogicFn::GroundSize, {},
              {{"left", "Left", T::Number}, {"bottom", "Bottom", T::Number}, {"width", "Width", T::Number}, {"height", "Height", T::Number}},
              "Where the ground of pixels begins in the play plane and how large it is now (m), with the height \"Restore pixel "
              "ground\" gave it. All 0: the map has none."),
        action("match.load_ground", "Ground of another scene", "Match", LogicFn::LoadGround, {{"scene", "Scene", T::Text}},
               {{"loaded", "Loaded", T::Bool}},
               "Puts the ground of pixels of another scene of the project in place of the one of the map: a level drawn in the "
               "editor. Every pixel comes to the same place in metres, where that scene has none is air. The map needs "
               "groundfill and a ground large enough; its materials and its size stay. Stamped pictures go. \"Restore pixel "
               "ground\" brings back that of the map."),
        action("match.save_copy", "Save a copy of the world", "Match", LogicFn::SaveCopy, {}, {{"saved", "Saved", T::Bool}},
               "Saves the world of this match and keeps a copy of it that stays as it is: for a button \"Save\". The title screen lists "
               "it among the saved worlds (\"Saved world\": kept by hand); whoever plays it on gets a new world made from it. Writes "
               "files, so do it when a player asks for it. Saved: false if they could not be written."),
        action("match.keep_moment", "Keep this moment", "Match", LogicFn::KeepMoment, {{"place", "Place", T::Number, 1}}, {},
               "Remembers the match as it is now under a place from 1 to 4: what was dug or built in its ground of pixels, the "
               "variables that are saved with the match, and its random numbers. Players, enemies and objects are not part of it. "
               "To show it again later: \"Show a kept moment\". It is saved with the match; a new match has none."),
        action("match.show_moment", "Show a kept moment", "Match", LogicFn::ShowMoment, {{"place", "Place", T::Number, 1}},
               {{"shown", "Shown", T::Bool}},
               "The ground of pixels, the saved variables and the random numbers are again as they were when the moment was kept, "
               "e.g. to play the best shot of a match once more: the same steps of the rules then end the same way. Variables "
               "that are not saved stay as they are. The present waits: whatever happens meanwhile is undone by \"Back to the "
               "present\", and a match saved meanwhile is saved as it is in the present. Shown: whether there was one in this place."),
        action("match.leave_moment", "Back to the present", "Match", LogicFn::LeaveMoment, {}, {{"shown", "Shown", T::Bool}},
               "Ends \"Show a kept moment\": the ground and the variables are exactly as they were before it, also those that are "
               "kept for new worlds. Shown: whether a moment was shown."),
        action("match.forget_moment", "Forget a kept moment", "Match", LogicFn::ForgetMoment, {{"place", "Place", T::Number, 1}}, {},
               "Empties a place of \"Keep this moment\": then it is no longer saved with the match."),
        action("match.keep_ground", "Keep the ground", "Match", LogicFn::KeepGround, {{"place", "Place", T::Number, 1}},
               {{"kept", "Kept", T::Bool}},
               "Keeps the ground of pixels as it is now - dug, filled, with its pictures - under a place from 1 to 64, for every "
               "later match of the project on this computer (the one of the server): a level a player has built. Places 0 to -15 are "
               "only remembered while the match runs, to undo steps. Writes a file, so do it when the player asks for it and not "
               "all the time. Kept: false if there is no ground or it cannot be written."),
        action("match.show_ground", "Show a kept ground", "Match", LogicFn::ShowGround, {{"place", "Place", T::Number, 1}},
               {{"shown", "Shown", T::Bool}},
               "Puts a ground of \"Keep the ground\" into the match, in place of all that was dug and filled. Every player gets it "
               "like any other change. Shown: false if nothing is kept there, if it was kept on another map (its ground in the "
               "editor has changed since) or its file is damaged; then nothing changes."),
        action("match.forget_ground", "Forget a kept ground", "Match", LogicFn::ForgetGround, {{"place", "Place", T::Number, 1}}, {},
               "Empties a place of \"Keep the ground\"."),
        value("match.has_ground", "Is a ground kept", "Match", LogicFn::HasGround, {{"place", "Place", T::Number, 1}},
              {{"kept", "Kept", T::Bool}},
              "Whether \"Show a kept ground\" would find one in this place that fits the map."),
        action("match.restart", "Start a new match", "Match", LogicFn::RestartMatch, {}, {},
               "After this pass of the rules the match goes back to the start: enemies, guards, pickups, timers, the "
               "objects of the map, the values of the players and the variables; then \"New match begins\" runs "
               "(the players stay where they are and keep what they carry)."),
        action("match.let_join", "Let others join", "Match", LogicFn::LetJoin, {{"open", "Others can join", T::Bool, 1}}, {},
               "Whether new players may join this match from now on. A world started alone begins closed, a hosted one and "
               "a server open. Closed, nobody new gets in (who is there stays), and the game is not found in the "
               "network; open, a match started alone becomes a hosted one: its menu no longer stops the time."),
        action("match.tell_searchers", "Tell those who look for a game", "Match", LogicFn::TellSearchers,
               {{"info1", "Number 1", T::Number}, {"info2", "Number 2", T::Number}, {"info3", "Number 3", T::Number},
                {"info4", "Number 4", T::Number}}, {},
               "Four numbers a title screen can show of this match in its list of the games in the network (node \"Game in "
               "the network\"): what they mean the project decides, e.g. the map and how many places are free."),
        action("match.announce", "Message to everyone", "Match", LogicFn::Announce, {{"text", "Text", T::Text}, {"number", "Number", T::Number}},
               {}, "Line in the chat of all players. {} in the text is replaced by the number."),
        action("match.announce_player", "Message about a player", "Match", LogicFn::AnnouncePlayer,
               {{"text", "Text", T::Text}, {"player", "Player", T::Player}, {"number", "Number", T::Number}}, {},
               "Line in the chat of all players. {name} in the text is replaced by the name of the player, {} by the number."),
        action("match.set_bots", "Set computer players", "Match", LogicFn::SetBots,
               {{"count", "Count", T::Number, 3}, {"character", "Character", T::Text}, {"strength", "Strength", T::Number, 1}}, {},
               "Makes sure this many computer players are in the match (they join or leave; 0 = none). They are players "
               "like the humans for the rules: they have values, enter volumes, pick things up and press the actions "
               "of their character now and then. Character = the rune they play (empty = the one of the project). A "
               "vehicle follows the roads of the map; on foot they go for the players they may hurt (on another side) "
               "along the ways of the map - with a blow, or with the action their character names for computer players "
               "(a shot) - and else stand. Strength = how fast they drive (1 = nearly all their vehicle has, 0.8 = leisurely). They leave when "
               "the last human does."),
        value("match.bots", "Number of computer players", "Match", LogicFn::BotCount, {}, {{"count", "Count", T::Number}}, ""),
        action("match.log", "Into the server log", "Match", LogicFn::LogLine,
               {{"text", "Text", T::Text}, {"number", "Number", T::Number}}, {}, "Line in the output of the server. {} = the number."),
        value("match.setting", "Setting of the world", "Match", LogicFn::Setting, {{"setting", "Setting", T::Setting}},
              {{"value", "Value", T::Number}},
              "What was chosen for a setting of the project when the world was created: the number of the chosen "
              "option (the settings and their options: page \"Project\")."),

        // ---------------------------------------------------------------------------------------------- Player
        value("player.count", "Number of players", "Players", LogicFn::PlayerCount, {}, {{"count", "Count", T::Number}}, ""),
        action("player.heal_all", "Heal all players", "Players", LogicFn::HealAllPlayers,
               {{"defeated_too", "Defeated too", T::Bool, 1}}, {}, "Full health; with \"Defeated too\" these get up again at once."),
        action("player.all_to_start", "All players to where they start", "Players", LogicFn::AllPlayersToStart, {}, {},
               "Puts all living players where they start: next to their own structure one starts at (a template with "
               "\"Owner starts here\", e.g. a bed), otherwise at a spawn point of the map or the start place."),
        action("player.heal", "Heal player", "Players", LogicFn::HealPlayer, {{"player", "Player", T::Player}}, {}, ""),
        action("player.give", "Give item", "Players", LogicFn::GiveItem,
               {{"player", "Player", T::Player}, {"item", "Item", T::Item, 0, "Gold"}, {"count", "Count", T::Number, 1}}, {}, ""),
        action("player.give_all", "Give item to everyone", "Players", LogicFn::GiveItemToAll,
               {{"item", "Item", T::Item, 0, "Gold"}, {"count", "Count", T::Number, 1}}, {}, ""),
        value("player.health", "Health of the player", "Players", LogicFn::PlayerHealth, {{"player", "Player", T::Player}},
              {{"health", "Health", T::Number}}, ""),
        value("player.place", "Place of the player", "Players", LogicFn::PlayerPlace, {{"player", "Player", T::Player}},
              {{"place", "Place", T::Place}}, ""),
        action("player.camera_signal", "Signal to the camera", "Players", LogicFn::SendCameraSignal,
               {{"player", "Player", T::Player}, {"name", "Name", T::Text}, {"number", "Number", T::Number, 1}}, {},
               "Tells the camera of this player that something happened: in the graph of their camera rune the event "
               "\"Signal arrives\" with this name runs (e.g. shake after a hit, number = how strong)."),
        action("player.set_character", "Set character", "Players", LogicFn::SetCharacter,
               {{"player", "Player", T::Player}, {"character", "Character", T::Text}}, {},
               "From now on the player moves and looks like this character (a rune of the kind Character): e.g. jump "
               "and run in a section of the map. Switching to jump and run puts the figure into its play plane."),
        action("player.set_camera", "Set camera", "Players", LogicFn::SetCamera,
               {{"player", "Player", T::Player}, {"camera", "Camera", T::Text}}, {},
               "From now on the player sees the game through this camera (a rune of the kind Camera): first person, "
               "third person or from the side."),

        // ----------------------------------------------------------------------------------------------- Enemies
        action("enemy.start_wave", "Start wave", "Enemies", LogicFn::StartWave,
               {{"template", "Template", T::Template}, {"count", "Count", T::Number, 3}, {"spacing", "Spacing", T::Number, 1.5}, {"health", "Health", T::Number},
                {"damage", "Damage", T::Number}, {"structure_damage", "Damage to structures", T::Number}, {"speed", "Speed", T::Number},
                {"spawn_point", "Spawn point", T::Number}},
               {},
               "This many enemies appear one after the other (spacing in s) at an enemy spawn point. Several waves can "
               "run at once. What the enemies do is up to their orders: give them one in \"Enemy appears\" (e.g. attack a "
               "structure). Health, damage and speed: 0 = as in the template. Spawn point: its number (1 = the first of "
               "the map); 0 = the one placed with \"Place enemy spawn point\", without it those of the map in turn."),
        action("enemy.place_spawn", "Place enemy spawn point", "Enemies", LogicFn::PlaceEnemySpawn,
               {{"index", "Index", T::Number, 1}, {"camp", "Camp", T::Bool}}, {{"place", "Place", T::Place}},
               "Chooses where the waves come from and marks it on the minimap: the spawn point of the map with this "
               "number (in turn), on a map without one a spot behind the border of the player area whose direction "
               "follows from world and number. Camp: huts around a totem stand there during the attack."),
        action("enemy.spawn", "Spawn enemy", "Enemies", LogicFn::SpawnEnemy,
               {{"template", "Template", T::Template}, {"place", "Place", T::Place}}, {{"enemy", "Enemy", T::Enemy}},
               "An enemy with the values of its template at this place."),
        action("enemy.remove_all", "Remove all enemies", "Enemies", LogicFn::RemoveAllEnemies, {}, {},
               "All enemies disappear (without reward), also those of a wave still to come. Guards of the map "
               "stay."),
        value("enemy.count", "Number of enemies", "Enemies", LogicFn::EnemyCount, {}, {{"count", "Count", T::Number}},
              "Living enemies and those of the wave still to come (without the guards of the map)."),
        value("enemy.guards", "Number of guards", "Enemies", LogicFn::GuardCount, {}, {{"count", "Count", T::Number}},
              "Living guards: enemies the map puts at fixed spots. They do not count towards the wave."),
        action("enemy.reset_guards", "Reset guards", "Enemies", LogicFn::ResetGuards, {}, {},
               "Puts all guards of the map back at their spots, also the defeated ones (e.g. at the start of every round)."),
        value("enemy.place", "Place of the enemy", "Enemies", LogicFn::EnemyPlace, {{"enemy", "Enemy", T::Enemy}}, {{"place", "Place", T::Place}},
              ""),
        action("player.set_faction", "Put player on a side", "Players", LogicFn::SetPlayerFaction,
               {{"player", "Player", T::Player}, {"faction", "Faction", T::Number}}, {},
               "Makes the player a member of this faction of the project (1 = its first faction template) and puts it "
               "at its camp. Nothing happens if the project has no such faction."),
        action("player.set_figure", "Set the figure of a player", "Players", LogicFn::SetPlayerFigure,
               {{"player", "Player", T::Player}, {"place", "Place", T::Number, 1}}, {},
               "The player plays with this figure of those its character offers (a character with \"figure choice\": "
               "the templates \"Figure\" of the project in their order, 1 = the first). Nothing happens if there is "
               "no such figure."),
        value("player.figure", "Figure of the player", "Players", LogicFn::PlayerFigure,
              {{"player", "Player", T::Player}}, {{"place", "Place", T::Number}},
              "Which of the figures its character offers the player plays with (1 = the first; 0 = none chosen or "
              "its character offers no choice)."),
        value("player.faction", "Faction of the player", "Players", LogicFn::PlayerFaction,
              {{"player", "Player", T::Player}}, {{"faction", "Faction", T::Number}},
              "1 = the first faction template of the project; 0 = the project has no factions"),
        action("player.to_start", "Put player at the start", "Players", LogicFn::SendPlayerToStart,
               {{"player", "Player", T::Player}}, {},
               "Puts the player with full health at a spawn point of the map or at the start place - also a defeated one."),
        action("player.give_power", "Give power", "Players", LogicFn::GivePower,
               {{"player", "Player", T::Player}, {"power", "Power", T::Number, 1}, {"seconds", "Seconds", T::Number}}, {},
               "Power 1 = double jump (side view: a second jump in the air), 2 = boost (a vehicle is faster and pushes "
               "harder, also off the road), 3 = spin (a vehicle spins out: it does not obey and loses its speed), "
               "4 = hold (the figure does not move by its keys: a countdown), 5 = shield (changes nothing by itself - "
               "the rules ask for it, the others see a ring of light). Seconds 0 = until it is taken; every power "
               "runs out on its own."),
        action("player.take_powers", "Take powers", "Players", LogicFn::TakePowers,
               {{"player", "Player", T::Player}}, {}, "The player loses all powers."),
        action("player.take_power", "Take power", "Players", LogicFn::TakePower,
               {{"player", "Player", T::Player}, {"power", "Power", T::Number, 1}}, {},
               "The player loses this one power (numbers as in \"Give power\")."),
        value("player.has_power", "Player has the power", "Players", LogicFn::HasPower,
              {{"player", "Player", T::Player}, {"power", "Power", T::Number, 1}}, {{"result", "Result", T::Bool}},
              "Whether the player has this power right now (numbers as in \"Give power\")."),
        value("player.is_bot", "Player is a computer player", "Players", LogicFn::IsBot, {{"player", "Player", T::Player}},
              {{"result", "Result", T::Bool}}, "True for the computer players of \"Set computer players\"."),
        action("player.bot_behavior", "Behavior of a computer player", "Players", LogicFn::BotBehavior,
               {{"player", "Player", T::Player}, {"sight", "Sight", T::Number, 90}, {"hearing", "Hearing", T::Number, 35},
                {"memory", "Memory", T::Number, 6}, {"distance_from", "Distance from", T::Number, 0.3},
                {"distance_to", "Distance to", T::Number, 0.85}, {"spread", "Aim spread", T::Number, 2}}, {},
               "How a computer player perceives and fights (e.g. a difficulty, or kinds of computer players): it goes "
               "only for opponents it sees (up to Sight m, nothing in the way) or hears (a shot or a blow up to "
               "Hearing m, steps close by) - else to where it last noticed one for Memory s, else it roams from spawn "
               "point to spawn point. Shooting (its character names an action for computer players), it stands and "
               "shoots from a share of its range on, chosen at random between Distance from and to (0.1 to 1) for "
               "each of its lives; its aim is off by up to Aim spread degrees. Nothing for a human. Hang it at "
               "\"Player joined\" with \"Player is a computer player\"."),
        value("player.has_chosen", "Player has chosen a figure", "Players", LogicFn::HasChosen,
              {{"player", "Player", T::Player}}, {{"result", "Result", T::Bool}},
              "Whether the player confirmed the choice at the start of their character. True if the character offers "
              "no choice, and always for computer players."),
        value("match.all_chosen", "All players have chosen a figure", "Match", LogicFn::AllChosen, {},
              {{"result", "Result", T::Bool}, {"waiting", "Still choosing", T::Number}},
              "Whether every human player confirmed the choice at the start of their character; still choosing = how "
              "many have not yet."),
        value("player.rank", "Rank of the player", "Players", LogicFn::PlayerRank,
              {{"player", "Player", T::Player}, {"name", "Name", T::Text}}, {{"rank", "Rank", T::Number}, {"of", "Of", T::Number}},
              "Where the player stands among all players (computer players too) by the value of this name: 1 = the "
              "highest value. Of = how many players there are. E.g. the place in a race by the way driven."),
        value("player.road_progress", "Way along the road", "Players", LogicFn::RoadProgress, {{"player", "Player", T::Player}},
              {{"share", "Share", T::Number}, {"meters", "Meters", T::Number}, {"beside", "Beside", T::Number}},
              "Where along the road of the map the player is: share 0..1 of its length from its first point (a closed "
              "road: one lap), the same in m, and how far beside its middle (m). On a bridge the deck counts, below "
              "it the road beneath. Without a road nearby: 0."),
        value("player.speed", "Speed of the player", "Players", LogicFn::PlayerSpeed, {{"player", "Player", T::Player}},
              {{"speed", "Speed", T::Number}, {"sideways", "Sideways", T::Number}},
              "How fast the player moves forward (negative: backwards) and sideways, in m/s."),
        value("player.on_ground", "Player is on the ground", "Players", LogicFn::PlayerOnGround, {{"player", "Player", T::Player}},
              {{"on_ground", "On the ground", T::Bool}}, "Whether the player stands on something (not jumping or falling)."),
        action("player.hurt", "Hurt player", "Players", LogicFn::HurtPlayer,
               {{"player", "Player", T::Player}, {"damage", "Damage", T::Number, 10}}, {},
               "Takes health from the player (armor does not count); at 0 they are defeated."),
        action("player.hurt_by", "Hurt player by", "Players", LogicFn::HurtPlayerBy,
               {{"player", "Player", T::Player}, {"damage", "Damage", T::Number, 10}, {"by", "By##player", T::Player}}, {},
               "Takes health from the player like \"Hurt player\", caused by another player (a shot): the one hit sees "
               "on the edges of the screen where it came from, and \"Player was defeated\" names who did it."),
        action("player.defeat", "Defeat player", "Players", LogicFn::DefeatPlayer,
               {{"player", "Player", T::Player}, {"burst", "Falls apart", T::Bool}}, {},
               "The player loses all health at once and is defeated (then \"Player was defeated\" runs). Falls apart: on "
               "a map in 2D the figure bursts into pieces and blood instead of showing its state \"defeat\" - all "
               "players see it, until it comes back."),
        action("player.back_after", "Bring the player back after", "Players", LogicFn::PlayerBackAfter,
               {{"player", "Player", T::Player}, {"seconds", "Seconds", T::Number, 3}}, {},
               "A defeated player comes back by itself after these seconds - where it starts: the camp of its side, its "
               "own place or the start - instead of after the usual 10 s. Nothing for a player who is not defeated. "
               "Hang it at \"Player was defeated\"; \"Own defeat\" of a screen rune counts the seconds."),
        value("player.in_volume", "Player is in the volume", "Players", LogicFn::PlayerInVolume,
              {{"player", "Player", T::Player}, {"volume", "Volume##box", T::Text}}, {{"result", "Result", T::Bool}},
              "Whether the player stands in a volume of the map with this name right now (e.g. asked by a timer)."),

        // ------------------------------------------------------------------------------------------- Templates
        table("template.property", "Property of the template", TableRead::Number,
              {{"template", "Template", T::Template}, {"property", "Property", T::Text, 0, "health"}}, {{"value", "Value", T::Number}},
              "A number a template of the project says, e.g. health of an enemy or damage of a weapon (yes = 1, a choice "
              "= its place from 0, a color = its number). The template may come from another node. 0 if it has no such "
              "property."),
        table("template.text", "Text of the template", TableRead::Text,
              {{"template", "Template", T::Template}, {"property", "Property", T::Text}}, {{"text", "Text", T::Text}},
              "A text a template says: its property of the kind text or image, or its name if no property is chosen. "
              "Connect it where a text or the file of an image is asked for."),
        table("template.link", "Template a template names", TableRead::Link,
              {{"template", "Template", T::Template}, {"property", "Property", T::Text}}, {{"other", "Template", T::Template}},
              "The other template a property of the kind template names: the weapon of a vehicle, the enemy of a wave. "
              "No template if none is chosen there."),
        table("template.number", "Template by its place", TableRead::Nth,
              {{"type", "Type", T::Text}, {"place", "Place", T::Number, 1}}, {{"template", "Template", T::Template}},
              "The first, second ... template of this type (its key, e.g. weapon) in the order of the project; no "
              "template beyond the last. So a slot of the bag or a number the rules keep becomes a template."),
        table("template.count", "Number of templates", TableRead::Count, {{"type", "Type", T::Text}}, {{"count", "Count", T::Number}},
              "How many templates of this type the project has."),
        table("template.place", "Place of the template", TableRead::Place, {{"template", "Template", T::Template}},
              {{"place", "Place", T::Number}},
              "Its place among the templates of its type, from 1 (the opposite of \"Template by its place\"). Nothing = 0."),

        // ------------------------------------------------------------------------------------------- Structures
        action("structure.place", "Place structure", "Structures", LogicFn::PlaceStructure,
               {{"template", "Template", T::Template}, {"place", "Place", T::Place}, {"name", "Name", T::Text}},
               {{"placed", "Placed", T::Bool}},
               "Puts a structure - a thing with health - of this template (base type Structure) at the place. The rules "
               "know it by its name; one that already has this name moves there and keeps its health. One of a "
               "template that stands in the grid snaps into it. Placed = false if it cannot stand there: water, too "
               "steep, a tree, outside the area, something else in the way."),
        action("structure.remove", "Remove structure", "Structures", LogicFn::RemoveStructure, {{"name", "Name", T::Text}}, {},
               "It disappears at once, without the event of its destruction."),
        value("structure.health", "Health of the structure", "Structures", LogicFn::StructureHealth, {{"name", "Name", T::Text}},
              {{"health", "Health", T::Number}, {"max", "Maximum", T::Number}, {"exists", "Exists", T::Bool}},
              "Of the structure with this name. Maximum = what its template gives it."),
        action("structure.set_health", "Set health of the structure", "Structures", LogicFn::SetStructureHealth,
               {{"name", "Name", T::Text}, {"health", "Health", T::Number, 100}}, {},
               "At most what its template gives it. At 0 it is gone (without the event of its destruction)."),
        value("structure.place_of", "Place of the structure", "Structures", LogicFn::StructurePlace, {{"name", "Name", T::Text}},
              {{"place", "Place", T::Place}}, ""),
        action("player.place_structure", "Let the player place a structure", "Structures", LogicFn::PlayerPlaceStructure,
               {{"player", "Player", T::Player}, {"template", "Template", T::Template}}, {{"placed", "Placed", T::Bool}},
               "As if the player built it in the build mode: a structure of this template (one players place) in front "
               "of the figure, paid from the bag, with the limits of the template - one more than a player may have "
               "replaces their oldest (a bed moves). Placed = false if the spot does not fit or the bag is short. E.g. "
               "on an action of the character: a key that sets up the bed."),
        value("player.structure_count", "Structures of the player", "Structures", LogicFn::PlayerStructureCount,
              {{"player", "Player", T::Player}, {"template", "Template", T::Template}}, {{"count", "Count", T::Number}},
              "How many structures of this template belong to the player (templates limited per player: who placed one "
              "owns it)."),
        value("match.start_place", "Start place", "Match", LogicFn::StartPlace, {}, {{"place", "Place", T::Place}},
              "Where players start who have no other place: at first the first spawn point of the map (a map without "
              "one: its middle; a landscape from the seed: a clearing near its middle)."),
        action("match.set_start", "Set start place", "Match", LogicFn::SetStartPlace, {{"place", "Place", T::Place}}, {},
               "From now on players start around this place. On a map with spawn points they start at those."),

        // -------------------------------------------------------------------------------- Events: actions, day, night
        event("event.player_action", "Player triggers an action", LogicEvent::PlayerAction, {{"name", "Name", T::Text}},
              {{"player", "Player", T::Player}, {"name", "Name", T::Text}},
              "A player pressed the key of an action of their character (rune of the kind Character, list \"Actions\"; "
              "name empty = any). Abilities start here: heal, shoot, place something."),
        event("event.day_begins", "Day begins", LogicEvent::DayBegins, {}, {}, "The sun rises."),
        event("event.night_begins", "Night begins", LogicEvent::NightBegins, {}, {}, "The sun sets."),
        event("event.templates_changed", "Templates changed", LogicEvent::TemplatesChanged, {}, {},
              "Values of templates of the project were changed while it runs: played in the editor, or by the server API. Whatever "
              "reads a template at the moment it needs it has the new value anyway - only who keeps a copy of one (a variable, a "
              "table of a script) reads it again here."),
        event("event.projectile_landed", "Projectile lands", LogicEvent::ProjectileLanded, {{"name", "Name", T::Text}},
              {{"player", "Player", T::Player}, {"name", "Name", T::Text}, {"place", "Place", T::Place}},
              "A projectile (\"Shoot projectile\") hit something or reached the end of its range. Player = who shot it "
              "(none for an enemy)."),
        event("event.projectile_hit", "Projectile hits a player", LogicEvent::ProjectileHit, {{"name", "Name", T::Text}},
              {{"player", "Player", T::Player}, {"name", "Name", T::Text}, {"hit", "Hit", T::Player}},
              "A projectile a player shot met another player (or computer player) and ends there. It does not hurt them "
              "by itself: what happens is up to this rule (spin a vehicle out, push, hurt). Without such a rule the "
              "projectiles of players fly through other players."),
        event("event.figure_chosen", "Player chose a figure", LogicEvent::FigureChosen, {},
              {{"player", "Player", T::Player}},
              "A player confirmed the choice at the start of their character (a figure of the jump and run, the car or "
              "a kart) - also when they change it later with C. E.g. start a countdown once everyone has chosen."),
        event("event.text_submitted", "Player submitted text", LogicEvent::TextSubmitted, {{"name", "Name", T::Text}},
              {{"player", "Player", T::Player}, {"name", "Name", T::Text}, {"number", "Number", T::Number}, {"length", "Length", T::Number}},
              "A HUD text field submitted a line. Check the player, number and length before storing any letters."),
        value("match.input_letter", "Submitted letter", "Match", LogicFn::InputLetter,
              {{"index", "Index", T::Number, 1}}, {{"value", "Value", T::Number}},
              "Character code at this position in the submitted line, from 1. Zero past the end or outside the event."),
        event("event.button_pressed", "Player pressed a button", LogicEvent::ButtonPressed, {{"name", "Name", T::Text}},
              {{"player", "Player", T::Player}, {"name", "Name", T::Text}, {"number", "Number", T::Number}},
              "A player clicked a button the screen rune draws (node \"Draw button\"; name empty = any). The number is "
              "the one of the button, e.g. the field of a board. Check here whether the player may do it."),

        // ------------------------------------------------------------------------------------ Events: behavior of enemies
        event("event.enemy_spawned", "Enemy appears", LogicEvent::EnemySpawned, {{"template", "Template", T::Template}},
              {{"enemy", "Enemy", T::Enemy}, {"template", "Template", T::Template}, {"guard", "Guard", T::Bool}},
              "An enemy is new in the match (wave, guard of the map or \"Spawn enemy\"). Give it its first order here. "
              "Guard = the map placed it at its spot."),
        event("event.enemy_sees", "Enemy notices a player", LogicEvent::EnemySeesPlayer, {{"template", "Template", T::Template}},
              {{"enemy", "Enemy", T::Enemy}, {"player", "Player", T::Player}, {"template", "Template", T::Template}},
              "A player came within the attention of the enemy (property of its template) while it noticed nobody."),
        event("event.enemy_loses", "Enemy loses the players", LogicEvent::EnemyLosesPlayer, {{"template", "Template", T::Template}},
              {{"enemy", "Enemy", T::Enemy}, {"template", "Template", T::Template}},
              "No player is within the attention of the enemy any more."),
        event("event.enemy_hit", "Enemy is hit", LogicEvent::EnemyHit, {{"template", "Template", T::Template}},
              {{"enemy", "Enemy", T::Enemy}, {"player", "Player", T::Player}, {"template", "Template", T::Template},
               {"health", "Health", T::Number}},
              "An enemy lost health and lives on; health = what it has left (e.g. flee below 20)."),
        event("event.enemy_thinks", "Enemy thinks", LogicEvent::EnemyThinks, {{"template", "Template", T::Template}},
              {{"enemy", "Enemy", T::Enemy}, {"template", "Template", T::Template}},
              "Twice per second for every living enemy: decide here what it does next (an order). Choose a template, "
              "otherwise it runs for all enemies."),
        event("event.enemy_arrived", "Enemy arrives", LogicEvent::EnemyArrived, {{"template", "Template", T::Template}},
              {{"enemy", "Enemy", T::Enemy}, {"template", "Template", T::Template}},
              "The enemy reached the place of its order \"go to a place\" or fled far enough."),

        // ------------------------------------------------------------------------------------------ Events: objects
        event("event.object_used", "Player uses an object", LogicEvent::ObjectUsed, {{"object", "Object", T::Text}},
              {{"player", "Player", T::Player}, {"object", "Object", T::Text}},
              "A player pressed E at an object of the map that can be used (inspector of the object). Object = its "
              "name; empty = any, in the rune of an object: this one."),
        event("event.object_touched", "Player touches an object", LogicEvent::ObjectTouched, {{"object", "Object", T::Text}},
              {{"player", "Player", T::Player}, {"object", "Object", T::Text}},
              "A player stepped onto or into a live object of the map (pressure plate, trap). Once per touch."),
        event("event.object_arrived", "Object arrives", LogicEvent::ObjectArrived, {{"object", "Object", T::Text}},
              {{"object", "Object", T::Text}}, "A movement or turn started by the logic is finished."),

        // ----------------------------------------------------------------------------------------------- World
        value("world.time", "Time of day", "World", LogicFn::TimeOfDay, {},
              {{"hours", "Hours", T::Number}, {"night", "Night", T::Bool}}, "0..24, e.g. 13.5 = half past one."),
        action("world.set_time", "Set time of day", "World", LogicFn::SetTimeOfDay, {{"hours", "Hours", T::Number, 12}}, {},
               "For everyone, 0..24."),
        action("world.stop_clock", "Stop the clock", "World", LogicFn::StopClock, {{"stopped", "Stopped", T::Bool, 1}}, {},
               "The time of day stands still (or runs again)."),
        action("world.set_clouds", "Set cloud cover", "World", LogicFn::SetClouds, {{"cover", "Cover", T::Number, 0.5}}, {},
               "0 = clear .. 1 = overcast; -1 = the weather changes by itself again."),
        action("world.set_wind", "Set wind", "World", LogicFn::SetWind, {{"strength", "Strength", T::Number, 0.5}}, {},
               "0 = calm .. 1 = storm; -1 = with the weather."),
        action("world.set_rain", "Set rain", "World", LogicFn::SetRain, {{"amount", "Amount", T::Number, 0.6}}, {},
               "0 = dry .. 1 = downpour, the same for all players (with the sound of it); -1 = with the weather "
               "(stormy weather rains under dense clouds). Set the clouds dense with it."),
        action("world.set_mist", "Set mist", "World", LogicFn::SetMist, {{"amount", "Amount", T::Number, 0.5}}, {},
               "Mist over the land: 0 = clear .. 1 = one sees about a hundred metres (0.4: a few hundred). -1 = only "
               "the ground fog of the morning again."),
        action("sound.play", "Play sound", "World", LogicFn::PlaySound,
               {{"player", "Player", T::Player}, {"sound", "Sound", T::Text, 0, "hit"}, {"loudness", "Loudness", T::Number, 1}}, {},
               "Only this player hears it. Sound = its file name without the ending: a WAV file of the folder "
               "\"sounds\" of the project (it comes first), or one of the game, e.g. hit, death, jump, landing, swing, "
               "axe_wood, tree_impact, owl, bird, frog, ui_click."),
        action("sound.play_at", "Play sound at a place", "World", LogicFn::PlaySoundAt,
               {{"place", "Place", T::Place}, {"sound", "Sound", T::Text, 0, "hit"}, {"loudness", "Loudness", T::Number, 1}}, {},
               "Everyone hears it from this place (quieter with the distance)."),
        value("match.time", "Running time", "Match", LogicFn::MatchTime, {}, {{"seconds", "Seconds", T::Number}},
              "Seconds the server has been running. Remember it in a value and compare later: that is a cooldown."),

        // ------------------------------------------------------------------------------- Players: values, abilities
        value("player.value", "Value of the player", "Players", LogicFn::PlayerValue,
              {{"player", "Player", T::Player}, {"name", "Name", T::Text}}, {{"value", "Value", T::Number}},
              "A number the rules keep per player under this name (0 until set): a resource, a score, the time of a "
              "cooldown. A screen rune shows it with \"Value of the match\"."),
        action("player.set_value", "Set value of the player", "Players", LogicFn::SetPlayerValue,
               {{"player", "Player", T::Player}, {"name", "Name", T::Text}, {"value", "Value", T::Number}}, {}, ""),
        value("player.number", "Number of the player", "Players", LogicFn::PlayerNumber, {{"player", "Player", T::Player}},
              {{"number", "Number", T::Number}},
              "Its place on the server, from 0 - the same number \"Player in the list\" of a screen rune gives. So a "
              "list of the rules can keep something per player (entry number + 1) that every screen reads, e.g. the "
              "frags and deaths of all players for a table of the scores."),
        action("player.set_team", "Set team of the player", "Players", LogicFn::SetTeam,
               {{"player", "Player", T::Player}, {"team", "Team", T::Number, -1}}, {},
               "Who fights whom: players of different teams may hurt each other with a blow, and computer players go for "
               "those of other teams. Team 0 = its faction again (the standard: without factions all belong together, "
               "the computer opponents against them), 1, 2, ... = teams of the rules, -1 = a team of its own: against "
               "everyone (free for all - hang it at \"Player joined\")."),
        action("player.change_value", "Change value of the player", "Players", LogicFn::ChangePlayerValue,
               {{"player", "Player", T::Player}, {"name", "Name", T::Text}, {"amount", "Amount", T::Number, 1}},
               {{"value", "Value", T::Number}}, "Adds the amount (negative: subtracts). Value = what it is afterwards."),
        value("player.position", "Position of the player", "Players", LogicFn::PlayerPosition, {{"player", "Player", T::Player}},
              {{"feet", "Feet", T::Vector}, {"eyes", "Eyes", T::Vector}}, ""),
        value("player.view", "View of the player", "Players", LogicFn::PlayerView, {{"player", "Player", T::Player}},
              {{"yaw", "Yaw", T::Number}, {"pitch", "Pitch", T::Number}},
              "Where the player looks, in degrees: yaw 0 = north, 90 = east; pitch up positive."),
        action("player.teleport", "Move player to a point", "Players", LogicFn::TeleportPlayer,
               {{"player", "Player", T::Player}, {"position", "Position", T::Vector}}, {},
               "Puts the feet of the player at this point at once (a portal)."),
        action("player.push", "Push player", "Players", LogicFn::PushPlayer,
               {{"player", "Player", T::Player}, {"forward", "Forward", T::Number}, {"right", "Right", T::Number}, {"up", "Up", T::Number, 8}},
               {},
               "Adds speed in m/s along the view of the player: a jump pad (up 12), a knockback (forward -8), a dash "
               "(forward 14). The movement of the character slows it down again."),
        value("player.item_count", "Number of items", "Players", LogicFn::ItemCount,
              {{"player", "Player", T::Player}, {"item", "Item", T::Item, 0, "Gold"}}, {{"count", "Count", T::Number}},
              "How many of this item the player carries."),
        value("player.holds", "Item in the hand", "Players", LogicFn::HoldsItem,
              {{"player", "Player", T::Player}, {"item", "Item", T::Item, 0, "Gold"}}, {{"result", "Result", T::Bool}},
              "Whether the player holds this item in the hand right now (the slot of the tool) - a gun shoots only "
              "while it is held."),
        action("player.take_item", "Take item", "Players", LogicFn::TakeItem,
               {{"player", "Player", T::Player}, {"item", "Item", T::Item, 0, "Gold"}, {"count", "Count", T::Number, 1}},
               {{"taken", "Taken", T::Bool}},
               "Removes this many if the player has them (a price, a potion that is used up). Taken tells whether."),
        action("player.shoot", "Shoot projectile", "Players", LogicFn::ShootProjectile,
               {{"player", "Player", T::Player}, {"name", "Name", T::Text}, {"speed", "Speed", T::Number, 25},
                {"damage", "Damage", T::Number, 20}, {"range", "Range", T::Number, 40}, {"look", "Look", T::Number, 0}, {"spread", "Spread", T::Number, 0}},
               {},
               "A projectile flies from the eyes of the player along their view (speed in m/s up to 1000, range in m). It "
               "hurts the first enemy it meets; where it ends, \"Projectile lands\" runs with this name. From a "
               "vehicle it starts at its front and follows the ground and the roads. Look: 0 = a ball of fire that "
               "lights its surroundings, 1 = a bullet with a thin streak. Spread: up to so many degrees off the view, by "
               "chance (the server picks, every player sees the same shot)."),
        value("player.nearest", "Nearest player", "Players", LogicFn::NearestPlayer,
              {{"place", "Place", T::Place}, {"radius", "Radius", T::Number, 20}},
              {{"player", "Player", T::Player}, {"found", "Found", T::Bool}}, "The living player nearest to the place within the radius (m)."),

        // ------------------------------------------------------------------------------------- Enemies: abilities
        action("enemy.hurt", "Hurt enemy", "Enemies", LogicFn::HurtEnemy,
               {{"enemy", "Enemy", T::Enemy}, {"damage", "Damage", T::Number, 10}}, {},
               "Takes health from the enemy; at 0 it is defeated (\"Enemy was defeated\" then runs without a player)."),
        action("enemy.hurt_around", "Hurt enemies around a place", "Enemies", LogicFn::HurtEnemiesAround,
               {{"place", "Place", T::Place}, {"radius", "Radius", T::Number, 4}, {"damage", "Damage", T::Number, 20}},
               {{"count", "Count", T::Number}}, "All enemies within the radius (m) lose health: an explosion, a trap. Count = how many."),
        value("enemy.health", "Health of the enemy", "Enemies", LogicFn::EnemyHealth, {{"enemy", "Enemy", T::Enemy}},
              {{"health", "Health", T::Number}, {"share", "Share", T::Number}}, "Share: 1 = full, 0 = defeated."),
        value("enemy.nearest", "Nearest enemy", "Enemies", LogicFn::NearestEnemy,
              {{"place", "Place", T::Place}, {"radius", "Radius", T::Number, 20}},
              {{"enemy", "Enemy", T::Enemy}, {"found", "Found", T::Bool}}, "The living enemy nearest to the place within the radius (m)."),
        action("enemy.remove", "Remove enemy", "Enemies", LogicFn::RemoveEnemy, {{"enemy", "Enemy", T::Enemy}}, {},
               "It disappears at once, without reward and without the event of a defeat."),

        // ----------------------------------------------------------------------------------------------- Behavior
        action("enemy.go_to", "Order: go to a place", "Behavior", LogicFn::EnemyGoTo,
               {{"enemy", "Enemy", T::Enemy}, {"place", "Place", T::Place}}, {},
               "The enemy walks there and stays; then \"Enemy arrives\" runs. An order applies until the next one. On the "
               "way it fights whoever comes within its reach."),
        action("enemy.pursue", "Order: pursue a player", "Behavior", LogicFn::EnemyPursue,
               {{"enemy", "Enemy", T::Enemy}, {"player", "Player", T::Player}}, {},
               "The enemy follows this player and attacks them, however far they run."),
        action("enemy.flee", "Order: flee from a place", "Behavior", LogicFn::EnemyFlee,
               {{"enemy", "Enemy", T::Enemy}, {"place", "Place", T::Place}, {"distance", "Distance##length", T::Number, 25}}, {},
               "The enemy runs away from the place without fighting until it is this far away (m); then \"Enemy "
               "arrives\" runs."),
        action("enemy.attack_structure", "Order: attack a structure", "Behavior", LogicFn::EnemyAttackStructure,
               {{"enemy", "Enemy", T::Enemy}, {"name", "Name", T::Text}}, {},
               "The enemy marches to the structure with this name - around walls in the grid or through the weakest spot "
               "- and strikes it (\"Damage to structures\" of its template). Players near its way distract it. When "
               "the structure is gone, the order ends."),
        action("enemy.hold", "Order: stay", "Behavior", LogicFn::EnemyHold, {{"enemy", "Enemy", T::Enemy}}, {},
               "The enemy stands still and only strikes at who comes within its reach."),
        action("enemy.as_usual", "Order: as usual", "Behavior", LogicFn::EnemyAsUsual, {{"enemy", "Enemy", T::Enemy}}, {},
               "No order any more: it guards the spot it appeared at (a guard of the map: its spot) and attacks "
               "players who come near."),
        action("enemy.shoot", "Enemy shoots at a player", "Behavior", LogicFn::EnemyShoot,
               {{"enemy", "Enemy", T::Enemy}, {"player", "Player", T::Player}, {"name", "Name", T::Text},
                {"speed", "Speed", T::Number, 14}, {"damage", "Damage", T::Number, 8}},
               {},
               "A projectile flies from the enemy to where the player stands now (stepping aside dodges it). Where it "
               "ends, \"Projectile lands\" runs with this name."),
        action("enemy.set_speed", "Set speed of the enemy", "Behavior", LogicFn::EnemySetSpeed,
               {{"enemy", "Enemy", T::Enemy}, {"factor", "Factor", T::Number, 1}}, {},
               "Factor on the speed of its template (2 = twice as fast)."),
        action("enemy.set_strength", "Set strength of the enemy", "Behavior", LogicFn::EnemySetStrength,
               {{"enemy", "Enemy", T::Enemy}, {"health", "Health", T::Number, 1}, {"damage", "Damage", T::Number, 1}}, {},
               "Factors on the health and the damage of its template (1.5 = one and a half times); it has its full "
               "health then. E.g. in \"Enemy appears\": the guards of a map by a setting of the world."),
        action("enemy.remember", "Enemy remembers", "Behavior", LogicFn::EnemyRemember,
               {{"enemy", "Enemy", T::Enemy}, {"name", "Name", T::Text}, {"value", "Value", T::Number}}, {},
               "Keeps a number per enemy under this name (up to four names): its state, a time, a counter."),
        value("enemy.remembered", "What the enemy remembers", "Behavior", LogicFn::EnemyRemembered,
              {{"enemy", "Enemy", T::Enemy}, {"name", "Name", T::Text}}, {{"value", "Value", T::Number}}, "0 until it remembers something."),

        // ------------------------------------------------------------------------------------------------ Objects
        action("object.move", "Move object", "Objects", LogicFn::ObjectMove,
               {{"object", "Object", T::Text}, {"x", "x", T::Number}, {"y", "y", T::Number, 3}, {"z", "z", T::Number},
                {"seconds", "Seconds", T::Number, 2}},
               {},
               "Moves a live object of the map (with everything below it in the scene tree) evenly to this offset from "
               "its place in the scene (m; y = up): a door, a lift, a platform. 0 0 0 = back. Players standing on it ride "
               "along. Object = its name; empty in the rune of an object: this one."),
        action("object.turn", "Turn object", "Objects", LogicFn::ObjectTurn,
               {{"object", "Object", T::Text}, {"degrees", "Degrees", T::Number, 90}, {"seconds", "Seconds", T::Number, 1}}, {},
               "Turns it around the vertical axis to this angle, counted from how it stands in the scene."),
        action("object.show", "Show or hide object", "Objects", LogicFn::ObjectShow,
               {{"object", "Object", T::Text}, {"visible", "Visible", T::Bool, 1}}, {},
               "Hidden it is not drawn and nobody collides with it: a wall that vanishes, a bridge that appears."),
        action("object.model", "Change model of an object", "Objects", LogicFn::ObjectModel,
               {{"object", "Object", T::Text}, {"model", "Model", T::Text}}, {},
               "Shows a live object that is a model file with another model: the vehicle or weapon somebody chose. The "
               "model comes from a property of the kind model (\"Text of the template\"), so every player has it. Empty = "
               "its own again."),
        value("object.position", "State of the object", "Objects", LogicFn::ObjectPosition, {{"object", "Object", T::Text}},
              {{"position", "Position", T::Vector}, {"moving", "Moving", T::Bool}, {"visible", "Visible", T::Bool}},
              "Where it is now (m), whether a movement is running and whether it is shown."),

        value("scene.count", "Count objects of a scene", "Objects", LogicFn::SceneCount,
              {{"scene", "Scene", T::Text}, {"what", "What", T::Text}}, {{"count", "Count", T::Number}},
              "How many objects of any scene of the project are of this template or have this name. The scene is only read, "
              "nothing of it appears: a level the rules build from it. A screen rune can read the 2D scenes that templates of the project name."),
        value("scene.object", "Object of a scene", "Objects", LogicFn::SceneObject,
              {{"scene", "Scene", T::Text}, {"what", "What", T::Text}, {"place", "Place", T::Number, 1}},
              {{"found", "Found", T::Bool}, {"position", "Position", T::Vector}, {"width", "Width", T::Number},
               {"height", "Height", T::Number}, {"left", "Faces left", T::Bool}},
              "One of these objects, counted from 1 in the order of the list of the editor: its foot point and, if it has a "
              "size of its own (a marker, a volume, a shape), that size in metres."),
        value("scene.ground", "Ground of a scene", "Objects", LogicFn::SceneGround, {{"scene", "Scene", T::Text}},
              {{"found", "Found", T::Bool}, {"left", "Left", T::Number}, {"bottom", "Bottom", T::Number},
               {"width", "Width", T::Number}, {"height", "Height", T::Number}},
              "Where the ground of pixels of a scene of the project begins and how large it is, in metres."),
        value("scene.is_tried", "Scene is tried out", "Objects", LogicFn::SceneTried, {{"scene", "Scene", T::Text}},
              {{"tried", "Tried", T::Bool}},
              "Whether the match was started to try this scene: with \"Play\" in the tab of a scene a template names. The "
              "rules can then begin with it at once instead of with their menu."),

        // ---------------------------------------------------------------------------------------------- Math
        flow("math.formula", "Formula", "Math", K::Formula, {}, {},
             "One line of math in place of many nodes, e.g. a*a + b*b or a > 0 and b < c. The letters a to z are its "
             "inputs. + - * / % ^, comparisons, and, or, not, min, max, abs, floor, ceil, round, sqrt, sin, cos "
             "(degrees), clamp(x, from, to), lerp(a, b, share), if(condition, then, otherwise)."),
        math("math.add", "A + B", "Math", LogicOp::Add, {a, b}, {result}, ""),
        math("math.sub", "A - B", "Math", LogicOp::Sub, {a, b}, {result}, ""),
        math("math.mul", "A x B", "Math", LogicOp::Mul, {a, {"b", "B", T::Number, 1}}, {result}, ""),
        math("math.div", "A / B", "Math", LogicOp::Div, {a, {"b", "B", T::Number, 1}}, {result},
             "Divided by 0 gives 0."),
        math("math.pow", "A to the power of B", "Math", LogicOp::Pow, {a, {"b", "B", T::Number, 2}}, {result}, ""),
        math("math.min", "Smaller of A and B", "Math", LogicOp::Min, {a, b}, {result}, ""),
        math("math.max", "Larger of A and B", "Math", LogicOp::Max, {a, b}, {result}, ""),
        math("math.round", "Round", "Math", LogicOp::Round, {{"number", "Number", T::Number}}, {result}, "To the nearest whole number."),
        math("math.floor", "Round down", "Math", LogicOp::Floor, {{"number", "Number", T::Number}}, {result}, ""),
        math("math.ceil", "Round up", "Math", LogicOp::Ceil, {{"number", "Number", T::Number}}, {result}, ""),
        math("math.clamp", "Clamp", "Math", LogicOp::Clamp,
             {{"number", "Number", T::Number}, {"from", "From", T::Number}, {"to", "To", T::Number, 1}}, {result}, "Keeps the number between From and To."),
        value("math.random", "Random number", "Math", LogicFn::Random, {{"from", "From", T::Number}, {"to", "To", T::Number, 1}},
              {result}, "A different number between From and To every time."),
        math("math.select", "Select", "Math", LogicOp::Select,
             {{"condition", "Condition", T::Bool}, {"if_true", "If true", T::Number, 1}, {"otherwise", "Otherwise", T::Number}}, {result}, ""),
        math("math.sin", "Sine", "Math", LogicOp::Sin, {{"degrees", "Degrees", T::Number}}, {result}, "Angle in degrees."),
        math("math.cos", "Cosine", "Math", LogicOp::Cos, {{"degrees", "Degrees", T::Number}}, {result}, "Angle in degrees."),
        math("math.abs", "Amount", "Math", LogicOp::Abs, {{"number", "Number", T::Number}}, {result}, "Without the sign."),
        math("math.mod", "Remainder of A / B", "Math", LogicOp::Mod, {a, {"b", "B", T::Number, 1}}, {result},
             "E.g. a time that starts over every B seconds."),
        math("math.animation", "Frame of an animation", "Math", LogicOp::Animation,
             {{"time", "Time", T::Number}, {"frames", "Frames", T::Number, 4}, {"per_second", "Per second", T::Number, 8},
              {"loop", "Again and again", T::Bool, 1}},
             {{"frame", "Frame", T::Number}},
             "Which picture of an animation shows at this time (seconds, e.g. the time of \"Draw the screen\" minus "
             "when it started): 1, 2 ... Frames, then from 1 again - or it stays on the last one. For the frame of "
             "\"Draw image\"."),
        math("math.lerp", "Blend", "Math", LogicOp::Lerp, {a, {"b", "B", T::Number, 1}, {"share", "Share", T::Number, 0.5}}, {result},
             "Between A (share 0) and B (share 1)."),
        math("math.noise", "Noise", "Math", LogicOp::Noise, {{"x", "x", T::Number}, {"seed", "Seed", T::Number}}, {result},
             "Smooth random curve between -1 and 1: feed it the time times a pace (e.g. for shaking). Another seed "
             "gives another curve."),
        math("math.approach", "Approach", "Math", LogicOp::Approach,
             {{"current", "Current", T::Number}, {"target", "Target", T::Number}, {"rate", "Rate", T::Number, 5}, {"seconds", "Seconds", T::Number}},
             {result},
             "Moves Current a share of the way to Target: soft following or fading out. Rate = how fast (per second), "
             "Seconds = the time since the last frame."),

        // -------------------------------------------------------------------------------------------- Comparison
        math("compare.greater", "A > B", "Comparison", LogicOp::Greater, {a, b}, {truth}, ""),
        math("compare.less", "A < B", "Comparison", LogicOp::Less, {a, b}, {truth}, ""),
        math("compare.greater_equal", "A >= B", "Comparison", LogicOp::GreaterEqual, {a, b}, {truth}, ""),
        math("compare.less_equal", "A <= B", "Comparison", LogicOp::LessEqual, {a, b}, {truth}, ""),
        math("compare.equal", "A = B", "Comparison", LogicOp::Equal, {a, b}, {truth}, ""),
        math("compare.not_equal", "A not equal to B", "Comparison", LogicOp::NotEqual, {a, b}, {truth}, ""),
        math("compare.and", "And", "Comparison", LogicOp::And, {{"a", "A", T::Bool}, {"b", "B", T::Bool}}, {truth}, ""),
        math("compare.or", "Or", "Comparison", LogicOp::Or, {{"a", "A", T::Bool}, {"b", "B", T::Bool}}, {truth}, ""),
        math("compare.not", "Not", "Comparison", LogicOp::Not, {{"a", "A", T::Bool}}, {truth}, ""),

        // ------------------------------------------------------------------------------------------------- Places
        math("place.distance", "Distance", "Places", LogicOp::Distance, {{"a", "A", T::Place}, {"b", "B", T::Place}},
             {{"meters", "Meters", T::Number}}, ""),
        math("place.offset", "Offset place", "Places", LogicOp::Offset,
             {{"place", "Place", T::Place}, {"direction", "Direction", T::Number}, {"distance", "Distance##length", T::Number, 5}}, {{"place", "Place", T::Place}},
             "Direction in degrees: 0 = north, 90 = east."),
        math("place.from_xz", "Place from x and z", "Places", LogicOp::MakePlace, {{"x", "x", T::Number}, {"z", "z", T::Number}},
             {{"place", "Place", T::Place}}, "Fixed place on the map (m)."),
        math("place.x", "x of a place", "Places", LogicOp::PlaceX, {{"place", "Place", T::Place}}, {{"x", "x", T::Number}}, ""),
        math("place.z", "z of a place", "Places", LogicOp::PlaceZ, {{"place", "Place", T::Place}}, {{"z", "z", T::Number}}, ""),

        // ------------------------------------------------------------------------------------------------ Vectors
        math("vector.make", "Vector from x, y, z", "Vectors", LogicOp::MakeVector,
             {{"x", "x", T::Number}, {"y", "y", T::Number}, {"z", "z", T::Number}}, {{"vector", "Vector", T::Vector}},
             "A point or a direction in space (m; y = up)."),
        math("vector.x", "x of a vector", "Vectors", LogicOp::VectorX, {{"vector", "Vector", T::Vector}}, {{"x", "x", T::Number}}, ""),
        math("vector.y", "y of a vector", "Vectors", LogicOp::VectorY, {{"vector", "Vector", T::Vector}}, {{"y", "y", T::Number}}, ""),
        math("vector.z", "z of a vector", "Vectors", LogicOp::VectorZ, {{"vector", "Vector", T::Vector}}, {{"z", "z", T::Number}}, ""),
        math("vector.add", "Vector A + B", "Vectors", LogicOp::VectorAdd, {{"a", "A", T::Vector}, {"b", "B", T::Vector}},
             {{"vector", "Vector", T::Vector}}, ""),
        math("vector.sub", "Vector A - B", "Vectors", LogicOp::VectorSub, {{"a", "A", T::Vector}, {"b", "B", T::Vector}},
             {{"vector", "Vector", T::Vector}}, "The way from B to A."),
        math("vector.scale", "Vector x number", "Vectors", LogicOp::VectorScale,
             {{"vector", "Vector", T::Vector}, {"factor", "Factor", T::Number, 1}}, {{"vector", "Vector", T::Vector}}, ""),
        math("vector.length", "Length of a vector", "Vectors", LogicOp::VectorLength, {{"vector", "Vector", T::Vector}},
             {{"meters", "Meters", T::Number}}, ""),
        math("vector.lerp", "Blend vectors", "Vectors", LogicOp::VectorLerp,
             {{"a", "A", T::Vector}, {"b", "B", T::Vector}, {"share", "Share", T::Number, 0.5}}, {{"vector", "Vector", T::Vector}},
             "Between A (share 0) and B (share 1)."),
        math("vector.offset", "Move along the axes", "Vectors", LogicOp::VectorOffset,
             {{"point", "Point", T::Vector}, {"yaw", "Yaw", T::Number}, {"pitch", "Pitch", T::Number},
              {"forward", "Forward", T::Number}, {"right", "Right", T::Number}, {"up", "Up", T::Number}},
             {{"point", "Point", T::Vector}},
             "Moves the point along the axes of a view direction (yaw and pitch in degrees): e.g. 5 m back and 2 m up "
             "from the eyes of the figure. Yaw 0 and pitch 0 = the axes of the world (forward = north)."),
        math("vector.direction", "Direction from angles", "Vectors", LogicOp::Direction,
             {{"yaw", "Yaw", T::Number}, {"pitch", "Pitch", T::Number}}, {{"vector", "Vector", T::Vector}},
             "Vector of length 1. Yaw: 0 = north, 90 = east; pitch: up positive."),
        math("vector.angles", "Angles to a point", "Vectors", LogicOp::Angles, {{"from", "From", T::Vector}, {"to", "To", T::Vector}},
             {{"yaw", "Yaw", T::Number}, {"pitch", "Pitch", T::Number}, {"meters", "Meters", T::Number}},
             "The direction in which To lies seen from From - a camera at From with these angles looks at To."),

        // ------------------------------------------------------------------------------------------------- Camera
        event("camera.frame", "Every frame", LogicEvent::CameraFrame, {},
              {{"seconds", "Seconds", T::Number}, {"time", "Time", T::Number}},
              "Runs before every picture. Seconds = time since the last frame, Time = seconds since the start. Compute "
              "the camera here and end with \"Set camera\"."),
        event("camera.signal", "Signal arrives", LogicEvent::CameraSignal, {{"name", "Name", T::Text}},
              {{"name", "Name", T::Text}, {"number", "Number", T::Number}},
              "The rules of the match sent this player a signal (node \"Signal to the camera\"; name empty = any). "
              "Remember it in a variable, e.g. the strength of a shake."),
        value("camera.view", "Camera of the view", "Camera", LogicFn::CameraOfView, {},
              {{"position", "Position", T::Vector}, {"yaw", "Yaw", T::Number}, {"pitch", "Pitch", T::Number}, {"fov", "View angle", T::Number}},
              "The camera the view of this rune gives (first person, third person, from the side): change it a bit "
              "instead of computing everything yourself."),
        value("camera.figure_position", "Position of the figure", "Camera", LogicFn::FigurePosition, {},
              {{"feet", "Feet", T::Vector}, {"eyes", "Eyes", T::Vector}}, "Where the own figure stands (m)."),
        value("camera.figure_view", "View of the figure", "Camera", LogicFn::FigureView, {},
              {{"yaw", "Yaw", T::Number}, {"pitch", "Pitch", T::Number}},
              "Where the player looks (mouse), in degrees: yaw 0 = north, 90 = east; pitch up positive."),
        value("camera.figure_motion", "Movement of the figure", "Camera", LogicFn::FigureMotion, {},
              {{"velocity", "Velocity", T::Vector}, {"speed", "Speed", T::Number}, {"on_ground", "On the ground", T::Bool}},
              "Velocity in m/s (speed: on the ground plane)."),
        value("camera.figure_health", "Health of the figure", "Camera", LogicFn::FigureHealth, {},
              {{"health", "Health", T::Number}, {"share", "Share", T::Number}}, "Share: 1 = full, 0 = defeated."),
        value("camera.figure_power", "Figure has the power", "Camera", LogicFn::OwnPower, {{"power", "Power", T::Number, 2}},
              {{"result", "Result", T::Bool}},
              "Whether the own figure has this power right now (numbers as in \"Give power\": 2 = boost - e.g. a wider "
              "view angle while it lasts)."),
        value("camera.action_held", "Action is held", "Camera", LogicFn::OwnActionHeld, {{"name", "Name", T::Text}},
              {{"result", "Result", T::Bool}},
              "Whether the player holds the key of this action of their character right now (zoom while aiming, look "
              "back). The player chooses the key in the options of the game."),
        action("camera.set", "Set camera", "Camera", LogicFn::SetCameraPose,
               {{"position", "Position", T::Vector}, {"yaw", "Yaw", T::Number}, {"pitch", "Pitch", T::Number},
                {"roll", "Roll", T::Number}, {"fov", "View angle", T::Number}}, {},
               "The picture of this frame is seen from here. Angles in degrees; roll tilts the picture sideways; view "
               "angle 0 = unchanged."),

        // ---------------------------------------------------------------------------------------------- Character
        event("character.step", "Every step", LogicEvent::CharacterStep, {}, {{"seconds", "Seconds", T::Number}},
              "Runs for every simulation step of a player with this character (60 per second), on the server and in the "
              "prediction of the client. Keep it small. The variables of this rune belong to each player (at most four "
              "numbers)."),
        event("character.action", "Action pressed", LogicEvent::CharacterAction, {{"name", "Name", T::Text}},
              {{"name", "Name", T::Text}},
              "The key of an action of this character was pressed in this step (list \"Actions\" in the inspector; "
              "name empty = any)."),
        value("character.input", "Input", "Character", LogicFn::CharInput, {},
              {{"forward", "Forward", T::Number}, {"right", "Right", T::Number}, {"jump", "Jump##key", T::Bool}, {"sprint", "Sprint##key", T::Bool}},
              "The keys of the player in this step: forward and right from -1 to 1."),
        value("character.action_held", "Action is held", "Character", LogicFn::CharActionHeld, {{"name", "Name", T::Text}},
              {{"result", "Result", T::Bool}}, "Whether the key of this action is down right now."),
        value("character.motion", "Movement", "Character", LogicFn::CharMotion, {},
              {{"forward", "Forward", T::Number}, {"right", "Right", T::Number}, {"up", "Up", T::Number}, {"speed", "Speed", T::Number},
               {"on_ground", "On the ground", T::Bool}, {"air", "Seconds in the air", T::Number}},
              "Speed in m/s along the view of the figure, and how long it has been off the ground."),
        value("character.view", "View", "Character", LogicFn::CharView, {},
              {{"yaw", "Yaw", T::Number}, {"pitch", "Pitch", T::Number}}, "In degrees: yaw 0 = north, 90 = east; pitch up positive."),
        value("character.stamina", "Stamina", "Character", LogicFn::CharStamina, {}, {{"points", "Points", T::Number}}, "From 0 to the stamina of the character."),
        action("character.set_speed", "Speed in this step", "Character", LogicFn::CharSetSpeed, {{"factor", "Factor", T::Number, 1.5}}, {},
               "Factor on the walking speed for this step (set it every step while it should apply: a sprint, a slow field)."),
        action("character.set_jump", "Jump height in this step", "Character", LogicFn::CharSetJump, {{"factor", "Factor", T::Number, 1.5}}, {},
               "Factor on the height of a jump that starts in this step."),
        action("character.set_gravity", "Gravity in this step", "Character", LogicFn::CharSetGravity, {{"factor", "Factor", T::Number, 0.3}}, {},
               "Factor on the gravity for this step (gliding: 0.3 while falling)."),
        action("character.jump", "Jump now", "Character", LogicFn::CharJump, {{"factor", "Factor", T::Number, 1}}, {},
               "The figure takes off in this step, also in the air (double jump). Factor on the height."),
        action("character.push", "Push", "Character", LogicFn::CharPush,
               {{"forward", "Forward", T::Number, 12}, {"right", "Right", T::Number}, {"up", "Up", T::Number}}, {},
               "Adds speed in m/s along the view (a dash: forward 12). The movement slows it down again."),
        action("character.use_stamina", "Use stamina", "Character", LogicFn::CharUseStamina, {{"points", "Points", T::Number, 10}},
               {{"enough", "Enough", T::Bool}}, "Takes this many points if the figure has them; Enough tells whether."),

        // ---------------------------------------------------------------------------------------------------- HUD
        event("screen.frame", "Draw the screen", LogicEvent::ScreenFrame, {},
              {{"seconds", "Seconds", T::Number}, {"time", "Time", T::Number}},
              "Runs for every picture. Draw here what the player should see: texts, bars, boxes."),
        event("screen.signal", "Signal arrives", LogicEvent::CameraSignal, {{"name", "Name", T::Text}},
              {{"name", "Name", T::Text}, {"number", "Number", T::Number}},
              "The rules of the match sent this player a signal (node \"Signal to the camera\"; name empty = any). "
              "Remember it in a variable, e.g. the strength of a shake."),
        event("screen.templates_changed", "Templates changed", LogicEvent::TemplatesChanged, {}, {},
              "Values of templates of the project were changed while it runs: played in the editor, or by the server API. Whatever "
              "reads a template at the moment it needs it has the new value anyway - only who keeps a copy of one (a variable, a "
              "table of a script) reads it again here."),
        value("screen.health", "Own health", "Screen", LogicFn::ScreenHealth, {},
              {{"health", "Health", T::Number}, {"max", "Maximum", T::Number}, {"share", "Share", T::Number}}, "Share: 1 = full, 0 = defeated."),
        value("screen.stamina", "Own stamina", "Screen", LogicFn::ScreenStamina, {}, {{"share", "Share", T::Number}}, "1 = full."),
        value("screen.value", "Value of the match", "Screen", LogicFn::ScreenValue, {{"name", "Name", T::Text}}, {{"value", "Value", T::Number}},
              "A value of the own player (\"Set value of the player\") or a variable of the rules that is shown \"for a "
              "screen rune\", by its name."),
        value("screen.match", "State of the match", "Screen", LogicFn::ScreenMatch, {},
              {{"seconds", "Seconds left", T::Number}, {"enemies", "Enemies", T::Number}, {"won", "Won", T::Bool},
               {"lost", "Lost", T::Bool}},
              "Time left of the phase (-1 = no limit), enemies left, and whether the match is won or lost (its rules "
              "changed to a phase of that kind)."),
        value("screen.motion", "Own movement", "Screen", LogicFn::OwnMotion, {},
              {{"speed", "Speed", T::Number}, {"forward", "Forward", T::Number}, {"on_ground", "On the ground", T::Bool}},
              "How fast the own figure moves in m/s (forward: negative when it rolls backwards) - e.g. a speedometer."),
        value("screen.power", "Own power", "Screen", LogicFn::OwnPower, {{"power", "Power", T::Number, 2}},
              {{"result", "Result", T::Bool}},
              "Whether the own figure has this power right now (numbers as in \"Give power\")."),
        value("screen.item_count", "Own items", "Screen", LogicFn::ScreenItemCount, {{"item", "Item", T::Item, 0, "Gold"}},
              {{"count", "Count", T::Number}}, "How many of this item the own player carries."),
        value("screen.holds", "Own item in the hand", "Screen", LogicFn::ScreenHoldsItem,
              {{"item", "Item", T::Item, 0, "Gold"}}, {{"result", "Result", T::Bool}},
              "Whether the own player holds this item in the hand (the slot of the tool) - e.g. the ammunition shown "
              "only with the gun."),
        value("screen.action_held", "Action is held", "Screen", LogicFn::OwnActionHeld, {{"name", "Name", T::Text}},
              {{"result", "Result", T::Bool}},
              "Whether the player holds the key of this action of their character right now (a map or a list that "
              "shows while the key is down). The player chooses the key in the options of the game."),
        value("screen.action_key", "Button of an action", "Screen", LogicFn::ScreenActionKey, {{"name", "Name", T::Text}},
              {{"kind", "Kind", T::Number}, {"button", "Button", T::Number}},
              "What the player presses for this action of their character (or command of the game), to draw a picture of "
              "it beside what it does. Kind: 0 = nothing, 1 = a key, 2 = the mouse, 3 = a gamepad with the letters A B X Y, "
              "4 = one of the PlayStation, 5 = one of Nintendo (B is the lower button), 6 = another one, whose buttons are best drawn "
              "by their place; of a gamepad only while the player uses it. Button of a gamepad: 1 lower (A, "
              "cross), 2 right, 3 left, 4 upper, 5 and 6 shoulders, 7 and 8 triggers, 9 and 10 small ones (View, Menu), 11 and "
              "12 sticks pressed, 13 to 16 directional pad up, down, left, right, 17 to 20 left stick pushed up, down, "
              "left, right, 21 to 24 the right one. Button of the mouse: 1 left, 2 right, 3 middle, 4 and 5 the side ones. In a "
              "text \"{key NAME}\" draws that picture by itself."),
        value("screen.size", "Size of the screen", "Screen", LogicFn::ScreenSize, {},
              {{"width", "Width", T::Number}, {"height", "Height", T::Number}},
              "In the units of the interface (the height is 720 at the size 100 %)."),
        layout("screen.area", "Area##screen", LogicFn::ScreenArea,
               {{"x", "x", T::Number}, {"y", "y", T::Number}, {"width", "Width", T::Number}, {"height", "Height", T::Number},
                {"anchor", "Anchor", T::Number, 5}, {"scale", "Scale##area", T::Number, 1}, {"fit", "Shrink to fit", T::Bool},
                {"padding", "Padding", T::Number}, {"color", "Color", T::Text, 0, "101418"}, {"opacity", "Opacity", T::Number},
                {"radius", "Corner radius", T::Number}, {"border", "Border", T::Number},
                {"border_color", "Border color", T::Text, 0, "5a4632"}},
               {{"width", "Width", T::Number}, {"height", "Height", T::Number}},
               "Everything drawn by the flow \"Inside\" (also by the custom events it triggers) counts its place from this "
               "area instead of the screen: anchor 7 is its top left corner, 5 its middle. Width or height 0: as large as "
               "the area around it. Scale: the area and all in it so much larger; \"Shrink to fit\" makes it smaller where "
               "the room is not enough. Padding stays free on all sides. With an opacity above 0 it has a ground, as a "
               "card. Gives the size of the inside."),
        layout("screen.strip", "Strip", LogicFn::ScreenStrip,
               {{"side", "Side", T::Number, 8}, {"size", "Size", T::Number, 40}, {"gap", "Gap", T::Number}},
               {{"width", "Width", T::Number}, {"height", "Height", T::Number}},
               "Cuts a strip off the area being drawn in: at the top (side 8, as on the number pad), at the bottom (2), "
               "left (4) or right (6). The flow \"Inside\" draws in the strip, everything after \"Done\" in the same "
               "area has the rest: a head, a foot, a column at the side. Gap: free between them. Size 0: all that is left."),
        layout("screen.grid", "Grid", LogicFn::ScreenGrid,
               {{"x", "x", T::Number}, {"y", "y", T::Number}, {"width", "Width", T::Number}, {"height", "Height", T::Number},
                {"anchor", "Anchor", T::Number, 5}, {"count", "Count", T::Number, 3}, {"columns", "Columns", T::Number, 1},
                {"cell_width", "Cell width", T::Number}, {"cell_height", "Cell height", T::Number}, {"gap", "Gap", T::Number, 8},
                {"row_gap", "Gap between rows", T::Number, -1}, {"align", "Alignment", T::Number, 7},
                {"scroll", "Scrolls", T::Bool}, {"show", "Shown cell", T::Number}},
               {{"number", "Number", T::Number}, {"width", "Width", T::Number}, {"height", "Height", T::Number}},
               "The flow \"Inside\" runs once per cell with its number (from 1) and draws in that cell. One column is a "
               "list, 0 columns as many as fit side by side. Cell width or height 0: they share the area. Alignment (as on "
               "the number pad): where cells stand that do not fill it, each row by itself. Gap between rows -1: as the "
               "gap. Scrolls: a list longer than the area moves with the wheel, a bar at its right edge and the keys; only "
               "the cells in sight run, so do not count in them. Shown cell: whenever this changes the list goes there."),
        value("screen.area_size", "Size of the area", "Screen", LogicFn::ScreenAreaSize, {},
              {{"width", "Width", T::Number}, {"height", "Height", T::Number}},
              "Of the area, strip or cell being drawn in, in its units; outside of any that of the screen."),
        value("screen.ground_loading", "Ground is loading", "Screen", LogicFn::ScreenGroundLoading, {},
              {{"loading", "Loading", T::Bool}, {"share", "Share loaded", T::Number}},
              "True while the ground of pixels of the map is still on its way from the server, or another one takes the place "
              "of most of it and its rock and plants are being built (\"Show the ground in depth\") - for a bar on a page that waits. A crater "
              "or a building does not count. Share: from 0 to 1, it never goes back; 1 when nothing is loading. On the "
              "loading screen it goes on after the content of the server is there."),
        value("screen.ground_probe", "Probe pixel ground", "Screen", LogicFn::GroundProbe,
              {{"x", "x", T::Number}, {"y", "y", T::Number}, {"radius", "Radius", T::Number, 0.1},
               {"depth", "Depth", T::Number, 64}},
              {{"solid", "Solid", T::Bool}, {"found", "Found", T::Bool}, {"height", "Height", T::Number},
               {"frame", "Frame", T::Number}},
              "Solid if the square around x,y touches solid ground on the current 2D map (radius 0 to 2 m). "
              "Found and Height give the highest solid pixel at or below y across that width, down to Depth (0 to 256 m). "
              "Frame is the brush frame there, or zero for bare ground."),
        value("screen.back_probe", "Is there a wall behind", "Screen", LogicFn::BackProbe, {{"x", "x", T::Number}, {"y", "y", T::Number}},
              {{"solid", "Solid", T::Bool}}, "Whether the wall behind the ground of pixels stands at this point (not in a window or a hole)."),
        value("screen.ground_size", "Size of the pixel ground", "Screen", LogicFn::GroundSize, {},
              {{"left", "Left", T::Number}, {"bottom", "Bottom", T::Number}, {"width", "Width", T::Number}, {"height", "Height", T::Number}},
              "Where the ground of pixels begins in the play plane and how large this player has it at the moment (m) - for "
              "\"Draw pixel ground\", whose picture is all of it. All 0: the map has none."),
        value("screen.ground_piece", "Loose piece of the ground", "Screen", LogicFn::GroundPiece, {{"piece", "Piece", T::Number, 1}},
              {{"found", "Found", T::Bool}, {"x", "x", T::Number}, {"y", "y", T::Number}, {"left", "Left", T::Number},
               {"right", "Right", T::Number}, {"bottom", "Bottom", T::Number}, {"top", "Top", T::Number}, {"area", "Area", T::Number}},
              "Where the loose piece of the ground of pixels with this number (1 to 24) is shown now: its centre of mass, the box "
              "around it (m) and how large it is (m²). \"Draw pixel ground\" and \"Draw ground in depth\" show the pieces by themselves."),
        value("screen.ground_contact", "Contact with pixel ground", "Screen", LogicFn::GroundContact,
              {{"x", "x", T::Number}, {"y", "y", T::Number}, {"radius", "Radius", T::Number, 1}},
              {{"touching", "Touching", T::Bool}, {"direction", "Direction", T::Number}, {"depth", "Depth", T::Number}},
              "Where a circle around x,y (radius up to 2 m) lies in solid ground of the current 2D map: a round body "
              "pressed against a wall, a wheel on a slope. Direction: from its middle to that ground in degrees (0 = "
              "right, 90 = up, -90 = down). Depth: how far its rim is in the ground there (m, 0 to the radius)."),
        value("screen.gamepad", "Gamepad", "Screen", LogicFn::ScreenGamepad, {},
              {{"used", "In use", T::Bool}, {"left_x", "Left stick x", T::Number}, {"left_y", "Left stick y", T::Number},
               {"right_x", "Right stick x", T::Number}, {"right_y", "Right stick y", T::Number},
               {"left_trigger", "Left trigger", T::Number}, {"right_trigger", "Right trigger", T::Number}},
              "The sticks (-1 to 1, right and down positive, 0 while they rest) and triggers (0 to 1) of the player's "
              "gamepad, to aim or to move a pointer of your own. In use: the last thing the player touched was the "
              "gamepad and not the keyboard or the mouse. Its buttons are keys of the actions of the character "
              "(node Action is held), so the player can change them."),
        value("screen.gamepad_battery", "Battery of the gamepad", "Screen", LogicFn::ScreenGamepadBattery, {},
              {{"percent", "Percent", T::Number, -1}, {"charging", "Charging", T::Bool}},
              "How full the battery of the player's gamepad is, 0 to 100: to show it in a menu or to warn in time. -1 while "
              "it is not known - no gamepad, one on a cable without a battery, or it has not told yet. The steps are coarse: "
              "ten percent for gamepads of the PlayStation, four levels for those of the Xbox."),
        value("screen.gamepad_number", "Gamepad by number", "Screen", LogicFn::ScreenGamepadNumber, {{"number", "Number", T::Number}},
              {{"connected", "Connected", T::Bool}, {"which", "Which one", T::Number}, {"touched", "Touched", T::Bool},
               {"percent", "Percent", T::Number, -1}, {"charging", "Charging", T::Bool}},
              "One of several gamepads at this computer: the first is 1, the next 2, up to 8. It keeps its number, also when it "
              "goes and comes back. Number 0 asks for the one in use (Which one: its number, 0 = none). Touched: one of its "
              "buttons was pressed in this picture or a stick pushed, also while it does not count (Only this gamepad)."),
        value("screen.pointer_position", "Pointer position", "Screen", LogicFn::ScreenPointerPosition, {},
              {{"x", "x", T::Number}, {"y", "y", T::Number}, {"available", "Available", T::Bool},
               {"secondary", "Right button held", T::Bool}, {"primary", "Left button held", T::Bool},
               {"pressed", "Left button pressed", T::Bool}, {"released", "Left button released", T::Bool},
               {"secondary_pressed", "Right button pressed", T::Bool}, {"mouse", "Mouse in use", T::Bool}},
              "Position from the top left in interface units, as in \"Size of the screen\" - inside an area from its top "
              "left, in its units. Without a pointer on the screen both coordinates are -1 and Available is false. Mouse in use: false from "
              "the first use of a gamepad until the player really moves the mouse again - the game hides the cursor of the "
              "system meanwhile, and a pointer drawn by the screen should not show either."),
        action("screen.text", "Draw text", "Screen", LogicFn::ScreenText,
               {{"text", "Text", T::Text}, {"number", "Number", T::Number}, {"x", "x", T::Number, 16}, {"y", "y", T::Number, 16},
                {"anchor", "Anchor", T::Number, 7}, {"size", "Size", T::Number, 1}, {"color", "Color", T::Text, 0, "ffffff"},
                {"number2", "Second number", T::Number}, {"font", "Font", T::Number}, {"width", "Width", T::Number},
                {"wrap", "Wrap", T::Bool}, {"shadow", "Text shadow", T::Bool, 1}, {"opacity", "Opacity", T::Number, 1}},
               {{"height", "Height", T::Number}},
               "{} in the text is replaced by the number, a second {} by the second number; {m:ss} writes a number "
               "as minutes and seconds. Font: 0 = bold, 1 = regular, 2 = the serif of titles. {key NAME} draws the key or button the player chose for the action NAME of "
               "their character as a small picture, {button NAME} a certain one (space, esc, mouse-left, pad-a ...; of two names, "
               "{button esc pad-b}, that of what the player uses). {player}, {message} and {chat} take a number as the place in that list and write the name or "
               "line there (node \"Lines of the game\"); {field NAME} writes what was typed into the text field NAME. x and y count from the anchor into the screen, in units of the "
               "interface. Anchor like the number pad: 7 = top left, 8 = top center, 9 = top right, 5 = center, 1 = "
               "bottom left, 3 = bottom right. Width: at most so wide (units), a longer text is cut and ends with "
               "\"...\" (0 = as long as it is) - or, with Wrap, is broken into lines at spaces. Height: of what was drawn "
               "(units), to put the next thing below it."),
        value("screen.text_width", "Width of a text", "Screen", LogicFn::ScreenTextWidth,
              {{"text", "Text", T::Text}, {"number", "Number", T::Number}, {"size", "Size", T::Number, 1},
               {"font", "Font", T::Number}, {"number2", "Second number", T::Number}},
              {{"width", "Width", T::Number}},
              "How wide \"Draw text\" would write this text (units of the interface), translated and with its "
              "placeholders filled: a button or a box as wide as its words, in every language and at every size."),
        action("screen.bar", "Draw bar", "Screen", LogicFn::ScreenBar,
               {{"share", "Share", T::Number, 1}, {"x", "x", T::Number, 16}, {"y", "y", T::Number, 16}, {"width", "Width", T::Number, 160},
                {"height", "Height", T::Number, 12}, {"anchor", "Anchor", T::Number, 7}, {"color", "Color", T::Text, 0, "d04040"}},
               {}, "A bar filled to this share (0..1), on a dark ground. Anchor like the number pad (7 = top left)."),
        action("screen.box", "Draw box", "Screen", LogicFn::ScreenBox,
               {{"x", "x", T::Number, 8}, {"y", "y", T::Number, 8}, {"width", "Width", T::Number, 200}, {"height", "Height", T::Number, 60},
                {"anchor", "Anchor", T::Number, 7}, {"color", "Color", T::Text, 0, "101418"}, {"opacity", "Opacity", T::Number, 0.6},
                {"border", "Border", T::Number}, {"border_color", "Border color", T::Text, 0, "5a4632"},
                {"radius", "Corner radius", T::Number}, {"border_opacity", "Border opacity", T::Number, 1}},
               {}, "A filled rectangle with optional rounded corners. Radius and inside border width use interface units. "
               "Zero radius gives square corners. Border opacity is independent of the fill."),
        value("screen.entry", "Entry of a list of the match", "Screen", LogicFn::ScreenEntry,
              {{"name", "Name", T::Text}, {"index", "Index", T::Number, 1}}, {{"value", "Value", T::Number}},
              "An entry of a list of the rules (a variable with several entries) that is shown \"for a screen rune\", "
              "counted from 1."),
        action("screen.edit_text", "Edit text in the HUD", "Screen", LogicFn::ScreenEditText,
               {{"name", "Name", T::Text}, {"number", "Number", T::Number}, {"list", "List", T::Text},
                {"index", "Index", T::Number, 1}, {"length", "Length", T::Number, 12},
                {"x", "x", T::Number}, {"y", "y", T::Number}, {"width", "Width", T::Number, 200},
                {"height", "Height", T::Number, 42}, {"anchor", "Anchor", T::Number, 5}, {"size", "Size", T::Number, 1},
                {"radius", "Corner radius", T::Number}},
               {{"focused", "Focused", T::Bool}, {"chosen", "Chosen by keys", T::Bool}},
               "Click to edit up to 32 Latin-1 letters from a public list starting at Index. Enter or clicking away "
               "submits the change to the rules. Esc cancels. Ctrl+C, X, V and A work with the clipboard. While \"Buttons by "
               "keys\" runs the arrow keys and a gamepad choose the field like a button: confirming begins to write and ends "
               "it, going back leaves the line as it was. Draw the saved letters with {letters NAME} using "
               "the first number as the starting index and the second as the length."),
        action("screen.send_button", "Send button event", "Screen", LogicFn::ScreenSendButton,
               {{"name", "Name", T::Text}, {"number", "Number", T::Number}}, {},
               "Sends a named button event during play without drawing a button. Use it on input changes. "
               "Only the last button event in a frame is sent. The rules must validate the number and player."),
        action("screen.send_text", "Send text event", "Screen", LogicFn::ScreenSendText,
               {{"name", "Name", T::Text}, {"number", "Number", T::Number}, {"text", "Text", T::Text},
                {"number1", "Number 1", T::Number}, {"number2", "Number 2", T::Number}}, {},
               "Sends a text during play as if the player had typed it into a field of this name: the rules get the event "
               "\"Player submitted text\". Placeholders are filled in first, e.g. {save_letters NAME COUNT}. Up to 32 "
               "Latin-1 letters, one text per frame (the first). The rules must validate it."),
        action("screen.button", "Draw button", "Screen", LogicFn::ScreenButton,
               {{"name", "Name", T::Text}, {"number", "Number", T::Number}, {"text", "Text", T::Text},
                {"x", "x", T::Number}, {"y", "y", T::Number}, {"width", "Width", T::Number, 120},
                {"height", "Height", T::Number, 40}, {"anchor", "Anchor", T::Number, 5},
                {"color", "Color", T::Text, 0, "2a3038"}, {"size", "Size", T::Number, 1},
                {"hit_only", "Click area only in game", T::Bool}, {"confirm", "Accept Enter in game", T::Bool},
                {"cancel", "Accept Esc in game", T::Bool}, {"radius", "Corner radius", T::Number},
                {"primary", "Primary menu button", T::Bool}, {"steps", "Left and right are its own", T::Bool}},
               {{"hovered", "Mouse over it", T::Bool}, {"pressed", "Clicked", T::Bool},
                {"focused", "Chosen by keys", T::Bool}},
               "A box with a text that the player can click (while playing the screen rune needs \"Mouse pointer\"). With a "
               "name the rules get the event \"Player pressed a button\" with its name and number. \"Clicked\" is true in "
               "the picture of the click: what the screen itself does then (a branch behind the button), e.g. an entry of "
               "the menu - such a button needs no name. In the menu the arrow keys and Enter (a gamepad: the stick and A) "
               "choose a button too, the arrows by where the buttons lie; while playing they do with \"Buttons by keys\". "
               "\"Chosen by keys\" is true for the button they stand on (to draw it raised). {} in the text is replaced by the number. Anchor like the number pad (5 = center). "
               "Click area only leaves the drawing to the graph outside menus. Accept Enter in game makes the first "
               "such button drawn in the HUD take Enter in place of opening chat."
               " Accept Esc in game does the same for Esc before pausing. Left and right are its own: chosen while "
               "playing, only up and down lead on to another button - for a row whose value left and right change."),
        action("screen.button_keys", "Buttons by keys", "Screen", LogicFn::ScreenButtonKeys, {}, {},
               "While this node runs in every picture, the arrow keys, Tab and Enter (a gamepad: the stick and A) choose "
               "the buttons of \"Draw button\" while playing as in a menu - for a page of the screen on which nothing is "
               "played, e.g. a lobby. With a gamepad the default button is chosen at once. The choice begins anew after a "
               "picture without this node: leave it out once when another page appears. The keys still reach the actions "
               "of the character. The mouse takes over when it moves."),
        action("screen.sound", "HUD sound", "Screen", LogicFn::ScreenSound,
               {{"sound", "Sound", T::Text}, {"loudness", "Loudness", T::Number, 1}, {"speed", "Speed", T::Number, 1},
                {"side", "Side", T::Number}}, {},
               "Play a local sound once in the game HUD. Use a project WAV name without .wav. Trigger on an event. "
               "Up to eight sounds play per frame. Speed 0.5..2 plays it slower or faster (and lower or higher), Side -1 is left, 1 right."),
        action("screen.vibrate", "Vibrate", "Screen", LogicFn::ScreenVibrate,
               {{"strong", "Strong", T::Number, 0.5}, {"weak", "Weak", T::Number, 0.5}, {"seconds", "Seconds", T::Number, 0.2}}, {},
               "Let the gamepad of the player vibrate, once: a hit, a landing, an engine. Strong is the heavy motor (a deep "
               "rumble), Weak the light one (a fine buzz), 0 to 1 each; up to 5 seconds. Effects at the same time do "
               "not add up, the strongest is felt. Nothing happens for a player at the keyboard or with the vibration "
               "switched off in the options."),
        action("screen.use_gamepad", "Only this gamepad", "Screen", LogicFn::ScreenUseGamepad, {{"number", "Number", T::Number, 1}}, {},
               "Several people play in turns at this computer, each with a gamepad: only the one with this number counts while the node "
               "runs in every picture, and it is taken to be in use. While it is not connected all of them count. Keyboard and mouse "
               "always do, and Start opens the menu from every gamepad. Nothing of it reaches the server: who may act there is a rule."),
        action("screen.ignore_gamepad", "Ignore a gamepad", "Screen", LogicFn::ScreenIgnoreGamepad, {{"number", "Number", T::Number, 2}}, {},
               "This gamepad does nothing while the node runs in every picture, the others count: it belongs to somebody who waits for "
               "their turn."),
        action("screen.gamepad_light", "Light of a gamepad", "Screen", LogicFn::ScreenGamepadLight,
               {{"number", "Number", T::Number, 1}, {"color", "Color", T::Text, 0, "ffffff"}}, {},
               "The lamp of this gamepad gets a color, e.g. that of the team (gamepads of the PlayStation have one). It keeps the color "
               "until it is told another one."),
        action("screen.loop", "Sound in the background", "Screen", LogicFn::ScreenLoop,
               {{"sound", "Sound", T::Text}, {"loudness", "Loudness", T::Number, 1}, {"speed", "Speed", T::Number, 1}}, {},
               "Loop a WAV of the project (its name without .wav) beside the music: wind, surf, a fire. Run it in every frame as long as "
               "it is to be heard; up to eight different ones sound at once. It swells and fades within about a second, also when its "
               "loudness jumps."),
        action("screen.speech", "Speech", "Screen", LogicFn::ScreenSpeech,
               {{"sound", "Sound", T::Text}, {"loudness", "Loudness", T::Number, 1}, {"speed", "Speed", T::Number, 1}},
               {{"playing", "Playing", T::Bool}, {"level", "Level##voice", T::Number}, {"seconds", "Seconds", T::Number}},
               "Say a WAV of the project once (its name without .wav), in the language of the player if there is a NAME.de.wav. Run it in every "
               "frame as long as it may be heard: it begins when it is first asked for, ends by itself, and breaks off "
               "when it is not asked for any more or another one is. Only one speaks at a time, the last choice wins. Level (0 to 1) is how loud the "
               "voice is at this moment, for a mouth that moves with it. Seconds is the length, 0 without such a "
               "file and in the first frame."),
        action("screen.music", "Background music", "Screen", LogicFn::ScreenMusic,
               {{"sound", "Sound", T::Text}, {"loudness", "Loudness", T::Number, 1}, {"speed", "Speed", T::Number, 1}}, {},
               "Loop a WAV from the project's sounds folder. Use the name without .wav. Run every frame to keep "
               "playing. The last choice wins. Loudness 0..1 changes the level without restarting the track. Speed 0.5..2 "
               "plays it slower or faster (and lower or higher), it glides there within a second."),
        action("screen.water", "Draw water plane", "Screen", LogicFn::ScreenWater,
               {{"horizon", "Horizon", T::Number}, {"waterline", "Waterline", T::Number, 200},
                {"camera_x", "Camera x", T::Number}, {"ppm", "Pixels per metre", T::Number, 16},
                {"time", "Time", T::Number}, {"light_x", "Light x", T::Number}, {"light_y", "Light y", T::Number, -180},
                {"daylight", "Daylight", T::Number, 1}, {"color", "Color", T::Text, 0, "246680"},
                {"front", "Foreground", T::Bool}, {"haze_tint", "Haze tint", T::Text, 0, "ffffff"},
                {"wave_drift", "Wave drift", T::Number}, {"wind", "Wind", T::Number},
                {"shimmer", "Shimmer", T::Number}, {"mist", "Mist", T::Number},
                {"air_color", "Color of the air", T::Text}, {"sky_color", "Color of the sky", T::Text},
                {"light_size", "Size of the light", T::Number, 90}, {"surf", "Foam at the shore", T::Number, 1},
                {"cave_glow", "Glow in caves", T::Number}, {"cave_color", "Color of that glow", T::Text, 0, "35cfc4"},
                {"veil", "Veil", T::Number}, {"veil_color", "Color of the veil", T::Text, 0, "ffffff"}, {"view", "Length of the view", T::Number}}, {},
               "Draw distant water in perspective down to the waterline. Repeat with Foreground after the playfield "
               "for the near surface. Positions are offsets from screen centre. Camera x and wave drift are in metres, "
               "time in seconds. Use accumulated drift and wind (-1 left to 1 right) on both passes. Shimmer (0 to 2) is "
               "the light the foreground throws up on the ground close above it. It also mirrors the lights of \"Light the "
               "ground\". Mist (0 to 1) lies over the horizon of the distant water, so that no line shows where it meets "
               "the background. Color of the air is what the water fades into towards the horizon, color of the sky "
               "what it mirrors from overhead, as your backdrop shows them: one color, or three with spaces between for night, "
               "dusk and day (\"5a4f86 f2a06c bfdde6\"), blended by the daylight (empty: built in, from daylight and haze "
               "tint). Size of the light is the width of the sun or moon in screen units, its path on the water "
               "gets as wide. Foam at the shore (0 to 2) laps at the ground, with spray in a strong wind. Glow in caves (0 to "
               "2) lights the water below arches and overhangs of the pixel ground. Veil (0 to 1) is how much of its color - rain, "
               "dust - lies over the air and the sky it mirrors, it dims the path of the light too: draw such a veil over your backdrop before the distant water, not "
               "over it, or the water in front begins with a line. Length of the view (units): 0 = the wide view that belongs to a camera which moves and zooms; any other value is a true lens for water seen from above at a slant - the larger, the narrower and flatter, with the horizon as far above the window as it takes - whose waves stay in their place (\"Begin a scene in depth\" stands in it)."),
        action("screen.clouds", "Draw clouds", "Screen", LogicFn::ScreenClouds,
               {{"time", "Time", T::Number}, {"drift", "Drift", T::Number}, {"light_x", "Light x", T::Number},
                {"light_y", "Light y", T::Number, -180}, {"daylight", "Daylight", T::Number, 1},
                {"cover", "Cloud cover", T::Number, 0.5}, {"haze_tint", "Haze tint", T::Text, 0, "ffffff"},
                {"swirl", "Curls", T::Number}, {"stars", "Stars", T::Number}, {"light_size", "Size of the light", T::Number},
                {"lit_color", "Color in the light", T::Text}, {"shade_color", "Color in the shade", T::Text}}, {},
               "Draw moving clouds across the screen. Set time in seconds, drift and light position in screen units "
               "from the centre, daylight and cloud cover from 0 to 1. Curls (0 to 1) turn the banks into long bands that "
               "roll up at their ends. Stars (0 to 1) twinkle behind the clouds, none in front of a moon as wide as Size of "
               "the light (screen units). Colors: one, or three for night, dusk and day as for the water (empty: built in, from "
               "daylight and haze tint)."),
        action("screen.scorch", "Scorch the ground", "Screen", LogicFn::ScreenScorch,
               {{"x", "x", T::Number}, {"y", "y", T::Number}, {"radius", "Radius", T::Number, 2},
                {"strength", "Strength", T::Number, 1}}, {},
               "A burnt place on the pixel ground: soot and ash, and what grew there is gone. Run it before Draw pixel "
               "ground, in every picture as long as the place is to be seen. Position and radius in metres of the map, "
               "strength 0 to 1. Up to 64 places; one that stays the same costs next to nothing."),
        action("screen.light", "Light the ground", "Screen", LogicFn::ScreenLight,
               {{"x", "x", T::Number}, {"y", "y", T::Number}, {"radius", "Radius", T::Number, 6},
                {"strength", "Strength", T::Number, 1}, {"color", "Color", T::Text, 0, "ff9441"},
                {"along_x", "Along x", T::Number}, {"along_y", "Along y", T::Number}}, {},
               "A light on the pixel ground, for this picture. Run it after Draw pixel ground (with a Fill scale) and "
               "before the foreground water, which mirrors it. Position and radius in metres of the map, strength 0 "
               "to 8. Beyond 64 lights the nearest ones become one. Along x, y (metres): the light is a tube from x, y this "
               "far, as bright all along it - one light for a neon tube or a strip of lamps. Between what is built (\"Skin of the ground by outline\") it "
               "shines only as far as walls and floors let it."),
        action("screen.fire", "Draw fire", "Screen", LogicFn::ScreenFire,
               {{"x", "x", T::Number}, {"y", "y", T::Number}, {"width", "Width", T::Number, 120},
                {"height", "Height", T::Number, 160}, {"anchor", "Anchor", T::Number, 5}, {"time", "Time", T::Number},
                {"strength", "Strength", T::Number, 1}, {"seed", "Seed", T::Number}, {"wind", "Wind", T::Number},
                {"image", "Image", T::Text}, {"columns", "Columns", T::Number, 8}, {"rows", "Rows", T::Number, 8},
                {"rate", "Images per second", T::Number, 30}}, {},
               "A burning fire with smoke, sparks and embers. The rectangle holds the highest flames, the foot lies "
               "three tenths of its height above its lower edge. Over the pixel ground the fire follows the slope below it and "
               "goes out where there is none. Time in seconds, strength 0 to 1 (how high it burns), wind -1 (left) to 1 "
               "(right). Give each fire another seed. Draw fires one after the other: that is one draw call. Image is the film "
               "of a fire, a sheet of Columns x Rows pictures played in a loop: red says how bright it is, green how hot, "
               "blue how dense the smoke, and the fire stands at fifteen sixteenths of their height. Without one the flames "
               "are computed."),
        action("screen.ground_debris", "Draw ground fragments", "Screen", LogicFn::ScreenGroundDebris,
               {{"event", "Event ID", T::Number}, {"elapsed", "Elapsed seconds", T::Number, -1},
                {"x", "x", T::Number}, {"y", "y", T::Number}, {"radius", "Radius", T::Number, 3},
                {"count", "Count", T::Number, 18}, {"gravity", "Gravity", T::Number, 24},
                {"speed", "Speed", T::Number, 14}, {"lifetime", "Lifetime", T::Number, 1.2},
                {"smallest", "Smallest piece", T::Number, 0.36}, {"largest", "Largest piece", T::Number, 1.15}},
               {}, "Call once per frame after Draw pixel ground. Change Event ID before each impact. Negative elapsed "
               "seconds record the original ground. From zero, removed pieces within Radius (metres) fly and bounce "
               "until Lifetime (seconds). Up to 48 local pieces, speed in m/s, gravity in m/s squared. "
               "Pieces are Smallest to Largest piece (metres) wide, most of them small, and large ones fly slower."),
        action("screen.ground", "Draw pixel ground", "Screen", LogicFn::ScreenGround,
               {{"x", "x", T::Number}, {"y", "y", T::Number}, {"width", "Width", T::Number, 1280},
                {"height", "Height", T::Number, 720}, {"anchor", "Anchor", T::Number, 5},
                {"dug_tint", "Tint of dug areas", T::Text}, {"material", "Surface material", T::Number},
                {"fill_scale", "Fill resolution", T::Number}, {"relief", "Relief", T::Number},
                {"light_x", "Light x", T::Number}, {"light_y", "Light y", T::Number},
                {"light_radius", "Light radius", T::Number}, {"light_strength", "Light strength", T::Number},
                {"light_color", "Light color", T::Text}, {"sun_angle", "Sky angle", T::Number},
                {"daylight", "Daylight", T::Number, -1}, {"blend_tiles", "Blend two tiles", T::Bool},
                {"cover_bases", "Cover picture bases", T::Bool}}, {},
               "With a Screen camera on a 2D map, draw the whole pixel ground once in this rectangle. Holes show "
               "what was drawn behind it. Set a tint (RRGGBB) to show a shaded wall only where material was removed. "
               "Surface material selects the look of a scene material for the whole ground (0 keeps the original looks). "
               "With a selected material, positive fill resolution samples its image directly (2 doubles texels per metre). "
               "With daylight from 0 to 1 the light travels left to right at angles 0 to 180 degrees. "
               "Blend two tiles uses two equal-height variants stacked vertically in the fill image. "
               "Cover picture bases draws the surface strip across the foot of supported pictures. "
               "Relief uses alpha as height. Light position and radius are in world metres, color is RRGGBB. "
               "Anchor like the number pad (5 = center)."),
        action("screen.ground_skin", "Look of a skin of the ground", "Screen", LogicFn::ScreenGroundSkin,
               {{"skin", "Skin##ground", T::Number, 1}, {"pattern", "Pattern", T::Text, 0, "courses"}, {"block_width", "Block width", T::Number, 1.5},
                {"block_height", "Block height", T::Number, 0.7}, {"rock", "Stone color", T::Number, 0x9A8F7E},
                {"rock_low", "Second stone color", T::Number, 0x7C7468}, {"groove", "Joint color", T::Number, 0x3E362F},
                {"wet", "Wet color", T::Number, -1}, {"cover", "Cover color", T::Number, -1}, {"cover_dry", "Dry cover color", T::Number, -1},
                {"roughness", "Roughness", T::Number, 0.6}, {"edges", "Pale edges", T::Number, 1}, {"brightness", "Brightness", T::Number, 1},
                {"saturation", "Saturation", T::Number, 1}, {"cover_share", "Cover", T::Number, 0.5}, {"blades", "Blades", T::Number, -1},
                {"leaves", "Leaves", T::Number, -1}, {"variety", "Variety", T::Number, 0.5}, {"rim", "Rim color", T::Number, -1}},
               {}, "Before \"Show the ground in depth\", in every picture: what the ground looks like where the rules gave it this skin (1 to 7, "
               "\"Skin of the ground by outline\"), and the wall behind it with this skin. Patterns: courses (hewn blocks in rows, Block width "
               "and Block height in metres, each of another length), planks (timber: a floor of boards on joists, a post where it is higher than "
               "wide; Block width is the distance of the joists, Block height the width of a board), tiles (a roof: Block width and "
               "Block height of a tile), plaster (a smooth wall, its stones show in places, with Roughness 0 nowhere), panels (painted plates of metal of uneven size, Block width and Block height "
               "are their mean; below 0.8 m they are wall tiles), grating (a catwalk: rails, struts every Block width, bars every Block height), casing (a "
               "pipe or hose: ribs every Block height, clamps every Block width), cardboard (brown board in pieces of this size, with tape "
               "and folds), paper (coloured sheets one before the other: length of their waves and distance of their edges), studs (bricks of "
               "plastic, with studs wherever they are open above), blocks (painted wood), board (fields of a game in both stone colors, each "
               "begins at a multiple of its size from 0, 0; Roughness below 0.1 is printed card), felt (sewn together from pieces of this size), "
               "glazing (the front of a high-rise: width of a window, height of a floor; by night Variety says how many are lit), "
               "rock (as the rest of the ground, in these colors). "
               "A skin without this node looks like rock. The stones are painted between both stone colors, Variety 0 to 1 says "
               "how much they differ; Roughness 0 to 1: how worn and uneven they are. What grows lies only on edges under the open sky: Cover 0 "
               "to 1 how much of them it takes, Blades and Leaves per square metre. Rim color paints the upper edge of panels and gratings and the "
               "clamps of a casing (-1: none); it is the tape of cardboard, a third color of paper, studs and blocks, the frame of a board, the "
               "thread of felt and the light in the windows of glazing. Colors are numbers (0xRRGGBB); -1 (also Blades and Leaves) = "
               "those of \"Show the ground in depth\". Another Pattern, size, Roughness, Cover, Blades or Leaves builds the ground anew, the rest changes at once."),
        action("screen.ground_relief", "Show the ground in depth", "Screen", LogicFn::ScreenGroundRelief,
               {{"eye_x", "Eye x", T::Number}, {"eye_y", "Eye y", T::Number}, {"distance", "Distance", T::Number, 60},
                {"depth", "Depth", T::Number, 5}, {"bulge", "Bulge", T::Number, 1.2}, {"plates", "Stone width", T::Number, 1.6},
                {"roughness", "Roughness", T::Number, 0.6}, {"rock", "Rock color", T::Number, 0xA88A63},
                {"rock_low", "Lower rock color", T::Number, 0x6E5648}, {"groove", "Groove color", T::Number, 0x4A3630},
                {"wet", "Wet color", T::Number, 0x3A2C2C}, {"cover", "Cover color", T::Number, 0x6FA03A},
                {"cover_dry", "Dry cover color", T::Number, 0xA5A04A}, {"low", "Low height", T::Number},
                {"high", "High height", T::Number, 20}, {"waterline", "Waterline", T::Number, -10000},
                {"overhang", "Overhang", T::Number, 0.5}, {"blades", "Blades", T::Number}, {"blade_height", "Blade height", T::Number, 0.4},
                {"blade_color", "Blade color", T::Number, 0x6FA82E}, {"leaves", "Leaves", T::Number},
                {"leaf_color", "Leaf color", T::Number, 0x4E8A2C}, {"models", "Models", T::Text},
                {"model_height", "Model height", T::Number}, {"time", "Time", T::Number}, {"wind", "Wind", T::Number}, {"brightness", "Brightness", T::Number, 1},
                {"saturation", "Saturation", T::Number, 1},
                {"lean", "Slant of the stones", T::Number, 32}, {"strata", "Rock layers", T::Number}, {"edges", "Pale edges", T::Number, 1},
                {"shore", "Shore of the plants", T::Number, -10000}, {"built", "Built from picture", T::Number},
                {"back_distance", "Distance of the wall behind", T::Number, 2.6}, {"back_shade", "Darkness inside", T::Number, 0.7},
                {"inside_light", "Light inside", T::Number, 0x6E5E50}, {"back_dim", "Darker behind the plane", T::Number}},
               {}, "Call right after Draw pixel ground: the ground becomes a solid body with depth, light and shadows instead of "
               "a painted picture. What lies in the plane of the map keeps its place on the screen, so everything drawn in 2D "
               "still fits it. Eye x and y: the point of the map the eye looks at (metres); Distance, Depth (behind the plane), "
               "Bulge (in front of it), Stone width, Overhang and Blade height are metres. Roughness 0 to 1: how far the stones stand "
               "out of each other. Slant of the stones: degrees their long side rises. Rock layers 0 to 1: bands of the two rock "
               "colors through all stones. Pale edges 0 to 2. Colors are numbers (0xRRGGBB), "
               "as the color fields of a template give them. "
               "The rock goes from its lower color at Low height to Rock color at High height and is wet around the Waterline. "
               "Shore of the plants: the height of the water by which models are strewn over the ground (none: the Waterline). Keep it "
               "where it was while water rises or falls, and what grows stays as it is and is flooded. "
               "Blades and Leaves are the number per square metre of what grows on top (0 = none). Models is the file of a "
               "model for each printed picture, # stands for its number; Model height is that of a whole picture cell in "
               "metres. A template of the project must name the files; they are shown in the colors of their corners, without "
               "images. Rock over a printed picture was there first and shows in its place; pictures with a number from Built from "
               "picture on (0 = none) are built during a match and stay their model, whatever comes to lie on them. "
               "The wall behind (\"Wall behind the ground by outline\") stands at its Distance behind the plane (1 to 5 metres). In front of it one is indoors: the sun "
               "comes in only through its holes and windows and those of the roof, it gets dark by Darkness inside (0 to 1) the farther one is "
               "from them, and Light inside is the color of the faint light that is left. Darker behind the plane (0 to 1) lets the back of floors "
               "and the wall behind step back, by day too: what one can stand on is what is bright. "
               "Wind -1 to 1. Brightness (0 to 3) is that of sun and sky, Saturation (0 = grey, 1 = as chosen, to 2) of all its colors. "
               "The shape of the body is Depth, Bulge, Stone width, Roughness, Slant of the stones, Overhang, Blades, Blade height "
               "and color, Leaves and their color, Models, Model height, Built from picture and Distance of the wall behind: another value there builds all of it anew in the "
               "background (the old one stays until then, at most twice a second). The other values change at once."),
        action("screen.depth_scene", "Begin a scene in depth", "Screen", LogicFn::ScreenDepthScene,
               {{"x", "x", T::Number}, {"y", "y", T::Number}, {"eye_x", "Eye x", T::Number}, {"eye_y", "Eye y", T::Number, 10},
                {"distance", "Distance", T::Number, 40}, {"ppm", "Pixels per metre", T::Number, 16}, {"depth", "Depth", T::Number, 60},
                {"front", "Front", T::Number, 4}, {"sun_angle", "Sky angle", T::Number, 60}, {"daylight", "Daylight", T::Number, 1},
                {"waterline", "Waterline", T::Number, -10000}, {"shallows", "Shallows", T::Number, 1.5},
                {"time", "Time", T::Number}, {"wind", "Wind", T::Number}, {"brightness", "Brightness", T::Number, 1},
                {"saturation", "Saturation", T::Number, 1}},
               {}, "A scene in depth without the ground of the map: a harbour, a shelf, a map of islands. \"Draw model in depth\" and \"Draw the "
               "ground of a scene small\" put things into it, \"Place in depth\" says where they are on the screen, \"Turn the eye\" turns "
               "it; one scene in depth per picture. The eye stands Distance metres before the plane z = 0 at the height Eye y and looks at it at a right angle; the point it "
               "looks at is at x, y of the screen (offsets from its middle, in units), and in that plane a metre is Pixels per metre units wide. "
               "With y far above the window everything is seen from above at a slant. "
               "What stands farther than Depth behind the plane or Front before it may lose its shadow or be cut. At the Waterline there is "
               "foam, and what lies deeper fades out within the metres of Shallows. To stand in \"Draw water plane\" drawn before: its horizon = y, "
               "its waterline = y + Eye y above the water times Pixels per metre, its length of the view = Distance times Pixels per metre, the same Pixels per metre."),
        action("screen.scene_model", "Draw the ground of a scene small", "Screen", LogicFn::ScreenSceneModel,
               {{"scene", "Scene", T::Text}, {"x", "x", T::Number}, {"y", "y", T::Number}, {"z", "z", T::Number},
                {"size", "Size", T::Number, 0.1}, {"yaw", "Yaw", T::Number}, {"level", "Level", T::Number},
                {"depth", "Depth", T::Number, 16}, {"stones", "Stone width", T::Number, 9}, {"roughness", "Roughness", T::Number, 0.6},
                {"rock", "Rock color", T::Number, 0xA88A63}, {"rock_low", "Lower rock color", T::Number, 0x6E5648},
                {"groove", "Groove color", T::Number, 0x4A3630}, {"cover", "Cover color", T::Number, 0x6FA03A},
                {"cover_dry", "Dry cover color", T::Number, 0xA5A04A}, {"color", "Color", T::Text, 0, "ffffff"},
                {"glow", "Glow", T::Number}, {"opacity", "Opacity", T::Number, 1}},
               {{"shown", "Shown", T::Bool}}, "The ground of pixels of a scene of the project as a simple body in a scene in depth: a level on a map, a "
               "model of it on a table. Only 2D scenes named by a template of the project can be shown. The middle of the ground "
               "at the height Level (metres of the scene) stands at x, y, z. Size 0.1: ten metres of the scene are one. Depth, Stone width and Level are "
               "metres of the scene, the colors numbers (0xRRGGBB) as the color fields of a template give them. It is built "
               "once in the background and shown as soon as it is done (Shown); another scene, Level, shape or rock color builds it anew, so none of "
               "them may follow the time. Color, Glow and Opacity as in \"Draw model in depth\"."),
        action("screen.model", "Draw model in depth", "Screen", LogicFn::ScreenModel,
               {{"model", "Model", T::Text}, {"x", "x", T::Number}, {"y", "y", T::Number}, {"z", "z", T::Number},
                {"size", "Size", T::Number, 1}, {"yaw", "Yaw", T::Number}, {"pitch", "Pitch", T::Number}, {"roll", "Roll", T::Number},
                {"mirror", "Mirror", T::Bool}, {"squash", "Squash", T::Number}, {"squash_direction", "Squash direction", T::Number},
                {"stretch", "Stretch", T::Number, 1}, {"image", "Image", T::Text}, {"columns", "Columns", T::Number, 1},
                {"rows", "Rows", T::Number, 1}, {"frame", "Frame", T::Number, 1}, {"color", "Color", T::Text, 0, "ffffff"},
                {"glow", "Glow", T::Number}, {"opacity", "Opacity", T::Number, 1}},
               {}, "A model file of the project (folder \"models\") in the scene of \"Show the ground in depth\" or \"Begin a scene in depth\", after that node: lit, with "
               "shadows, hidden by the rock in front of it. x, y and z are metres of the map, z towards the viewer. Size 1 = the metres of "
               "the file. Stretch lengthens it along its own x, then it is turned by Pitch (about x), Yaw (about y) and Roll (clockwise "
               "on the screen), all in degrees. Squash as in \"Draw image\". The colors are those of its corners. The name of a material "
               "says how a part is lit: \"gloss\", \"metal\", \"glow\", \"leaf\" (moves in the wind), anything else is matt; a part whose material "
               "begins with \"image\" shows the image, one picture of its sheet by Columns, Rows and Frame. Color tints it, Glow is light of its own."),
        action("screen.ground_camera", "Turn the eye of the ground in depth", "Screen", LogicFn::ScreenGroundCamera,
               {{"x", "x", T::Number}, {"y", "y", T::Number}, {"yaw", "Yaw", T::Number}, {"pitch", "Pitch", T::Number}},
               {}, "After \"Show the ground in depth\": the eye goes around the point x, y of the map to the right (Yaw) and up (Pitch), in "
               "degrees up to 60. That point keeps its place on the screen; what is drawn in 2D finds its place with \"Place in depth\"."),
        action("screen.ground_scatter", "Strew models over the ground in depth", "Screen", LogicFn::ScreenGroundScatter,
               {{"model", "Model", T::Text}, {"place", "Place", T::Number, 1}, {"density", "Density", T::Number, 0.2},
                {"smallest", "Smallest size", T::Number, 0.8}, {"largest", "Largest size", T::Number, 1.2}, {"seed", "Seed", T::Number}, {"clusters", "Clusters", T::Number}},
               {}, "Every picture after \"Show the ground in depth\", before \"Draw ground fragments\": copies of a model stand all over the "
               "rock (up to 32 such nodes). Place: 1 on top, 2 hanging from below, 3 in the shade of caves and ledges, 4 at the waterline, "
               "5 on the front. Density is their number per square metre of such places, Size 1 = the metres of the file, whose foot (or "
               "where it hangs from) is its origin. Clusters: 0 = evenly, 1 = only in clusters some metres across. They are built with the ground and go away with a crater; a changed value "
               "builds them all anew, so none of them may follow the time. On top (1) what is taller than 0.75 m stands behind the figures."),
        action("screen.ground_shock", "Shake what grows on the ground in depth", "Screen", LogicFn::ScreenGroundShock,
               {{"x", "x", T::Number}, {"y", "y", T::Number}, {"reach", "Reach", T::Number, 8}, {"strength", "Strength", T::Number, 1},
                {"elapsed", "Elapsed", T::Number}, {"speed", "Speed", T::Number, 40}},
               {}, "After \"Show the ground in depth\", in every picture while it lasts (up to 16): the pressure of an explosion at "
               "x, y of the map. Its front runs outwards from there at Speed (metres per second) as far as Reach (metres). "
               "Blades, leaves, strewn plants and every part of a model whose material is \"leaf\" bend away from it as it comes "
               "by, swing back and are at rest about 2 seconds later. Strength 0 to 2, weaker the farther off. Elapsed: seconds "
               "since the explosion. Only the picture: rules and shots know nothing of it."),
        action("screen.cascade", "Draw falling water", "Screen", LogicFn::ScreenCascade,
               {{"x", "x", T::Number}, {"top", "Top", T::Number}, {"bottom", "Bottom", T::Number}, {"width", "Width", T::Number, 3},
                {"z", "z", T::Number, 1.6}, {"lip", "Lip", T::Number, 0.8}, {"flow", "Flow##water", T::Number, 1}, {"begins", "Begins", T::Number, 1e6},
                {"time", "Time", T::Number}, {"seed", "Seed", T::Number}, {"gap_x", "Gap x", T::Number}, {"gap_y", "Gap y", T::Number},
                {"gap", "Gap##round", T::Number}, {"color", "Color", T::Text, 0, "3d8f94"}, {"foam", "Foam color", T::Text, 0, "e9f6f5"},
                {"opacity", "Opacity", T::Number, 1}},
               {}, "A waterfall in the scene of \"Show the ground in depth\" or \"Begin a scene in depth\", after that node (up to 32 with "
               "\"Draw foam where water lands\"): a sheet of water, Width metres wide, that leaves the rock at the height Top and lands at "
               "Bottom, both in metres of the map, z metres in front of its plane. It is lit by sun, sky and lamps, lies before all "
               "figures and models behind it and is hidden by the rock before it, so boulders stand out of it. Lip: metres it comes forward "
               "out of the rock at its top. Flow: how much water, 1 = a full sheet, towards 0 it is torn into strands and gone. Begins: only below this "
               "height is there water - let it sink from Top to Bottom with about 6 m/s and the fall runs dry; let Bottom sink from Top down and a "
               "new one comes. Time in seconds, always going on. Gap x, Gap y and Gap (radius in m, 0 = none): something round the "
               "water parts around and closes again below. Only the picture: it makes no sound, and where it lands is for the rune to find "
               "out (\"Probe pixel ground\")."),
        action("screen.spray", "Draw foam where water lands", "Screen", LogicFn::ScreenSpray,
               {{"x", "x", T::Number}, {"y", "y", T::Number}, {"z", "z", T::Number, 1.7}, {"width", "Width", T::Number, 3},
                {"strength", "Strength", T::Number, 1}, {"time", "Time", T::Number}, {"seed", "Seed", T::Number},
                {"foam", "Foam color", T::Text, 0, "e9f6f5"}, {"opacity", "Opacity", T::Number, 1}},
               {}, "The foot of a waterfall, or a wave that breaks on a rock: foam boils up over Width metres and soft clouds of mist rise "
               "from it and drift off with the wind of the scene. x and y are metres of the map, z towards the viewer. After \"Draw falling water\", "
               "so that it lies before it. Strength 0 to 1 fades it in and out. Time in seconds, always going on."),
        action("screen.sway_ground_piece", "Sway a loose piece", "Screen", LogicFn::ScreenSwayPiece,
               {{"piece", "Piece", T::Number, 1}, {"angle", "Angle", T::Number}, {"right", "Right", T::Number}, {"up", "Up", T::Number}},
               {}, "In every picture while it lasts: the loose piece of the ground with this number is shown turned about its centre of mass "
               "(degrees, clockwise, up to 45; only in depth) and moved (m, up to 2) - it trembles before it falls, tilts on its way. "
               "Only the picture: for the rules it is where it was."),
        value("screen.depth_point", "Place in depth", "Screen", LogicFn::ScreenDepthPoint,
              {{"x", "x", T::Number}, {"y", "y", T::Number}, {"z", "z", T::Number}},
              {{"screen_x", "Screen x", T::Number}, {"screen_y", "Screen y", T::Number}, {"scale", "Scale", T::Number}},
              "Where a point of the scene (metres of the map, z towards the viewer) is on the screen, from its middle in units of the "
              "interface, and how much larger things are there than in the plane of the map. Scale 0: it is not to be seen or no ground "
              "is shown in depth."),
        action("screen.image", "Draw image", "Screen", LogicFn::ScreenImage,
               {{"image", "Image", T::Text}, {"x", "x", T::Number}, {"y", "y", T::Number}, {"width", "Width", T::Number},
                {"height", "Height", T::Number}, {"anchor", "Anchor", T::Number, 5},
                {"color", "Color", T::Text, 0, "ffffff"}, {"opacity", "Opacity", T::Number, 1},
                {"turn", "Turn", T::Number}, {"mirror", "Mirror", T::Bool}, {"columns", "Columns", T::Number, 1},
                {"rows", "Rows", T::Number, 1}, {"frame", "Frame", T::Number, 1}, {"pixel_art", "Pixel art", T::Bool},
                {"squash", "Squash", T::Number}, {"squash_direction", "Squash direction", T::Number},
                {"crop_x", "Crop start", T::Number}, {"crop_width", "Crop width", T::Number, 1},
                {"fade_x", "Horizontal fade", T::Number}, {"crop_y", "Crop top", T::Number},
                {"crop_height", "Crop height", T::Number, 1}, {"radius", "Corner radius", T::Number}},
               {},
               "An image file of the project (PNG, JPG or BMP in its folder \"images\"; drop the file onto the editor), by "
               "its file name. Width and height in units of the interface: both 0 = as large as the image, one of them 0 "
               "= it follows the other. The color tints it (white = as it is). Turn: degrees clockwise about its middle; "
               "mirror: left and right swapped (a figure that walks the other way). An image of several pictures in a "
               "grid (a sprite sheet): columns and rows say how it is divided, frame which picture is drawn (1 = top "
               "left, row by row) - with \"Frame of an animation\" it plays. Pixel art keeps edges sharp when magnified. "
               "Squash presses it flat after turning: the share it loses along the squash direction (0.2 = a fifth "
               "flatter; degrees clockwise like Turn, 0 = along the width of the screen, 90 = along its height), and "
               "across it grows by as much, so its area stays - a ball pressed against a wall. Negative stretches it "
               "(-0.9 to 0.9). Crop start and width, top and height select fractions of the frame before mirroring. Horizontal "
               "fade softens both edges over this fraction of the displayed width (0 to 0.5). Corner radius (units) rounds "
               "the corners of an image without turn and squash, as those of a box."),
        action("screen.film", "Draw film", "Screen", LogicFn::ScreenFilm,
               {{"film", "Film", T::Text}, {"x", "x", T::Number}, {"y", "y", T::Number}, {"width", "Width", T::Number},
                {"height", "Height", T::Number}, {"anchor", "Anchor", T::Number, 5}, {"time", "Time", T::Number},
                {"opacity", "Opacity", T::Number, 1}, {"radius", "Corner radius", T::Number},
                {"rate", "Pictures per second", T::Number, 12}},
               {{"shown", "Shown", T::Bool}},
               "A small film of the project (folder \"films\": NAME.mjpg, JPEG pictures one after the other, each up to 960 x "
               "540) at this time in seconds, again and again. Name: without the ending. One film at a time. Shown is "
               "false when there is none, also for a player who does not have the project themselves."),
        value("screen.image_frame", "Frame of a state of an image", "Screen", LogicFn::ScreenImageFrame,
              {{"image", "Image", T::Text}, {"state", "State", T::Text, 0, "idle"}, {"time", "Time", T::Number}},
              {{"frame", "Frame", T::Number}},
              "Which picture of a pixel picture (.pix) shows at this time (seconds since the state began) in a state it "
              "names in a line \"anim\": its own pictures in its order, each as long as the line says (one held "
              "longer than another), again and again or staying on the last one. 1 = its first picture; 1 too if it "
              "has no such state. For the frame of \"Draw image\" (one row, as many columns as it has pictures)."),
        action("screen.circle", "Draw circle", "Screen", LogicFn::ScreenCircle,
               {{"x", "x", T::Number}, {"y", "y", T::Number}, {"size", "Size", T::Number, 40},
                {"anchor", "Anchor", T::Number, 5}, {"color", "Color", T::Text, 0, "e0b050"}, {"opacity", "Opacity", T::Number, 1},
                {"stroke", "Stroke width", T::Number}, {"share", "Share", T::Number, 1}},
               {}, "Draw a disc or set a stroke width for a ring. Share (0 to 1) draws part of the circle clockwise from the top."),

        // The menu of the game (Esc) is drawn by the project: the same nodes as for the screen, and what an entry does
        event("screen.menu", "Draw the menu", LogicEvent::ScreenMenu, {},
              {{"seconds", "Seconds", T::Number}, {"time", "Time", T::Number}},
              "Runs for every picture while the menu of the game is open (Esc), after \"Draw the screen\". Draw the menu "
              "of your project here: a ground, a title, buttons - and behind every button what it does (\"Clicked\"). "
              "For more than one page (options, connection) branch on \"Page of the menu\". A screen rune without this "
              "event gets the plain menu of the engine."),
        event("screen.title", "Draw the title screen", LogicEvent::ScreenTitle, {},
              {{"seconds", "Seconds", T::Number}, {"time", "Time", T::Number}},
              "Runs for every picture before a world is played, when the game is started with this project alone "
              "(best3dgame --project NAME): the first screen of your game. Draw it like the menu - a ground, a title, "
              "buttons - and behind the buttons \"Start a world\", \"Join a server\", \"Quit the game\". Pages work "
              "as in the menu (\"Page of the menu\"). Leaving a match leads back here. A project without this event "
              "starts in the main menu of the engine."),
        event("screen.loading", "Draw the loading screen", LogicEvent::ScreenLoading, {},
              {{"seconds", "Seconds", T::Number}, {"time", "Time", T::Number}, {"share", "Share loaded", T::Number},
               {"joining", "Joins others", T::Bool}},
              "Runs for every picture between the title screen and the first picture of a match: while the game connects "
              "and loads what the server sends. It keeps the variables of the title, so its picture can go on. \"Share "
              "loaded\" goes from 0 to 1 while the content of the server arrives (-1: nothing to load, or not known "
              "yet), \"Joins others\" tells a game of others from one started here. \"Leave the match\" gives up. A title "
              "without this event gets the plain panel of the engine."),
        event("screen.character", "Draw the character view", LogicEvent::ScreenCharacter, {},
              {{"seconds", "Seconds", T::Number}, {"time", "Time", T::Number}},
              "Runs for every picture while the character view (key C) is open, over the figure and the equipment the "
              "game shows there. Draw the recipes of a match here (\"Recipes\", \"Recipe\", \"Craft\") with "
              "buttons like those of the menu. A screen rune with this event draws them itself: the game leaves its own "
              "list out."),
        value("screen.recipes", "Recipes", "Menu", LogicFn::ScreenRecipes, {},
              {{"count", "Count", T::Number}, {"room", "Room", T::Number}},
              "How many recipes the match has (in the character view; 0 elsewhere) and how much room there is left of "
              "the figure (units from the left edge of the screen)."),
        value("screen.recipe", "Recipe", "Menu", LogicFn::ScreenRecipe, {{"place", "Place", T::Number, 1}},
              {{"exists", "There is one", T::Bool}, {"item", "Item", T::Item}, {"can", "Can be made", T::Bool},
               {"here", "At its station", T::Bool}},
              "A recipe of the match (place from 1): the item it makes, whether the player has what it needs and is "
              "where it is made (can be made) and whether the player is at the structure it needs (always for one "
              "made by hand). {recipe}, {recipe_needs} and {recipe_missing} in a text with the place as number: its "
              "name (and station), what it needs (\"3 Wood, 2 Stone\") and what is missing."),
        action("screen.craft", "Craft", "Menu", LogicFn::ScreenCraft, {{"place", "Place", T::Number, 1}}, {},
               "Makes the recipe at this place (from 1). The server checks that the player can."),
        action("screen.item_icon", "Draw an item icon", "Screen", LogicFn::ScreenItemIcon,
               {{"item", "Item", T::Item}, {"x", "x", T::Number}, {"y", "y", T::Number}, {"size", "Size", T::Number, 2},
                {"anchor", "Anchor", T::Number, 7}, {"faded", "Faded", T::Bool}},
               {},
               "The icon of an item in pixels (size: screen pixels per pixel of the icon, times the scale of the "
               "interface; 12 pixels wide). Faded: pale, as what cannot be made now. Anchor like the number pad."),
        action("screen.start_world", "Start a world", "Menu", LogicFn::ScreenStartWorld,
               {{"name", "Name", T::Text}, {"open", "Others can join", T::Bool, 0}, {"new", "New world", T::Bool, 0}},
               {},
               "Starts a match of this project in the world of this name (empty = the name of the project; it is made "
               "if it does not exist yet, otherwise continued). With \"New world\" it is always a new one: the name "
               "gets the next free number (\"Name 2\", \"Name 3\" ...), and the settings the title screen chose apply. "
               "With \"Others can join\" the game hosts it: friends connect to the address the node \"Session\" and "
               "the texts {internet}, {network}, {port} name. Only on the title screen."),
        value("screen.saves", "Saved worlds", "Menu", LogicFn::ScreenSaves, {}, {{"count", "Count", T::Number}},
              "How many saved worlds of this project there are on this computer (the title screen; 0 elsewhere). "
              "\"Saved world\" says more of each, \"Draw text\" with {save} and a place writes its name, "
              "{save_played} when it was last played."),
        value("screen.save", "Saved world", "Menu", LogicFn::ScreenSave, {{"place", "Place", T::Number, 1}},
              {{"exists", "There is one", T::Bool}, {"players", "Players", T::Number}, {"copy", "Kept by hand", T::Bool}},
              "The saved world of this project at this place of the list (from 1; the one played last comes first): "
              "whether there is one, how many players it knows and whether it is a copy of \"Save a copy of the world\", which "
              "stays as it is when it is played on. {save} with the place as its number writes its "
              "name (also as the text of a button: its number is the place)."),
        action("screen.continue_world", "Continue a world", "Menu", LogicFn::ScreenContinueWorld,
               {{"place", "Place", T::Number, 1}, {"open", "Others can join", T::Bool, 0}}, {},
               "Plays the saved world at this place of the list of \"Saved worlds\" on, with the settings it was made "
               "with. With \"Others can join\" the game hosts it. Only on the title screen."),
        action("screen.delete_world", "Delete a saved world", "Menu", LogicFn::ScreenDeleteWorld,
               {{"place", "Place", T::Number, 1}}, {},
               "Deletes the saved world at this place of the list of \"Saved worlds\" for good: its folder with the "
               "save states of all its players. Only on the title screen, only a world of this project - let the "
               "player confirm it first (a page that asks)."),
        action("screen.title_camera", "Camera of the title", "Menu", LogicFn::ScreenTitleCamera,
               {{"x", "x", T::Number}, {"y", "y", T::Number}, {"z", "z", T::Number}, {"yaw", "Turn", T::Number},
                {"pitch", "Pitch", T::Number}},
               {},
               "Where the camera of the picture behind the title stands (m on the map; turn and pitch in degrees, 0 = "
               "looking north, level) - instead of the first start point of the map. On a map in 2D: x and y are the "
               "middle of the picture. Only on the title screen; it stays until the rune sets another."),
        action("screen.join_server", "Join a server", "Menu", LogicFn::ScreenJoinServer,
               {{"field", "Text field", T::Text, 0, "address"}}, {},
               "Connects to the server whose address the player typed into the text field of this name (\"Draw a text "
               "field\"): the code of a game in the own network ({code} of its host), a name or an IP address, with "
               "\":port\" if it is not the standard one. Only on the title screen."),
        value("screen.network_games", "Games in the network", "Menu", LogicFn::ScreenNetworkGames, {},
              {{"count", "Count", T::Number}},
              "How many games of this project others can join were found in the own network (and on this computer). The "
              "title screen looks for them as long as it asks for this. Matches of friends at a service (\"Friends\") count too. \"Game in the network\" says more of each, "
              "\"Draw text\" with {game} and a place writes its name, \"Join a game of the network\" joins it."),
        value("screen.network_game", "Game in the network", "Menu", LogicFn::ScreenNetworkGame,
              {{"place", "Place", T::Number, 1}},
              {{"exists", "There is one", T::Bool}, {"players", "Players", T::Number}, {"most", "Most players", T::Number},
               {"hosted", "A player hosts it", T::Bool}, {"info1", "Number 1", T::Number}, {"info2", "Number 2", T::Number},
               {"info3", "Number 3", T::Number}, {"info4", "Number 4", T::Number}, {"fits", "Can be joined", T::Bool}},
              "The game at this place of \"Games in the network\" (from 1): its players, whether a player hosts it ({game} "
              "is then the name of that player, otherwise that of the server) and what its rules tell (\"Tell those who "
              "look for a game\"). One of another version cannot be joined: they stand last, {game_problem} of a text says "
              "why."),
        action("screen.join_game", "Join a game of the network", "Menu", LogicFn::ScreenJoinGame,
               {{"place", "Place", T::Number, 1}}, {},
               "Joins the game at this place of \"Games in the network\". Only on the title screen."),
        value("screen.friends", "Friends", "Menu", LogicFn::ScreenFriends, {},
              {{"available", "There is a service", T::Bool}, {"count", "Count", T::Number}, {"open", "Can be invited", T::Bool}},
              "The friends of the player who are online at the service the project names (project page \"Playing with "
              "friends\", e.g. Steam). No service: its plugin or its program is not there. They can be invited while the "
              "player hosts a match others can join (\"Let others join\"). \"Draw text\" with {friend} and a place writes a "
              "name; who plays this game stands first. Open matches of friends are among the \"Games in the network\"."),
        value("screen.friend", "Friend", "Menu", LogicFn::ScreenFriend, {{"place", "Place", T::Number, 1}},
              {{"exists", "There is one", T::Bool}, {"playing", "Plays this game", T::Bool}, {"invited", "Was invited", T::Bool}},
              "The friend at this place of \"Friends\" (from 1): whether they have this game open right now, and whether "
              "they were invited to this match already ({friend} of a text is the name)."),
        action("screen.invite_friend", "Invite a friend", "Menu", LogicFn::ScreenInviteFriend,
               {{"place", "Place", T::Number, 1}}, {},
               "Invites the friend at this place of \"Friends\" to the match of the player: the service tells them, and one "
               "click there brings them here."),
        value("screen.save_value", "Value of a saved world", "Menu", LogicFn::ScreenSaveValue,
              {{"place", "Place", T::Number, 1}, {"name", "Variable", T::Text}, {"entry", "Entry", T::Number, 1}},
              {{"value", "Value", T::Number}},
              "What a saved variable of the rules is in the saved world at this place of \"Saved worlds\" (0 = it has none "
              "of that name; entry: of a list) - e.g. to show whose turn it is before the match goes on. {save_letters "
              "NAME COUNT} in a text writes so many entries of a list of that world as letters: its numbers are the place "
              "and the first entry. Only on the title screen - but place 0 is what this computer keeps for new worlds of the "
              "project, also during a match of a project every player has (\"content installed\"): e.g. the looks a guest "
              "brings along."),
        action("screen.remember", "Remember", "Screen", LogicFn::ScreenRemember,
               {{"name", "Name", T::Text}, {"entry", "Entry", T::Number, 1}, {"value", "Value", T::Number}}, {},
               "Remembers a number on this computer, for this project, beyond the end of the match: what its player has "
               "seen, reached and played. Every player has their own, also who joins a server; the rules never see it. "
               "Name: up to 64 letters, without = and brackets; up to 512 names with up to 16384 entries each. 0 forgets "
               "it. Only in a project the player has themselves (\"content installed\")."),
        value("screen.remembered", "Remembered", "Screen", LogicFn::ScreenRemembered,
              {{"name", "Name", T::Text}, {"entry", "Entry", T::Number, 1}}, {{"value", "Value", T::Number}},
              "What \"Remember\" wrote on this computer, in this match, an earlier one or on the title screen (0 = "
              "nothing). {remembered_letters NAME COUNT} in a text writes so many entries as letters, its number is the "
              "first entry."),
        value("screen.date", "Date", "Screen", LogicFn::ScreenDate, {},
              {{"year", "Year", T::Number}, {"month", "Month", T::Number}, {"day", "Day", T::Number},
               {"hour", "Hour", T::Number}, {"minute", "Minute", T::Number}},
              "The date and the time of day at the player, from the clock of this computer."),
        action("screen.copy", "Copy a text", "Menu", LogicFn::ScreenCopy, {{"text", "Text", T::Text}}, {},
               "Puts the text into the clipboard, with its placeholders filled in - e.g. {code} or {internet} for friends."),
        action("screen.text_field", "Draw a text field", "Menu", LogicFn::ScreenTextField,
               {{"name", "Name", T::Text, 0, "address"}, {"text", "Text", T::Text}, {"x", "x", T::Number},
                {"y", "y", T::Number}, {"width", "Width", T::Number, 420}, {"height", "Height", T::Number, 30},
                {"anchor", "Anchor", T::Number, 5}},
               {{"entered", "Enter pressed", T::Bool}},
               "A row the player types into (up to 64 characters), with the text in front of it. The screen keeps "
               "what was typed under the name: \"Join a server\" reads it. Only in \"Draw the menu\" and \"Draw the "
               "title screen\"."),
        value("screen.keys", "Key bindings", "Menu", LogicFn::ScreenKeys, {},
              {{"sections", "Sections", T::Number}, {"section", "Section", T::Number}, {"rows", "Rows", T::Number},
               {"waiting", "Waiting", T::Number}, {"clash", "Clash", T::Bool}, {"standard", "All standard", T::Bool}},
              "The keys the player can change, for a page of them a rune draws: how many sections there are (movement, "
              "actions, quick bar, build mode, the actions of the character - only those the project uses), which one "
              "is shown (from 1), how many rows it has, which place waits for a key (0 = none, 1 = key, 2 = "
              "alternative, 3 = gamepad), whether a key triggers two commands and whether all keys are the standard. "
              "In a text {key_section} names the section; with the place of a row as the number {key_name} names its "
              "command and {key_1}, {key_2}, {key_3} its key, alternative and button of the gamepad (\"...\" while it "
              "waits). While a rune reads this node, the next key pressed goes to the place that waits."),
        value("screen.key_row", "Row of the key bindings", "Menu", LogicFn::ScreenKeyRow, {{"place", "Place", T::Number, 1}},
              {{"exists", "There is one", T::Bool}, {"clash1", "Key clashes", T::Bool},
               {"clash2", "Alternative clashes", T::Bool}, {"clash3", "Gamepad clashes", T::Bool}},
              "A row of the section shown (place from 1): whether its key, alternative key or button of the gamepad "
              "also triggers another command."),
        action("screen.key_change", "Change a key", "Menu", LogicFn::ScreenKeyChange,
               {{"place", "Place", T::Number, 1}, {"slot", "Slot", T::Number, 1}}, {},
               "The place of this row waits for the next key (slot 1 = key, 2 = alternative, 3 = gamepad): the player "
               "presses one, Backspace for none, Esc leaves it as it was. The choice is saved with the settings."),
        action("screen.key_section", "Show a section of the keys", "Menu", LogicFn::ScreenKeySection,
               {{"step", "Step", T::Number, 1}}, {}, "Shows the next (1) or the previous (-1) section of the keys; it stops "
               "at the ends."),
        action("screen.keys_standard", "Standard keys", "Menu", LogicFn::ScreenKeysStandard, {}, {},
               "All keys back to the standard (also those of actions of characters not played now)."),
        value("screen.menu_page", "Page of the menu", "Menu", LogicFn::ScreenMenuPage, {}, {{"page", "Page", T::Number}},
              "Which page of its menu the screen shows: 0 when the menu opens. Esc leads from another page back to "
              "page 0, from page 0 into the game. -1 on a title that lies behind a page of the engine (its options): then "
              "only its scene shows."),
        action("screen.show_menu_page", "Show page of the menu", "Menu", LogicFn::ScreenShowMenuPage,
               {{"page", "Page", T::Number, 1}}, {},
               "From the next picture on the menu shows this page (what an entry like \"Options\" or \"Back\" does). The "
               "numbers are yours: draw every page behind a comparison with \"Page of the menu\"."),
        action("screen.colors", "Colors of the menu", "Menu", LogicFn::ScreenColors,
               {{"text", "Text", T::Text, 0, "f2ebdd"}, {"accent", "Highlight", T::Text, 0, "e8be6a"},
                {"field", "Ground", T::Text, 0, "0b0907"}, {"border", "Border", T::Text, 0, "5a4632"},
                {"radius", "Corner radius", T::Number}},
               {},
               "The colors of the buttons and settings drawn after it: their text, the highlight (the chosen one, a "
               "set switch), the ground of a setting and its border. A button brings its own ground. Put it at the "
               "start of \"Draw the menu\" so the menu fits the look of your game."),
        value("screen.wheel", "Mouse wheel over an area", "Menu", LogicFn::ScreenWheel,
              {{"x", "x", T::Number}, {"y", "y", T::Number}, {"width", "Width", T::Number, 200},
               {"height", "Height", T::Number, 200}, {"anchor", "Anchor", T::Number, 5}},
              {{"notches", "Notches", T::Number}, {"over", "Mouse over it", T::Bool}},
              "How far the mouse wheel turned in this frame while the pointer is over this area (placed like \"Draw "
              "box\"): positive = turned away from the player, i.e. up. A list that scrolls: a variable of its first "
              "place, lowered by the notches, the rows drawn from it."),
        value("screen.setting_value", "Value of a setting", "Menu", LogicFn::ScreenSettingValue,
              {{"setting", "Setting", T::Text, 0, "volume"}},
              {{"there", "Exists", T::Bool}, {"switch", "Switch", T::Bool}, {"on", "On", T::Bool},
               {"position", "Position", T::Number}, {"count", "Count", T::Number}},
              "Where a setting of the program stands, for a control the rune draws itself (keys as in \"Draw a "
              "setting\"): a switch and whether it is on, or the level (position from 0) among how many. "
              "{setting KEY} in \"Draw text\" writes what is chosen."),
        action("screen.change_setting", "Change a setting", "Menu", LogicFn::ScreenChangeSetting,
               {{"setting", "Setting", T::Text, 0, "volume"}, {"step", "Step", T::Number, 1}},
               {}, "Moves a setting of the program one level up (step 1) or down (-1); a switch flips. With a button "
               "of its own the rune builds the control it wants. Only in \"Draw the menu\" and on the title screen."),
        action("screen.setting", "Draw a setting", "Menu", LogicFn::ScreenSetting,
               {{"setting", "Setting", T::Text, 0, "volume"}, {"text", "Text", T::Text}, {"x", "x", T::Number},
                {"y", "y", T::Number}, {"width", "Width", T::Number, 420}, {"height", "Height", T::Number, 30},
                {"anchor", "Anchor", T::Number, 5}},
               {{"there", "Exists", T::Bool}},
               "A row of the menu that shows a setting of the program and lets the player change it (arrows or a "
               "switch): put the ones your game needs onto its options page. On the title screen \"world:NAME\" "
               "shows the setting NAME of the project for a new world, and \"Start a world\" plays what was chosen. "
               "Setting = its key: language, "
               "display_mode, vsync, max_fps, background_fps, interface_size, volume, music_volume, sound_output, screen_shake, vibration, minimap_turns, "
               "mouse_sensitivity, mouse_vertical, "
               "render_scale, shader_detail, antialiasing, shadows, water_reflection, clouds, light_shafts, bloom, "
               "occlusion, color_grading, graphics_quality (one choice that sets the others), plants; ai_chat (only for the host: \"Exists\" tells). Text = another name for it "
               "(empty = the one of the game, translated). Only in \"Draw the menu\"."),
        action("screen.pointer", "Mouse pointer", "Screen", LogicFn::ScreenPointer,
               {{"hidden", "Hide cursor", T::Bool}}, {},
               "Use the mouse for screen controls while this node runs each frame. A screen can also enable pointer "
               "input in its settings. Hide cursor hides the system cursor for this frame and keeps position, "
               "buttons and wheel available."),
        action("screen.no_pause", "Go on in the background", "Screen", LogicFn::ScreenNoPause, {}, {},
               "While this node runs in every picture, another window in front of the game (Alt+Tab) opens no menu and pauses "
               "nothing, and back in the game the mouse works at once - for a page or a match where there is nothing to "
               "pause. The player still opens the menu with its key."),
        action("screen.open_menu", "Open the menu", "Menu", LogicFn::ScreenOpenMenu, {}, {},
               "Opens the menu of the game as Esc does (e.g. a button on the screen of a game played with the pointer)."),
        action("screen.close_menu", "Close the menu", "Menu", LogicFn::ScreenCloseMenu, {}, {},
               "Closes the menu, the game goes on (the entry \"Continue\")."),
        action("screen.open_page", "Open a page of the game", "Menu", LogicFn::ScreenOpenPage, {{"page", "Page", T::Number, 1}}, {},
               "Shows a page the engine brings: 1 = all options (graphics, display, sound, keys), 3 = character and bag, "
               "4 = debug panel, 5 = only the key bindings. \"Back\" there returns to the menu. The options you can also "
               "draw yourself (\"Draw a setting\"), the connection too (\"Session\")."),
        action("screen.leave", "Leave the match", "Menu", LogicFn::ScreenLeave, {}, {},
               "Back to the main menu: ends the own world (it is saved), stops hosting or disconnects from the server."),
        action("screen.quit", "Quit the game", "Menu", LogicFn::ScreenQuit, {}, {}, "Ends the program (the own world is saved)."),
        value("screen.session", "Session", "Menu", LogicFn::ScreenSession, {},
              {{"online", "Online", T::Bool}, {"hosting", "Hosting", T::Bool}, {"players", "Players", T::Number},
               {"ping", "Ping", T::Number}, {"paused", "Paused", T::Bool}},
              "How this player plays: online on a server, hosting it for others, how many players are there, the ping in "
              "ms, and whether the match stands still while the menu is open (nobody else plays). A text names the rest: {world} the world or the server, {port} its UDP port, {internet} and {network} "
              "the addresses friends of a host enter (- = none), {code} a short code for friends in the own network, "
              "{address} the server a client is connected to."),
        action("screen.show_part", "Show a part of the built-in HUD", "Screen", LogicFn::ScreenShowPart,
               {{"part", "Part", T::Number, 1}}, {},
               "What the game itself draws into the picture are parts, and the screen shows those this graph asks for, "
               "in every picture it wants them: 1 = health, stamina and the quick bar, 2 = the map, 3 = resources and "
               "the action bar, 4 = the marks of a match (health of enemies and structures; in side view health, "
               "power and goal), 5 = the death screen, 6 = the list of the players, 7 = the messages, 8 = the chat, "
               "9 = the build mode and the recipes, 10 = the choice of a figure, 11 = crosshair, names and damage "
               "numbers. The runes \"Hud\" and \"Basics\" of the package \"Standard\" show them all, or 5 to 11 - "
               "a screen that draws a part itself leaves that one out. (10 shows nothing any more: the choice of a "
               "figure is drawn by a screen rune - nodes \"Figure choice\", \"Figure to choose\".)"),
        action("screen.draw_part", "Draw a part of the built-in HUD", "Screen", LogicFn::ScreenDrawPart,
               {{"part", "Part", T::Number, 2}, {"x", "x", T::Number, 14}, {"y", "y", T::Number, 14},
                {"anchor", "Anchor", T::Number, 0}, {"size", "Size", T::Number, 1}},
               {},
               "Draws a part of the built-in HUD where this graph wants it: 1 = health, stamina and the quick bar, 2 = the "
               "map, 3 = resources and the action bar. Anchor like the number pad (7 = top left, 3 = bottom right), x and y "
               "from there; anchor 0 = where the game puts it. Size 1 = as in the game. The game then does not draw that "
               "part itself."),
        value("screen.defeat", "Own defeat", "Screen", LogicFn::ScreenDefeat, {},
              {{"defeated", "Defeated", T::Bool}, {"seconds", "Seconds", T::Number},
               {"since", "Defeated for", T::Number}, {"back", "Back for", T::Number},
               {"where", "Comes back", T::Number}, {"by", "By someone", T::Bool}},
              "Whether the own figure is defeated, the seconds until it comes back, how long it has been defeated (0 "
              "while it is not) and how long ago it came back (very large: never) - to darken the picture and fade "
              "it in again. Comes back: 0 at the start, 1 at its own place, 2 in the camp of its side ({camp} in a "
              "text names the side). By someone: whether someone defeated it - {killer} in a text names who. The "
              "rune \"Defeat\" of the package \"Standard\" draws the death screen with it (the rune \"Basics\" uses "
              "it); part 5 of the built-in HUD is the older one."),
        value("screen.language", "Uses language", "Screen", LogicFn::ScreenLanguage,
              {{"code", "Language code", T::Text, 0, "en"}}, {{"matches", "Matches", T::Bool}},
              "True if the player uses this language code (for example de). Use for localized pictures or animations. "
              "Translate screen text in the project's language files."),
        value("screen.lines", "Lines of the game", "Screen", LogicFn::ScreenLines, {},
              {{"players", "Players", T::Number}, {"messages", "Messages", T::Number}, {"chat", "Chat lines", T::Number},
               {"list", "List key held", T::Bool}, {"typing", "Typing", T::Bool}, {"bottom", "Messages end", T::Number}},
              "How many players are in the list of the match (computer players too), messages of the game are shown "
              "and lines of the chat there are (the last eight); whether the player holds the key of the list of the "
              "players (not while building), types in the chat, and where the messages of the game end (units "
              "from the bottom: above health and stamina). To draw them yourself: \"Draw a line of the game\" in the "
              "look of the game, or \"Draw text\" with {player}, {message} or {chat} in its text - each takes a "
              "number as the place (from 1; messages and chat: 1 = the newest) and writes that name or line; {server} "
              "names the server. Then leave out parts 6, 7 and 8 of the built-in HUD (12 keeps the line where the chat "
              "is typed)."),
        action("screen.draw_line", "Draw a line of the game", "Screen", LogicFn::ScreenDrawLine,
               {{"list", "List", T::Number, 1}, {"place", "Place", T::Number, 1}, {"x", "x", T::Number, 8},
                {"y", "y", T::Number, 70}, {"anchor", "Anchor", T::Number, 1}, {"width", "Width", T::Number, 420},
                {"size", "Size", T::Number, 1}},
               {{"height", "Height", T::Number}, {"shown", "Shown", T::Bool}},
               "Draws a line of a list of the game in its look: list 1 = a player of the list of the match (its color, "
               "its name, its race and side at the right end of the width; the own one lit), 2 = a message of the game, "
               "3 = a line of the chat (who wrote it in its color, the text broken into lines within the width). "
               "Messages and chat lines fade out as in the game. Place from 1 (messages and chat: 1 = the newest). "
               "Height: units it took (0: there is none, or it has faded) - stack the lines with it. Anchor like the "
               "number pad (1 = bottom left: the newest at the bottom, the next above it)."),
        value("screen.player", "Player in the list", "Screen", LogicFn::ScreenPlayer, {{"place", "Place", T::Number, 1}},
              {{"exists", "There is one", T::Bool}, {"me", "It is me", T::Bool}, {"computer", "Computer", T::Bool},
               {"color", "Color", T::Number}, {"number", "Number", T::Number}},
              "The player at this place of the list of the match (from 1): whether there is one, whether it is the own "
              "player, a computer player, its color as a number (1 to 12, the colors of the names) and its number (as "
              "\"Number of the player\" of the rules: entry number + 1 of a list they keep per player). \"Draw text\" "
              "with {player} and the place as its number writes the name."),
        value("screen.sky", "Time and weather", "Screen", LogicFn::ScreenSky, {},
              {{"hour", "Hour", T::Number}, {"clouds", "Clouds", T::Number}, {"wind", "Wind", T::Number}},
              "The time of day as hours (0..24; {m:ss} of hour x 60 writes it as a clock) and how cloudy and windy it "
              "is (0..1)."),
        value("screen.figures", "Figure choice", "Screen", LogicFn::ScreenFigures, {},
              {{"open", "Open", T::Bool}, {"count", "Count", T::Number}, {"shown", "Shown", T::Number},
               {"own", "Own", T::Number}, {"vehicles", "Vehicles", T::Bool}},
              "The choice of a figure of the own character (\"figure choice\": the templates \"Figure\" of the project): "
              "whether it is open now (at the start, and while the player changes the figure), how many figures there "
              "are to choose, which one is shown (from 1: the arrow keys move it, 1 to 9 pick one, jump chooses it) and "
              "which one the player plays with (0 = none yet); \"Vehicles\": the character drives. Draw the choice "
              "while it is open: the names with {figure} and {figure_text} in a text (the number is the place)."),
        value("screen.marks", "Marks of the match", "Screen", LogicFn::ScreenMarks, {},
              {{"count", "Count", T::Number}, {"rest", "Rest", T::Number}},
              "In a world in 3D during a match: how many health bars there are to draw (enemies within 30 m of the "
              "camera that live, damaged structures nearby) and whether the own figure can rest: 1 = it can lie down "
              "in a structure to rest in ({key use} names the key), 2 = it lies there. The rune \"Marks\" of the package "
              "\"Standard\" draws them (\"Hud\" uses it)."),
        value("screen.actions", "Actions of the match", "Screen", LogicFn::ScreenActions, {},
              {{"gather", "Gather", T::Number}, {"craft", "Craft", T::Number}, {"build", "Build", T::Number},
               {"pouch", "Pouch at", T::Number}},
              "How the buttons of the actions of a match look: 0 = the project has none (no gathering spots, recipes "
              "or structures players place), 1 = it can be done, 2 = it asks for it (a recipe can be made by hand), 3 = "
              "it is on (the build mode), 4 = not now (the match is over). Pouch at: the left edge of the pouch of "
              "resources (part 3 of the built-in HUD; units from the left). A rune that reads this node draws the bar "
              "itself: the game leaves its own out. {key use}, {key character} and {key build} name the keys."),
        value("screen.vitals", "Health and quick bar", "Screen", LogicFn::ScreenVitals, {},
              {{"shown", "Shown", T::Bool}, {"quick_bar", "Quick bar", T::Bool}, {"x", "x", T::Number},
               {"y", "y", T::Number}, {"width", "Width", T::Number}, {"stamina_y", "Stamina y", T::Number}},
              "Where health, stamina and the quick bar of the own figure stand, as the game lays them out: the health "
              "bar at x, y (units from the top left) and this wide, the stamina at Stamina y below it. Shown: they "
              "belong in the picture now (not while a figure is chosen). Quick bar: there are slots (none in a side "
              "view, where only the health is shown). \"Own health\" and \"Own stamina\" say how full they are, \"Slot of "
              "the quick bar\" what lies in a slot. A rune that reads this node draws them itself: the game leaves out "
              "part 1 of its HUD and puts the messages of the game above them."),
        value("screen.quick_slot", "Slot of the quick bar", "Screen", LogicFn::ScreenQuickSlot,
              {{"place", "Place", T::Number}},
              {{"item", "Item", T::Item}, {"count", "Count", T::Number}, {"x", "x", T::Number}, {"y", "y", T::Number},
               {"size", "Size", T::Number}},
              "A slot of the quick bar: place 0 is the hand (what the figure holds), 1 to 6 the slots the keys 1 to 6 "
              "choose ({key hotbar1} names the key). Its item (none: no item) and how many, its top left corner "
              "(units from the top left) and its edge. An item icon of the size 3 fills it but for a margin of 5."),
        value("screen.pouch", "Pouch of resources", "Screen", LogicFn::ScreenPouch, {},
              {{"count", "Count", T::Number}, {"x", "x", T::Number}, {"y", "y", T::Number}, {"width", "Width", T::Number},
               {"height", "Height", T::Number}},
              "The resources of the match the player carries (during a match all of them, else those "
              "there are of): how many rows and the box around them (units from the top left), at the bottom right. A "
              "rune that reads this node draws the pouch itself: the game leaves out its own (part 3), its action bar "
              "stays left of it."),
        value("screen.pouch_slot", "Resource of the pouch", "Screen", LogicFn::ScreenPouchSlot,
              {{"place", "Place", T::Number, 1}},
              {{"item", "Item", T::Item}, {"amount", "Amount", T::Number}, {"x", "x", T::Number}, {"y", "y", T::Number},
               {"text_x", "Text x", T::Number}, {"text_y", "Text y", T::Number}},
              "A row of the pouch (from 1): the resource, how much of it the player has, where its icon stands (size "
              "2, units from the top left) and where its amount is written."),
        value("screen.aim", "Target ahead", "Screen", LogicFn::ScreenAim, {},
              {{"shown", "Shown", T::Bool}, {"kind", "Kind", T::Number}, {"share", "Share", T::Number},
               {"problem", "Missing", T::Bool}, {"hit", "Hit", T::Bool}, {"plant", "Plant in reach", T::Bool}},
              "What the cross in the middle of the picture aims at. Shown: there is a cross now (a world in 3D, the own "
              "figure lives). Kind: 0 nothing, 1 a thing to gather or pick up, 2 an enemy, 3 a plant to fell (Share: how "
              "far it is felled). {target} in a text names it, {target_hint} says what the player can do with it; "
              "Missing: the hint says what is missing (a tool). Hit: the own blow hit just now (a quarter of a second). Plant "
              "in reach: the tool in the hand reaches one it can fell (also when a piece or a gathering spot in front of it is "
              "named). A rune that reads this node draws the cross itself: the game leaves its own out (part 11 keeps the names "
              "and damage numbers)."),
        value("screen.aim_doing", "What the key does ahead", "Screen", LogicFn::ScreenAimDoing, {},
              {{"doing", "Doing", T::Number}, {"count", "Count", T::Number}, {"of", "Of", T::Number}},
              "What a key of the player does at the target of the cross, to word the hint of \"Target ahead\" oneself "
              "({key use}, {key attack} name the keys): 0 nothing, 1 pick up (Count: how much it gives), 2 chop a "
              "felled trunk into pieces (Count: blows), 3 mine (Count of Of: blows done), 4 attack, 5 fell a plant (Count: "
              "blows left), 6 use an object of the map (its hint in the inspector)."),
        value("screen.build", "Build mode", "Screen", LogicFn::ScreenBuild, {},
              {{"open", "On", T::Bool}, {"problem", "Not possible", T::Bool}, {"cost", "Costs", T::Bool},
               {"back", "Gives back", T::Bool}},
              "Whether the player is in the build mode, whether the structure cannot stand where it would, whether it "
              "costs something and whether tearing down the one in front gives something back. {build_name}, {build_cost} and {build_problem} in a text name the structure, its "
              "cost and why it cannot stand there, {build_back} what comes back for the structure in front. "
              "A rune that reads this node draws the build mode itself: the game leaves its own panel out."),
        action("screen.action_icon", "Draw an action icon", "Screen", LogicFn::ScreenActionIcon,
               {{"icon", "Icon", T::Number, 1}, {"x", "x", T::Number}, {"y", "y", T::Number}, {"size", "Size", T::Number, 2},
                {"anchor", "Anchor", T::Number, 7}, {"faded", "Faded", T::Bool}},
               {},
               "An icon of the actions of a match in pixels: 1 = gather, 2 = craft, 3 = build (size: screen pixels per "
               "pixel of the icon, times the scale of the interface; 12 pixels wide). Faded: pale, as what is not "
               "possible now. Anchor like the number pad."),
        value("screen.mark", "Mark of the match", "Screen", LogicFn::ScreenMark, {{"place", "Place", T::Number, 1}},
              {{"exists", "There is one", T::Bool}, {"x", "x", T::Number}, {"y", "y", T::Number},
               {"share", "Share", T::Number}, {"kind", "Kind", T::Number}},
              "A health bar of \"Marks of the match\" (place from 1): where it stands in the picture (units of the "
              "interface from the top left: the middle of the bar), its share of health and of what: 1 = an enemy, 2 "
              "= a structure that stands free, 3 = a structure in the grid (a wall)."),
        value("screen.figure", "Figure to choose", "Screen", LogicFn::ScreenFigure, {{"place", "Place", T::Number, 1}},
              {{"exists", "There is one", T::Bool}, {"seen", "In the picture", T::Bool}, {"x", "x", T::Number},
               {"y", "y", T::Number}},
              "A figure of the choice (place from 1). While the choice is open in a world in 3D the figures stand in a "
              "row in front of the camera: x and y say where the feet of this one are in the picture (units of the "
              "interface from the top left, for anchor 7), so a card can stand below it. On a map in 2D they are not in "
              "the picture - \"Draw a figure to choose\" draws its picture."),
        action("screen.choose_figure", "Choose a figure", "Screen", LogicFn::ScreenChooseFigure,
               {{"place", "Place", T::Number, 1}}, {},
               "The player plays with the figure at this place of the choice (e.g. a click on its card); closes the "
               "choice. The server checks that the character offers it."),
        value("screen.races", "Races to choose", "Screen", LogicFn::ScreenRaces, {},
              {{"count", "Count", T::Number}, {"own", "Own", T::Number}},
              "The races of the project (templates \"Race\") the player can play with: how many there are (0 = the "
              "project has none, or the character does not say \"choose race\") and which one the own figure is (place from 1). {race} and {race_text} in a text name "
              "one and what sets it apart (the number is the place)."),
        action("screen.choose_race", "Choose a race", "Screen", LogicFn::ScreenChooseRace,
               {{"place", "Place", T::Number, 1}}, {},
               "The player plays with the race at this place of \"Races to choose\" from now on (e.g. a click on its "
               "button in the menu). The server checks that the project offers it."),
        value("screen.sides", "Sides to choose", "Screen", LogicFn::ScreenSides, {},
              {{"count", "Count", T::Number}, {"own", "Own", T::Number}},
              "The sides of the match (templates \"Faction\", when the project names \"sides factions\"): how many "
              "there are (0 = none, or the character does not say \"choose side\") and on which one the player fights (place from 1). {side} and {side_text} in a "
              "text name one and its description (the number is the place)."),
        action("screen.choose_side", "Choose a side", "Screen", LogicFn::ScreenChooseSide,
               {{"place", "Place", T::Number, 1}}, {},
               "The player fights for the side at this place of \"Sides to choose\" from now on: the server moves "
               "them to its camp (as \"Put player on a side\" of the rules)."),
        action("screen.show_figure", "Show a figure", "Screen", LogicFn::ScreenShowFigure,
               {{"place", "Place", T::Number, 1}}, {},
               "Shows the figure at this place of the choice (e.g. the mouse over its card): the one jump chooses."),
        action("screen.draw_figure", "Draw a figure to choose", "Screen", LogicFn::ScreenDrawFigure,
               {{"place", "Place", T::Number, 1}, {"x", "x", T::Number}, {"y", "y", T::Number},
                {"size", "Size", T::Number, 4}, {"anchor", "Anchor", T::Number, 5}},
               {},
               "Draws the picture of a figure of the choice as it stands (its own picture in 2D or the built-in one of "
               "its look; size: screen pixels per pixel of the picture, times the scale of the interface). Only on a "
               "map in 2D - in a world in 3D the figures stand in the world. Anchor like the number pad."),
    };
}

// Where each node works: the camera, character and HUD nodes only in a rune of that kind; flow, variables and math
// in all of them; everything else asks or changes the match (server)
void assignDomains(std::vector<NodeDef>& catalog) {
    for (NodeDef& def : catalog) {
        const std::string_view key = def.key, category = def.category;
        if (key.starts_with("camera.")) def.domain = NodeDomain::Camera;
        else if (key.starts_with("character.")) def.domain = NodeDomain::Character;
        else if (key.starts_with("screen.")) def.domain = NodeDomain::Screen;
        else if (key == "scene.count" || key == "scene.object" || key == "scene.ground") def.domain = NodeDomain::MatchAndScreen;
        else if (key == "flow.for_each_player" || key == "flow.call_script" || key == "flow.start_timer" || key == "flow.stop_timer") def.domain = NodeDomain::Match;
        else if (key == "event.custom" || key == "event.run" || category == "Flow" || category == "Variables" || category == "Math" ||
                 category == "Comparison" || category == "Vectors" || category == "Places")
            def.domain = NodeDomain::Any;
    }
}
// lang-table-end
} // namespace

std::span<const NodeDef> nodeCatalog() {
    static const std::vector<NodeDef> catalog = [] {
        std::vector<NodeDef> all = buildCatalog();
        assignDomains(all);
        return all;
    }();
    return catalog;
}

const char* oldSettingNode(std::string_view key) {
    if (key == "match.setting_rounds") return "Rounds";
    if (key == "match.setting_difficulty") return "Difficulty";
    if (key == "match.setting_prepare") return "Preparation time";
    return nullptr;
}

std::string currentNodeKey(std::string_view key) {
    if (key == "hud.screen") return "screen.size";
    if (key.starts_with("hud.")) return "screen." + std::string(key.substr(4));
    if (key == "enemy.place_village") return "enemy.place_spawn";
    return std::string(key);
}

const NodeDef* findNodeDef(std::string_view key) {
    if (key == "player.all_to_beds") key = "player.all_to_start"; // (its key in older rune files)
    if (oldSettingNode(key)) key = "match.setting";
    const bool older = key.starts_with("hud.") || key == "enemy.place_village";
    const std::string current = older ? currentNodeKey(key) : std::string();
    if (older) key = current;
    for (const NodeDef& def : nodeCatalog())
        if (key == def.key) return &def;
    return nullptr;
}
