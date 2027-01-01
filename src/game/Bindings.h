#pragma once

#include <array>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/InputCode.h"
#include "rules/PlayStyle.h"

class Input;

// Keys of the game that the player can change (options "Controls").
//
// The game never asks for a key but for a command: "is Jump held", "was Use pressed". Every command has three places
// for what triggers it – a key, an alternative key (both keyboard or mouse) and a button of the gamepad –, a standard
// for each, and what the player chose instead (saved with the settings, only where it differs from the standard).
// The actions of the character a project brings (rules/PlayStyle.h CharacterAction: the rune names their standard
// keys) are rows of the same list while that character is played; the player changes them the same way.
// Not here on purpose: Esc / Start (menu), Enter (chat) and the F keys of the debug tools – they are fixed.
//
// Client only: the server gets what the commands mean (PlayerCommand::buttons, ::actions), never the keys.
enum class Command : uint8_t {
    Forward, Back, Left, Right, Jump, Sprint,
    Attack, Use, Character, Players, Hotbar1, Hotbar2, Hotbar3, Hotbar4, Hotbar5, Hotbar6,
    Build, BuildNext, BuildTurn, BuildRemove,
    Count
};
enum class BindSection : uint8_t { Movement, Actions, QuickBar, Build, Character, Count };
// What the world being played has, as far as it decides which commands the list shows and how movement is called
// (Game::describeCommands). The standard is everything under neutral names: the main menu, whatever project comes
struct CommandUse {
    Movement movement = Movement::Free;
    bool walks = true;    // a figure the keys steer
    bool back = true;     // ... that does something with "back" (side view: only one that can crouch)
    bool sprints = true;
    bool strikes = true;  // something the primary action does
    bool uses = true;     // something to use, gather or lie down in
    bool bag = true;      // items to carry
    bool figures = false; // no items, but a figure to choose (the key of the character changes it)
    bool builds = true;   // structures players place
    bool players = true;  // a list of the players
    bool operator==(const CommandUse&) const = default;
};
constexpr int kBindSlots = kActionKeys; // key, alternative key, gamepad
constexpr int kPadSlot = 2;
const char* bindSectionName(BindSection section); // displayed (English)

class Bindings {
public:
    struct Row {
        std::string key;  // in the settings: "jump", or "action NAME" for an action of a character
        std::string name; // English for a command, as the project wrote it for an action (shown: rowName)
        BindSection section = BindSection::Movement;
        std::array<InputCode, kBindSlots> standard{}, code{};
        bool action = false;
        bool used = true; // listed: what is played has something it does (CommandUse), or the project names it
    };

    explicit Bindings(const Input& input);

    // --- Asking (the game) ---
    bool held(Command command) const;    // while the game is active (mouse captured), like Input::isKeyDown
    bool pressed(Command command) const; // in this frame, also without capture
    bool actionPressed(size_t index) const; // edges, including taps shorter than a simulation step
    bool actionHeld(size_t index) const; // action of the character played (index in CharacterStyle::actions)
    bool actionHeldInMenu(size_t index) const; // ... with a free mouse (the title of a project), not while a text is typed
    // What to press for it, to stand in a hint: the picture of the key (keyPicture) – or of the button, while the gamepad
    // is what the player uses
    std::string label(Command command) const;
    std::string actionLabel(size_t index) const; // the same for an action of the character played
    // ... as the code itself, 0 = nothing: that of the gamepad while the player uses it
    InputCode   actionCode(size_t index) const { return rowCode((size_t)Command::Count + index); }
    InputCode   codeOf(std::string_view key) const;
    std::string labelOf(std::string_view key) const; // ... of the row with this key ("jump"; "" = no such row)
    bool        padActive() const; // the gamepad is what the player uses
    // Call once per frame before asking (edges of what the touch controls hold)
    void newFrame();
    // Touch controls (phone): hold a command as if its key was down
    void force(Command command, bool down) { forced_[(size_t)command] = down; }
    void releaseForced() { forced_.fill(false); }

    // --- The actions of the character played (rows of the section Character); cheap when nothing changed ---
    void setActions(std::span<const CharacterAction> actions);
    // --- What is played: the commands it uses and what its project calls them (both cheap when nothing changed) ---
    void setProject(std::span<const CommandStyle> commands);
    void setUse(const CommandUse& use);
    std::string rowName(size_t row) const; // as shown, in the language of the player

    // --- Changing (options) ---
    std::span<const Row> rows() const { return rows_; }
    // Another key for this place of a row (0 = none); false if the code does not fit the place (a gamepad button
    // only into the gamepad's, a key not into it) or cannot be bound at all
    bool set(size_t row, int slot, InputCode code);
    void resetAll();              // everything back to the standard, also for actions not shown now
    bool allStandard() const { return saved_.empty(); }
    // The same code triggers another command that applies at the same time (shown as a warning)
    // Whether the key of this place also triggers another listed row (one that is not used triggers nothing). Two actions
    // the project itself gave the same key share it on purpose: they apply at different times
    bool clashes(size_t row, int slot) const;

    // --- Settings: lines "bind=KEY1 KEY2 PAD ROWKEY" (keys as inputCodes(), "-" = none) ---
    void        loadLine(std::string_view value); // what follows "bind="
    std::string settingsText() const;             // all lines, each with "\n"

private:
    void rebuild(); // rows_ from the commands, the actions and what is saved
    std::string rowLabel(size_t index) const;
    InputCode   rowCode(size_t index) const;
    bool down(const Row& row) const;
    bool pressed(const Row& row) const;
    void checkStick(); // sets stickSteers_

    const Input*                         input_;
    std::vector<Row>                     rows_;
    // Nothing that is used has the left stick for itself: then it does what the directional pad does, as in the menus
    bool                                 stickSteers_ = false;
    std::vector<CharacterAction>         actions_;
    std::vector<CommandStyle>            commands_;
    CommandUse                           use_;
    std::map<std::string, std::array<InputCode, kBindSlots>> saved_; // by Row::key: what differs from the standard
    std::array<bool, (size_t)Command::Count> forced_{}, forcedBefore_{}, forcedPressed_{};
};
