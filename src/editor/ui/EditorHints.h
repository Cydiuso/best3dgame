#pragma once

#include "core/Text.h"

// Hints the status bar shows for an area of the editor: what mouse and keys do there, the parts separated by "  ·  ".
// The overview of keys and mouse (F1, EditorHelp.cpp) lists the same texts part by part – so both always say the same
// and a language translates them once.
inline constexpr const char* kHintLogicCanvas =
    trKey("Drag: pin to pin connects, onto empty space suggests fitting nodes  ·  right click on a pin "
          "disconnects  ·  drag on empty space: select with a frame  ·  right button: move the section  ·  "
          "Ctrl+C/V: copy, paste  ·  C: comment  ·  mouse wheel: scale");
inline constexpr const char* kHintAssetCards =
    trKey("Click: select, place with the next click into the scene  ·  double click: open  ·  right "
          "click: rename, move, delete, new  ·  drag onto a folder: move");
inline constexpr const char* kHintAssetTree =
    trKey("Click: show the folder  ·  arrow: fold  ·  right click: rename, move, delete  ·  drop a "
          "card on a folder: move it there");
inline constexpr const char* kHintScript =
    trKey("Ctrl+Space: suggestions  ·  F12 or Ctrl+click: where a name was made, Alt+Left: back  ·  Ctrl+Shift+O: functions  ·  "
          "Ctrl+Shift+F: search in the project  ·  Ctrl+F, Ctrl+H, F3: find, replace  ·  right click: more");
inline constexpr const char* kHintSearch =
    trKey("Click or Enter: go there  ·  F4, Shift+F4: next and previous place, in any tab  ·  Tab: to the other field  ·  Esc: close");
