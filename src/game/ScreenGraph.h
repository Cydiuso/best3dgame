#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "logic/LogicProgram.h"
#include "math/Random.h"
#include "net/Protocol.h"
#include "rules/PlayStyle.h"

class Overlay;
struct ContentPack;
struct Inventory;

// The images a screen rune draws (Overlay::sprite), packed into one atlas of HudRenderer::kImageAtlasSize squared
// that the renderer gets once per project (Renderer::uploadScreenSprites): the image files of the project that the
// rune names (they come with the content of the server; the editor reads its folder "images"), and a white disc the
// node "Draw circle" tints. Images larger than 1024 pixels are halved until they fit.
class ScreenSprites {
public:
    struct Sprite {
        float u0 = 0, v0 = 0, u1 = 0, v1 = 0; // section of the atlas, 0..1
        int   width = 0, height = 0;          // pixels of the image (its size in units of the interface)
    };
    // Packs the disc and every image file among these (others, e.g. models, are skipped); broken files and what no
    // longer fits are left out (the log names them)
    void build(const ContentPack& pack);
    const Sprite* find(std::string_view name) const; // nullptr = no such image
    const Sprite& disc() const { return disc_; }
    // The atlas as RGBA bytes (empty before build())
    const std::vector<uint32_t>& pixels() const { return pixels_; }
    size_t count() const { return sprites_.size(); }

private:
    Sprite                                       disc_;
    std::vector<std::pair<std::string, Sprite>>  sprites_;
    std::vector<uint32_t>                        pixels_;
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
// Positions count in the units of the interface from an anchor into the screen (anchor as on the number pad: 7 = top
// left, 5 = center, 3 = bottom right), so a HUD fits every window size and interface scale.
//
// Performance: one small program per frame (a few dozen instructions, a few rectangles and texts into the overlay that
// is drawn anyway); stats() counts, the game names the cost at the end of a test run. It decides nothing about the game.
class ScreenGraph : public LogicHost {
public:
    // What the graph can ask for in this frame
    struct Frame {
        int    health = 0, maxHealth = 1;
        float  stamina = 1;        // 0..1
        float  secondsLeft = -1;   // of the phase
        int    enemies = 0;
        const Inventory* inventory = nullptr;
        float  width = 1280, height = 720; // screen in pixels
        float  scale = 1;                  // pixels per unit of the interface
        float  seconds = 0;                // since the last frame
        double time = 0;                   // s since the start
        // The actions of the own character and which of them are held (bit = index), as in PlayerCommand::actions
        std::span<const CharacterAction> actions;
        uint8_t actionsHeld = 0;
        // What the player presses for each of them, as a hint names it (Bindings::actionLabel); for "{key NAME}"
        std::span<const std::string> actionKeys;
        // The own figure: how fast it moves (m/s: on the ground plane, and along its heading) and its powers
        float   speed = 0, forward = 0;
        bool    onGround = true;
        uint8_t powers = 0;
        // The mouse pointer (pixels; ScreenStyle::pointer) and whether the left button went down in this frame: buttons
        // light up under it and take the click. Without a pointer (-1) nothing can be clicked
        float   pointerX = -1, pointerY = -1;
        bool    clicked = false;
    };
    // A button that was clicked: the number of its name among screenButtonNames() and the number of the button
    struct Press {
        uint8_t button = 0;
        int16_t number = 0;
    };

    // Compiles the graph; errors go into the log and leave the HUD without a graph (the built-in one then applies).
    // sprites: the images the graph may draw (already uploaded to the renderer); without them images and circles
    // are left out
    void load(const ScreenStyle& style, const ScreenSprites* sprites = nullptr);
    void clear();
    bool active() const { return !vm_.program().entries.empty(); }
    bool builtin() const { return builtin_ || !active(); } // draw the built-in HUD of the game too
    void setValues(const ScreenMsg& msg); // values of the rules by name
    void signal(std::string_view name, float number);
    void draw(const Frame& frame, Overlay& overlay);
    const LogicVm::Stats& stats() const { return vm_.stats(); }
    int drawn() const { return drawn_; } // texts, bars and boxes of the last frame
    // The clicks of the last draw() on buttons (at most one: the topmost one under the pointer takes it)
    std::vector<Press> takePresses() { return std::exchange(presses_, {}); }

    void logicCall(LogicFn fn, const double* in, double* out, std::span<const std::string> texts) override;

private:
    LogicVm                    vm_;
    bool                       builtin_ = true;
    ScreenMsg                  values_; // what the rules show: single values and lists
    std::vector<ScreenSprites::Sprite> imageOfText_; // per text of the program: the image of that file name (width 0 = none)
    ScreenSprites::Sprite      disc_;                // the white disc of "Draw circle" (width 0 = none)
    std::vector<uint32_t>      colors_; // per text of the program: its color if it is one ("#RRGGBB"), otherwise white
    std::vector<int>           buttonOfText_; // per text of the program: the number of the button of that name, -1
    std::vector<Press>         presses_;
    const Frame*               frame_ = nullptr; // while the graph runs
    Overlay*                   overlay_ = nullptr;
    int                        drawn_ = 0;
    Random                     rng_{0x48D0u};
};
