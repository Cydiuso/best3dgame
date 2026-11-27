#pragma once

#include <cstdint>
#include <span>
#include <string_view>

#include "ui/Ui.h"

// Colors of the editor. The game keeps its warm bronze look (UiColor); a tool you look at for hours wants calm, neutral
// surfaces on which the scene and the colored things (nodes, pins, thumbnails) stand out – as Unreal, Unity, Godot and
// Blender do it. Several themes to choose from (title bar or project page), saved in editor/panels.txt ("theme KEY").
//
// The surfaces lie in layers, each a little lighter than the one below: window (ground of pages and of the area behind
// the panels) < panel < header (title strip of a panel, bars) < title bar (the strip you grab to move the window – it
// must stand out). Borders are darker than the panels in the dark themes, so areas are separated without bright lines.
// All colors sRGB as 0xRRGGBBAA.
struct EditorTheme {
    const char* key;  // in the settings file and for --theme
    const char* name; // displayed (English, translated when shown)
    UiTheme     ui;   // the widgets (buttons, fields, rows)
    uint32_t    window, panel, header, titleBar, border;
    uint32_t    text, textDim, accent, ok, error;
    uint32_t    selection; // selected row of a list
    uint32_t    hover;     // row under the mouse (laid over the ground)
    uint32_t    closeHot;  // "close" under the mouse
    uint32_t    splitter;  // draggable edge under the mouse
    uint32_t    tooltip;   // ground of an explanation at the mouse
    // Logic canvas
    uint32_t    canvas, gridLine, nodeBody, nodeBorder;
    uint32_t    nodeTitle; // text on the colored head of a node (the heads keep their colors in every theme)
    uint32_t    execPin;   // flow pins and links (the data pins keep their colors)
    uint32_t    backdrop;  // 0xRRGGBB: background of the template preview and of pages the renderer clears
    bool        textShadows; // drop shadows under text (only the bronze look of the game uses them)
};

// Colors for the rows of the list of the objects (SceneEntity::color 1..kEntityColors -> index 0..7): mid tones that
// stand out on dark and on light panels alike; the same in every theme, since they are saved with the scene
inline constexpr uint32_t kRowColors[8] = {0xE0605AFF, 0xE8914AFF, 0xDDBB44FF, 0x7CC466FF,
                                           0x4FBDB0FF, 0x5A9CE8FF, 0xA682E6FF, 0xDD7CB8FF};

std::span<const EditorTheme> editorThemes(); // the first is the default
// Theme of this key; unknown or empty: the default
const EditorTheme& editorTheme(std::string_view key);
