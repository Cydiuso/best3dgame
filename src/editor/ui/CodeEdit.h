#pragma once
// A text of many lines to edit, with line numbers and the colors of Lua: what the editor shows for a script
// (EditorScript.cpp). Only what writing rules needs - caret and selection by keys and mouse, copy and paste, indenting,
// whole lines (move, double, delete, comment), pairs of brackets, undo of its own, finding and replacing, jumping to a
// line. What the names in the text mean it does not know: that comes from outside (logic/ScriptIndex). ui/TextEdit is its
// small sister for one line.
//
// Lines and columns count from 0 here and from 1 on the screen; positions are bytes into the text. The font has one
// width for all characters, a tab reaches to the next multiple of four columns.
#include <cstdint>
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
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

    struct Note { // something wrong at a line: marked there, the text behind it
        int         line = 0; // from 1
        std::string text;     // as shown
    };
    struct Frame {
        Ui&                ui;
        Overlay&           overlay;
        const Input&       input;
        const Window&      window;
        const EditorTheme& theme;
        float              x = 0, y = 0, w = 0, h = 0; // pixels
        float              scale = 1, time = 0;
        std::span<const Note> notes;
        std::function<bool(std::string_view)> known;  // "sound.play": a function of the engine (gets a color)
        bool               readOnly = false;
        std::string_view   marked;                    // every place of it is marked (what is searched for)
        std::pair<size_t, size_t> link;               // this part is underlined: a click with Ctrl leads somewhere
        std::function<bool(std::string_view)> whole;  // the text has no open block: Enter then adds the "end" that is missing
        bool               keysTaken = false;         // a list above the text has the arrow keys, Enter, Tab and Esc
    };
    bool draw(const Frame& frame); // reads the input too; true: the text was changed
    bool focused() const { return focused_; } // it has the keyboard

    void        takeKeyboard() { wantFocus_ = show_ = true; }
    void        goTo(int line);             // the caret there, in view, with the keyboard
    void        insert(std::string_view text, int caretBack = 0); // replaces the selection; caret so far before its end
    bool        find(std::string_view what, bool forward);        // the next place from the caret on, round the end
    void        append(std::string_view text, int caretBack = 0); // behind everything, after an empty line
    void        replaceAt(size_t from, size_t to, std::string_view with, int caretBack = 0);
    bool        replaceFound(std::string_view what, std::string_view with); // the selection if it is that, then on to the next
    int         replaceAll(std::string_view what, std::string_view with);   // how many
    std::pair<int, int> foundAt(std::string_view what) const; // the selection is number a (from 1, 0 = none) of b places
    void        select(size_t from, size_t to); // the caret behind it, in view, with the keyboard
    void        comment();                      // the lines of the selection: a comment, or none any more
    void        moveLines(int by);              // ... one up (-1) or down
    void        doubleLines(bool below);        // ... once more; the caret stays in the ones above or below
    void        deleteLines();
    void        undo();
    void        redo();
    int         line() const { return lineAt(caret_); }
    int         column() const { return columnOf(caret_); }
    int         lines() const { return (int)starts_.size(); }
    size_t      caret() const { return caret_; }
    size_t      startOf(int line) const { return starts_[(size_t)(line < 0 ? 0 : line < lines() ? line : lines() - 1)]; }
    bool        selected() const { return caret_ != anchor_; }
    unsigned    revision() const { return revision_; } // another one after every change
    // Where the last picture had it (pixels): the top left corner of a place, and the place under a point of the text
    std::pair<float, float> pixelOf(size_t pos) const;
    float       lineHeight() const { return lineH_; }
    std::optional<size_t> placeUnder(float x, float y) const;
    std::optional<size_t> takeLinkClick() { return std::exchange(linkClick_, std::nullopt); } // clicked with Ctrl held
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
    void   enter(const Frame& f);
    void   indent(bool back);
    std::pair<int, int> chosenLines() const; // first and last of the selection
    void   replaceLines(int first, int last, const std::string& with, bool keep); // keep: what was selected stays so
    std::optional<std::pair<size_t, size_t>> bracketPair() const; // the brackets at the caret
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
    float               textX_ = 0, textY_ = 0, textW_ = 0, textH_ = 0, charW_ = 1, lineH_ = 1; // of the last picture
    std::optional<size_t> linkClick_;
    // Worked out when asked for, for the text of one revision
    struct Brackets {
        unsigned                               revision = ~0u;
        std::vector<std::pair<size_t, size_t>> pairs; // sorted by the opening one, and turned round
    };
    mutable Brackets    brackets_;
    struct Places { // of what is searched for
        unsigned            revision = ~0u;
        std::string         what;
        std::vector<size_t> at;
    };
    mutable Places      places_;
    const std::vector<size_t>& placesOf(std::string_view what) const;
};
