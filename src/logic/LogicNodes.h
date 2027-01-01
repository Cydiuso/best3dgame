#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Visual logic: catalog of the nodes from which game rules are put together in the editor.
//
// Guidelines (so the logic costs nothing in the game):
// - A graph is compiled into flat bytecode when loading (LogicProgram.h) – at runtime there are no nodes, no names and
// no memory allocations anymore.
// - The rules of a match only run when something happens (event nodes), never per frame, and only where the rules are
// decided (on the server; the single-player game has its server inside the game).
// - Three small exceptions run more often, each one program of a few dozen instructions (microseconds):
//   the graph of a camera rune (NodeDomain::Camera, game/CameraGraph.h) and that of a screen rune (NodeDomain::Screen,
//   game/ScreenGraph.h) per frame on the client – they only read what the client knows anyway and only set the camera or
//   draw the HUD, they decide nothing about the game; and the graph of a character rune (NodeDomain::Character,
//   rules/CharacterGraph.h) per simulation step of a player, on the server and in the prediction of the client with
//   the same code and the same state (its variables travel in PlayerState::memory).
// - Nodes are large, finished building blocks ("start wave", "heal all players"). What runs per tick over many things
// (enemy AI, pathfinding, movement, combat) stays C++ and is only triggered and configured by the graph.
//
// New nodes: an entry in LogicNodes.cpp; if it needs the game world, add a LogicFn or LogicEvent and its implementation
// in server/ServerLogic.cpp.
// Type of a pin. Only equal types can be connected.
enum class PinType : uint8_t {
    Exec,     // control flow: in which order actions run
    Number,   // number
    Bool,     // truth (true/false)
    Text,     // text (only fixed in the node, e.g. the name of a timer or a message)
    Player,   // a player
    Enemy,    // an enemy
    Template, // template (asset with properties, Project.h)
    Phase,    // phase of the match
    Item,     // item
    Setting,  // setting of the worlds of the project (Project.h ProjectSetting)
    Place,    // place on the map (x, z in m)
    Vector,   // point or direction in space (x, y, z in m; y = up)
};
const char* pinTypeName(PinType type);
// Registers per value (place: x and z)
constexpr int pinSlots(PinType type) {
    return type == PinType::Exec ? 0 : type == PinType::Place ? 2 : type == PinType::Vector ? 3 : 1;
}
// The value is stored as text in the node (name), the number for it only results when compiling
constexpr bool pinIsNamed(PinType type) {
    return type == PinType::Text || type == PinType::Template || type == PinType::Phase || type == PinType::Item ||
           type == PinType::Setting;
}
// These types cannot be entered as fixed values: the pin must be connected
constexpr bool pinNeedsLink(PinType type) {
    return type == PinType::Player || type == PinType::Enemy || type == PinType::Place || type == PinType::Vector;
}
// Where a node works: in the rules of a match (server), in the graph of a camera rune (client, per frame), of a
// character rune (per simulation step, server and prediction), of a screen rune (client, per frame) or in all of them
// (math, flow, variables). The compiler refuses nodes of another side
enum class NodeDomain : uint8_t { Match, Camera, Character, Screen, Any, MatchAndScreen };
const char* nodeDomainError(NodeDomain side); // text of the error for a node that does not belong on this side

enum class NodeKind : uint8_t {
    Event,          // start of a rule: "when this happens" (inputs are filters, outputs the details)
    CustomEvent,    // custom event (name in the node), triggered by the node "Trigger custom event". It may take values
                    // and give some back (LogicNode::param, logic/LogicGraph.h EventValues): outputs of this node
    Action,         // does something, then continues at the exec output
    Pure,           // only computes (no flow): evaluated when an action needs the value
    Table,          // reads the templates of the project (NodeDef::code = TableRead): the compiler makes a table of it
    Formula,        // computes a line of arithmetic (LogicNode::param, logic/LogicFormula.h): like Pure, pins from the text
    Branch,         // branch: true / false
    Sequence,       // sequence: then 1, then 2, then 3 one after the other
    ForEachPlayer,  // loop over all players
    Repeat,         // loop N times
    Layout,         // an area of a screen rune: its flow runs inside it, once per cell (logic/ScreenLayout.h)
    Trigger,        // trigger a custom event: its inputs are the values the event takes, its outputs those it gives back
    GiveBack,       // sets the values a custom event gives back, then continues
    GetVariable,    // read a variable (LogicNode::param = name)
    SetVariable,    // set a variable
    ChangeVariable, // change a number variable by an amount
    GetEntry,       // read an entry of a list (a variable with several entries; LogicNode::param = name)
    SetEntry,       // set an entry of a list
    // A rune as a building block (LogicNode::param = path of the rune; logic/LogicGraph.h RunePart):
    RunRune,        // run that rune: its inputs are set from the pins, its flows "This rune is run" run, its outputs
                    // are read - the pins are the variables the rune marks as input and output
    RunEntry,       // start of a flow in the rune that is run (LogicNode::param = its own path, set when the graphs
                    // are put together: Project::graphOf)
    RunExit,        // in the rune that is run: runs what its caller connected at the flow pin with this name (the
                    // name is the fixed value of the node, LogicNode::param = its own path as for RunEntry), then
                    // continues. Every name is a flow output of "Run a rune" (LogicGraph::execOutputs); while it
                    // runs, the outputs of that node have the values the rune has then
    CallScript,     // call a function a script of the match offers (LogicNode::param = "SCRIPT#FUNCTION",
                    // logic/Script.h): its inputs and outputs are the pins (LogicGraph::parts)
};
// The pins of the node are those of another rune or of a function of a script (LogicNode::param names it)
constexpr bool nodeRunsPart(NodeKind kind) { return kind == NodeKind::RunRune || kind == NodeKind::CallScript; }
// What a node of the kind Table reads (LogicGraph::templates)
enum class TableRead : uint16_t { Number, Text, Nth, Count, Place, Link };
// The node works on a variable of the graph (LogicNode::param names it)
constexpr bool nodeUsesVariable(NodeKind kind) {
    return kind == NodeKind::GetVariable || kind == NodeKind::SetVariable || kind == NodeKind::ChangeVariable ||
           kind == NodeKind::GetEntry || kind == NodeKind::SetEntry;
}

// Steps of the bytecode. From Add on: pure computation steps (evalLogicOp) that the compiler also computes when all
// inputs are fixed (constant folding).
enum class LogicOp : uint8_t {
    Return,
    Jump,           // target
    JumpIfNot,      // register, target
    JumpIfNegative, // register, target
    Call,           // target (until Return)
    CallAt,         // register that holds the target (an exit of a rune: RunExit; 0 = nothing connected)
    Address,        // target -> register (what a later CallAt calls)
    Native,         // function of the game world (LogicFn)
    CallScript,     // text of the script, text of its function, number of output values, input registers
    Move,
    Add, Sub, Mul, Div, Pow, Min, Max, Round, Floor, Ceil, Clamp,
    Greater, Less, GreaterEqual, LessEqual, Equal, NotEqual, And, Or, Not, Select,
    Distance, // places: ax, az, bx, bz
    Offset,   // place, direction (degrees, 0 = north), distance -> place
    MakePlace, PlaceX, PlaceZ,
    // Numbers (angles in degrees)
    Sin, Cos, Abs, Mod, Lerp,
    Noise,    // x, seed -> smooth random curve -1..1 (the same x gives the same value)
    Approach, // current, target, rate (1/s), seconds -> nearer to the target, independent of the frame rate
    Animation, // time (s), frames, frames per second, loop -> frame 1..frames
    // Vectors (three values each)
    MakeVector, VectorX, VectorY, VectorZ, VectorAdd, VectorSub, VectorScale, VectorLength, VectorLerp,
    VectorOffset, // point, yaw, pitch, forward, right, up -> point moved along the axes of this view direction
    Direction,    // yaw, pitch -> unit vector
    Angles,       // from, to -> yaw, pitch, distance (the direction in which "to" lies)
    // Lists (a variable with several entries in consecutive registers). The first two operands are no registers but
    // the first register of the list and its number of entries; the index counts from 1, outside the list an entry
    // reads 0 and is not written. Never folded by the compiler (the list changes while the rules run)
    Entry,        // first, count, index -> value
    SetEntry,     // first, count, index, value
};
constexpr int kLogicOpInputs = 8, kLogicOpOutputs = 4; // most values a computation step reads and writes
// Computes a pure step (LogicOp from Add on): in = inputs (kLogicOpInputs), out = result (kLogicOpOutputs)
void evalLogicOp(LogicOp op, const double* in, double* out);
int  logicOpOutputs(LogicOp op); // values it writes (place: 2, vector: 3)

// Events of the game world. Order of the details = outputs of the event node
enum class LogicEvent : uint8_t {
    MatchStart,     // new match (new world or restarted)
    PhaseBegin,     // phase
    PhaseTimeUp,    // phase
    PlayerJoined,   // player
    PlayerDefeated, // player, by (the player who hurt them last, -1 = none), by a player (0/1)
    EnemyDefeated,  // enemy, player (who defeated it), template
    WaveDefeated,   // no enemy is alive anymore and none is still coming
    StructureHit,   // name of the structure, health afterwards, enemy (rules/Structure.h)
    StructureDestroyed, // name of the structure, place
    StructureBuilt,     // player, template, place: a player placed a structure (build mode, "Let the player place ...")
    StructureTornDown,  // player, template, place: a player tore one down
    Timer,          // name
    PlayerFell,     // player (side view: fell below the abyss; a map without a ground: below the map)
    PickedUp,       // player, type (touched a pickup of the map)
    VolumeEntered,  // player, volume (name of a volume of the map, scene/Scene.h SceneVolume)
    VolumeLeft,     // player, volume
    // Graph of a camera rune (client):
    CameraFrame,    // seconds since the last frame, time (s)
    CameraSignal,   // name, number (sent by the rules of the match: node "Signal to the camera"; also the HUD graph)
    // Rules of a match, continued:
    PlayerAction,   // player, name (an action of the character: its key was pressed)
    DayBegins,      // the sun rises
    NightBegins,    // the sun sets
    EnemySpawned,   // enemy, template, guard (the map placed it at its spot)
    EnemySeesPlayer, // enemy, player, template (a player came within its attention)
    EnemyLosesPlayer, // enemy, template (nobody within its attention any more)
    EnemyHit,       // enemy, player, template, health (what it has left)
    EnemyThinks,    // enemy, template (twice per second per enemy, only if a rule asks for it)
    EnemyArrived,   // enemy, template (reached the place of its order)
    ObjectUsed,     // player, object (name of the object in the scene: the player pressed "use" at it)
    ObjectTouched,  // player, object (the player stands on it or in it)
    ObjectArrived,  // object (a movement of the logic is finished)
    ProjectileLanded, // player (who shot, -1 = an enemy), name, place
    // Graph of a character rune (per simulation step):
    CharacterStep,  // seconds of the step
    CharacterAction, // name (an action of the character was pressed in this step)
    // Graph of a screen rune (client):
    ScreenFrame,       // seconds since the last frame, time (s)
    // Rules of a match, continued:
    ProjectileHit,  // player (who shot), name, hit (the player it met; only computed if a rule asks)
    FigureChosen,   // player (confirmed the figure choice of their character: a figure, the car, a kart)
    ButtonPressed,  // player, name, number (clicked a button of the screen rune: node "Draw button")
    // Graph of a screen rune, continued (client):
    ScreenMenu,     // seconds since the last frame, time (s): every picture while the menu of the game is open
    ScreenTitle,    // seconds since the last frame, time (s): every picture of the title screen of a game started alone
    ScreenCharacter, // seconds since the last frame, time (s): every picture while the character view is open
    TextSubmitted,     // player, field name, number, length (letter codes available for this event)
    ScreenLoading,     // seconds since the last frame, time (s), share loaded (-1: unknown), another's game: while a world is joined
    TemplatesChanged,  // values of templates were changed while the match runs (rules and screen)
    Count,
};

// Functions of the game world (server/ServerLogic.cpp). Inputs and results as the pins of the node
enum class LogicFn : uint16_t {
    NextPlayer, // (previous or -1) -> next player or -1
    StartTimer, StopTimer,
    SetPhase, CurrentPhase, PhaseSecondsLeft, EndPhase, RestartMatch,
    Announce, LogLine,
    Setting,
    PlayerCount, HealAllPlayers, AllPlayersToStart, HealPlayer, GiveItem, GiveItemToAll, PlayerHealth, PlayerPlace,
    StartWave, PlaceEnemySpawn, SpawnEnemy, RemoveAllEnemies, EnemyCount, EnemyPlace, GuardCount, ResetGuards,
    SendPlayerToStart, GivePower, TakePowers, HurtPlayer,
    TemplateProperty,
    // Structures (rules/Structure.h; server/ServerStructures.cpp): things with health, known by their name
    PlaceStructure,     // template, place, name -> placed
    RemoveStructure,    // name
    StructureHealth,    // name -> health, maximum, exists
    SetStructureHealth, // name, health
    StructurePlace,     // name -> place
    PlayerPlaceStructure, // player, template -> placed: as if the player built it in front of themselves
    PlayerStructureCount, // player, template -> count: how many of this template belong to the player
    StartPlace, SetStartPlace, // where players start who have no other place
    Random,
    PlayerInVolume, DefeatPlayer,
    PlayerBackAfter,  // player, seconds: a defeated player comes back after these seconds
    SetCharacter, SetCamera,
    SendCameraSignal, // player, name, number -> event CameraSignal in the camera graph of that player
    // Graph of a camera rune (game/CameraGraph.cpp):
    CameraOfView,     // -> position, yaw, pitch, view angle: the camera the form of the rune gives
    FigurePosition,   // -> feet, eyes
    FigureView,       // -> yaw, pitch (where the player looks)
    FigureMotion,     // -> velocity, speed, on the ground
    FigureHealth,     // -> health, share 0..1
    SetCameraPose,    // position, yaw, pitch, roll, view angle
    // Rules of a match, continued (server/ServerLogic.cpp):
    MatchTime,        // -> seconds the server runs
    SetTimeOfDay, TimeOfDay, SetClouds, SetWind, SetRain, SetMist, StopClock,
    PlaySound,        // player, name, volume
    PlaySoundAt,      // place, name, volume (everyone hears it from there)
    PlayerValue, SetPlayerValue, ChangePlayerValue, // values of a player by name (resources, cooldowns, score)
    SetTeam, // player, team: who fights whom (0 = its faction, -1 = a team of its own)
    PlayerNumber, // player -> its number (slot on the server, the same as screen.player gives)
    BotBehavior,  // computer player: sight, hearing, memory, distance (share of range) from/to, aim spread (degrees)
    PlayerPosition, PlayerView, TeleportPlayer, PushPlayer,
    ItemCount, TakeItem,
    ShootProjectile,  // player, name, speed, damage, range, look (ProjectileLook)
    HurtEnemy, HurtEnemiesAround, EnemyHealth, NearestEnemy, NearestPlayer, RemoveEnemy,
    // Orders for an enemy (what it does until the next order; the movement itself stays C++)
    EnemyGoTo, EnemyPursue, EnemyFlee, EnemyAttackStructure, EnemyHold, EnemyAsUsual,
    EnemyShoot,       // enemy, player, name, speed, damage
    EnemySetSpeed, EnemySetStrength, EnemyRemember, EnemyRemembered,
    // Objects of the map the logic moves (server/ServerObjects.cpp)
    ObjectMove, ObjectTurn, ObjectShow, ObjectModel, ObjectPosition,
    // Graph of a character rune (rules/CharacterGraph.cpp):
    CharInput, CharActionHeld, CharMotion, CharView, CharStamina,
    CharSetSpeed, CharSetJump, CharSetGravity, CharJump, CharPush, CharUseStamina,
    // Graph of a screen rune (game/ScreenGraph.cpp):
    ScreenHealth, ScreenStamina, ScreenValue, ScreenMatch, ScreenItemCount, ScreenSize,
    ScreenText, ScreenBar, ScreenBox,
    ScreenEntry,                 // name, index -> value: an entry of a list of the rules shown "for a screen rune"
    ScreenButton,                // name, number, label, x, y, width, height, anchor, color, size, hit only ... steps -> hovered, clicked, focused
    ScreenImage,                 // image, x, y, width, height, anchor, color, opacity, turn, mirror, columns, rows, frame, pixel_art,
                                 // squash, squash direction
    ScreenCircle,                // x, y, size, anchor, color, opacity
    // Graphs on the client (camera, HUD): an action of the own character is held
    OwnActionHeld,
    // Rules of a match, continued (server/ServerRunes.cpp):
    TakePower, HasPower,      // player, power (numbered from 1, rules/SideScroller.h SidePower)
    SetBots, BotCount, IsBot, // computer players: count + character; -> count; player -> truth
    PlayerRank,               // player, name of a value -> rank among all players by that value (1 = the highest), of
    RoadProgress,             // player -> share of the road driven (0..1), m along it, m beside its middle
    PlayerSpeed,              // player -> m/s (forward, sideways)
    PlayerOnGround,           // player -> truth
    AnnouncePlayer,           // text, player, number: line in the chat with the name of the player
    // Graphs on the client (camera, HUD): motion and powers of the own figure
    OwnMotion,                // -> speed (m/s), forward (m/s), on the ground
    OwnPower,                 // power -> truth
    // Rules of a match, continued: the figure choice of the players (rules/PlayStyle.h figureChoices)
    HasChosen,                // player -> truth
    AllChosen,                // -> truth, how many humans are still choosing
    // Graph of a screen rune, continued (game/ScreenGraph.cpp): the menu a project draws itself (event ScreenMenu).
    // What these ask for the game does after the graph ran (ScreenGraph::takeCommands)
    ScreenOpenMenu, ScreenCloseMenu,
    ScreenPointer, // the mouse is a pointer while the screen asks for it in every picture
    ScreenOpenPage,           // page: 1 all options, 3 character, 4 debug panel, 5 key bindings
    ScreenLeave, ScreenQuit,  // leave the match (to the main menu), quit the program
    ScreenSession,            // -> online, hosting, players, ping (ms), paused
    ScreenMenuPage,           // -> the page of its menu the graph shows (0 = the first; Esc leads back to it)
    ScreenShowMenuPage,       // page
    ScreenColors,             // text, highlight, ground, border: the colors of buttons and settings
    ScreenSetting,            // setting (key), text, x, y, width, height, anchor -> there: a setting of the program
    ScreenAimDoing,           // -> doing, count, of: what a key does at the target of the cross (to word the hint)
    // Areas what a screen rune draws counts from (logic/ScreenLayout.h; NodeKind::Layout)
    ScreenArea,               // x, y, width, height, anchor, scale, fit, padding, color, opacity, radius, border, border
                              // color -> width, height
    ScreenStrip,              // side, size, gap -> width, height
    ScreenGrid,               // x, y, width, height, anchor, count, columns, cell width, cell height, gap, gap between
                              // rows, alignment, scroll, shown cell -> number, width, height
    ScreenLayoutNext,         // -> the next cell of the one opened last, 0 = it is over (written by the compiler)
    ScreenAreaSize,           // -> width, height of the area drawn in
    ScreenWheel,              // x, y, width, height, anchor -> notches: the mouse wheel over an area (a list that scrolls)
    ScreenSettingValue,       // setting (key) -> exists, switch, on, position, count: read a setting of the program
    ScreenChangeSetting,      // setting (key), step: one level up (+1) or down (-1); a switch flips
    ScreenSky,                // -> hour, clouds, wind
    SetPlayerFigure,          // player, place
    PlayerFigure,             // player -> place
    ScreenFigures,            // -> open, count, shown, own, vehicles: the figure choice of the own character
    ScreenFigure,             // place -> exists, in the picture, x, y: a figure to choose
    ScreenMarks,              // -> count, rest: the marks of a match in the picture
    ScreenActions,            // -> gather, craft, build, pouch: the action bar of a match
    ScreenBuild,              // -> open, problem, cost, back: the build mode
    ScreenActionIcon,         // icon, x, y, size, anchor, faded: an icon of the action bar
    ScreenRecipes,            // -> count, room: the recipes of the match (character view)
    ScreenRecipe,             // place -> exists, item, can, here: a recipe
    ScreenCraft,              // place: make it (the server checks)
    ScreenItemIcon,           // item, x, y, size, anchor, faded: the icon of an item
    ScreenRaces,              // -> count, own: the races the project offers (the own one's place)
    ScreenChooseRace,         // place: play with that race (the server checks)
    ScreenSides,              // -> count, own: the sides of the match (the own one's place)
    ScreenChooseSide,         // place: fight for that side (the server checks)
    ScreenMark,               // place -> exists, x, y, share, kind: a health bar above an enemy or a structure
    ScreenChooseFigure,       // place: choose it (closes the choice)
    ScreenShowFigure,         // place: show it (the one the keys move from)
    ScreenDrawFigure,         // place, x, y, size, anchor: its picture in 2D
    ScreenShowPart,           // part: a part of the built-in HUD is drawn in this picture (ScreenGraph::part)
    ScreenDrawPart,           // part, x, y, anchor, size: that part of the built-in HUD, placed by the graph
    ScreenDefeat,             // -> the own figure is defeated, seconds until it comes back
    ScreenLines,              // -> how many players are in the list, messages and chat lines there are
    ScreenPlayer,             // place in the list (from 1) -> there is one, it is me, computer, its color (number)
    ScreenDrawLine,           // list, place, x, y, anchor, width, size -> height, shown: a line in the look of the game
    // The title screen of a project (event ScreenTitle): what its entries ask the game to do
    ScreenStartWorld,         // name of the world (text; empty = the name of the project), others can join
    ScreenJoinServer,         // name of the text field that holds the address
    ScreenTextField,          // name, label, x, y, width, height, anchor -> Enter was pressed in it
    ScreenSaves,              // -> how many saved worlds of the project there are (the title screen)
    ScreenSave,               // place (from 1, last played first) -> there is one, how many players it knows
    ScreenContinueWorld,      // place, others can join: play that saved world on
    ScreenDeleteWorld,        // place: delete that saved world (its folder)
    ScreenTitleCamera,        // x, y, z, yaw, pitch: where the camera behind the title stands (m, degrees)
    // The HUD of a figure drawn by a rune (the game leaves its own parts out: ScreenGraph::drawsVitals, drawsPouch)
    ScreenVitals,             // -> shown, quick bar, x, y, width (health bar), stamina y
    ScreenQuickSlot,          // place (0 = the hand) -> item, count, x, y, size
    ScreenPouch,              // -> count, x, y, width, height: the pouch of resources
    ScreenPouchSlot,          // place -> item, amount, x, y, text x, text y
    ScreenAim,                // -> shown, kind, share, problem, hit, tree: what the cross in the middle aims at
    ScreenTextWidth,          // text, number, size, font, second number -> width (units): as "Draw text" would write it
    // Factions of the project (rules/Faction.h)
    SetPlayerFaction,         // player, faction (1 = the first template) - to its camp
    PlayerFaction,            // player -> its faction (1 = the first; 0 = the project has none)
    // A state of an image of a screen rune (a pixel picture's line "anim"): image, state, time -> its frame then
    ScreenImageFrame,
    // A ground of pixels of the map (world/PixelGround.h): a circle dug away -> how many pixels went
    CarveGround,              // place (vector), radius
    // The key bindings drawn by a rune (game/Bindings.h)
    ScreenKeys,               // -> sections, section, rows, waiting, clash, standard
    ScreenKeyRow,             // place -> exists, clash of key / alternative / gamepad
    ScreenKeyChange,          // place, slot: wait for the key of this place
    ScreenKeySection,         // step: show another section
    ScreenKeysStandard,       // all keys back to the standard
    HoldsItem,                // player, item -> whether it is in their hand (server)
    ScreenHoldsItem,          // item -> whether it is in the own hand (screen rune)
    HurtPlayerBy,             // player, damage, by (player): hurt, caused by another player
    GroundProbe,              // x, y, radius, depth -> solid, found, height (pixel ground)
    PlayerActionHeld,         // player, action name -> held
    ScreenGround,             // x, y, width, height, anchor, optional tint of dug areas, material override
    ScreenGamepad,            // -> used, left x, y, right x, y, left trigger, right trigger
    ScreenPointerPosition,    // -> x, y, available, secondary held, primary held, pressed, released, secondary pressed, mouse in use
    ScreenMusic,              // sound (project WAV), loudness: loop for this screen
    ScreenLanguage,           // language code -> whether the client uses this language
    ResetGround,              // height (m, 0 = as high as the map): restore the scene ground without restarting the match
    GroundSize,               // -> left, bottom, width, height (m) of the ground of pixels as it is now
    StepGroundBody,           // feet, velocity, dimensions and settings -> new feet, velocity and resting flag
    StepGroundBall,           // middle, velocity, radius and settings -> new middle, velocity, touching, strike, turned, resting
    ScreenSendButton,         // name, number -> the same single action channel as a clicked button
    StampGround,              // centre, horizontal and vertical radii, fill, roughness, seed -> changed pixels
    InputLetter,              // position -> character code in the submitted text
    ScreenSendText,           // name, number, text, number 1, number 2 -> the event of a submitted text, without a field
    ScreenEditText,           // named, editable field in a pointer HUD, populated from a numeric list
    OutlinePoint,             // x, y, corner -> points so far
    FillOutline,              // fill, roughness, seed -> changed pixels
    SkinOutline,              // skin, seed -> changed pixels
    BackOutline,              // fill, skin, roughness, seed -> changed pixels
    CarveBack,                // x, y, radius, roughness, seed -> changed pixels
    BackProbe,                // x, y -> whether there is a wall behind
    ClearCrumbs,              // area -> changed pixels
    StampPicture,             // bottom centre, size, frame, mirror -> filled pixels
    SaveCopy,                 // -> whether a copy of the world was kept (Server::saveCopy)
    // Moments of a match (Server::Moment): its ground of pixels, saved variables and random numbers
    KeepMoment,               // place
    ShowMoment,               // place -> whether there is one
    LeaveMoment,              // -> whether one was shown
    ForgetMoment,             // place
    ScreenSound,              // sound (project WAV), loudness, speed, side: local HUD effect
    ScreenVibrate,            // strong, weak, seconds: the gamepad of this player
    ScreenActionKey,          // action name -> kind, button (what the player presses for it, to draw a picture of it)
    // Any scene of the project as a plan (Scene.h sceneThing)
    LoadGround,               // scene -> loaded: its ground of pixels in place of that of the map
    SceneCount,               // scene, template or name -> how many of its objects are that
    SceneObject,              // scene, template or name, place -> found, position, width, height, faces left
    SceneGround,              // scene -> found, left, bottom, width, height of its ground of pixels
    SceneTried,               // scene -> whether the match was started to try it (editor, --try-scene)
    GroundContact,            // x, y, radius -> touching, direction, depth (a circle on the pixel ground)
    ScreenClouds,             // layered moving clouds with directional lighting
    ScreenWater,              // perspective water plane in front of or behind the play plane
    ScreenGroundSkin,         // skin, pattern, block size, colors, ...: how a skin of the ground in depth looks
    ScreenGroundRelief,       // eye, shape, colors, plants, models of the pixel ground in depth
    ScreenModel,              // a model of the project in the scene of the ground in depth
    ScreenGroundCamera,       // the eye turned about a point of the play plane
    ScreenGroundScatter,      // models strewn over the rock of that scene
    ScreenGroundShock,        // the pressure of an explosion shakes what grows in that scene
    ScreenCascade,            // a sheet of falling water in that scene
    ScreenSpray,              // foam and mist where it lands
    ScreenLoop,               // sound (project WAV), loudness, speed: sounds on while it is asked for in every picture
    ScreenSpeech,             // sound (project WAV), loudness, speed -> playing, level, seconds: one clip in the language of the player
    ScreenDepthPoint,         // a point of that scene -> its place on the screen, how large things are there
    ScreenGroundDebris,       // pieces of a removed area of the pixel ground
    ScreenFire,               // a burning fire that follows the pixel ground below it
    ScreenScorch,             // a burnt place on the pixel ground
    ScreenLight,              // a light on the pixel ground and in the near water
    LetJoin,                  // others can join (server)
    TellSearchers,            // four numbers for those who look for a game (net/Discovery.h)
    ScreenNetworkGames,       // -> how many games of the project were found in the own network, whether they can be looked for
    ScreenNetworkGame,        // place -> exists, players, most players, hosted, four numbers of its rules, can be joined
    ScreenJoinGame,           // place: join that game
    ScreenFriends,            // -> is there a service for friends, how many are online, whether they can be invited now
    ScreenFriend,             // place -> exists, plays this game, was invited
    ScreenInviteFriend,       // place: invite that friend to the match
    ScreenSaveValue,          // place, name of a variable, entry -> its number in that saved world
    ScreenCopy,               // text: into the clipboard
    ScreenDepthScene,         // eye, distance, light, water: a scene in depth of models only, without a ground
    ScreenSceneModel,         // the pixel ground of any scene of the project as a small model in such a scene
    ScreenButtonKeys,         // the arrow keys choose the buttons of the HUD in this picture
    ScreenNoPause,            // another window in front of the game opens no menu in this picture
    KeepGround,               // place -> kept: what was dug, filled and printed, for later matches too (0: only in memory)
    ShowGround,               // place -> shown: into the match
    ForgetGround,             // place
    HasGround,                // place -> kept
    RemovePicture,            // point -> removed, frame: the picture printed there
    // Loose pieces of the ground of pixels (world/GroundPieces.h)
    AnchorPoint,              // x, y, radius -> points so far
    LoosenGround,             // depth, area -> pieces, pixels
    GroundPiece,              // piece -> found, x, y, left, right, bottom, top, area
    MoveGroundPiece,          // piece, dx, dy -> moved x, moved y, blocked
    PieceContact,             // piece, x, y, radius -> touching, direction, depth
    PieceProbe,               // piece, x, y, depth -> found, top, bottom
    SetGroundPiece,           // piece, keep: ground again where it is, or gone
    ScreenSwayPiece,          // piece, angle, right, up: how it is shown in this picture
    ScreenGroundLoading,      // -> the ground is on its way or changed for another one, how far that is
    ScreenGamepadBattery,     // -> percent (-1 = not known), charging
    ScreenGamepadNumber,      // number (0 = in use) -> connected, number, touched, percent, charging
    ScreenUseGamepad,         // number: only this one counts until the next picture
    ScreenIgnoreGamepad,      // number: this one does not
    ScreenGamepadLight,       // number, color: its lamp
    ScreenRemember,           // name, entry, value: for this project on this computer
    ScreenRemembered,         // name, entry -> value
    ScreenDate,               // -> year, month, day, hour, minute of this computer
    ScreenFilm,               // film, x, y, width, height, anchor, time, opacity, radius, rate -> shown
    Count,
};

// Places for the moments of a match (node "Keep this moment"), counted from 1
inline constexpr int kMoments = 4;
inline constexpr int kKeptGrounds = 64; // places of "Keep the ground" in files of the project: 1 .. 64
inline constexpr int kGroundsInMemory = 16; // ... and only while the match runs: 0, -1 .. -15, the steps one can undo

struct PinDef {
    const char* key;            // in the file (unique within the node)
    const char* name;           // displayed
    PinType     type;
    double      value = 0;      // default (number, truth)
    const char* text = "";      // default (text, template, phase, item)
};

struct NodeDef {
    const char*         key;      // in the file, e.g. "enemy.start_wave"
    const char*         name;     // displayed
    const char*         category; // tab in the node list
    NodeKind            kind;
    uint16_t            code;     // LogicOp (Pure/Action with a computation step), LogicFn or LogicEvent
    bool                native;   // code is a LogicFn
    std::vector<PinDef> in, out;  // without exec pins (they follow from kind)
    const char*         help;
    NodeDomain          domain = NodeDomain::Match;
};
// The node can be used in a graph of this side (Match or Camera)
constexpr bool nodeFits(const NodeDef& def, NodeDomain side) {
    return def.domain == NodeDomain::Any || def.domain == side ||
           (def.domain == NodeDomain::MatchAndScreen && (side == NodeDomain::Match || side == NodeDomain::Screen));
}

std::span<const NodeDef> nodeCatalog();
const NodeDef*           findNodeDef(std::string_view key);
// The key a node has today: the nodes of the screen rune were "hud.NAME" when it was called the screen rune (rune files
// of then are read, a graph keeps the key of today)
std::string              currentNodeKey(std::string_view key);
// Older rune files had three nodes for settings the engine itself brought (rounds, difficulty, preparation time).
// They are the node "Setting of the world" now: the name of the setting such a key stands for, otherwise nullptr
// (LogicGraph::parseLine converts the node, Project::load adds the setting to a project that lacks it)
const char*              oldSettingNode(std::string_view key);

// Exec pins by the kind of the node
constexpr bool nodeHasExecIn(NodeKind kind) {
    return kind != NodeKind::Event && kind != NodeKind::CustomEvent && kind != NodeKind::RunEntry &&
           kind != NodeKind::Pure && kind != NodeKind::Table && kind != NodeKind::Formula && kind != NodeKind::GetVariable && kind != NodeKind::GetEntry;
}
// (a node "Run a rune" has more: the exits of its rune, LogicGraph::execOutputs)
std::span<const char* const> nodeExecOutputs(NodeKind kind);    // displayed names
std::span<const char* const> nodeExecOutputKeys(NodeKind kind); // the same in the file
// The pins of these nodes follow from the values of a custom event (LogicNode::param, LogicGraph.h EventValues)
constexpr bool nodeHasEventValues(NodeKind kind) {
    return kind == NodeKind::CustomEvent || kind == NodeKind::Trigger || kind == NodeKind::GiveBack;
}
// This input of a node cannot be connected (filter of an event, name of a custom event)
constexpr bool nodeInputFixed(NodeKind kind, size_t pin) {
    return kind == NodeKind::Event || kind == NodeKind::RunExit || (nodeHasEventValues(kind) && pin == 0);
}
