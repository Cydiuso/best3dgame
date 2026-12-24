#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "rules/Equipment.h"
#include "renderer/Camera.h"

class Input;
class Overlay;
class PlayerInventory;
class World;

// Character view: the camera swings in front of the own figure, left and right of it are the equipment slots, next to
// them the bag (which cannot be seen on the figure) and the stats. Only what the items of the project (items()) need is
// there: without anything to wear no slots of the body and no stats, without a tool no slot of the hand, and no bag
// where everything there is goes into the pouch.
//
// Controls: drag an item and release it on a slot, or click it and then click the destination. Right-click equips or
// unequips. Dragging next to the slots turns the figure.
class CharacterScreen {
public:
    struct Info {
        std::string name;
        uint32_t    color = 0; // sRGB 0xRRGGBB, player color
        std::string subtitle;  // e.g. server
        std::string closeKey;  // the key that opens and closes this view, as the settings have it
    };

    void open();
    void close();
    // Close immediately, without a transition (session change)
    void reset() {
        close();
        blend_ = 0;
    }
    bool isOpen() const { return open_; }
    // Item "in the hand" (clicked, not yet dropped)?
    bool isHolding() const { return held_ >= 0; }
    void cancelHold();

    // Transition between game view (0) and character view (1)
    void  update(float frameTime);
    float blend() const { return blend_; }
    // Camera for the current transition; feet/bodyYaw = own figure
    // figureScale: size of the figure relative to a human (small races: camera closer and lower)
    Camera camera(const Camera& firstPerson, const Vec3& feet, float bodyYaw, float figureScale, const World& world,
                  float aspect) const;

    // Draw the UI and evaluate the mouse. Returns true if it should close. leftRoom (pixels): what a list left of
    // the slots needs (the recipes) - the two columns move closer to the figure, as far as they can, to leave it
    bool draw(Overlay& overlay, const Input& input, PlayerInventory& inventory, const Info& info, float scale,
              float width, float height, float time, float leftRoom = 0.0f);
    // Left edge of the column left of the figure (after draw; pixels, also where the project needs no slots there) –
    // there is room left of it, e.g. for crafting
    float leftEdge() const { return leftEdge_; }

private:
    struct SlotRect {
        int   slot;
        float x, y, size;
    };

    int  slotAt(float x, float y) const;
    void tryMove(PlayerInventory& inventory, int from, int to, float time);
    void message(std::string text, bool error, float time);

    void drawSlot(Overlay& o, const SlotRect& r, const Inventory& inv, int hover, float s) const;
    void drawTooltip(Overlay& o, const Inventory& inv, int slot, float mx, float my, float s, float W, float H) const;
    void drawStats(Overlay& o, const Inventory& inv, int hover, float x, float y, float w, float s) const;

    bool  open_ = false;
    float blend_ = 0;
    float orbit_ = 0;        // rotation of the figure by dragging (radians)
    float screenX_ = 0.37f;  // where the figure stands horizontally on the screen (0..1)

    std::vector<SlotRect> slots_;
    float                 leftEdge_ = 0;
    float                 panelX_ = 0, panelY_ = 0, panelW_ = 0, panelH_ = 0;
    int                   held_ = -1;       // slot of the held item
    bool                  dragging_ = false; // button still pressed since picking up
    bool                  rotating_ = false;
    float                 pressX_ = 0, pressY_ = 0, lastMouseX_ = 0;

    std::string messageText_;
    bool        messageError_ = false;
    float       messageUntil_ = 0;
};
