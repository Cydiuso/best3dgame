// Overview of keys and mouse (F1) – see Editor.h.
//
// One page above everything: what mouse and keys do in the scene, in the asset browser, on the canvas of a rune and
// everywhere. It replaces the list "Controls" that filled the inspector of the scene. F1, Esc or a click close it.
// The parts of the hints of the status bar (ui/EditorHints.h) are listed line by line, so nothing is told twice in
// different words.
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/ui/EditorHints.h"
#include "editor/ui/EditorLayout.h"
#include "platform/Keys.h"

namespace {
struct HelpSection {
    std::string              title;
    std::vector<std::string> lines;
};

// The parts of a hint of the status bar ("a  ·  b  ·  c")
void addParts(std::vector<std::string>& lines, const std::string& hint) {
    static const std::string kSeparator = "  ·  ";
    for (size_t start = 0; start <= hint.size();) {
        const size_t end = std::min(hint.find(kSeparator, start), hint.size());
        if (end > start) lines.push_back(hint.substr(start, end - start));
        start = end + kSeparator.size();
    }
}

std::vector<HelpSection> helpSections() {
    std::vector<HelpSection> sections;
    HelpSection scene{tr("Scene"), {}};
    for (const char* text :
         {trKey("Right mouse button + WASD/Q/E: fly"), trKey("Mouse wheel: forward/back, with RMB speed"),
          trKey("Left: select, drag at the gizmo"), trKey("Shift + click: select several"), trKey("Drag a frame: select what lies in it"),
          trKey("W/E/R: move/rotate/scale"), trKey("R at a volume or shape: drag sides and corners"),
          trKey("(Shift while dragging: snap)"), trKey("Choose an asset below, click into the scene"),
          trKey("(Shift: place several)"), trKey("Del deletes, Ctrl+D duplicates"), trKey("Ctrl+C/X/V: copy, cut, paste"),
          trKey("F: look at it, Ctrl+S: save")})
        scene.lines.push_back(tr(text));
    sections.push_back(std::move(scene));
    HelpSection scripts{tr("Scripts"), {}};
    addParts(scripts.lines, tr(kHintScript));
    for (const char* text : {trKey("Ctrl+T: functions of all scripts, Ctrl+P: open a script, Ctrl+G: to a line"), trKey("Shift+F12: every use of a name"),
                             trKey("Alt+Up/Down: move lines, Ctrl+D: double, Ctrl+Shift+K: delete"),
                             trKey("Ctrl+# or Ctrl+/: comment on or off")})
        scripts.lines.push_back(tr(text));
    sections.push_back(std::move(scripts)); // (below the scene)
    HelpSection assets{tr("Asset browser"), {}};
    addParts(assets.lines, tr(kHintAssetCards));
    addParts(assets.lines, tr(kHintAssetTree));
    sections.push_back(std::move(assets));
    HelpSection ground{tr("Ground of pixels"), {}};
    for (const char* text : {trKey("B brush, L line, P shape, F fill"), trKey("S smooth, R roughen, M select, C clean up"),
                             trKey("[ ] or Ctrl+wheel: size, X: add or erase"), trKey("Shift while painting: the other way")})
        ground.lines.push_back(tr(text));
    sections.push_back(std::move(ground));
    HelpSection runes{tr("Runes"), {}};
    addParts(runes.lines, tr(kHintLogicCanvas));
    runes.lines.push_back(tr("Del deletes, Ctrl+D duplicates"));
    sections.push_back(std::move(runes));
    sections.push_back({tr("Everywhere"),
                        {tr("Ctrl+S: save scene and project"), tr("F5: play, Shift+F5: stop"), tr("Ctrl+Z: undo, Ctrl+Y: redo"),
                         tr("Ctrl+Shift+F: search and replace in the project"), tr("F4, Shift+F4: next and previous place of the search"),
                         tr("Drag the edge between two areas: their size"), tr("F1: this overview")}});
    return sections;
}
} // namespace

// First in the frame: F1 opens it; while it is open it takes mouse and keys (F1, Esc or a click close it)
void Editor::updateHelp() {
    Input& in = window_->input();
    if (!helpOpen_) {
        if (in.wasKeyPressed(VK_F1) && !ui_->typing() && !in.isMouseCaptured() && page_ == Page::Editor) {
            helpOpen_ = true;
            in.swallowFrame();
        }
        return;
    }
    if (in.wasKeyPressed(VK_F1) || in.wasKeyPressed(VK_ESCAPE) || in.wasMouseClicked() || in.wasRightClicked()) helpOpen_ = false;
    in.swallowFrame();
}

void Editor::drawHelp() {
    if (!helpOpen_) return;
    const float S = s(), W = (float)window_->clientWidth(), H = (float)window_->clientHeight();
    const float line = std::max(1.0f, std::round(S)), pad = 18 * S, rowH = 19 * S, titleH = 26 * S, gap = 14 * S;
    const std::vector<HelpSection> sections = helpSections();
    // Two columns: the scene on the left, the rest on the right (a narrow window: one below the other is too tall, so
    // the columns only get narrower)
    const float w = std::min(W - 40 * S, 980 * S), columnW = (w - 3 * pad) * 0.5f;
    auto heightOf = [&](const HelpSection& section) { return titleH + (float)section.lines.size() * rowH + gap; };
    float left = 0, right = 0;
    for (size_t i = 0; i < sections.size(); ++i) (i < 2 ? left : right) += heightOf(sections[i]);
    const float headH = 40 * S, h = std::min(H - 30 * S, headH + std::max(left, right) + pad);
    const float x = std::round((W - w) * 0.5f), y = std::round((H - h) * 0.5f);
    overlay_->rect(0, 0, W, H, 0x00000080); // the editor behind it steps back
    overlay_->rect(x, y, w, h, th().panel);
    overlay_->outline(x, y, w, h, line, th().border);
    overlay_->rect(x, y, w, headH, th().header);
    overlay_->text(x + pad, y + (headH - Overlay::lineHeight(1.2f * S)) * 0.5f, tr("Keys and mouse"), th().text, 1.2f * S, true,
                  FontStyle::Bold);
    const std::string close = tr("F1 or Esc: close");
    overlay_->text(x + w - pad - Overlay::textWidth(close, S), y + (headH - Overlay::lineHeight(S)) * 0.5f, close, th().textDim, S);
    float columnY[2] = {y + headH + pad * 0.7f, y + headH + pad * 0.7f};
    for (size_t i = 0; i < sections.size(); ++i) {
        const int   column = i < 2 ? 0 : 1;
        const float cx = x + pad + (float)column * (columnW + pad);
        float&      cy = columnY[column];
        if (cy + titleH > y + h - 6 * S) continue; // (a low window: what does not fit is left out)
        overlay_->text(cx, cy, sections[i].title, th().accent, S, true, FontStyle::Bold);
        cy += titleH;
        for (const std::string& text : sections[i].lines) {
            if (cy + rowH > y + h - 6 * S) break;
            // What you do in the color of text, what it does paler ("Mouse wheel: scale")
            const size_t colon = text.find(": ");
            const std::string what = colon == std::string::npos ? text : text.substr(0, colon + 1);
            const float whatW = Overlay::textWidth(what, S);
            overlay_->text(cx, cy, fitText(what, columnW, S), th().text, S);
            if (colon != std::string::npos && whatW + 6 * S < columnW)
                overlay_->text(cx + whatW + 5 * S, cy, fitText(text.substr(colon + 2), columnW - whatW - 5 * S, S), th().textDim, S);
            cy += rowH;
        }
        cy += gap;
    }
}
