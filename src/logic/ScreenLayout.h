#pragma once

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "logic/LogicNodes.h"

// Where things of a screen rune stand: the areas its nodes "Area", "Strip" and "Grid" open. Everything drawn while the
// flow "Inside" of such a node runs counts its place from that area instead of the whole screen - also what custom
// events draw that are triggered there. A grid runs its flow once per cell; one that scrolls keeps its position from
// picture to picture, by the node and the cells it lies in.
//
// Only arithmetic (pixels in, pixels out), so the game (game/ScreenGraph), the editor and the tests of a project work
// with the same places. The compiler makes a loop of each node (NodeKind::Layout): open(), then next() until it says 0.

// A rectangle in pixels
struct LayoutBox {
    float x = 0, y = 0, w = 0, h = 0;
    bool  holds(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; }
    LayoutBox cut(const LayoutBox& other) const; // what both have in common (w or h 0: nothing)
};

struct LayoutArea {
    float     left = 0, top = 0, width = 1280, height = 720; // pixels
    float     scale = 1;                                     // pixels per unit of the interface
    bool      clipped = false; // only what lies in clip is seen and can be clicked
    LayoutBox clip;
    bool      barred = false;  // the pointer is on the scroll bar of a list around it: on nothing in here
    // A box of w x h pixels that sits x, y units from the anchor inside the area. Anchor as on the number pad: 7 8 9
    // top, 4 5 6 middle, 1 2 3 bottom
    LayoutBox place(double anchor, float x, float y, float w, float h) const;
};

class ScreenLayout {
public:
    // The mouse pointer (pixels; outside the screen: none), for the lists that scroll
    struct Pointer {
        float x = -1, y = -1;
        bool  down = false, clicked = false;
        float wheel = 0;   // notches, positive = turned away from the player
        float seconds = 0; // since the last picture
    };
    // The buttons and fields the host has drawn so far in this picture and the one the keys stand on (its number). A
    // list runs only the cells in sight, so numbers shift while it scrolls: open() and next() keep the focus on its
    // widget, and bring a cell into sight when the keys reach it
    struct Widgets {
        int  count = 0, focus = -1;
        bool byKeys = false; // the keys are used at the moment, not the mouse
    };
    struct Bar { // the scroll bar of a list that has just ended
        LayoutBox track, thumb;
        bool      hot = false; // dragged, or under the pointer
    };

    // A picture begins. goesOn: right after the last one - otherwise every list begins at its top again
    void begin(const LayoutArea& screen, const Pointer& pointer, bool goesOn);
    // A flow begins with the whole screen (the last one may have been aborted inside an area)
    void restart();
    const LayoutArea& area() const { return area_; }
    // The node that was opened last: its whole box, before the padding
    const LayoutBox& frame() const { return frame_; }
    float            frameScale() const { return blocks_.empty() ? area_.scale : blocks_.back().inside.scale; }
    // The node fn (in: its inputs as in the catalog; out: size of the inside, for a grid its number first). where: the
    // same for every run of the same node (LogicVm::callPlace)
    void open(LogicFn fn, const double* in, double* out, uint32_t where, Widgets& widgets);
    // The next cell of the node opened last: its number from 1, and area() is its place. 0 = it is over, and area() is
    // that around the node again
    int  next(Widgets& widgets);
    std::optional<Bar> takeBar() { return std::exchange(bar_, std::nullopt); }
    // A node inside a list has used the wheel itself: the list stays
    void takeWheel() { pointer_.wheel = 0; }

private:
    struct Scroll { // a list, kept over the pictures
        uint64_t key = 0, outer = 0; // outer: the list in whose cell it lies
        bool     seen = false, dragging = false;
        float    offset = 0, target = 0, grab = 0; // units; grab: pixels from the top of the thumb
        double   show = 0;                         // the cell asked for last
        // The numbers of the first widget of each cell that ran, counted from the start of the list, and of the end
        std::vector<std::pair<int, int>> firsts;
        int      end = 0;
        int      focusCell = 0, focusWidget = 0;
    };
    struct Block { // a node whose flow runs
        LayoutArea around, inside; // inside: of an area or strip; around: for a strip what it leaves
        bool       grid = false;
        int        cell = 0, last = 1;
        // Only for a grid (pixels)
        int   count = 1, columns = 1, column = 0; // column: where cells narrower than the area stand (0 left, 1, 2)
        float x = 0, y = 0, cellW = 0, cellH = 0, pitchX = 0, pitchY = 0;
        LayoutBox box;
        int   scroll = -1; // index into scrolls_
        float room = 0;    // how far it scrolls (units)
        bool  barred = false; // the pointer is on its scroll bar
        // The widget the keys stand on: its cell (0 = in none), its number there, or how far behind the list (-1 = no)
        int   focusCell = 0, focusWidget = 0, behind = -1, focusBefore = -1, start = 0;
    };
    void openArea(const double* in, double* out);
    void openStrip(const double* in, double* out);
    void openGrid(const double* in, double* out, uint32_t where, Widgets& widgets);
    void scrollGrid(Block& block, uint64_t key, float content, double show, Widgets& widgets);
    void cellArea(const Block& block);
    void endGrid(Block& block, Widgets& widgets);
    uint64_t keyOf(uint32_t where) const;

    LayoutArea          screen_, area_;
    LayoutBox           frame_;
    Pointer             pointer_;
    std::vector<Block>  blocks_;
    std::vector<Scroll> scrolls_;
    std::optional<Bar>  bar_;
};
