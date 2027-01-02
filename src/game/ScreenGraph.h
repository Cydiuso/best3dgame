#pragma once

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "game/GroundDebris.h"
#include "game/GroundRelief.h"
#include "game/ReliefModels.h"
#include "game/ReliefPieces.h"
#include "logic/LogicNodes.h"
#include "logic/LogicProgram.h"
#include "logic/ScreenLayout.h"
#include "math/Random.h"
#include "renderer/image/ImageFile.h" // PictureCells
#include "net/Protocol.h"
#include "platform/Input.h"
#include "rules/PlayStyle.h"
#include "ui/Ui.h"
#include "renderer/overlay/FlatLayer.h" // FlatGroundImage, GroundScorch

class Bindings;
class Overlay;
struct ContentPack;
struct Inventory;
struct UiTheme;
class PixelGround;

// The screen (event "Draw the screen": the HUD) is drawn smaller than the menus: at this share of the scale of the
// interface (Game::hudScale; the editor's page "Screen" shows it the same way)
inline constexpr float kHudScale = 0.7f;

// The parts of the built-in HUD a screen rune can place itself (node "Draw a part of the built-in HUD"): the game
// draws one into an overlay of its own, at its usual place and at this scale - the graph moves it from there
class ScreenParts {
public:
    virtual void drawHudPart(int part, Overlay& into, float scale) = 0;
protected:
    ~ScreenParts() = default;
};

// The settings of the program a menu of a project can show (node "Draw a setting"), by their key – "volume",
// "language", "shadows" ... (the game implements it: Game::settingShown, the table kSettings in GameUi.cpp). A project
// chooses the ones its game needs: a game on the screen has no shadows to set.
class ScreenSettings {
public:
    // The keys of the settings of the program (Game::setting knows each; the editor offers them in a list), besides
    // "world:NAME" for a setting of the project on its title screen
    static constexpr const char* kKeys[] = {
        "language", "display_mode", "vsync", "max_fps", "background_fps", "interface_size", "volume", "music_volume", "sound_output",
        "screen_shake", "vibration", "button_pictures",
        "mouse_sensitivity", "mouse_vertical",
        "minimap_turns", "render_scale", "shader_detail", "antialiasing", "shadows", "water_reflection", "clouds",
        "light_shafts", "bloom", "occlusion", "color_grading", "graphics_quality", "plants", "ai_chat"};
    struct Shown {
        std::string label, value; // translated: the name of the setting and what is chosen
        bool        isSwitch = false, on = false; // a switch (checkbox) instead of levels
        int         position = -1, count = 0;     // levels: where it stands among how many (-1 = no dots)
        bool        typed = false; // levels of a number: it may also be typed exactly, in a field beside the arrows
    };
    // false = no setting of that key, or none here (e.g. the host's switch on a client)
    virtual bool settingShown(std::string_view key, Shown& shown) = 0;
    virtual void changeSetting(std::string_view key, int step) = 0; // -1 / +1; a switch flips
    virtual void typeSetting(std::string_view, std::string_view) {}  // a setting with Shown::typed: what was typed
protected:
    ~ScreenSettings() = default;
};

// The images a screen rune draws (Overlay::sprite), packed into one atlas HudRenderer::kSpriteAtlasSize wide and as
// high as its rows need (up to 16384 rows or the limit of the GPU; then half as wide again, then the largest images are
// halved)
// that the renderer gets once per project (Renderer::uploadScreenSprites): the image files of the project that the
// rune names (they come with the content of the server; the editor reads its folder "images").
// Images larger than 3840 pixels are halved until they fit.
class ScreenSprites {
public:
    struct Sprite {
        float u0 = 0, v0 = 0, u1 = 0, v1 = 0; // section of the atlas, 0..1
        int   width = 0, height = 0;          // pixels of the image (its size in units of the interface)
        int   frames = 1;                     // pictures side by side (a pixel picture says it; game/FlatView)
        PictureCells cells;                   // what a pixel picture says of them: states, the hand (ImageFile.h)
        std::string  pixelsOf;                // a pixel picture whose pixels are another image: its name
        // Its normal map (normalMapOf: an image of the same size beside it): where in the atlas, as the shift from
        // this one (u, v); normals = false without one
        bool  normals = false;
        float normalDu = 0, normalDv = 0;
        int   index = 0; // its place among the sprites (for the pixels kept of it)
    };
    // The file bytes of an image by its name, to read it again (empty: not there)
    using Files = std::function<std::vector<uint8_t>(const std::string& name)>;
    // Packs every image file among these (others, e.g. models, are skipped); broken files and what no
    // longer fits are left out (the log names them). flatLooks: also the built-in looks of a map in 2D
    // (game/FlatView.h, "look:NAME"). skip: images among them that are not for the screen (those only a material of
    // the map names: textures of the renderer, and large)
    // known: an atlas that may be the same one (the title of a game shows the images its match does). If it is, this one
    // shares it: dozens of large images are not unpacked and kept twice
    void build(const ContentPack& pack, bool flatLooks = false, std::span<const std::string> skip = {},
               int imageLimit = 12288, const ScreenSprites* known = nullptr);
    const Sprite* find(std::string_view name) const; // nullptr = no such image

    // The pixels of the atlas are only needed until the renderer has them: 345 MB of a game with large pictures. With
    // somewhere to read the images again, releaseAtlas() lets go of them; atlas() unpacks and packs them anew when the
    // renderer needs them once more. What the processor reads of single pictures meanwhile stays: see below. Without
    // reloadFrom (the editor) everything is kept. The first call names it (an atlas shared with `known` keeps its own)
    void reloadFrom(Files files) const;
    // RGBA bytes, height() rows of width() pixels (empty before build()). Only from the main thread
    const std::vector<uint32_t>& atlas() const;
    void releaseAtlas() const;
    // Images whose pixels stay when the atlas is let go: the processor composes the painted ground of them
    void keep(std::span<const std::string> names) const;
    // The pixels of a sprite, rows `stride` apart: kept ones, those of the atlas, or read from its file now (and then
    // kept). Callable from several threads. They stay until releaseAtlas
    struct Texels {
        const uint32_t* data = nullptr;
        int             stride = 0;
    };
    Texels texels(const Sprite& sprite) const;
    // ... and as a copy that nothing keeps (width x height)
    std::vector<uint32_t> copyOf(const Sprite& sprite) const;
    // Is this pixel of the atlas at least half opaque? (of every picture, also without the atlas)
    bool opaque(int x, int y) const;
    // The lowest row of pixels of a sprite (width of them)
    std::span<const uint32_t> bottomRow(const Sprite& sprite) const;
    uint64_t key() const;  // of the images in it: the same for the same atlas, 0 before build()
    int width() const;
    int height() const;
    size_t count() const;
    bool empty() const { return !state_; } // before build()

private:
    struct State;                  // (ScreenGraph.cpp)
    std::shared_ptr<State> state_; // shared with the atlas it was `known` from
};

// The graph of the screen rune of the project (rules/PlayStyle.h ScreenStyle::graph), executed on the client: for every
// picture the event "Draw the screen" runs and draws texts, bars and boxes on top of the picture – from the own figure
// (health, stamina, items), the state of the match and the values the rules publish (ScreenMsg: the values of the own
// player, "Set value of the player", and variables shown "for a screen rune"). Signals of the rules arrive as the event
// "Signal arrives". The built-in HUD of the game is drawn too unless the rune turns it off.
//
// Buttons (node "Draw button") are boxes the player clicks with the mouse pointer (ScreenStyle::pointer): the game sends
// the click to the server (PlayerAction::Kind::Button), where the rules get the event "Player pressed a button".
//
// The menu of the game (Esc) is the project's too: while it is open the event "Draw the menu" runs after "Draw the
// screen" (drawMenu). There buttons and settings are widgets of the interface (ui/Ui.h) in the colors the rune names
// (node "Colors of the menu"): the mouse, the arrow keys and Enter and so a gamepad choose them, they sound and are
// found by test scripts like those of the engine's menus. A button tells the graph that it was clicked (output
// "Clicked"), nodes say what the entry does: show another page of the menu (the graph draws its pages itself: "Page
// of the menu"; Esc leads back to page 0), close the menu, open a page the engine brings (key bindings, the bag),
// leave the match, quit – the graph only asks (takeCommands), the game does it afterwards. "Draw a setting" puts a
// setting of the program onto the page (ScreenSettings): the options of a game are its project's choice. A screen
// rune without the event leaves the plain menu of the engine (hasMenu).
//
// Positions count in the units of the interface from an anchor into the screen (anchor as on the number pad: 7 = top
// left, 5 = center, 3 = bottom right), so a HUD fits every window size and interface scale.
//
// Performance: one small program per frame (a few dozen instructions, a few rectangles and texts into the overlay that
// is drawn anyway); stats() counts, the game names the cost at the end of a test run. It decides nothing about the game.
class ScreenGraph : public LogicHost {
public:
    // What the graph can ask for in this frame
    struct Frame {
        uint32_t picture = 0; // counts the pictures of the game (0 = not said), so a menu knows if it was there before
        int    health = 0, maxHealth = 1;
        float  stamina = 1;        // 0..1
        float  secondsLeft = -1;   // of the phase
        int    enemies = 0;
        bool   won = false, lost = false; // the match has ended so (node "State of the match")
        const Inventory* inventory = nullptr;
        float  width = 1280, height = 720; // screen in pixels (while the graph runs: the area it draws in, ScreenLayout)
        float  left = 0, top = 0;          // the corner of that area; the caller leaves it at 0
        float  scale = 1;                  // pixels per unit of the interface
        float  seconds = 0;                // since the last frame
        double time = 0;                   // s since the start
        // The actions of the own character and which of them are held (bit = index), as in PlayerCommand::actions
        std::span<const CharacterAction> actions;
        ActionBits actionsHeld = 0;
        // What the player presses for each of them, as a hint names it (Bindings::actionLabel); for "{key NAME}"
        std::span<const std::string> actionKeys;
        // ... and for the commands of the game ("{key jump}", "{key left}": the keys of the settings, Bindings::labelOf)
        const Bindings* bindings = nullptr;
        // The page of the key bindings a rune draws (node "Key bindings"): the sections shown (BindSection), the place
        // of the one shown among them, the rows of it (indices into Bindings::rows), the place that waits for a key
        // (index into Bindings::rows, -1 = none; slot 0 key, 1 alternative, 2 gamepad)
        std::span<const int>    keySections;
        int                     keySection = 0;
        std::span<const size_t> keyRows;
        int                     keyWaitRow = -1, keyWaitSlot = 0;
        // The own figure: how fast it moves (m/s: on the ground plane, and along its heading) and its powers
        float   speed = 0, forward = 0;
        bool    onGround = true;
        uint8_t powers = 0;
        // Pointer coordinates in pixels. Presses can arrive between frames even when neither button is held.
        float   pointerX = -1, pointerY = -1;
        bool pointerAvailable() const { return pointerX >= 0 && pointerX < width && pointerY >= 0 && pointerY < height; }
        bool    clicked = false, secondaryDown = false, primaryDown = false, released = false, secondaryPressed = false;
        // The gamepad: whether the player uses it right now, its sticks and triggers (input::PadAxis), its names of buttons
        bool    padUsed = false;
        // false: the mouse lies untouched since the gamepad was used, its pointer is hidden (Input::mouseResting)
        bool    mouseUsed = true;
        std::array<float, input::kAxisCount> padAxes{};
        input::PadBrand padBrand = input::PadBrand::Xbox;
        int     padBattery = -1; // percent, -1 = not known (Input::padBattery)
        bool    padCharging = false;
        int     padNumber = 0; // which of several gamepads it is, 0 = none (Input::padNumber)
        std::array<Input::PadSlot, Input::kPadSlots> pads{}; // all of them by their numbers
        uint32_t padsTouched = 0; // bit number - 1: used in this frame
        // The clip that speaks (GameAudio::speech): its name, whether it still does, how loud at this moment, its length (s)
        std::string_view speech;
        bool  speaking = false;
        float speechLevel = 0, speechSeconds = 0;
        // Only the focused HUD field receives committed text, never chat or menu input.
        std::string_view typed;
        bool editBack = false, editClear = false, editEnter = false, editCancel = false;
        bool editAll = false, editCopy = false, editCut = false; // (what is pasted counts as typed)
        // Arrow keys (-1/+1) and Tab pressed in this frame, for buttons chosen by keys (node "Buttons by keys")
        int  arrowX = 0, arrowY = 0, tab = 0;
        bool arrowHeld = false; // ... and that is the repeat of one that is held: it stops where there is no button further on
        float   wheel = 0; // the mouse wheel in this frame, notches (positive = turned away from the player)
        // How this player plays (node "Session") and what a text can name of it: "{world}" the world or the server,
        // "{port}" its UDP port, "{address}" where a client is connected to, "{internet}" and "{network}" the
        // addresses friends of a host enter ("-" = none)
        bool    online = false, hosting = false;
        int     players = 1, pingMs = 0;
        bool    paused = false; // the menu is open and the match stands still: nobody else plays
        std::string_view world, port, address, internet, network;
        std::string_view code; // for friends in the own network (net/Discovery.h joinCode; "-" = none)
        // The own figure is defeated, the seconds until it comes back, and who defeated it ("{killer}" in a text;
        // node "Own defeat")
        bool    defeated = false;
        float   reviveSeconds = 0;
        float   defeatedFor = 0;  // s since it was defeated (0 while it is not)
        float   backFor = 1e6f;   // s since it last came back from a defeat (large: never)
        std::string_view killer;
        // Where it comes back: 0 at the start, 1 at its own place (a structure of the project it starts at), 2 in the
        // camp of its side, named by "{camp}"
        int     reviveWhere = 0;
        std::string_view camp;
        // The recipes of a match while the character view is open (event "Draw the character view", nodes "Recipes",
        // "Recipe", "Craft"; {recipe}, {recipe_needs} and {recipe_missing} of a text): what it makes (an item), its
        // name (with the station it needs), its ingredients, those missing, whether it can be made now and whether
        // the player is where it is made. craftRoom: units from the left edge to the figure of the view
        struct Recipe {
            int         item = 0;
            std::string name, needs, missing;
            bool        can = false, here = false;
        };
        std::span<const Recipe> recipes;
        float craftRoom = 0;
        // Time of day (hours 0..24) and weather 0..1 (node "Time and weather")
        float   hour = 12, clouds = 0, wind = 0;
        // The list of the players (roster), the messages of the game and the chat lines (newest first) - nodes "Lines of the
        // game", "Player in the list", placeholders {player}, {message} and {chat} of a text
        // For "Draw a line of the game" (the look of the game): name - of a chat line who wrote it ("" for a line of
        // the game), detail - of a player its race and side; ink and nameInk its colours (RGBA); alpha: how far it has
        // faded out (0..1)
        struct Line {
            std::string text;
            uint8_t     color = 0; // a player: index into kPlayerColors
            bool        me = false, computer = false;
            int         id = -1; // a player: its number on the server
            std::string name, body, detail;
            uint32_t    ink = 0xFFFFFFFF, nameInk = 0xFFFFFFFF;
            float       alpha = 1;
        };
        std::span<const Line> roster, messages, chat;
        // The key of the list of the players is held (online, not building), the chat is being typed, and where the
        // messages of the game end: units of the interface from the bottom (above health and stamina)
        bool    playerList = false, typing = false;
        float   messagesBottom = 70;
        std::string_view server; // the name of the server ({server} of a text)
        // The saved worlds of the project on this computer, last played first (the title screen: nodes "Saved worlds",
        // "Saved world", "Continue a world"; {save} and {save_played} of a text)
        struct Save {
            std::string name, played; // its folder's name; when it was last played (as saved, empty = never)
            int         players = 0;
            bool        copy = false; // kept by hand (WorldInfo::copy)
        };
        std::span<const Save> saves;
        // A saved variable of the rules in the saved world at a place (from 1), by its name and entry (from 1); 0 = none.
        // Place 0: what this computer keeps for new worlds of the project (WorldStore::loadKept), also during a match
        std::function<double(int place, std::string_view name, int entry)> saveValue;
        // What the screen of the project remembers on this computer and its films (game/ScreenFiles.h; nodes "Remember",
        // "Remembered", "Draw film"; {remembered_letters} of a text); none of them: not a project this player has
        std::function<double(std::string_view name, int entry)>             remembered;
        std::function<void(std::string_view name, int entry, double value)> remember;
        struct FilmPicture {
            int   width = 0, height = 0; // 0: there is no such film
            float u = 0, v = 0;          // its share of the texture (Overlay::film)
        };
        std::function<FilmPicture(std::string_view film, double time, double rate)> film;
        // The games of the project found in the own network (title screen: nodes "Games in the network", "Game in the
        // network"; {game}, {game_problem} of a text): address - what joins it, info - what its rules tell, problem - why it
        // cannot be joined (another version; translated), empty = it can
        struct FoundGame {
            std::string          name, address;
            int                  players = 0, maxPlayers = 0;
            bool                 hosted = false;
            std::array<float, 4> info{};
            std::string          problem;
        };
        std::span<const FoundGame> games;
        // The friends of the player at a service like Steam (nodes "Friends", "Friend", "Invite a friend"; {friend} of
        // a text), whether there is one, and whether they can be invited to the match of the player now
        struct Friend {
            std::string name;
            bool        playing = false, invited = false;
        };
        std::span<const Friend> friends;
        bool                    friendsKnown = false, canInvite = false;
        // The choice of a figure of the own character (nodes "Figure choice", "Figure to choose"; {figure} and
        // {figure_text} of a text): the figures offered, in order. x, y: where the feet of its model stand in the
        // picture (units of the interface from the top left; -1 = not in the picture: a map in 2D). picture: the image
        // "Draw a figure to choose" draws (its own, or the built-in look of a map in 2D; empty in a world in 3D)
        struct Figure {
            std::string_view name, description, picture;
            float            x = -1, y = -1;
        };
        std::span<const Figure> figures;
        bool choosing = false, choosingVehicles = false;
        // Marks of a match in a world in 3D (nodes "Marks of the match", "Mark of the match"): health bars above the
        // enemies near the camera and above damaged structures, where they stand in the picture (units of the
        // interface from the top left). kind: 1 an enemy, 2 a structure that stands free, 3 one in the grid (a wall).
        // rest: 1 the own figure can lie down in a structure to rest in, 2 it lies there
        struct Mark {
            float x = 0, y = 0, share = 1;
            int   kind = 1;
        };
        std::span<const Mark> marks;
        int  rest = 0;
        // The actions of a match (node "Actions of the match"): how its buttons look - 0 the match has none, 1 it can
        // be done, 2 it asks for it (a recipe can be made by hand), 3 it is on (the build mode), 4 not now (the match
        // is over) - and the left edge of the pouch of resources (units from the left; the width without one)
        int   gatherLook = 0, craftLook = 0, buildLook = 0;
        float pouchLeft = 0;
        // Health, stamina and the quick bar of the own figure (nodes "Health and quick bar", "Slot of the quick bar"):
        // whether they are drawn now (not while a figure is chosen), whether there is a quick bar (none in a side
        // view: only the health), where the health bar lies (units from the top left; stamina below it) and the slots
        // - the hand first, then 1 to 6 - with their item and count, their top left corner and their edge (units).
        // The game lays them out as it drew them itself (Game::vitalsLayout: an icon has whole pixels)
        struct Slot {
            int   item = 0, count = 0;
            float x = 0, y = 0;
        };
        bool  vitals = false, quickBar = false;
        float healthX = 0, healthY = 0, healthWidth = 0, staminaY = 0, slotSize = 0;
        std::span<const Slot> slots;
        // The pouch of resources (nodes "Pouch of resources", "Resource of the pouch"): its box (units from the top
        // left) and its rows - each a resource with its amount (x, y: its icon; the amount stands at textX, textY)
        float pouchX = 0, pouchY = 0, pouchWidth = 0, pouchHeight = 0, pouchTextX = 0;
        std::span<const Slot> pouch;
        std::span<const float> pouchTextY;
        // What the cross in the middle aims at (node "Target ahead"; {target} and {target_hint} of a text): whether
        // there is a cross now (a world in 3D, the figure alive), kind 0 nothing, 1 a thing to gather or pick up, 2 an
        // enemy, 3 a plant to fell (share: how far), the hint says what is missing, the own blow hit just now
        struct Aim {
            bool             shown = false;
            int              kind = 0;
            float            share = 0;
            bool             problem = false, hit = false;
            bool             tree = false; // a plant the tool in the hand can fell from here (even when kind is 1)
            int              doing = 0, count = 0, of = 0; // what its key does there (Game::AimTarget::Doing)
            std::string_view name, hint;
        } aim;
        // The build mode (node "Build mode"; {build_name}, {build_cost}, {build_problem} and {build_back} of a text): the
        // template the player places, what it costs, what speaks against the place (empty: it can be built) and what
        // tearing down the structure in front of the player gives back (empty: nothing, or none stands there)
        bool  building = false;
        std::string_view buildName, buildCost, buildProblem, buildBack;
        int  figureShown = 0, figureOwn = 0; // places from 1 (0 = none)
        // The races and sides a player may choose (nodes "Races to choose", "Sides to choose"; {race}, {race_text},
        // {side}, {side_text} of a text): name and a few words, in order; index: the race or faction it stands for
        struct Choice {
            std::string name, text;
            int         index = 0;
        };
        std::span<const Choice> races, sides;
        int ownRace = 0, ownSide = 0; // places from 1 (0 = none)
        // The settings of the program (node "Draw a setting"; only read while the graph runs)
        ScreenSettings* settings = nullptr;
        bool behindPage = false; // the title lies behind a page of the engine: its scene goes on, its menu is on no page
        // The parts of the built-in HUD (node "Draw a part of the built-in HUD"; only in the game)
        ScreenParts* parts = nullptr;
        const PixelGround* terrain = nullptr; // read-only snapshot for screen.ground_probe, in world coordinates
        // Compose lazily, once the draw node has selected a material for this frame.
        std::function<const FlatGroundImage&(int, bool, bool, std::span<const GroundScorch>)> ground;
        // That image as it was composed last (may be left out): enough while a ground in depth hides it - composing a new
        // map takes 50 ms and more
        std::function<const FlatGroundImage&()> groundBefore;
        // The picture showed the ground in depth: the painted one may let go of its image
        std::function<void()> releaseGround;
        // The body of the ground in depth, as far as it is built
        std::function<const std::vector<std::shared_ptr<const ReliefMesh>>&(const GroundRelief::Look&)> groundBody;
        std::function<const std::vector<std::shared_ptr<const ReliefMesh>>&()> groundComing; // (GroundRelief::coming)
        std::function<const std::vector<ReliefLoose>&()> groundLoose; // what of the body moves (GroundRelief::loose)
        PieceMotion* pieces = nullptr; // where loose pieces of the ground are shown (game/ReliefPieces.h)
        std::function<bool()> groundReplacing; // another ground takes the place of the shown one (GroundRelief::replacing)
        // The ground is on its way, or another one takes its place; how far that is (Game::followGround)
        bool  groundLoading = false;
        float groundShare = 1;
        bool waitForScene = false; // ... and all that is strewn over it has to be there in this picture
        std::function<ModelData(const std::string&)> model; // a model file of the project
        std::function<std::shared_ptr<const Scene>(const std::string&)> scene; // a 2D scene a template names; null: none
        const class Terrain* land = nullptr; // on which things of a scene may stand
    };
    // A button that was clicked: the number of its name among screenButtonNames() and the number of the button
    struct Press {
        uint16_t button = 0;
        int32_t  number = 0;
    };

    // What a node of the menu asks the game to do (the pages are those of "Open a page of the game", in its order)
    enum class Command : uint8_t { OpenMenu, CloseMenu, Options, Character, DebugPanel, Controls, Leave, Quit };
    // The title screen asks to play: a world of the project (node "Start a world") or a server ("Join a server")
    struct Start {
        std::string world;        // its name (empty = the name of the project)
        bool        open = false; // others can join: the game hosts it
        bool        fresh = false; // always a new world: the next free name after "world" (WorldStore::freeName)
    };
    // A setting the player changed in the menu: the text of the program that is its key, and the step
    struct SettingStep {
        std::string key;
        int         step = 0;
        std::string typed; // step 0: the value typed into the field of the row (Shown::typed)
    };

    // Compiles the graph; errors go into the log and leave the HUD without a graph (the built-in one then applies).
    // sprites: the images the graph may draw (already uploaded to the renderer); without them images and circles
    // are left out
    void load(const ScreenStyle& style, const ScreenSprites* sprites = nullptr);
    // The rune was changed while it runs (played in the editor): the new one takes its place in the same match. What the
    // rules have told stays, its own variables begin anew. buttons: the names the server knows the buttons by (those of
    // the style the match began with; a new one says nothing to the rules). false: it has errors, the old one goes on
    bool reload(const ScreenStyle& style, const std::vector<std::string>& buttons);
    // Values of templates changed while it runs (LogicVm::setTemplates); its event "Templates changed" follows at once
    void setTemplates(const std::shared_ptr<const TemplateTable>& templates);
    void clear();
    // How much of what a rune strews over a ground in depth is shown, 1 = as it says (a graphics option of the player)
    void setPlants(float share) { plants_ = share; }
    bool active() const { return !vm_.program().entries.empty(); }
    // What the game itself draws into the picture are parts a screen rune shows (node "Show a part of the built-in
    // HUD"; numbers as there): the game draws those the graph asked for in the last draw(). The runes "Hud" and
    // "Basics" of the package "Standard" show them all, or all but the HUD of a figure (1 to 4)
    enum Part {
        Vitals = 1,    // health, stamina and the quick bar
        Map = 2,       // the minimap
        Resources = 3, // the pouch and the action bar
        Marks = 4,     // marks of a match (enemies and structures); in side view health, power and goal
        Death = 5,     // "You have fallen" and when one comes back
        Players = 6,   // the list of the players (held key)
        Notices = 7,   // the messages of the game at the bottom left
        Chat = 8,      // the chat
        Build = 9,     // the build mode and the list of recipes in the bag
        Choice = 10,   // (once the choice of a figure; a screen rune draws it now - nodes "Figure choice", ...)
        Aim = 11,      // crosshair with what it aims at, names above figures, damage numbers, the red flash of a hit
        ChatInput = 12, // only the line where the chat is typed (for a graph that draws the chat lines itself)
        kPartCount = 13,
    };
    bool part(Part which) const { return ((parts_ >> which) & 1) && !((placed_ >> which) & 1); }
    // ... the graph drew that part itself, and where the game puts it (so what the game arranges around it still fits)
    bool placedAsUsual(Part which) const { return (usual_ >> which) & 1; }
    // The graph read "Actions of the match" / "Build mode" in its last draw(): it draws them itself, the game leaves
    // out its own action bar (part 3) and the panel of the build mode (part 9)
    bool drawsActions() const { return ownActions_; }
    bool drawsBuild() const { return ownBuild_; }
    // ... read "Health and quick bar" / "Pouch of resources": it draws them, the game leaves out parts 1 and 3 (the
    // pouch; its action bar stays where the pouch would be)
    bool drawsVitals() const { return ownVitals_; }
    bool drawsAim() const { return ownAim_; } // ... "Target ahead": the cross of part 11
    bool asksPointer() const { return pointerAsked_; } // node "Mouse pointer" in the last picture
    bool hidesPointer() const { return pointerHidden_; }
    bool goesOn() const { return goesOn_; } // node "Go on in the background" in the last picture
    // The mouse stands on a "Draw button" of the last picture (not while a press goes on that began beside the buttons)
    bool pointsAtButton() const { return pointsAtButton_; }
    bool drawsPouch() const { return ownPouch_; }
    // The colors of its menu (node "Colors of the menu"; 0xRRGGBB) and the theme of the interface made of them, for a
    // page of the engine opened from the menu (the key bindings): it keeps the look of the game
    struct Colors {
        uint32_t text = 0xF2EBDD, accent = 0xE8BE6A, field = 0x0B0907, border = 0x5A4632; // (the look of the engine)
        float radius = 0; // menu settings, in UI units
    };
    const Colors& colors() const { return look_; }
    UiTheme       pageTheme() const;
    // Values of the rules by name: what this update names, the others stay. An update in several parts (net/Protocol.h
    // ScreenMsg) shows once all of them are here; a newer one replaces an unfinished one
    void setValues(const ScreenMsg& msg);
    const ScreenMsg& values() const { return values_; } // what the rules have told
    // Test runs: every text and button that is drawn goes in here with its place (nullptr: nothing is noted)
    void setLabels(std::vector<Ui::WidgetInfo>* labels) { labels_ = labels; }
    void signal(std::string_view name, float number);
    void draw(const Frame& frame, Overlay& overlay);
    // The title or HUD chooses once per frame. A menu drawn over the HUD may override its choice.
    struct AudioCue {
        std::string_view sound;
        float loudness = 0;
        float speed = 1;
        float side = 0;  // -1 left .. 1 right (effects only)
    };
    static constexpr size_t kMostCues = 8; // effects of one picture, loops at a time
    AudioCue music() const { return music_; }
    std::span<const AudioCue> effects() const { return effects_; }
    AudioCue effect() const { return effects_.empty() ? AudioCue{} : effects_.back(); } // (the last one: tests of projects)
    std::span<const AudioCue> loops() const { return loops_; }
    // The clip that is to be spoken (node "Speech"), and how far the player's audio has come with it, told in the next Frame
    AudioCue speech() const { return speech_; }
    // What the last picture asked of the gamepad (node "Vibrate")
    std::span<const Input::Vibration> vibrations() const { return vibrations_; }
    // ... and which of several gamepads count until the next picture, their lamps (nodes "Only this gamepad", "Ignore a gamepad")
    const Input::PadWishes& padWishes() const { return padWishes_; }
    // The menu of the project: the graph has the event "Draw the menu"; drawMenu runs it (after draw(), on top of it)
    // between ui.begin() and ui.end() - its buttons and settings are widgets of that interface. menuOpened(): the menu
    // appears anew, on its page 0. menuBack(): Esc - true if it led from another page back to page 0
    bool hasMenu() const { return hasMenu_; }
    void drawMenu(const Frame& frame, Overlay& overlay, Ui& ui);
    void menuOpened() { menuPage_ = 0; }
    bool menuBack() { return std::exchange(menuPage_, 0) != 0; }
    int  menuPage() const { return menuPage_; }
    // The title screen of the project (event "Draw the title screen"), for a game started with the project alone: drawn
    // like the menu, with the same pages, colors, buttons and settings (drawTitle instead of draw() and drawMenu())
    bool hasTitle() const { return hasTitle_; }
    // What of a picture with graphics levels (PictureQuality) it can draw: the bits of PicturePart
    enum PicturePart { PictureGround = 1, PictureSea = 2, PictureSky = 4 };
    int  pictureParts() const { return pictureParts_; }
    // Whether its rune shows this part of the built-in HUD at some time (what belongs to a part needs no setting without it)
    bool mayShow(Part which) const { return (mayShow_ >> which) & 1; }
    // It scales itself to the window (rules/PlayStyle.h ScreenStyle::fitsWindow)
    bool fitsWindow() const { return fitsWindow_; }
    void drawTitle(const Frame& frame, Overlay& overlay, Ui& ui);
    // Between the title and the match (event "Draw the loading screen"), with the variables of the title. share: loaded
    // of the content of the server (0..1, -1 = unknown), joining: a game of others
    bool hasLoading() const { return hasLoading_; }
    bool hasValues() const { return valuesUpdate_ >= 0; } // the rules have told theirs at least once
    void drawLoading(const Frame& frame, Overlay& overlay, Ui& ui, float share, bool joining);
    // The character view of the project (event "Draw the character view"): drawn over the view the game shows (the
    // figure, the equipment), like the menu with buttons of the interface. A rune with it draws the recipes there
    // itself: the game leaves its own out. takeCraft(): the recipe a "Craft" asked for (from 1)
    bool hasCharacter() const { return hasCharacter_; }
    // What grows on the ground in depth is still being strewn (the loading screen waits for it)
    bool sceneBusy() const { return strewer_.busy(); }
    bool groundChanging() const { return groundChanging_; } // the picture of the old ground stays until the new one is done
    void drawCharacter(const Frame& frame, Overlay& overlay, Ui& ui);
    std::optional<int> takeCraft() { return std::exchange(craft_, std::nullopt); }
    std::optional<Start>       takeStart() { return std::exchange(start_, std::nullopt); }
    // The name of a saved world "Delete a saved world" asked for (the title screen)
    std::optional<std::string> takeDeleteWorld() { return std::exchange(deleteWorld_, std::nullopt); }
    // Where "Camera of the title" put the camera behind the title (x, y, z in m, yaw and pitch in degrees)
    struct TitleCamera {
        float x = 0, y = 0, z = 0, yaw = 0, pitch = 0;
    };
    std::optional<TitleCamera> takeTitleCamera() { return std::exchange(titleCamera_, std::nullopt); }
    std::optional<std::string> takeCopy() { return std::exchange(copy_, std::nullopt); } // for the clipboard
    // The graph asked for the games in the network in the last picture: the game looks for them then
    bool takeGamesAsked() { return std::exchange(gamesAsked_, false); }
    bool takeFriendsAsked() { return std::exchange(friendsAsked_, false); }
    std::optional<int> takeInvite() { return std::exchange(invite_, std::nullopt); } // the place of a friend, from 1
    std::optional<std::string> takeJoin() { return std::exchange(join_, std::nullopt); } // the address typed
    std::vector<Command>     takeCommands() { return std::exchange(commands_, {}); }
    std::vector<SettingStep> takeSettingSteps() { return std::exchange(settingSteps_, {}); }
    // What the nodes of the key bindings asked for in the last draw: the page was drawn (keep waiting for a key), a
    // step to another section, a place to wait at (row index into Bindings::rows, slot 0..2), all back to the standard
    struct KeyRequest {
        bool                                 shown = false, standard = false;
        int                                  step = 0;
        std::optional<std::pair<size_t, int>> change;
    };
    KeyRequest takeKeyRequest() { return std::exchange(keys_, {}); }
    // For the editor's screen page: note for everything drawn where it is (pixels) and which node drew it - behind
    // the nodes that called into that one, the outermost first (LogicVm::nodeChain). things(): those of the last
    // draw() and drawMenu() together, in the order drawn. showMenuPage: the page drawMenu() draws next
    struct Thing {
        float                 x = 0, y = 0, w = 0, h = 0;
        std::vector<uint32_t> nodes;
        LayoutArea            area; // its place counts from this one
    };
    void setRecording(bool on) {
        recording_ = on;
        vm_.setWatched(on);
    }
    const std::vector<Thing>& things() const { return things_; }
    void showMenuPage(int page) { menuPage_ = page; }
    const LogicVm::Stats& stats() const { return vm_.stats(); }
    std::string projectText(const std::string& english) const;
    bool hasText(std::string_view text) const { return std::ranges::find(vm_.program().texts, text) != vm_.program().texts.end(); }
    int drawn() const { return drawn_; } // texts, bars and boxes of the last frame
    // Route Enter only if the visible HUD has a default button. Deliver it once on the next draw.
    struct Submission {
        uint16_t field;
        int32_t number;
        std::string letters;
    };
    bool editing() const { return edit_.has_value(); }
    std::optional<Submission> takeSubmission() { return std::exchange(submission_, std::nullopt); }
    // byPad: a gamepad presses at once what it finds chosen, also when mouse or keyboard were used until now (wakeKeys)
    bool requestConfirm(bool byPad = false) {
        confirmPending_ = takesEnter(byPad);
        return confirmPending_;
    }
    bool requestCancel() {
        cancelPending_ = acceptsEscape_;
        if (cancelPending_) confirmPending_ = false;
        return cancelPending_;
    }
    // What a gamepad may press for the HUD: its buttons are chosen by keys, and Enter or Esc has somewhere to go
    bool buttonsByKeys() const { return byKeys_; }
    bool takesEnter(bool byPad = false) const { return acceptsEnter_ || (byPad && byKeys_ && !buttons_.empty()); }
    bool takesEscape() const { return acceptsEscape_; }
    // Once: why the rune did not get to its end in some picture (packed text; empty: it always did)
    std::string takeAbort() {
        if (abortTold_ || vm_.abortText().empty()) return {};
        abortTold_ = true;
        return vm_.abortText();
    }
    // The clicks of the last draw() on buttons (at most one: the topmost one under the pointer takes it)
    std::vector<Press> takePresses() { return std::exchange(presses_, {}); }
    // What the graph asked of the figure choice in the last draw(): choose the figure at this place (from 1), show it
    std::optional<int> takeChosenFigure() { return std::exchange(chosenFigure_, std::nullopt); }
    std::optional<int> takeShownFigure() { return std::exchange(shownFigure_, std::nullopt); }
    // A race or side the player chose with "Choose a race" / "Choose a side" (place from 1)
    std::optional<int> takeChosenRace() { return std::exchange(chosenRace_, std::nullopt); }
    std::optional<int> takeChosenSide() { return std::exchange(chosenSide_, std::nullopt); }

    void logicCall(LogicFn fn, const double* in, double* out, std::span<const std::string> texts) override;
    void logicFlowBegins() override;

private:
    struct Edit {
        Submission line;
        std::string original;
        bool selected = true, seen = false, inList = false; // inList: in a cell of a list that scrolls
    };
    std::optional<Edit> edit_;
    bool build(const ScreenStyle& style, const std::vector<std::string>& buttons, const ScreenSprites* sprites); // load, reload
    std::optional<Submission> submission_;
    // A line just submitted: its field shows it until the rules have answered (their list changes) or did not in time
    struct Sent {
        Submission  line;
        std::string before;
        double      until = 0; // Frame::time
    };
    std::optional<Sent> sent_;
    bool abortTold_ = false; // takeAbort
    void finishEdit(bool submit);
    void editField(const double* in, double* out, std::span<const std::string> texts);
    LogicVm                    vm_;
    AudioCue                   music_, speech_;
    std::vector<AudioCue>      effects_, loops_;
    std::vector<Input::Vibration> vibrations_;
    Input::PadWishes padWishes_;
    ScreenMsg                  values_; // what the rules show: single values and lists
    std::vector<ScreenMsg>     valueParts_; // the parts of an update that is not complete yet
    int                        valuesUpdate_ = -1; // number of the update shown last
    void applyValues(const ScreenMsg& msg);
    void forgetValues();
    // Per text of the program: where the value and the list of that name stand in values_ (-1 = none) - a graph reads
    // thousands of entries per picture. Made anew when a name joins
    std::vector<int>           valueOfText_, listOfText_;
    bool                       valueNamesFresh_ = false;
    void findValueNames(std::span<const std::string> texts);
    std::vector<ScreenSprites::Sprite> imageOfText_; // per text of the program: the image of that file name (width 0 = none)
    GroundDebris               debris_;
    ReliefDebris               reliefDebris_;
    ReliefStrewer              strewer_;
    struct Sway { int piece = 0; float angle = 0, right = 0, up = 0; }; // radians, m
    std::vector<Sway>          sways_; // of this picture
    void hemLamps(const Frame& f);  // ... and how far the lamps of the picture shine between the walls of what is built
    void strewOver(const Frame& f); // what grows on the body, then its loose parts where they are now
    bool                       strewn_ = false; // the plants of this picture stand already (what is thrown takes them along)
    SceneBodies                sceneBodies_;
    float                      plants_ = 1; // (setPlants)
    int                        pictureParts_ = 0;
    uint32_t                   mayShow_ = 0; // bit = Part
    bool                       fitsWindow_ = false;
    float air_[4] = {0, 0, 0, 0}; // sRGB over the horizon of the water drawn last (the last number 1: given)
    bool                           bodyUsed_ = false; // a picture of this screen has shown a ground in depth
    struct Painting { int material; bool mapped, coverBases; };
    std::optional<Painting>        unpainted_; // the painted ground of this picture, left as it was under the one in depth
    std::shared_ptr<ReliefPicture> scene_; // of the ground in depth of this picture, once it is shown
    std::unordered_map<std::string, ReliefModel> models_;    // by file name, as "Draw model in depth" asked for them
    std::unordered_map<std::string, TextureRef>  pictures_;  // images on them
    ReliefView reliefView() const;                           // of scene_
    TextureRef pictureFor(const std::string& name);
    const ReliefModel* modelOf(const Frame& f, double text, std::span<const std::string> texts); // null: there is none
    void       beginDepthScene(const Frame& f, const double* in);
    void       drawSceneBody(const Frame& f, const double* in, double* out, std::span<const std::string> texts);
    void       linearColor(double color, float* to) const; // the color of a text as r, g, b in linear light
    bool       tint(ReliefInstance& shown, double color, double glow, double opacity) const; // false: not to be seen
    void       drawModel(const Frame& f, const double* in, std::span<const std::string> texts);
    bool                       drewDebris_ = false;
    std::vector<GroundScorch>  scorched_; // burnt places for the pixel ground of this picture
    struct SkinLook { // of a skin of the ground (node "Look of a skin of the ground"), as the script gave it
        std::array<double, 19> in;
        ReliefSkin::Pattern    pattern = ReliefSkin::Rock;
    };
    std::array<std::optional<SkinLook>, kReliefSkins> skins_; // for this picture
    const ScreenSprites*       sprites_ = nullptr;   // all images (the pictures of figures to choose)
    std::optional<int>         chosenFigure_, shownFigure_, craft_, chosenRace_, chosenSide_;
    std::vector<uint32_t>      colors_; // per text of the program: its color if it is one ("#RRGGBB"), otherwise white
    std::vector<int>           buttonOfText_; // per text of the program: the number of the button of that name, -1
    std::vector<std::string>   buttonNames_; // the names of the buttons by their numbers
    void                       nameTexts(const std::vector<std::string>& texts); // fills these three for texts that are new
    // The texts as the player reads them: those the project says in the language of the player (ScreenStyle::
    // translations, from its language files), the others as written. Made anew when the language changes
    std::vector<ScreenStyle::Translation> translations_;
    std::vector<std::string>   shown_;
    std::string                shownLanguage_ = "?";
    uint32_t                 shownWords_ = 0; // projectTextsRevision() they are of
    void translate(std::span<const std::string> texts);
    std::vector<Press>         presses_;
    bool                       acceptsEnter_ = false, confirmPending_ = false;
    bool                       acceptsEscape_ = false, cancelPending_ = false;
    // Buttons of the HUD chosen by keys: asked for in this picture, in the last one; which one, whether it shows
    bool                       keysAsked_ = false, byKeys_ = false, keysShown_ = false;
    bool                       keysOfPad_ = false; // the choice shows because a gamepad is used
    int                        keyFocus_ = 0, defaultButton_ = -1; // (the second: the one Enter presses without a choice)
    float                      keysPointerX_ = -1, keysPointerY_ = -1; // the pointer when the keys were used last
    std::vector<int>           stepButtons_; // those that keep left and right for themselves
    std::vector<WidgetPlace>   buttons_; // the buttons of this picture
    // What each of them is (its place in the rune and its number), and the one the keys stood on in the last picture: another
    // button that comes or goes before it must not move the choice
    struct ButtonMark {
        uint32_t node = 0;
        double   number = 0;
        bool     operator==(const ButtonMark&) const = default;
    };
    std::vector<ButtonMark>    buttonMarks_;
    struct ChosenButton {
        ButtonMark  name;
        WidgetPlace place{.index = -1};
    };
    ChosenButton               chosenButton_;
    void                       keepChoice();
    int                        pointedButton_ = -1; // the one the mouse was over last, since the keys were used
    void                       wakeKeys(const Frame& frame);
    void                       moveKeyFocus(const Frame& frame);
    std::vector<Command>       commands_;
    bool                       pointerAsked_ = false, pointerHidden_ = false, goesOn_ = false;
    bool                       pointsAtButton_ = false, pressedElsewhere_ = false;
    std::vector<SettingStep>   settingSteps_;
    KeyRequest                 keys_;
    bool                       recording_ = false;
    std::vector<Thing>         things_;
    // "Draw a line of the game": a player, a message or a chat line in the look of the game (in: list, place, x, y,
    // anchor, width, size; out: height in units, shown)
    void drawLine(const Frame& f, const double* in, double* out);
    void note(float x, float y, float w, float h) {
        if (!recording_) return;
        const LayoutArea& area = layout_->area();
        LayoutBox box{x, y, w, h};
        if (area.clipped) box = area.clip.cut(box); // (of a cell scrolled out only what is seen)
        if (area.clipped && (box.w <= 0 || box.h <= 0)) return;
        things_.push_back({box.x, box.y, box.w, box.h, {vm_.nodeChain().begin(), vm_.nodeChain().end()}, area});
    }
    // Buttons, fields and rows of a picture: which node drew it, its number, its place. A click belongs to what stood
    // under the pointer in the picture before: something that has just appeared there - often because of this very
    // click - does not take it. One list per kind of picture (HUD, menu, title with loading screen, character view)
    struct Target {
        uint32_t node = 0; // LogicVm::callPlace
        double   number = 0;
        float    x = 0, y = 0, w = 0, h = 0;
    };
    std::vector<Target> targets_[4], targetsBefore_[4];
    uint32_t            targetsAt_[4] = {}; // Frame::picture they are from
    int                 picture_ = 0;       // the list of the picture being drawn
    bool beginTargets(int picture, const Frame& frame); // whether it goes on from the picture before
    bool takesClick(const Frame& f, double number, float x, float y, float w, float h);
    // The areas the graph draws in (nodes "Area", "Strip", "Grid"), one per kind of picture as above. While it runs,
    // frame_ is the copy work_, whose size, corner, scale and pointer are those of the area; screen_ is what the game gave
    ScreenLayout  layouts_[4];
    ScreenLayout* layout_ = &layouts_[0];
    const Frame*  screen_ = nullptr;
    Frame         work_;
    float         uiScale_ = 1; // of menu_, for a unit of the whole screen
    void softenGroundChange(const Frame& frame);
    std::shared_ptr<ReliefPicture> groundPicture_; // the ground in depth of this picture, if it has one
    bool   groundChanging_ = false; // another ground is on its way (softenGroundChange)
    double groundChanged_ = -1e9;   // s: when it was last
    void beginAreas(const Frame& frame, bool goesOn);
    void endAreas();
    void followArea(); // work_, the clip and the interface take on the area of the layout
    void openArea(LogicFn fn, const double* in, double* out);
    int  nextCell();
    void drawBar(const ScreenLayout::Bar& bar);
    ScreenLayout::Widgets widgets() const;
    void setWidgets(const ScreenLayout::Widgets& before, const ScreenLayout::Widgets& now);
    // The menu: whether the graph draws one, the interface its widgets go to while it runs, the page it shows
    bool                       hasMenu_ = false, hasTitle_ = false, hasLoading_ = false, hasCharacter_ = false;
    void runMenu(LogicEvent event, const Frame& frame, Overlay& overlay, Ui& ui, double third = 0, double fourth = 0);
    std::optional<Start>       start_;
    std::optional<std::string> deleteWorld_;
    std::optional<TitleCamera> titleCamera_;
    std::optional<std::string> join_;
    std::optional<std::string> copy_;
    bool gamesAsked_ = false, friendsAsked_ = false;
    std::optional<int> invite_;
    // What the player typed into the text fields (node "Draw a text field"), by the name of the field
    std::vector<std::pair<std::string, std::string>> fields_;
    std::string& field(std::string_view name);
    Ui*                        menu_ = nullptr;
    int                        menuPage_ = 0;
    int                        pageAsked_ = -1; // "Show page of the menu" in this run: shown from the next picture on
    Colors                     look_;
    uint32_t                   lastButton_ = 0x2A2118; // the ground of the button of the menu drawn last
    uint32_t                   parts_ = 0;             // parts of the built-in HUD asked for in the last draw() (bit = Part)
    bool                       ownActions_ = false, ownBuild_ = false; // (drawsActions, drawsBuild)
    bool                       ownVitals_ = false, ownPouch_ = false;  // (drawsVitals, drawsPouch)
    bool                       ownAim_ = false;                         // (drawsAim)
    uint32_t                   placed_ = 0, usual_ = 0; // ... those the graph drew itself there; of them: at the usual place
    std::unique_ptr<Overlay>   partOverlay_;           // what the game drew of a part, before it is moved to its place
    UiTheme themeFor(uint32_t button) const; // the colors as the theme of the interface, for a button of this color
    const Frame*               frame_ = nullptr; // while the graph runs
    Overlay*                   overlay_ = nullptr;
    int                        drawn_ = 0;
    int                        modelsShown_ = 0; // in depth, of this frame
    Random                     rng_{0x48D0u};
    std::vector<Ui::WidgetInfo>* labels_ = nullptr;
};
