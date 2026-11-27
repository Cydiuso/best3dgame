#pragma once
// Editing one line of text, as in every text field: a caret and a selection. Arrow keys, Home and End move the caret
// (Ctrl: by words), Shift selects on the way; a click sets the caret, dragging selects, a double click or Ctrl+A
// selects all; Ctrl+C/X/V copy, cut and paste; Backspace and Del delete the selection or one character
// (Ctrl+Backspace: everything). Typing replaces the selection. Text too long for its room scrolls so that the caret
// stays visible.
//
// The state of the one field that has the keyboard. Ui::textField uses it, and so does anything that draws a field
// of its own but has to read the keys before others do (the search of a drop-down list in the editor: it takes the
// input of the frame first and hides it from everything below).
#include <cstddef>
#include <cstdint>
#include <string>

class Input;
class Overlay;
class Window;

class TextEdit {
public:
    // The keyboard comes into a field with this text: the caret at its end, everything selected if selectAll
    void start(const std::string& value, float room, float scale, bool selectAll);
    // Keys and mouse of this frame. textX: left edge of the text on the screen (pixels); clicked: the mouse was
    // clicked into the field in this frame
    void edit(std::string& value, size_t maxBytes, const Input& in, const Window& window, float textX, float scale,
              bool clicked, float time);
    // The text (only what fits into the room), the selection behind it and – focused – the blinking caret.
    // selection: color of the selection (with alpha)
    void draw(Overlay& overlay, const std::string& value, float textX, float textY, float room, float scale, bool focused,
              float time, uint32_t textColor, uint32_t selection);
    void selectAll(const std::string& value) { anchor_ = 0, caret_ = value.size(); }

private:
    size_t caret_ = 0, anchor_ = 0; // bytes into the value; equal = nothing selected
    float  scroll_ = 0;             // how far the text is scrolled (pixels)
    bool   drag_ = false;           // the mouse held since a click into it: dragging selects
    float  lastClickAt_ = -10;      // for the double click
};
