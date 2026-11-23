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
    case PinType::Place: return trKey("Place");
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
    static const char* const kOne[] = {trKey("Out")};
    static const char* const kBranch[] = {trKey("True"), trKey("False")};
    static const char* const kSequence[] = {trKey("Then 1"), trKey("Then 2"), trKey("Then 3")};
    static const char* const kLoop[] = {trKey("Loop"), trKey("Done")};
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
        event("event.all_ready", "All players are ready", LogicEvent::AllReady, {}, {},
              "Everyone voted \"ready\" in a phase of the kind setup or preparation."),
        event("event.player_joined", "Player joined", LogicEvent::PlayerJoined, {},
              {{"player", "Player", T::Player}}, "A player is new in the match."),
        event("event.player_defeated", "Player was defeated", LogicEvent::PlayerDefeated, {},
              {{"player", "Player", T::Player}}, "A player has no health left."),
        event("event.enemy_defeated", "Enemy was defeated", LogicEvent::EnemyDefeated, {{"template", "Template", T::Template}},
              {{"enemy", "Enemy", T::Enemy}, {"player", "Player", T::Player}, {"template", "Template", T::Template}},
              "A player defeated an enemy (template empty = any enemy)."),
        event("event.wave_defeated", "All enemies are defeated", LogicEvent::WaveDefeated, {}, {},
              "Of a started wave nobody is alive any more and nobody else follows."),
        event("event.nexus_hit", "Nexus is hit", LogicEvent::NexusHit, {}, {{"health", "Health", T::Number}},
              "An enemy hit the nexus; health = what it has left."),
        event("event.nexus_destroyed", "Nexus is destroyed", LogicEvent::NexusDestroyed, {}, {},
              "The nexus has no health left."),
        event("event.timer", "Timer runs out", LogicEvent::Timer, {{"name", "Name", T::Text}}, {{"name", "Name", T::Text}},
              "A timer set with \"Start timer\" has run out."),
        event("event.player_fell", "Player fell off", LogicEvent::PlayerFell, {},
              {{"player", "Player", T::Player}},
              "Side view: a player fell below the height \"Abyss\" of the play style."),
        event("event.goal_reached", "Player reaches the nexus", LogicEvent::GoalReached, {},
              {{"player", "Player", T::Player}}, "Side view: a player arrived at the nexus (goal of the level)."),
        event("event.picked_up", "Player picks something up", LogicEvent::PickedUp, {},
              {{"player", "Player", T::Player}, {"kind", "Kind", T::Number}},
              "A player touched a pickup of the map (kind 0 = jump spring). It comes back after 20 s."),
        event("event.volume_entered", "Player enters a volume", LogicEvent::VolumeEntered, {{"volume", "Volume##box", T::Text}},
              {{"player", "Player", T::Player}, {"volume", "Volume##box", T::Text}},
              "A player walked into a volume of the map (object \"Volume\" in the scene). Volume = the name of that "
              "object, empty = any volume."),
        event("event.volume_left", "Player leaves a volume", LogicEvent::VolumeLeft, {{"volume", "Volume##box", T::Text}},
              {{"player", "Player", T::Player}, {"volume", "Volume##box", T::Text}},
              "A player walked out of a volume of the map (name of the object, empty = any). A defeated player does not "
              "count as leaving."),
        flow("event.custom", "Custom event", "Events", K::CustomEvent, {{"name", "Name", T::Text}}, {},
             "Start of a flow of your own; \"Trigger custom event\" with the same name starts it."),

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
             "Starts all nodes \"Custom event\" with this name and then continues here."),
        action("flow.start_timer", "Start timer", "Flow", LogicFn::StartTimer,
               {{"name", "Name", T::Text}, {"seconds", "Seconds", T::Number, 10}, {"repeat", "Repeat", T::Bool}}, {},
               "After this many seconds the event \"Timer runs out\" comes (with Repeat again and again)."),
        action("flow.stop_timer", "Stop timer", "Flow", LogicFn::StopTimer, {{"name", "Name", T::Text}}, {},
               "The timer no longer runs out."),

        // -------------------------------------------------------------------------------------------- Variables
        flow("variable.get", "Variable", "Variables", K::GetVariable, {}, {}, "Value of a variable of the game mode."),
        flow("variable.set", "Set variable", "Variables", K::SetVariable, {}, {}, "Gives the variable a value."),
        flow("variable.change", "Change variable", "Variables", K::ChangeVariable, {}, {},
             "Adds an amount to the variable (negative: subtracts)."),

        // ----------------------------------------------------------------------------------------------- Match
        action("match.set_phase", "Change phase", "Match", LogicFn::SetPhase,
               {{"phase", "Phase", T::Phase}, {"duration", "Duration", T::Number, -1}}, {},
               "Changes the phase. Duration in seconds, -1 = without a time limit. The ready votes start anew."),
        value("match.phase", "Current phase", "Match", LogicFn::CurrentPhase, {}, {{"phase", "Phase", T::Phase}}, ""),
        math("match.phase_is", "Phase is", "Match", LogicOp::Equal, {{"phase", "Phase", T::Phase}, {"is", "Is", T::Phase}},
             {truth}, "True if both phases are the same (e.g. Current phase and attack)."),
        value("match.seconds_left", "Time left of the phase", "Match", LogicFn::PhaseSecondsLeft, {}, {{"seconds", "Seconds", T::Number}},
              "Seconds until the end of the phase, -1 = without a time limit."),
        action("match.announce", "Message to everyone", "Match", LogicFn::Announce, {{"text", "Text", T::Text}, {"number", "Number", T::Number}},
               {}, "Line in the chat of all players. {} in the text is replaced by the number."),
        action("match.log", "Into the server log", "Match", LogicFn::LogLine,
               {{"text", "Text", T::Text}, {"number", "Number", T::Number}}, {}, "Line in the output of the server. {} = the number."),
        value("match.setting_rounds", "Setting: rounds", "Match", LogicFn::SettingRounds, {},
              {{"rounds", "Rounds", T::Number}}, "Number of rounds from the world settings (5, 10, 15, 20)."),
        value("match.setting_difficulty", "Setting: difficulty", "Match", LogicFn::SettingDifficulty, {},
              {{"factor", "Factor", T::Number}}, "Factor from the world settings (0.75 / 1 / 1.3 / 1.6)."),
        value("match.setting_prepare", "Setting: preparation time", "Match",
              LogicFn::SettingPrepareSeconds, {}, {{"seconds", "Seconds", T::Number}}, "From the world settings (120..300 s)."),

        // ---------------------------------------------------------------------------------------------- Player
        value("player.count", "Number of players", "Players", LogicFn::PlayerCount, {}, {{"count", "Count", T::Number}}, ""),
        action("player.heal_all", "Heal all players", "Players", LogicFn::HealAllPlayers,
               {{"defeated_too", "Defeated too", T::Bool, 1}}, {}, "Full health; with \"Defeated too\" these get up again at once."),
        action("player.all_to_beds", "All players to their beds", "Players", LogicFn::AllPlayersToBeds, {}, {},
               "Puts all living players at their bed (without a bed at the nexus)."),
        action("player.heal", "Heal player", "Players", LogicFn::HealPlayer, {{"player", "Player", T::Player}}, {}, ""),
        action("player.give", "Give item", "Players", LogicFn::GiveItem,
               {{"player", "Player", T::Player}, {"item", "Item", T::Item, 0, "Gold"}, {"count", "Count", T::Number, 1}}, {}, ""),
        action("player.give_all", "Give item to everyone", "Players", LogicFn::GiveItemToAll,
               {{"item", "Item", T::Item, 0, "Gold"}, {"count", "Count", T::Number, 1}}, {}, ""),
        value("player.health", "Health of the player", "Players", LogicFn::PlayerHealth, {{"player", "Player", T::Player}},
              {{"health", "Health", T::Number}}, ""),
        value("player.place", "Place of the player", "Players", LogicFn::PlayerPlace, {{"player", "Player", T::Player}},
              {{"place", "Place", T::Place}}, ""),

        // ----------------------------------------------------------------------------------------------- Enemies
        action("enemy.start_wave", "Start wave", "Enemies", LogicFn::StartWave,
               {{"template", "Template", T::Template}, {"count", "Count", T::Number, 3}, {"spacing", "Spacing", T::Number, 1.5}, {"health", "Health", T::Number},
                {"damage", "Damage", T::Number}, {"nexus_damage", "Damage to the nexus", T::Number}, {"speed", "Speed", T::Number}},
               {},
               "This many enemies march one after the other (spacing in s) from the enemy village to the nexus. Health, "
               "damage and speed: 0 = as in the template."),
        action("enemy.place_village", "Place enemy village", "Enemies", LogicFn::PlaceVillage,
               {{"index", "Index", T::Number, 1}}, {{"place", "Place", T::Place}},
               "Puts the village behind the border of the player area; the direction follows from world and index."),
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
        action("player.to_start", "Put player at the start", "Players", LogicFn::SendPlayerToStart,
               {{"player", "Player", T::Player}}, {},
               "Puts the player with full health at the start point of the map (without a bed) - also a defeated one."),
        action("player.give_power", "Give power", "Players", LogicFn::GivePower,
               {{"player", "Player", T::Player}, {"power", "Power", T::Number, 1}, {"seconds", "Seconds", T::Number}}, {},
               "Side view: power 1 = double jump (a second jump in the air). Seconds 0 = until it "
               "is taken."),
        action("player.take_powers", "Take powers", "Players", LogicFn::TakePowers,
               {{"player", "Player", T::Player}}, {}, "The player loses all powers."),
        action("player.hurt", "Hurt player", "Players", LogicFn::HurtPlayer,
               {{"player", "Player", T::Player}, {"damage", "Damage", T::Number, 10}}, {},
               "Takes health from the player (armor does not count); at 0 they are defeated."),
        action("player.defeat", "Defeat player", "Players", LogicFn::DefeatPlayer, {{"player", "Player", T::Player}}, {},
               "The player loses all health at once and is defeated (then \"Player was defeated\" runs)."),
        value("player.in_volume", "Player is in the volume", "Players", LogicFn::PlayerInVolume,
              {{"player", "Player", T::Player}, {"volume", "Volume##box", T::Text}}, {{"result", "Result", T::Bool}},
              "Whether the player stands in a volume of the map with this name right now (e.g. asked by a timer)."),
        value("template.property", "Property of the template", "Enemies", LogicFn::TemplateProperty,
              {{"template", "Template", T::Template}, {"property", "Property", T::Text, 0, "health"}}, {{"value", "Value", T::Number}},
              "Value of a property (also a custom one) from the template, e.g. health or Gold."),

        // ------------------------------------------------------------------------------------------------ Nexus
        value("nexus.health", "Health of the nexus", "Nexus", LogicFn::NexusHealth, {}, {{"health", "Health", T::Number}}, ""),
        action("nexus.set_health", "Set health of the nexus", "Nexus", LogicFn::SetNexusHealth,
               {{"health", "Health", T::Number, 100}}, {}, "0..100."),
        action("nexus.movable", "Nexus movable", "Nexus", LogicFn::SetNexusMovable, {{"allowed", "Allowed", T::Bool, 1}}, {},
               "Whether the players may move the nexus (once per match)."),
        value("nexus.place", "Place of the nexus", "Nexus", LogicFn::NexusPlace, {}, {{"place", "Place", T::Place}}, ""),

        // ---------------------------------------------------------------------------------------------- Math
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
    };
}
// lang-table-end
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
