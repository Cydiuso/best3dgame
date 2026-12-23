#pragma once
// A text of many lines to edit, with line numbers and the colors of Lua: what the editor shows for a script
// (EditorScript.cpp). Only what writing rules needs - caret and selection by keys and mouse, copy and paste, indenting,
// undo of its own, finding, jumping to a line. ui/TextEdit is its small sister for one line.
//
// Lines and columns count from 0 here and from 1 on the screen; positions are bytes into the text. The font has one
// width for all characters, a tab reaches to the next multiple of four columns.
#include <cstddef>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct EditorTheme;
class Input;
class Overlay;
class Ui;
class Window;

class CodeEdit {
public:
    // The text as it is outside. Another one than before: undo begins anew, the caret stays as near as possible
    void               setText(std::string_view text);
    const std::string& text() const { return text_; }

    struct Frame {
        Ui&                ui;
        Overlay&           overlay;
        const Input&       input;
        const Window&      window;
        const EditorTheme& theme;
        float              x = 0, y = 0, w = 0, h = 0; // pixels
        float              scale = 1, time = 0;
        std::span<const int> errorLines;              // from 1
        std::function<bool(std::string_view)> known;  // "sound.play": a function of the engine (gets a color)
        bool               readOnly = false;
    };
    bool draw(const Frame& frame); // reads the input too; true: the text was changed
    bool focused() const { return focused_; } // it has the keyboard

    void        takeKeyboard() { wantFocus_ = show_ = true; }
    void        goTo(int line);             // the caret there, in view, with the keyboard
    void        insert(std::string_view text, int caretBack = 0); // replaces the selection; caret so far before its end
    bool        find(std::string_view what, bool forward);        // the next place from the caret on, round the end
    void        append(std::string_view text, int caretBack = 0); // behind everything, after an empty line
    void        undo();
    void        redo();
    int         line() const { return lineAt(caret_); }
    int         column() const { return columnOf(caret_); }
    int         lines() const { return (int)starts_.size(); }
    std::string wordAtCaret() const;        // "sound.play"; inside a call that of the function
    std::string selectedText() const;
    // A color of the source code (number in kRowColors), darker where the ground is light
    static uint32_t sourceColor(const EditorTheme& theme, int row);

private:
    struct Edit { // one change: at pos, removed was replaced by added
        size_t      pos = 0;
        std::string removed, added;
        size_t      caret = 0, anchor = 0; // before it
    };
    size_t low() const { return caret_ < anchor_ ? caret_ : anchor_; }
    size_t high() const { return caret_ < anchor_ ? anchor_ : caret_; }
    int    lineAt(size_t pos) const;
    size_t lineEnd(int line) const;         // without its line break
    int    columnOf(size_t pos) const;
    size_t posAt(int line, int column) const;
    std::string_view lineText(int line) const;
    int    indentOf(int line) const;        // columns
    void   replace(size_t from, size_t to, std::string_view with, bool joins = false);
    void   changed();                       // lines and long comments anew
    void   moveTo(size_t pos, bool select);
    void   keys(const Frame& f);
    void   typed(std::string_view text);
    void   enter();
    void   indent(bool back);
    void   drawLine(const Frame& f, int line, float x, float y, float charW, int firstColumn, int columns) const;

    std::string         text_;
    std::vector<size_t> starts_{0};  // of the lines
    std::vector<int>    open_{-1};   // per line: it begins inside a long comment or text; -1 no, else level * 2 + comment
    std::vector<Edit>   undo_, redo_;
    size_t              caret_ = 0, anchor_ = 0; // equal = nothing selected
    int                 wantedColumn_ = -1;      // of the caret while it moves up and down
    float               top_ = 0;                // first line shown (whole lines)
    int                 left_ = 0;               // first column shown
    bool                focused_ = false, show_ = false, wantFocus_ = false, drag_ = false, dragBar_ = false;
    bool                joins_ = false;          // the next typed character belongs to the last step of undo
    float               lastClickAt_ = -10, blinkFrom_ = 0;
    unsigned            revision_ = 0;           // counts the changes
    int                 rows_ = 20;              // lines that fit (page up and down)
};
