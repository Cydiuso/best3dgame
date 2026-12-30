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
    Script,   // a script (rules as text, logic/Script.h)
    Scene,    // a scene (map)
    Template, // a template (asset with properties)
    Translation, // the texts of the project in other languages
    Character, // a rune of the kind Character (movement and figure)
    Camera,   // a rune of the kind Camera
    Screen,   // a rune of the kind Screen
    ChevronRight, // a folded row: there is more below it
    Eye, // list of the objects: shown in the editor
    EyeOff, // ... hidden in the editor
    Lock, // ... locked: a click into the scene does not select it
    Search, // a field that filters a list
    Prefab, // a prefab: objects saved as an asset of the project
    Model, // a model file of the project (glTF)
    Crosshair, // pick a thing by clicking it in the scene
    Check, // the value that applies, in a list to choose from
    // Kinds of objects (list of the objects, cards without a picture): Editor::kindIcon
    Group, // a group: an empty object that holds others together
    Volume, // a volume: an invisible box the rules ask about
    Tree, // a tree
    Light, // a light (torch)
    Spawn, // a spawn point
    Rock, // a gathering spot
    Wall, // a building piece
    Road, // a road or one of its points
    Star, // a pickup
    Crystal, // a structure (and the model of a crystal)
    House, // an enemy spawn point
    Cone, // a loose object of the physics
    Stop, // stops a sound that is playing
    Sound, // a sound file of the project
    Image, // an image file of the project
    // The tools of the ground of pixels of a map in 2D (EditorGround.cpp)
    GroundBrush, GroundLine, GroundShape, GroundFill, GroundSmooth, GroundRough, GroundSelect, GroundClean,
    Count
};

inline constexpr float kIconSize = 16;      // edge of an icon in UI units (the drawings fill a 24 x 24 grid)
inline constexpr float kIconLargeSize = 40; // the same drawings large, e.g. on the cards of the asset browser
// Pixel row of the image atlas (HudRenderer::kImageAtlasSize) from which the icons lie; above it the thumbnails
// (from 768: six rows of thumbnails = 96 assets above it, four rows of icon cells = 128 cells: every icon small, and
// large those the cards of the asset browser show – kLargeIcons in EditorIcons.cpp)
inline constexpr int kIconStripTop = 768;
// From this row the pictures of the projects (project selection, EditorProjects.cpp): cells of kPreviewW x kPreviewH
inline constexpr int kPreviewStripTop = 1024;
inline constexpr int kPreviewW = 320, kPreviewH = 180;

// The drawing of an icon (read once)
const SvgIcon& editorIcon(Icon which);
