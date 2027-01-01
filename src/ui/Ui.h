#pragma once

#include <string>
#include <vector>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "core/InputCode.h"
#include "ui/TextEdit.h"

class Input;
class Overlay;
class Window;

// Colors of the UI (sRGB, 0xRRGGBBAA). Style: dark, warm brown-black like old wood/leather, bronze borders, gold
// accent, parchment-white text – no cold blue, no neon.
namespace UiColor {
constexpr uint32_t kPanel = 0x14100CDC;
constexpr uint32_t kPanelBorder = 0x5A4632FF;
constexpr uint32_t kText = 0xF2EBDDFF;
constexpr uint32_t kTextDim = 0xB5AA96FF;
constexpr uint32_t kAccent = 0xE8BE6AFF;
constexpr uint32_t kError = 0xE0705EFF;
constexpr uint32_t kOk = 0x9CCB78FF;
constexpr uint32_t kButton = 0x2C241CF0;
constexpr uint32_t kButtonHot = 0x6E4424F8; // burnt bronze red under the mouse
} // namespace UiColor

// Colors of the widgets. The default is the look of the game (UiColor and the fields matching it); the editor sets its
// own (Ui::setTheme, editor/EditorTheme.h).
struct UiTheme {
    uint32_t text = UiColor::kText, textDim = UiColor::kTextDim, accent = UiColor::kAccent;
    uint32_t onAccent = 0x16110CFF;         // text on a surface in accent color
    uint32_t button = UiColor::kButton, buttonHot = UiColor::kButtonHot;
    uint32_t field = 0x0B0907F0;            // ground of rows and text fields
    uint32_t fieldBorder = 0x5A4A38FF, fieldBorderFocus = 0xD9A85AFF;
    uint32_t rowHot = 0xFFE6B414;           // highlight of menu entries and rows (laid over the ground)
    uint32_t stepDot = 0x8C7A62FF;          // level dots that are not selected (visible on a highlighted row too)
    uint32_t arrowBox = 0x7A6650FF;         // border of the arrow buttons
    float radius = 0; // setting rows and default button corners, in UI units
    uint32_t card = 0x1C1712E0, cardSelected = 0x3A2A18F0;
};

// Where a widget lies (pixels) and its number in the order of drawing
struct WidgetPlace {
    float x = 0, y = 0, w = 0, h = 0;
    int   index = 0;
};
// The widget an arrow key leads to from widget "from": the nearest one on that side (dx or dy = -1/+1), rather one
// straight ahead than one further aside. -1 = there is none
int widgetBeside(std::span<const WidgetPlace> places, int from, int dx, int dy);

// Very simple immediate-mode UI: widgets are called anew every frame and return right away whether they were triggered.
// Operated by mouse or keyboard (Tab/arrows switch, Enter triggers, typing writes into the selected text field, Ctrl+V
// pastes).
class Ui {
public:
    void begin(Overlay& overlay, const Input& input, const Window& window, float scale, float time);
    void end();

    // Testability (--ui): every widget remembers its label, value and position. A test script clicks on them by label,
    // and at the end the values are in the log. Call once per frame before all begin().
    struct WidgetInfo {
        std::string label, value;
        float       x = 0, y = 0, w = 0, h = 0;
        float       backX = -1, nextX = -1; // choice rows: x center of the "<" (back) and ">" (forward); otherwise -1
    };
    void newFrame() {
        lastWidgets_.swap(widgets_);
        widgets_.clear();
    }
    const std::vector<WidgetInfo>& lastWidgets() const { return lastWidgets_; } // from the last frame
    // The widget drawn last in this frame (where the arrows of a choice row lie: a caller that makes its value
    // clickable); nullptr before the first one
    const WidgetInfo* lastDrawn() const { return widgets_.empty() ? nullptr : &widgets_.back(); }

    void           setTheme(const UiTheme& theme) { theme_ = theme; }
    // Only a picture: its widgets are drawn but take neither mouse nor keys (the editor's preview of a menu)
    void           setInert(bool inert) { inert_ = inert; }
    const UiTheme& theme() const { return theme_; }

    // primary: the one main action of a bar or page (filled in accent color)
    bool button(std::string_view label, float x, float y, float w, float h, bool primary = false, float radius = 0);
    // The size of the labels of the next buttons, times the scale (1 = as every button; a screen rune's "Size")
    void setLabelSize(float factor) { labelSize_ = factor; }
    // false: the next widgets do not take the click of the mouse (it was meant for what stood there before them)
    void setClickable(bool on) { clickable_ = on; }
    // The next widgets are drawn at this scale, and only what lies in a rectangle (pixels) of them is under the mouse
    // and known to test scripts: an area of a screen rune (logic/ScreenLayout.h). Both hold until end()
    void setScale(float scale) { scale_ = scale; }
    void setClip(float x, float y, float w, float h) { clip_ = {x, y, w, h, 1}; }
    void noClip() { clip_ = {}; }
    // The keys stay on the widget they stand on although its number has changed (the rows before it are others now)
    void moveFocus(int index) {
        if (textOwner_ >= 0 && textOwner_ == focus_) textOwner_ = index;
        focus_ = index;
    }
    // Entry in the main menu: large, left-aligned text without a box; selected = this page is open
    bool menuItem(std::string_view label, float x, float y, float w, float h, bool selected);
    // Setting as a row "Label ....... < value >". Choice with arrows: returns -1 (click on "<" or key left), +1 (click
    // on ">", Enter, key right), 0 nothing. Only the two arrow buttons react to the mouse – a click on the rest of the
    // row selects it for the keyboard and changes nothing.
    // position/count: level 0..count-1 of count (ascending) – then dots below the value show where you are and how many
    // levels there are (a bar when there are many); only in rows at least 30 units high
    // valueWidth > 0: fixed width for the value between the arrows (pixels) – for rows that should form a grid side by
    // side but need more room for the value than the default; 0 = by row width
    int  choice(std::string_view label, std::string_view value, float x, float y, float w, float h, int position = -1,
                int count = 0, float valueWidth = 0);
    // Width of an arrow button of choice (pixels), for own calculations of valueWidth
    float choiceArrowWidth() const;
    // On/off as a row "Label ......... [x]": box on the right (at the position of the ">" of a choice row).
    // A click on the row, Enter or an arrow key toggles; returns true if it was toggled. (With arrowsByPlace the arrow
    // keys only move: beside a switch may lie another one.)
    // note: small addition left of the box (e.g. a count), empty = none
    bool checkbox(std::string_view label, bool checked, float x, float y, float w, float h, std::string_view note = {});
    // Tab of a page (side by side): selected in accent color with a line below. byKeys = false: the keys pass it over
    // (a gamepad changes the tabs with its shoulder buttons)
    bool tab(std::string_view label, float x, float y, float w, float h, bool selected, bool byKeys = true);
    // Selectable card (the caller draws the content into it afterwards); selected = currently chosen
    bool card(float x, float y, float w, float h, bool selected);
    // Slider: name on the left and value (valueText) on the right at the top, the track below; choose h for two lines.
    // Dragging with the mouse changes value (min..max); returns true while the value changes doing so.
    // step > 0: the value snaps to these steps, arrow keys (with focus) move by one step
    bool slider(std::string_view label, float& value, float min, float max, std::string_view valueText, float x,
                float y, float w, float h, float step = 0);
    // Text field with caret and selection (arrow keys, Home/End, Shift selects, Ctrl+A/C/X/V, click, drag, double
    // click). Returns true if Enter was pressed in the field. labelWidth > 0: fixed width of the label (pixels), so
    // fields below each other start flush
    bool textField(std::string_view label, std::string& value, size_t maxBytes, float x, float y, float w, float h,
                   float labelWidth = 0);

    // The room of an editor of its own (editor/ui/CodeEdit): a widget that takes a click and the whole keyboard, Tab
    // and Enter too. focused: it has it; returns whether it was clicked
    bool editArea(std::string_view label, float x, float y, float w, float h, bool& focused);

    void focus(int index) { focus_ = index; } // -1: nothing selected (keys go to nobody)
    int  focused() const { return focus_; }
    // The keys chose this widget and it shows that (not while the mouse is used)
    bool chosenByKeys(int index) const { return keyboardFocus(index); }
    bool usesKeys() const { return keyboardMode_ && !inert_; }
    // For this picture the arrow keys choose by where the widgets lie (cards side by side, columns) instead of by their
    // order. Left and right still step a setting that has the focus; Tab goes through all in their order
    void arrowsByPlace() { byPlace_ = true; }
    // Index the next widget of this frame gets
    int  nextIndex() const { return count_; }
    // A window lies over everything drawn so far in this frame: the keys reach only the widgets that follow
    void onlyFromHere() { first_ = count_; }
    // Widgets of a long list that are not drawn because they are scrolled out: they keep their numbers, so Tab goes
    // on to them and the focus stays with its row while the list scrolls
    void skip(int widgets) { count_ += widgets; }
    // Puts the keyboard into the text field that comes next (renaming in place). Call it every frame before the
    // field: caret and selection stay with it even if widgets before it come and go. selectAll: the first time, the
    // whole text is selected – typing replaces it
    void focusNextText(bool selectAll) {
        focus_ = count_;
        if (selectAll) textOwner_ = -1, selectAllNext_ = true;
        else if (textOwner_ >= 0) textOwner_ = count_;
    }
    // The text field that comes next begins with all selected when the keyboard comes into it, by a click too: what is
    // typed replaces what is there (numbers)
    void replaceNextText() { replaceNext_ = true; }
    // The text field drawn last has the keyboard. Who holds back what is typed takes it over as soon as this is false -
    // typing() stays true when a click leads from one field straight into another
    bool fieldFocused() const { return fieldFocused_; }
    // A text field had focus in the last frame (do not trigger shortcuts then)
    bool typing() const { return typing_; }

    // For sound: triggered elements or changes of the highlight since the last call (resets)
    int takeClicks() { return std::exchange(clicks_, 0); }
    int takeHovers() { return std::exchange(hovers_, 0); }
    // Whether the mouse stands on something a click works on (since begin)
    bool pointsAtControl() const { return pointsAtControl_; }
    float scale() const { return scale_; }

private:
    void fieldRow(float x, float y, float w, float h, bool hot, bool focused);
    bool hovered(float x, float y, float w, float h) const;
    bool report(int index, bool hot, bool triggered); // remembers highlight and triggering, returns triggered
    // Show focus or trigger with Enter only while the keyboard is being used – otherwise the first button would always
    // look as if under the mouse
    bool keyboardFocus(int index) const { return keyboardMode_ && focus_ == index && !inert_; }
    bool          inert_ = false;
    bool takeFocusAndClick(int index, float x, float y, float w, float h);

    UiTheme       theme_;
    Overlay*      overlay_ = nullptr;
    const Input*  input_ = nullptr;
    const Window* window_ = nullptr;
    float         scale_ = 1, time_ = 0;
    float         labelSize_ = 1; // setLabelSize
    bool          clickable_ = true; // setClickable
    WidgetPlace   clip_;             // setClip (index 1: there is one)
    bool inClip(float x, float y) const {
        return clip_.index == 0 || (x >= clip_.x && x < clip_.x + clip_.w && y >= clip_.y && y < clip_.y + clip_.h);
    }
    int           first_ = 0; // widget the keys begin with (onlyFromHere)
    int           focus_ = 0;
    int           count_ = 0;
    int           move_ = 0;
    bool          enter_ = false;
    int           sideways_ = 0; // arrow key left/right in this frame (-1/+1)
    bool          sidewaysUsed_ = false; // a widget took it
    bool          tab_ = false;          // move_ comes from Tab
    bool          held_ = false;         // move_ or sideways_ is the repeat of a held key: it stops where there is nothing further
    bool          byPlace_ = false;      // arrowsByPlace
    std::vector<WidgetPlace> places_;    // the widgets of this picture
    std::vector<WidgetInfo> widgets_, lastWidgets_;
    void record(std::string_view label, std::string_view value, float x, float y, float w, float h, float backX = -1,
                float nextX = -1) {
        if (!inClip(x + w * 0.5f, y + h * 0.5f)) return; // (scrolled out of sight)
        widgets_.push_back({keyWords(label), keyWords(value), x, y, w, h, backX, nextX});
    }
    bool          typing_ = false, typingNow_ = false;
    // The text field with the keyboard: which one (index, -1 = none) and its caret and selection (ui/TextEdit.h)
    int           textOwner_ = -1;
    TextEdit      text_;
    bool          selectAllNext_ = false, replaceNext_ = false, fieldFocused_ = false;
    bool          keyboardMode_ = false; // last used Tab/arrows (instead of the mouse)
    int           dragging_ = -1;        // slider currently being dragged
    int           hot_ = -1, lastHot_ = -1; // highlighted element in this or the last frame
    int           clicks_ = 0, hovers_ = 0;
    bool          pointsAtControl_ = false;
    float         lastMouseX_ = -1, lastMouseY_ = -1;
    // Choice row whose arrow is currently lighting up (after switching): element, side -1/+1, until time_
    int           flashIndex_ = -1, flashSide_ = 0;
    float         flashUntil_ = 0;
};
