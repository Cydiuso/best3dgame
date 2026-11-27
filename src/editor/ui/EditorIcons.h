#pragma once

#include "editor/ui/SvgIcon.h"

// Icons of the editor. Their drawings are SVG files (assets/icons, embedded into the program); the editor rasterizes
// them in the pixel size of the interface into the image atlas and tints them with a color of the theme
// (Editor::icon). A new icon: file in assets/icons, entry in EDITOR_ICONS (CMakeLists.txt), here and in the table of
// EditorIcons.cpp.
enum class Icon {
    ChevronDown, // "there is more behind this button"
    Minimize,    // window buttons of the title bar
    Maximize,
    Restore,
    Close,
    Save,
    Play,
    Projects, // the project selection
    Project,  // one project
    Folder,
    Options,
    Quit,
    Rune,     // a rune (graph of visual logic, logic/Project.h)
    Scene,    // a scene (map)
    Template, // a template (asset with properties)
    Character, // a rune of the kind Character (movement and figure)
    Camera,   // a rune of the kind Camera
    Hud,      // a rune of the kind HUD
    ChevronRight, // a folded row: there is more below it
    Eye, // list of the objects: shown in the editor
    EyeOff, // ... hidden in the editor
    Lock, // ... locked: a click into the scene does not select it
    Search, // a field that filters a list
    Prefab, // a prefab: objects saved as an asset of the project
    Model, // a model file of the project (glTF)
    Crosshair, // pick a thing by clicking it in the scene
    Check, // the value that applies, in a list to choose from
    Count
};

inline constexpr float kIconSize = 16;      // edge of an icon in UI units (the drawings fill a 24 x 24 grid)
inline constexpr float kIconLargeSize = 40; // the same drawings large, e.g. on the cards of the asset browser
// Pixel row of the image atlas (HudRenderer::kImageAtlasSize) from which the icons lie; above it the thumbnails
// (from 768: six rows of thumbnails = 48 assets above it, four rows of icon cells = 32 icons twice)
inline constexpr int kIconStripTop = 768;

// The drawing of an icon (read once)
const SvgIcon& editorIcon(Icon which);
