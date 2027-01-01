#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_set>
#include <vector>

#include "core/System.h"
#include "editor/ui/CodeEdit.h"
#include "editor/ui/EditorIcons.h"
#include "editor/ui/EditorTheme.h"
#include "game/Game.h"
#include "game/GrassField.h"
#include "game/SceneObjects.h"
#include "logic/LogicWatch.h"
#include "logic/ScriptIndex.h"
#include "logic/Project.h"
#include "models/PropModels.h"
#include "platform/Clock.h"
#include "platform/Window.h"
#include "renderer/Camera.h"
#include "renderer/MeshData.h"
#include "renderer/Renderer.h"
#include "renderer/TerrainData.h"
#include "renderer/TreeData.h"
#include "renderer/overlay/Overlay.h"
#include "scene/Prefabs.h"
#include "scene/Scene.h"
#include "world/PixelEdit.h"
#include "ui/Ui.h"
#include "world/Details.h"
#include "world/Wind.h"
#include "world/World.h"

struct MediaData; // what was made of an image or sound of a project (EditorMedia.cpp)

// Command line of the editor (EditorMain.cpp)
struct EditorOptions {
    int         maxFrames = 0;      // > 0: test run, exit after this many frames
    std::string screenshotPath;     // test run: last image as BMP
    std::string openScene;          // --scene NAME: open right away
    std::string newScene;           // --new eigen|seed: create a new scene right away
    std::string script;             // --script "...": editing steps for tests (see Editor::runScript)
    // Without one of --scene, --new, --project, --workspace or --script the editor starts with the project selection
    std::string project;            // --project NAME: edit this project (otherwise the example "Verteidigung")
    std::string workspace;          // --workspace scene|project|logic|templates: start with this tab (logic: the first
                                    // rune of the project, templates: the first template)
    std::string theme;              // --theme KEY: colors (EditorTheme.h; test runs use the default without it)
    std::optional<Camera> camera;   // --cam X Y Z YAW PITCH
    float       hours = -1;         // --time
    bool        rebuildThumbnails = false; // --new-thumbnails: render all thumbnails anew (otherwise from the cache)
    bool        vsync = true;
    bool        hidden = false;     // --hidden: test run without a window on the screen
    std::string language;           // --lang CODE: language of the interface (test runs are English without it)
};

// Editor (best3dgame_editor): develop a project without C++ – with the real renderer of the game.
//
// Start: the project selection (EditorProjects.cpp) – projects as cards, new project, settings. Everything else needs
// an open project.
//
// Window with an open project, from top to bottom:
//   title bar      program, "Project: NAME" ("*" = unsaved), theme, language, window buttons
//   main bar       tabs: the scene, the project and every rune or template opened | Save (everything), Play (F5)
//   workspace      what the active tab shows, in areas; every edge between two areas can be dragged (divider), the
//                  sizes are remembered per kind of tab
//   status bar     messages, otherwise a hint what the mouse and keys do here; on the right figures of the workspace
// (EditorChrome.cpp)
//
// Workspace "Scene" (Editor.cpp): the scene tree on the left, the inspector of the selected object (or of the brush) on
// the right, in the middle the scene with a strip of tools above and the asset browser below. The button "Scene: NAME"
// opens the list of the scenes (open another one, create a new one). A project plays on one scene, its map.
// Viewport controls: hold the right mouse button = look around, meanwhile fly with WASD/Q/E (Shift faster, mouse wheel
// changes the speed); otherwise mouse wheel = forward/back. Left click selects an object, dragging moves it on the
// ground. Click an asset in the browser, then click into the scene = place (Shift: several in a row). Tool "Terrain":
// painting with the left button raises/lowers/smooths/levels (custom map). Del deletes, Ctrl+D duplicates, F brings the
// camera to the object, Esc cancels. Ctrl+Z / Ctrl+Y undo and redo every change (EditorHistory.cpp).
//
// Tab "Project" (EditorProjectPage.cpp): map, play style, game mode with its phases, the runes every match runs and the
// templates. A rune tab = a graph of nodes you connect; a template tab = an asset with properties (e.g. an enemy with
// this much health) – see EditorLogic.cpp. Tabs: EditorTabs.cpp.
//
// Performance: painting the terrain computes and loads only the part that changed (uploadTerrain; grass, trees and
// the mesh for ray-traced shadows follow on release). Trees: only the placements change, the models stay.
class Editor {
public:
    int run(const EditorOptions& options);

private:
    enum class Tool { Select, Sculpt };
    enum class Brush { Raise, Lower, Smooth, Flatten };

    // --- Scene ---
    void newCustomScene(const std::string& name, float halfSize);
    void newSeedScene(const std::string& name, uint32_t seed, const std::string& landscape); // (a template of the project)
    Project       shownProject() const; // with the standards of its settings, as a new world has it
    WorldSettings sceneWorldSettings() const;
    struct WorldClock sceneClock() const; // the time of day of the open scene
    void followLandscape();
    void newFlatScene(const std::string& name); // a map in 2D (Scene::flatMap)

    // --- A map in 2D (Scene::flat, EditorFlat.cpp): edited in a view of its pictures as the game draws them
    // (game/FlatView.h) instead of the scene in 3D. The usual clicks work there: placing (groundUnderCursor gives the
    // point of the plane under the mouse), selecting (pickEntity the object whose picture is there); dragging moves
    // the selection in the plane (blocks by whole cells), the right button moves the view, the wheel zooms ---
    bool       flatScene() const { return scene_ && scene_->flat; }
    void       updateFlatCamera();   // (instead of the camera in 3D)
    void       updateFlatClicks();   // (instead of the gizmo and the frame for several)
    void       drawFlatScene();      // its picture between the panels (before them: they cover what sticks out)
    FlatView   flatView() const;
    bool       flatPoint(Vec3& out) const;                  // the point of the plane under the mouse
    bool       flatBox(const SceneEntity& e, float box[4]) const; // what its picture covers: min x, y, max x, y (m)
    uint32_t   flatPick(bool volumesOnly) const;           // the smallest object under the mouse (0 = none)
    void       ensureFlatSprites();  // the built-in looks and the images of the project in the atlas
    // File names in the folder "images" of the project, sorted (looked at again once a second)
    const std::vector<std::string>& projectImages();
    std::vector<std::string> projectImages_;
    std::string              projectImagesOf_;
    double                   projectImagesAt_ = -1;
    // The rows of an object of a map in 2D in the inspector: its picture, which way it faces (EditorFlat.cpp)
    bool       lightRows(SceneEntity& e, float x, float& y, float w);
    bool       flatObjectRows(SceneEntity& e, const AssetDef* def, float x, float& y, float w);
    // The ground of pixels (Scene::ground) with the tool "Paint ground" (tool_ Sculpt in a map in 2D, EditorGround.cpp):
    // its own row of tools in the inspector; each shows what it will change before it does, and is one step of undo.
    // What the tools do to the pixels: world/PixelEdit.h
    enum class GroundTool { Brush, Line, Shape, Fill, Smooth, Rough, Select, Clean, Count };
    struct GroundEdit {
        GroundTool tool = GroundTool::Brush;
        bool       erase = false;      // add or take away (Shift turns it round while held)
        int        material = 1;       // what is added
        float      radius = 1.0f;      // m: brush, line, smoothing, roughening
        int        strength = 1;       // of smoothing, 0..2
        float      rockSize = 0.6f;    // m: how far roughening breaks the edge
        float      edge = 0;           // m: how rough the edge of a shape is
        bool       curved = false;     // the shape swings through its points instead of having corners there
        float      crumbArea = 2.0f;   // m²: smaller pieces are crumbs
        // A stroke, a line or a drag while the left button is held
        bool        down = false;
        Vec3        start, last;       // m of the plane
        double      lastPass = 0;      // smoothing and roughening go in passes
        PixelGround before;            // roughening: the ground as the stroke found it
        bool        lineStarted = false; // a line begun with a click: the next click ends it
        std::vector<PixelGround::OutlinePoint> points; // of the shape being drawn
        // The selection: what is selected (of the ground with this number of changes; another one: dropped), the drag
        // that frames or moves it, and what was copied
        pixeledit::Mask  selection;
        uint64_t         selectionOf = 0;
        enum class Drag { None, Frame, Move } drag = Drag::None;
        bool             copy = false; // moving leaves the pixels where they were
        pixeledit::Piece clipboard;
        // What the tool would change where the mouse is, made anew only when something of the key is another
        pixeledit::Patch preview;
        std::string      previewKey;
        int              crumbs = 0;   // pieces in the preview of "clean up"
        pixeledit::Fill  filled = pixeledit::Fill::Done; // of the preview of filling
        // Air that cannot be filled, as the last preview found it (at this PixelGround::changes()): over it nothing is
        // looked for again while the mouse moves
        pixeledit::Mask  refused;
        pixeledit::Fill  refusal = pixeledit::Fill::Done;
        uint64_t         refusedOf = 0;
    };
    GroundEdit ground_;
    bool       groundActive() const { return tool_ == Tool::Sculpt && flatScene() && !scene_->ground.empty(); }
    void       updateGround();         // the mouse (instead of selecting objects)
    void       updateGroundKeys();     // the keys of the tools (instead of those of the objects)
    void       drawGround(const FlatView& view); // preview and cursor over the picture of the map
    void       flatGroundRows(float x, float& y, float w);
    void       addFlatGround();        // a ground where the view is (64 x 16 m, its bottom 4 m of the first material)
    std::string groundHint() const;    // the hint bar while a tool of the ground is chosen
    bool       groundScript(const std::string& cmd, std::istream& in); // the script steps "ground-..."
    void       chooseGroundTool(GroundTool tool);
    int        groundPaint() const;    // what adding or erasing writes now (Shift included)
    void       groundApply(const pixeledit::Patch& patch); // writes it; the selection stays with its ground
    void       groundStroke(const Vec3& from, const Vec3& to); // brush, smoothing, roughening along this way
    void       groundFill(const Vec3& at);
    void       closeGroundShape();
    pixeledit::Patch groundShape(const Vec3* mouse) const; // the shape as it is, with the mouse as its next point
    void       groundSelect(const Vec3& from, const Vec3& to, bool add); // a frame, or a click on a piece
    void       groundMove(int dx, int dy, bool copy); // the selection by so many pixels (dy down)
    void       groundMirror();
    void       groundDeleteSelection();
    void       groundCopy();
    void       groundPaste(const Vec3& at);
    void       groundRemoveCrumbs();
    void       resizeGroundBrush(int steps); // larger or smaller, in fixed steps
    static constexpr float kMinFlatPixels = 0.5f; // the farthest a map in 2D is seen from (FlatCamera::pixels)
    FlatCamera flatCamera_{.x = 0, .y = 6, .pixels = 4};
    FlatGroundLook groundLook_;      // the colours of the ground of pixels of the map (game/FlatView.h)
    bool       flatPanning_ = false, flatDragging_ = false, flatMoved_ = false;
    float      flatMouseX_ = 0, flatMouseY_ = 0;
    Vec3       flatGrabAt_;          // the point of the plane where the drag began
    // A frame drawn from an empty spot selects what it touches (flatFraming_; corner where it began, screen pixels);
    // a side of the one selected volume or shape dragged changes its size (flatSide_: 0..3 = left, right, top, bottom)
    bool       flatFraming_ = false;
    float      flatFrameX_ = 0, flatFrameY_ = 0;
    int        flatSide_ = -1;
    int        flatSideUnder() const; // the side of the selected volume or shape under the mouse (-1 = none)
    // Selects what touches the box x0..x1, y0..y1 of the plane (m), added to the selection or instead of it; how many
    int        selectInFlatFrame(float x0, float y0, float x1, float y1, bool add);
    void       flatSideHandles(const FlatView& view) const; // (drawn at its sides)
    bool       flatSpritesFresh_ = false;
    double     flatSpritesCheckAt_ = 0;
    std::string flatImagesKey_;      // names, sizes and dates of the image files in the atlas
    // adoptProject: if the scene belongs as a map to another project, load that one along (adoptProjectFor)
    bool openScene(const std::string& name, bool adoptProject = true);
    void saveScene();
    void playScene();               // save and start in the game: the scene alone, or as a match if it is the map
    void saveAll();                 // scene and project, whatever has changes (button "Save", Ctrl+S)
    void play();                    // button "Play", F5
    void closeScene();              // back to the list of the scenes
    bool sceneIsMap() const { return scene_ && !project_.map.empty() && project_.map == scene_->name; }
    // Build and upload world, terrain, trees, grass for scene_; fresh = another scene (its history and the aids of the
    // list begin anew), otherwise only into the renderer again (after playing in the editor)
    void loadSceneWorld(bool fresh = true);
    void setGrassBare(); // where no grass grows: under roads, floors and blocks; everywhere on a hidden ground
    // The models of the engine (files of several MB, most of a second): loaded before the first thing that can show
    // one - a scene, a thumbnail, the preview of a structure, a game with a world. A project of screens never does
    void uploadTerrain(bool finished = true); // load the terrain anew after painting: only the part that changed
    void noteTerrainChange(float x0, float z0, float x1, float z1); // heights in this rectangle (m) changed
    TerrainData terrainData_;       // custom map: what the renderer has (uploadTerrain updates the changed part)
    float       terrainRect_[4] = {}; // x0, z0, x1, z1 (m): what has changed since the last upload
    bool        terrainRectValid_ = false, terrainWhole_ = false; // ... or all of it (a change at the edge of the map)
    bool        terrainShadowStale_ = false; // the mesh for ray-traced shadows still has the heights before painting
    void uploadTrees();             // trees of the world + placed trees
    void markChanged(bool trees);   // scene changed (trees: set up anew)

    // --- Frame ---
    void updateCamera(float dt);
    // Personal views live in panels.txt, separate from the starting view shared with the scene.
    std::map<std::string, Scene::EditorView> sceneViews_;
    std::string sceneViewKey(const std::string& name, bool flat) const;
    Scene::EditorView currentView() const;
    void rememberSceneView();
    void restoreSceneView();
    void keepView();       // the view into the scene, saved with it (Scene::editorView)
    bool viewMoved() const;
    void updateViewport(float dt);
    void sculpt(const Vec3& at, float dt);
    void buildSceneMeshes();        // objects without a dedicated renderer, markers, torches
    void drawSceneWorkspace(float dt);
    void drawViewBar();             // strip above the scene: which scene, tools
    void drawSceneTree();           // list of the objects (EditorSceneTree.cpp)
    void drawInspector();
    void drawAssets();              // asset browser (EditorAssets.cpp)

    // --- Frame of the window (EditorChrome.cpp) ---
    void drawTitleBar();            // own title bar with the window buttons (the window has no system frame)
    // Button of a bar that opens something (a list, a menu): label on the left, an arrow on the right. Returns its
    // width through w; true when clicked
    bool dropButton(std::string_view label, float x, float y, float maxW, float h, float& w);
    void drawMainBar();             // tabs, save, play
    void drawStatusBar();
    void applyTheme(std::string_view key);
    const EditorTheme& th() const { return *theme_; }
    // Title strip of an area; returns the y below it (pixels)
    float panelHeader(float x, float y, float w, std::string_view title);
    void  panelGround(float x, float y, float w, float h); // ground of an area
    void  say(std::string text, double seconds = 4);        // message in the status bar (also in the log)
    // A step that would discard unsaved work needs a second click within a few seconds: the first one only says so
    bool  confirmed(std::string_view action, std::string_view question);
    const EditorTheme* theme_ = &editorTheme({});
    std::string themeKey_;          // as saved in panels.txt (empty = default)
    std::string language_;          // language of the interface as saved in panels.txt (code; empty = the game's)
    std::string hint_, figures_;    // status bar of this frame: what you can do here; figures of the workspace
    std::string panelHint_;         // ... from the area under the mouse (list of the objects, asset browser): goes first
    uint32_t    figuresColor_ = 0;
    std::string confirmAction_;     // action waiting for its second click
    double      confirmUntil_ = 0;

    // --- Menu of the title bar and options of the editor (EditorMenu.cpp) ---
    // The button "Project: NAME" at the left of the title bar opens a menu: save, play, project selection, the projects
    // opened last, folder of the project, options, quit. While it is open nothing below it sees the mouse or keys
    // (Input::swallowFrame) – so updateMenu runs first in the frame and drawMenu last.
    enum class MenuAction { None, Save, Undo, Redo, Search, Play, Projects, Recent, Folder, Export, Options, Quit };
    struct MenuItem {
        std::string label, key; // key: shortcut shown at the right
        Icon        icon = Icon::Count; // in front of the label (Count = none)
        MenuAction  action = MenuAction::None;
        std::string project;    // Recent: which one
        bool        enabled = true;
        bool        heading = false, separator = false; // not clickable: small heading, line
    };
    std::vector<MenuItem> menuItems() const;
    void  menuLayout(const std::vector<MenuItem>& items, float& w, float& h) const;
    void  updateMenu();
    void  drawMenu();
    void  runMenu(const MenuItem& item);
    void  showProjectFolder();
    void  showFolder(const std::filesystem::path& dir); // in the file manager of the system
    bool  menuOpen_ = false;
    int   menuHot_ = -1;
    float menuButtonW_ = 0;          // width of the button in the title bar (pixels, from the last frame)
    ChildProcess folderProcess_;     // file manager started by "Show the folder"
    // Options: a page of its own (drawOptionsPage) – the settings on the left, next to them the scene keeps running so
    // you see what the graphics levels of the preview do. Saved in panels.txt; test runs use the defaults
    void drawOptionsPage();
    bool  optionsOpen_ = false;
    bool  coveredByPage() const { return optionsOpen_ || exportOpen_; } // the options in place of the workspace, or the export above it
    float optionsScroll_ = 0, optionsWidth_ = 0; // width of the column of settings (pixels) while the scene is shown
    // Size of the interface in percent (kMinUiScale..kMaxUiScale): 100 = one unit is one pixel on a display without
    // scaling – a fixed size as in other tools (times Window::displayScale), not a share of the window
    static constexpr int kMinUiScale = 50, kMaxUiScale = 200;
    int   uiScalePercent_ = 100;
    int   fontPercent_ = 100;        // font size (80..125)
    float displayScale_ = 1;         // scale of the display the window is on (test runs: 1)
    bool  openLastAtStart_ = false;  // skip the project selection: straight into the project opened last
    // Graphics of the scene in the editor (the "preview"): level per setting, -1 = as the renderer starts (by GPU)
    enum Gfx { GfxShadows, GfxMsaa, GfxScale, GfxReflections, GfxClouds, GfxShafts, GfxBloom, GfxOcclusion, kGfxCount };
    static const char* gfxName(Gfx g);        // key in panels.txt
    int   gfxLevel(Gfx g) const;              // current level, read from the renderer
    int   gfxLevels(Gfx g) const;             // number of levels
    void  setGfxLevel(Gfx g, int level);      // applies it (the renderer may refuse, e.g. ray tracing)
    std::string gfxText(Gfx g) const;         // level as displayed
    int   gfx_[kGfxCount] = {-1, -1, -1, -1, -1, -1, -1, -1};
    std::vector<std::string> recent_;         // projects opened last, newest first (panels.txt)

    // --- Project selection and list of the scenes (EditorProjects.cpp) ---
    enum class Page { Projects, Editor };
    struct ProjectEntry {
        std::string name;
        bool        example = false;  // built in and not changed by the user
        std::filesystem::file_time_type time{};
        int         preview = -1;     // cell of its picture in the image atlas (-1 = none: a placeholder)
    };
    void refreshProjects();
    void drawProjectsPage();
    void drawProjectCards(float x, float y, float w, float h, std::string& open);
    void drawProjectsFolder(float x, float y, float w);
    void projectMenu(const std::string& name);     // right click on a card
    void duplicateProject(const std::string& name);
    void deleteProject(const std::string& name);   // (a changed example goes back to the built-in one)
    void changeProjectsFolder(const std::filesystem::path& dir); // empty = the standard folder
    // Projects that lie elsewhere (logic/Project.h AddedProject): into the list, out of it - their files stay
    void addProject(std::filesystem::path dir);    // its folder or its project.txt
    void forgetProject(const std::string& name);
    // The name of the open project changed (typed, undone): an added one keeps its folder, one of the projects folder
    // is saved under its new name there. Once per frame and before saving
    void followProjectName();
    bool nameTaken();                              // ... but never over another project: says so, nothing is saved
    std::filesystem::path addedDir_;               // the folder of the open project if it is an added one
    std::string           folderNamedBy_;          // the name its folder is found by (setOpenProject)
    std::string           savedName_;              // its name when it was loaded or saved

    // --- Pictures of the projects (EditorProjects.cpp): a card in the project selection shows one – the picture the
    // user gave the project (an image file dropped onto its card, or "Use the current view as its picture": the file
    // preview.png/.jpg/.bmp in the folder of the project, it goes along with the project), otherwise the view of its
    // scene the editor took when it was saved, closed or left (userDataDir()/editor/previews, only on this machine); a
    // project without a scene: what its screen rune draws, and what the game took while it was played
    // (Game::updateProjectPicture).
    // In the image atlas from kPreviewStripTop; a project beyond its cells shows the placeholder ---
    enum class PictureWish { None, Auto, Own };
    void  loadProjectPictures();                   // the pictures of projectList_ into the atlas
    bool  setOwnPicture(const std::string& project, const std::filesystem::path& image); // copy an image file
    void  removeOwnPicture(const std::string& project);
    void  wishPicture(PictureWish wish);           // take the view of the scene with the next pictures (if shown)
    void  updatePicture(bool sceneShown);          // per frame: request the capture, store it when it is there
    bool  pictureBusy() const { return pictureWish_ != PictureWish::None; }
    PictureWish pictureWish_ = PictureWish::None;
    int         pictureFrames_ = 0;                // frames waited for it
    bool        pictureRequested_ = false;
    bool        closeAfterPicture_ = false;        // close the project as soon as its picture is taken
    int         pictureRect_[4] = {};              // section of the scene in the window when it was requested
    int         screenPictureRect_[4] = {};        // where the page "Screen" drew the game in this frame, w = 0: nowhere

    // --- The window: small while the project selection is shown (like the launchers of other engines), the size of
    // the editor while a project is open (fitWindowToPage) ---
    void  fitWindowToPage();
    void  resizeToLauncher();
    Clock openingClock_;                           // since a project began to open (log)
    int   heldFrames_ = 0;                         // pictures until the window, held back for its new size, shows again

    // --- Opening a project: a loading screen (its picture, its name, how far it is) in the window as it is. Every step
    // runs between two pictures; then the editor draws a few pictures unseen behind the loading screen, which loads and
    // makes what they need, and only then the window takes the size of the editor (fitWindowToPage) ---
    struct OpeningStep {
        const char*           text; // what it does (English, translated when shown)
        std::function<void()> run;
    };
    void beginOpening(const std::string& name, std::vector<OpeningStep> steps);
    bool opening() const { return openingAt_ >= 0; }
    bool openingUnseen() const { return openingAt_ > (int)openingSteps_.size(); } // the editor draws behind it
    void updateOpening();                          // per frame: the next step
    void drawOpening();
    static constexpr int kUnseenFrames = 3;
    std::vector<OpeningStep> openingSteps_;
    int         openingAt_ = -1;                   // -1 = none; 0 = its first picture, then one more per frame
    bool        openingHeld_ = false;              // test: it stays as it is (script step "loading-screen")
    std::string openingName_;
    int         openingPicture_[2] = {};           // pixels of its picture in the atlas (from kPreviewStripTop), 0 = none
    bool  launcherShown_ = false;                  // the window has the size of the project selection
    bool  startingInProject_ = false;              // started straight into a project: no small window meanwhile
    bool  editorMaximized_ = false;                // the editor's window as it was before the selection made it small
    int   editorSize_[2] = {1600, 900};            // pixels
    std::string projectSearch_;                    // filter of the cards (over the projects and the templates)
    // The built-in examples the user has not changed lie in a folder of their own among the cards, "Templates"
    bool        templatesOpen_ = false;
    void        openTemplates(bool open);
    std::vector<size_t> shownProjects() const;     // the cards to show: places in projectList_
    std::string projectHot_;                       // the card under the mouse (an image dropped there is its picture)
    double      projectClickAt_ = -10;             // last click on a card (a double click opens it)
    void        dropOnProjects(const std::filesystem::path& file); // a file dragged onto the project selection
    void        leaveProject();                    // back to the selection (closeProject, after the picture)
    bool        folderEditing_ = false;            // the field to type a folder is open: another one of the projects ...
    bool        folderAdds_ = false;               // ... or that of a project to add to the list
    bool        folderFresh_ = false;              // just opened: it takes the keys
    void        openFolderField(bool adds);
    void        chooseProject();                   // the dialog of the system for the folder of a project to add
    void        updateFolderChoice();              // per frame: its answer
    std::string folderText_;
    void openProject(const std::string& name);   // load it and show its map (behind the loading screen)
    void readProject(const std::string& name);   // ... its first step
    void showProject();                          // ... its second: the page of the editor with the map
    void closeProject();                         // back to the project selection
    void createProject();
    void drawScenesPage(float x0, float y0, float x1, float y1);
    // A game in 2D (the camera of the project shows only the HUD, CameraView::Screen, and there is no map) has no scene
    // to edit: the workspace Scene shows its screen instead – the screen rune drawn as the player sees it, with the start
    // values of the match (drawScreenPage, EditorProjects.cpp)
    bool screenProject() const;
    void drawScreenPage(float x0, float y0, float x1, float y1);
    void showScreenPage(int page); // another value of screenMenuPage_
    ScreenGraph                  screenPreview_;     // the screen rune of that page, compiled when screenKey_ changes
    Overlay                   screenOverlay_; // what it draws, moved into the page
    ScreenSprites             screenSprites_;   // the images of that rune, as the renderer has them
    std::string               screenImagesKey_; // names, sizes and dates of the image files they were built from
    std::string               screenKey_;     // project, rune and projectRevision_ it was compiled for
    // The page as an editor of the screen: what it shows (shape and size of the picture; the menu and its page) and
    // what is picked - the node of a rune of the project that drew the thing under the mouse. Dragging moves it: its
    // x and y from its anchor, in units of the interface (so the result fits every window)
    bool                      screenPageOpen_ = false; // shown in a project with a world too (inspector of the rune)
    int                       screenShape_ = 0, screenSize_ = 1; // which shape and size of the picture (drawScreenPage)
    // -1 = the screen alone, 0..9 the menu on that page, 10..19 the title screen on page 0..9 (it stands alone),
    // -2 = the figure choice open over the screen (the figures of the project, with their pictures in 2D)
    int                       screenMenuPage_ = -1;
    std::shared_ptr<const FigureCatalog>  screenFigureCatalog_;   // (made with the preview: screenKey_)
    std::vector<std::string>              screenFigurePictures_;
    std::vector<ScreenGraph::Frame::Figure> screenFigures_;
    std::string               screenPickRune_;         // the picked node: its rune and its number there (0 = none)
    uint32_t                  screenPickNode_ = 0;
    bool                      screenPickMenu_ = false; // it is a thing of the menu (drawn at the scale of the menus)
    bool                      screenDragging_ = false, screenDragMoved_ = false;
    float                     screenDragMouseX_ = 0, screenDragMouseY_ = 0; // the mouse when the drag began ...
    // More picked things (Shift + click): moved and deleted together with the one the panel shows
    std::vector<std::pair<std::string, uint32_t>> screenAlso_;
    struct ScreenGrab {          // a node that a drag moves: its rune, its number and its x and y when the drag began
        std::string rune;
        uint32_t    node = 0;
        double      x = 0, y = 0;
        float       unit = 1; // pixels per unit where it stands
    };
    std::vector<ScreenGrab>   screenGrab_;
    // While dragging: the frame of all that moves when the drag began (pixels of the picture) and the lines it snaps
    // to - edges and middles of the other things and of the picture -, and the guide shown now (-1 = none)
    float                     screenGrabBox_[4] = {0, 0, 0, 0};
    std::vector<float>        screenSnapX_, screenSnapY_;
    float                     screenGuideX_ = -1, screenGuideY_ = -1;
    std::optional<std::pair<float, float>> screenScriptDrag_; // script step "screen-drag": the way (share of the picture)
    bool                      screenScriptAdd_ = false;       // script step "screen-pick-add": as a click with Shift
    int                       screenEdits_ = 0;        // changes while dragging: the preview is compiled anew
    std::optional<std::pair<float, float>> screenScriptPick_; // script step "screen-pick": where (share of the picture)
    std::vector<Project::GraphSource> screenSources_;  // which rune the nodes of the preview came from
    Ui                        screenUi_;               // draws the widgets of the menu in the preview (inert)
    bool                      screenMove(double dx, double dy); // the picked nodes by units of the interface
    bool                      screenMoveNode(const std::string& runePath, uint32_t id, double dx, double dy);
    Rune*                     screenRuneFor(std::string_view eventType);            // where a new thing goes
    uint32_t                  screenAdd(std::string_view type, std::string_view text, // a new thing, picked
                                        std::span<const std::pair<std::string_view, double>> values = {});
    bool                      screenDelete();                                       // the picked things
    bool                      screenDeleteOne();                                    // the one the panel shows
    bool                      runScreenScript(const std::vector<std::string>& words);
    Page                      page_ = Page::Projects;
    std::vector<ProjectEntry> projectList_;
    int                       projectSelected_ = 0;
    float                     projectScroll_ = 0, sceneListScroll_ = 0;
    std::string               newProjectName_;
    // What a new project starts from: 0 = empty (Project::empty – nothing of the built-in game), N = a copy of the Nth
    // built-in example (exampleProjects)
    int                       newProjectBase_ = 0;
    std::string               lastProject_;         // opened last (= recent_.front()): listed first
    bool                      scenesOpen_ = false;  // workspace Scene shows the list of the scenes
    bool                      newSceneAsMap_ = true;
    // labelWidth: width of the label in UI units. owner: whose value it is, for fields with the same label (or none)
    // beside each other (empty = that of the selected object)
    bool numberField(std::string_view label, float& value, float x, float y, float w, float h, float labelWidth = 70,
                     std::string_view owner = {});
    // A choice row whose value can be typed too: the arrows step as in every choice row (returns -1, +1, 0), a click on
    // the value between them turns the row into a text field - Enter or leaving it takes the number into typed (true
    // then; it stays untouched otherwise). number: what is typed over at first (the value without its unit)
    int  typedChoice(std::string_view label, std::string_view shown, float number, float x, float y, float w, float h,
                     int position, int count, float& typed, bool& wasTyped);
    uint64_t typedSince_ = 0; // frame in which a click on its value began typing in a typedChoice
    // A colour 0xRRGGBB as "#RRGGBB" in a text field (taken like numberField) with its swatch beside it
    bool colorField(std::string_view label, uint32_t& rgb, float x, float y, float w, float h, float labelWidth = 70);
    // Dragging on the label of a number field changes its value (numberField); vectorRow: count of them (3: x, y, z)
    // in one row
    int  vectorRow(const char* const labels[], float* const values[], float x, float y, float w, float h, int count = 3);
    std::string scrubKey_;           // field whose label is held (as editLabel_; empty = none)
    float       scrubX_ = 0, scrubStart_ = 0;
    bool        scrubMoved_ = false, scrubCursor_ = false; // dragged far enough; this frame: the mouse is on such a label
    // Name as a text field that keeps what is typed until Enter or until the field is left (so it can be emptied and
    // typed anew); true then, with the new text in typed, if it differs from current. labelWidth: pixels
    // (maxBytes: how long the text may get)
    bool nameField(std::string_view label, const std::string& current, std::string& typed, float x, float y, float w,
                   float h, float labelWidth, size_t maxBytes = 60);
    // Key of the field being edited (editLabel_): its label and what it belongs to – a field of the same label that
    // shows something else meanwhile (another object selected) must not take the typed text over
    std::string editKey(std::string_view label, std::string_view owner) const;
    uint64_t frameNo_ = 0, editSeen_ = 0; // frame counter; frame in which the field being edited was last shown

    // --- Viewport ---
    bool     overViewport() const;
    bool     cursorRay(Vec3& origin, Vec3& dir) const;
    // Spot under the mouse where something lands: terrain or any object of the scene (normal: of that surface).
    // skipSelection: the selected objects do not count (dragging them)
    bool     groundUnderCursor(Vec3& out, Vec3* normal = nullptr, bool skipSelection = false) const;
    Vec3     surfaceBelow(const Vec3& from, bool skipSelection, Vec3* normal = nullptr) const;
    bool     sceneHit(const Vec3& o, const Vec3& d, float maxT, bool skipSelection, float& t, Vec3& normal) const;
    bool     terrainUnderCursor(Vec3& out, float& distance) const;
    uint32_t pickRay(const Vec3& o, const Vec3& d, bool volumesOnly) const;
    uint32_t pickEntity(bool volumesOnly = false) const; // volumesOnly: only a volume counts
    void     addRoadPoint(uint32_t road);                 // "Add point" at a road (scene/Scene.h SceneRoad)
    // templateName: template of an enemy or a structure (assets "enemy", "structure")
    void     placeAsset(const std::string& key, const Vec3& ground, const std::string& templateName = {},
                        Vec3 surface = {0, 1, 0});
    // Enemy kinds of the project for drawing in the scene (with the indices of their loaded models)
    std::vector<MonsterDef> sceneEnemyDefs() const;
    void     drawTemplateIcon(float x, float y, float size, const MonsterStyle& style); // card in the asset browser
    void     focusSelected();
    // Approximate size of an object for selection and marker: center above the foot point and radius (m)
    void entityBounds(const SceneEntity& e, const WorldPlacement& p, Vec3& center, float& radius) const;
    // Outline of the selection in the picture (renderer/OutlineData.h): built with the meshes of the frame
    void     buildOutline();
    SceneParts                      sceneParts_;    // which object produced which part of meshes_/models_
    std::vector<uint32_t>           outlineTrees_;
    std::vector<OutlineData::Range> outlineRanges_;
    std::vector<ModelInstance>      outlineModels_;
    std::vector<OutlineData::Range> outlineSurfaces_; // in surfaces_
    OutlineData                     outline_;
    void     runScript(int frame);

    // --- Thumbnails of the assets (EditorThumbnails.cpp): every asset on its own on a small map, pictured with the
    // real renderer (a few frames per asset, then the image is fetched) and shrunk into the image atlas of the UI.
    // As other editors do it (Godot's resource previews, Unreal's thumbnail cache): every image is saved on its own with
    // a key of what determines it, so it survives restarts and new builds – only an asset that is new or has changed is
    // rendered, and that happens behind the project selection instead of in front of a waiting user. ---
    static constexpr int kThumbSize = 128; // pixels per thumbnail in the atlas
    static constexpr int kThumbRows = kIconStripTop / kThumbSize; // rows of thumbnails; below them lie the icons
    static constexpr int kThumbFrames = 5; // frames per asset (shadows, clouds and light settle)
    // Increase after changes that alter how all assets look (light, renderer); one asset: AssetDef or --new-thumbnails
    static constexpr uint32_t kThumbVersion = 2;
    void     initThumbnails(bool renderAll);  // read the cache, queue what is missing
    void     queueAllThumbnails();            // button "Render the previews anew"
    void     updateThumbnails();              // per frame: next step of the queue (needs the window without a scene)
    void     stageThumbnail(int asset);       // set up the asset, camera in front of it
    void     storeThumbnail(int asset, const std::vector<uint32_t>& rgba, uint32_t w, uint32_t h);
    bool     thumbnails() const { return thumbAsset_ >= 0; } // one is being rendered right now (scene_ is its map)
    bool     thumbnailsPending() const { return thumbnails() || !thumbQueue_.empty(); }
    static uint64_t thumbKey(const AssetDef& def);
    void     loadThumbnails();
    void     saveThumbnails() const;
    void     writeThumbnailSheet(const std::string& path) const; // test runs: all of them as one BMP
    // Steps that build a world (open a scene, a project) wait until the thumbnails are done: their small map uses the
    // same renderer. Runs the step right away if nothing is pending
    void     whenReady(std::function<void()> step);
    int                   thumbAsset_ = -1, thumbFrame_ = 0, thumbTotal_ = 0;
    std::vector<int>      thumbQueue_;     // assets still to render (indices into assetCatalog)
    std::vector<uint32_t> thumbAtlas_;
    std::vector<bool>     hasThumb_;       // per asset (index into assetCatalog)
    // Plants: drawn from their values (models/TreeModels plantPicture), in the cells behind those of the assets - the
    // project may change while its scene is open, and then the renderer has no room for a map of thumbnails
    std::vector<PlantDef> plantPictures_;  // whose pictures lie there
    bool     drawPlantPictures();          // the next one that is missing or outdated (one per frame); true = atlas changed
    // Cell of the atlas with the picture of this plant (-1 = none yet)
    int      plantPictureCell(const std::string& plant) const;
    std::vector<std::function<void()>> waiting_;
    Clock                 thumbClock_;

    // --- Icons (EditorIcons.cpp): drawings from SVG files, rasterized in the pixel size of the interface into the
    // strip of the image atlas below the thumbnails, tinted when drawn (colors of the theme) ---
    bool  rasterizeIcons();                   // true = the atlas has changed (upload it)
    float iconSize() const { return (float)iconPx_; } // edge of an icon in pixels
    // x, y = top left; large: the size kIconLargeSize (cards)
    void  icon(Icon which, float x, float y, uint32_t color, bool large = false);
    void  iconCentered(Icon which, float centerX, float centerY, uint32_t color, bool large = false);
    static Icon kindIcon(AssetKind kind);     // what an object of this kind is, at a glance (list of the objects, cards)
    int   iconPx_ = 0, iconLargePx_ = 0;      // sizes the atlas holds them in (0 = not yet)

    // --- Gizmo at the selected object (EditorGizmo.cpp), drawn in screen space over the scene (always visible, the
    // same size at every distance): move (arrows x/y/z, square in the middle = free on the ground), rotate (ring around
    // the vertical axis), scale (uniform, cubes at the axes). W/E/R switch, Shift snaps (1 m, 15°, 0.1).
    // Objects with a size (volumes, shapes) show instead of the scale axes handles at their sides and corners, as
    // Unity's BoxBoundsHandle and the corner mode of Unreal's CubeGrid: a side moves alone (the opposite one stays, Alt:
    // both), a corner moves its three sides; Ctrl at a top corner of a box raises or lowers only that corner (slanted
    // top, ramp).
    enum class GizmoMode { Move, Rotate, Scale };
    enum class Handle { None, X, Y, Z, Ground, Ring, Scale, Face, Corner, Part };
    // Box of the selected object with a size, in the world (sizeBox): foot point, size (m), axes along its width and
    // depth; top corners at their height (a slanted box)
    struct SizeBox {
        Vec3  foot, size, ax, az;
        float yaw = 0, scale = 1;    // radians, factor of the parents times its own (world size = size * scale)
        float top[4] = {};           // m: top face at the corners (order of SceneEntity::corners)
        bool  slants = false;        // box or wedge: Ctrl moves a top corner alone
        bool  sphere = false;        // only the sides (all three sizes stay equal)
        Vec3  face(int f) const;     // middle of side f (0/1 +x/-x, 2/3 +y/-y, 4/5 +z/-z)
        Vec3  corner(int k) const;   // corner k (bits: +x = 1, +y = 2, +z = 4)
        Vec3  normal(int f) const;
    };
    bool       sizeBox(SizeBox& box) const;          // false: nothing with a size alone selected, or not Scale
    bool       sizeBoxOf(const SceneEntity& e, SizeBox& box) const;
    // Side or corner of the selected volume or shape, chosen by clicking on it once it is selected (part_ = Face or
    // Corner, partIndex_ as SizeBox::face/corner). It lights up, and the gizmo sits at it with arrows along the axes of
    // the object (Handle::Part, gizmoHotPart_ = arrow): a side has one arrow along its normal, a corner three – the
    // height arrow of a top corner of a box or wedge raises only that corner. Esc: back to the whole object
    Handle     part_ = Handle::None;
    int        partIndex_ = -1;
    uint32_t   partOwner_ = 0;
    bool       partActive() const;
    bool       pickPart(Handle& kind, int& index) const;              // part of the selected object under the mouse
    Vec3       partPoint(const SizeBox& b) const;                     // where its gizmo sits
    int        partArrows(const SizeBox& b, Vec3 dirs[3], int axes[3]) const; // outward directions, axis of the object
    void       updatePartDrag(const Vec3& o, const Vec3& d, bool snap);
    void       applyPartMove(int arrow, float moved, bool both, bool snap);
    void       clearPart() { part_ = Handle::None; partIndex_ = -1; partOwner_ = 0; }
    bool       cornerSlants(int corner) const;       // Ctrl at this corner of the selection slants the top
    int        gizmoHotPart_ = -1, gizmoDragPart_ = -1; // side or corner under the mouse / being dragged
    SizeBox    grabBox_;                             // box when grabbing a side or corner
    Vec3       grabPoint_;                           // corner: where the mouse ray met the plane of the screen
    void       updateSizeDrag(const Vec3& o, const Vec3& d, bool snap);
    void       applySizeGrowth(const float grow[3], const float sign[3], bool both, bool snap);
    struct GizmoFrame {          // position of the gizmo in this frame
        bool  valid = false;
        Vec3  pivot;             // foot point of the object (world)
        float length = 1;        // m: axis length that is kGizmoPixels long in the picture
        float cx = 0, cy = 0;    // pivot on the screen (pixels)
    };
    GizmoFrame gizmoFrame() const;
    bool       project(const Vec3& p, float& x, float& y) const; // world -> pixels in the window (false: behind the camera)
    Handle     gizmoHandleAt(const GizmoFrame& g, int* part = nullptr) const; // handle under the mouse (part: side/corner)
    void       beginGizmoDrag(Handle handle);
    void       updateGizmoDrag();                                  // while the mouse is pressed
    void       drawGizmo();
    GizmoMode  gizmoMode_ = GizmoMode::Move;
    // Snapping (strip above the scene, saved with the settings): on = dragging with the gizmo and placing by click
    // snap to the grid, Shift then drags freely; off = Shift snaps. Steps: metres along the ground (half of it for
    // heights and sizes, a quarter for the corners of a shape) and degrees of a rotation
    bool       snapOn_ = false;
    float      snapMove_ = 1.0f, snapTurn_ = 15.0f;
    Handle     gizmoHot_ = Handle::None, gizmoDrag_ = Handle::None;
    // State when grabbing: world position, height above the ground, rotation (degrees), size; handle value (axis
    // parameter in m, angle in radians or mouse distance in pixels) and offset ground -> foot point when moving freely
    Vec3       grabPos_, grabOffset_;
    struct Grab { // pose of a selected object when the drag began
        uint32_t id = 0;
        Vec3     world;
        float    height = 0, yaw = 0, scale = 1;
        Vec3     size;                // volumes and shapes
        float    corners[4] = {};
    };
    std::vector<Grab> grabs_; // all objects the drag moves (selectionRoots)
    void       restoreGrabs(); // back to these poses (Esc)
    float      grabHeight_ = 0, grabYaw_ = 0, grabScale_ = 1, grabValue_ = 0;
    void       buildDragMotions();    // dragged trees at the new spot for this frame (TreeMotion::placed)
    std::vector<TreeMotion> treeMotions_;
    bool       treesPending_ = false; // slider in the inspector dragged: upload the trees on release

    // --- Tabs (EditorTabs.cpp): the documents of the main bar – the project always first (only its icon), the scene
    // always, runes, templates and the translations once opened (double click in the asset browser, page Project); those
    // can be closed. All but the project can be dragged to another place. The active tab decides the workspace: Logic
    // shows its rune, Templates its template ---
    enum class Workspace { Scene, Project, Logic, Templates, Translations };
    struct DocTab {
        Workspace   kind = Workspace::Scene;
        std::string name;                 // rune: its path; template: its name
        float       viewX = 0, viewY = 0; // rune: section of the canvas, kept while another tab is shown
        int         zoom = 8; // level of kZooms (EditorLogicDetail.h)
    };
    // Where the canvas of a rune was left (section and zoom), per project and rune: a rune opened again – tab closed,
    // another project, a new start – shows the same spot. Kept with the settings ("rune-view PROJECT<tab>RUNE<tab>X Y
    // ZOOM"); taken when a rune tab is left, closed or its window closes, when another project loads and when saving
    struct RuneView {
        float x = 0, y = 0;
        int   zoom = 8;
    };
    std::map<std::string, RuneView> runeViews_; // key: project + '\t' + path of the rune
    void keepRuneView(const std::string& rune, float x, float y, int zoom);
    void keepOpenRuneViews(std::map<std::string, RuneView>& into) const; // of the rune tabs and tab windows open now
    void openTab(Workspace kind, const std::string& name = {}); // the tab of it (new if not open yet) becomes active
    void activateTab(size_t index);
    void closeTab(size_t index);           // the scene and the project stay
    static bool tabClosable(const DocTab& tab) { return tab.kind != Workspace::Scene && tab.kind != Workspace::Project; }
    void moveTab(size_t from, size_t to);  // to another place in the bar (the project stays first)
    void resetTabs();                      // only the project and the scene, the scene active
    // How a project was left: its tabs, the runes in windows of their own, the scene and the folder of the asset browser.
    // Opened again it looks like that. Kept per project (by its name) with the settings, lines "session"
    struct Session {
        struct Tab {
            Workspace   kind = Workspace::Scene;
            std::string name;
            bool operator==(const Tab&) const = default;
        };
        std::vector<Tab>         tabs;       // from left to right; none = the project has not been open yet
        Tab                      active;
        std::vector<std::string> windows;    // runes
        std::string              scene, assetTab, assetFolder;
        std::string              weights;    // the list of the weights stands in place of a template (sharesShown_)
        bool operator==(const Session&) const = default;
    };
    std::map<std::string, Session> sessions_;
    Session sessionSaved_;                 // of the open project, as it stands in the file
    double  sessionAt_ = 0;                // not looked at again before this time
    Session currentSession() const;
    void    keepSession();                 // of the open project, which is about to be left
    void    showSession(const Session& session); // tabs, windows and asset browser (the scene: openSessionScene)
    void    openSessionScene(const Session& session); // ... or the map of the project
    void    updateSession();               // every frame: now and then into the file, for an editor that ends badly
    std::string sessionLines(const std::string& project, const Session& session) const;
    void    readSessionLine(const std::string& value);
    void enterTab(size_t index);           // take over what the tab shows (activateTab without keeping the old view)
    void renameTabs(Workspace kind, const std::string& before, const std::string& after);
    void closeTabsOf(Workspace kind, const std::string& name);
    void keepValidTabs();                  // after loading another project: tabs of what it does not have go
    std::string tabLabel(const DocTab& tab) const;
    void drawTabs(float x, float right);   // in the main bar
    void tabMenu(size_t index);            // right click on a tab

    // (kinds of dragging on the logic canvas and a pin of a node: EditorLogic.cpp)
    enum class LogicDrag { None, Pan, Node, Link, Frame, Comment, CommentSize };
    struct LogicPin { // one pin of a node
        uint32_t node = 0;
        uint8_t  pin = 0;
        bool     exec = false, output = false;
        bool     valid() const { return node != 0; }
    };
    // --- Tabs in their own window (EditorWindows.cpp): a rune tab can leave the main window (right click on the tab,
    // or dragging it down out of the bar) and gets a window of the system – e.g. on a second screen, next to the
    // scene. It is the same editor: one project, one history. The window shows only the interface (Renderer::
    // addOverlayWindow), so the scene and templates (with their preview) stay in the main window. ---
    // What a window that shows a rune remembers. The code of the logic workspace works on members of the editor;
    // while a tab window is drawn its set is swapped into them (swapLogicView) and the main window's waits here
    struct LogicView {
        Workspace               workspace = Workspace::Logic;
        std::string             runeOpen;
        LogicProgram            program;
        std::vector<LogicError> errors;
        uint64_t                compiledRevision = 0;
        uint32_t                selected = 0;
        std::vector<uint32_t>   also;
        uint32_t                alsoFor = 0;
        uint32_t                commentSelected = 0;
        float                   frameX = 0, frameY = 0;
        int                     variableSelected = -1;
        float                   x = 0, y = 0, view[4] = {};
        int                     zoom = 8;
        LogicDrag               drag = LogicDrag::None;
        LogicPin                linkFrom;
        float                   mouseX = 0, mouseY = 0;
        std::string             nodeSearch;
        bool                    sideRulesOpen = false, styleGraph = false;
        float                   paletteScroll = 0, styleScroll = 0, styleHeight = 0;
        bool                    suggestOpen = false;
        LogicPin                suggestFrom;
        float                   suggestX = 0, suggestY = 0, suggestScroll = 0, suggestMouseX = 0, suggestMouseY = 0;
        std::string             suggestSearch;
        int                     suggestIndex = 0;
        std::string             editLabel, editText, scrubKey;
        int                     dividerHot = -1, dividerDrag = -1;
        float                   dividerGrab = 0, dividerRect[4] = {};
        bool                    dividerVertical = true;
        std::string             hint, figures, panelHint;
        uint32_t                figuresColor = 0;
    };
    void swapLogicView(LogicView& view);
    struct TabWindow {
        Window      window;
        Overlay     overlay;
        Ui          ui;
        std::string rune;       // path of the rune it shows
        LogicView   view;
        int         shown = -1; // its number at the renderer
        bool        dock = false; // "Into the main window" was clicked: the tab goes back into the bar
    };
    static constexpr int kTabWindowW = 1200, kTabWindowH = 760; // size a tab window opens with (pixels at scale 1)
    void detachTab(size_t index);                     // this rune tab into a window of its own
    void dockTabWindow(size_t index, bool activate);  // back into the bar of the main window
    void closeTabWindow(size_t index);                // without a tab coming back
    void closeTabWindows();
    void drawTabWindows();                            // per frame, after the main window
    void drawTabWindowBar(TabWindow& tab);            // its strip at the top: which rune, back into the main window
    int  tabWindowOf(std::string_view rune) const;    // -1 = none shows it
    bool tabWindowsBusy() const;                      // a drag or typing in one of them
    std::vector<std::unique_ptr<TabWindow>> tabWindows_;
    std::vector<FrameData::WindowOverlay>   windowOverlays_; // of this frame, for the renderer
    TabWindow* drawingWindow_ = nullptr;   // the tab window being drawn (nullptr: the main window)
    // While a tab window is drawn the set of the main window waits in its LogicView. Code that changes what the main
    // window shows (its tabs) can be reached from there too – a button "Open the rune", undo: for its scope it takes
    // the main window's set back into the members
    struct MainViewScope {
        explicit MainViewScope(Editor& editor) : editor_(editor), swapped_(editor.drawingWindow_ && !editor.mainViewIn_) {
            if (!swapped_) return;
            editor_.swapLogicView(editor_.drawingWindow_->view);
            editor_.mainViewIn_ = true;
        }
        ~MainViewScope() {
            if (!swapped_) return;
            editor_.swapLogicView(editor_.drawingWindow_->view);
            editor_.mainViewIn_ = false;
        }
        MainViewScope(const MainViewScope&) = delete;
        MainViewScope& operator=(const MainViewScope&) = delete;

    private:
        Editor& editor_;
        bool    swapped_;
    };
    bool mainViewIn_ = false;
    // Counts the changes of the project: every window that shows a rune compiles anew when its count is behind
    uint64_t   projectRevision_ = 1, compiledRevision_ = 0;
    bool runTabScript(const std::vector<std::string>& words);
    std::vector<DocTab> tabs_{{.kind = Workspace::Project}, {.kind = Workspace::Scene}};
    size_t              activeTab_ = 1;
    // Dragging a tab: the one held (index, -1 = none), where the mouse grabbed it and whether it moved far enough
    int                 tabDrag_ = -1;
    float               tabDragX_ = 0;
    bool                tabDragging_ = false;

    // --- Page of the project (EditorProjectPage.cpp): map, play style, game mode, its runes, templates ---
    void drawProjectWorkspace();
    float drawProjectColumn(float x, float y, float w);   // name, map, play style (returns the y below it)
    float drawGameModeColumn(float x, float y, float w);  // game mode and its phases
    void  drawSettingTarget(ProjectSetting& setting, size_t index, float x, float& y, float w);
    float drawProjectRunesColumn(float x, float y, float w); // runes of the project, templates
    std::string runeToAdd_;                // choice "Add" in the list of the runes of the project
    float projectPageScroll_ = 0, projectPageHeight_ = 0; // the page scrolls when it is longer than the window
    // Choice from a list of names (a drop-down row, dropRow) at y, which moves below it; empty: first entry "empty"
    // with this text. id tells the row apart from others of the same label (default: the label); usedKey: see
    // dropField; icon in front of every name; translate: the names are English texts of the game (items) – shown
    // translated, stored as they are. Returns true when another name was chosen
    bool pickName(std::string_view label, std::string& value, const std::vector<std::string>& names, const char* empty,
                  float x, float& y, float w, std::string_view id = {}, std::string_view usedKey = {},
                  Icon icon = Icon::Count, bool translate = false, bool sounds = false); // sounds: names of sounds

    // --- Project: visual logic and templates (EditorLogic.cpp) ---
    void loadProject(const std::string& nameOrPath, const std::string& example = {}); // example: what a new one copies
    // All projects to choose from: the built-in examples and those in the user's folder
    std::vector<std::string> projectNames() const;
    // If the scene is the map of another project, load that one – then "Spielen (F5)" plays it with its rules and play
    // style (e.g. the level of the example "Sprunglauf" in side view). Not with an unsaved project
    void adoptProjectFor(const std::string& sceneName);
    std::vector<std::string> projectChoices_; // for the choice in the toolbar (anew every few seconds)
    double                   projectChoicesAt_ = -100;
    void saveProject();
    void playProject();          // save and try it in the game (F5): test world with this project
    void compileProject();       // compile like the game: errors for the display (rune shown) and for playing (all)
    // Problems that stop a match of the project: no phase, or a rune of the match missing or with errors. Per rune of
    // the match (project, then the map's): path and errors (-1 = it does not exist)
    std::vector<std::pair<std::string, int>> matchRuneErrors_;
    bool projectPlayable() const;
    void projectChanged();       // unsaved + compile anew
    void renameReferences(PinType type, const std::string& before, const std::string& after);
    void logProjectSummary() const;
    bool runProjectScript(const std::string& step);
    void drawLogicWorkspace();
    // --- Scripts (EditorScript.cpp): the tab of a script shows its text ---
    void drawScriptWorkspace();
    void drawScriptWords(CodeEdit& code, float x, float y, float w, float h, bool readOnly);
    static std::string newScriptText(RuneKind kind);       // what a new one begins with
    CodeEdit&   codeOf(const std::string& path);
    CodeEdit&   openCode() { return codeOf(runeOpen_); } // of the script shown
    void        scriptTyped(const CodeEdit& code);
    void        flushScript();                 // the project follows what was typed (before saving, playing, another tab)
    bool        writingScript() const;
    void        renameRuneInScripts(const std::string& before, const std::string& after);
    std::vector<std::string> offeredFunctions() const;
    bool        runScriptScript(const std::vector<std::string>& words);
    std::map<std::string, CodeEdit> codes_;    // caret, undo ... of the scripts that were open, by their path
    bool        scriptPending_ = false, scriptCompile_ = false; // typed, but the project / this script is not compiled yet
    double      scriptTypedAt_ = -10;
    std::string scriptTypedIn_;                // its path (other windows show other scripts)
    std::string codeFind_, codeSearch_, codeReplace_;
    bool        codeReplaceShown_ = false; // Ctrl+H: the second row of the bar above the text
    bool        codeFindFocus_ = false;
    float       codeWordsTop_ = 0;
    // Left of the text: the runes and scripts of the project in their folders; red: something is wrong in it. Not in a
    // window of its own
    void drawScriptList(float x, float y, float w, float h);
    void scriptListMenu(const std::string& path);
    void newScriptBeside(const std::string& folder, RuneKind kind);
    std::set<std::string>      scriptsFolded_;    // folders
    std::string                scriptsSearch_, scriptsRevealed_; // filter; the script the list has scrolled to
    float                      scriptsScroll_ = 0;
    std::map<std::string, int> runeErrors_;       // mistakes per rune or script, of what the project runs (compileProject)
    struct {
        std::string path, text; // "" = none
        int         line = 0;   // of a script, from 1
    } matchError_;              // the first of them that keeps the match from being played: "Play" leads there
    // Into a script at a place, marked: at the start of the next frame (its tab opens, or its window comes to the front)
    struct ScriptSpot {
        std::string path;
        int         line = 0, column = 0, length = 0; // from 0, bytes; length -1: the whole line
    };
    void goToScript(ScriptSpot spot) { scriptJump_ = std::move(spot); }
    std::optional<ScriptSpot> scriptJump_;
    // Errors that ended an event while a match ran in the editor (logic/LogicWatch.h): a strip above the workspace names
    // the first one - a click opens the script there -, its tab marks the lines and lists them all. They stay after the
    // match until the next one begins or that script is changed
    void updateScripts();            // first in the frame: jumps, new errors, the strip takes its click
    void drawScriptFault();          // the strip, above the workspace
    void scriptFaultRect(float& x, float& y, float& w, float& h) const;
    void drawScriptProblems(float x, float y, float w, float h);
    std::vector<LogicWatchProblem> scriptFaults_;
    uint64_t                       scriptFaultsSeen_ = 0;
    size_t                         scriptFaultsKnown_ = 0;     // that many were closed: the strip waits for another one
    std::set<std::string>          scriptTouched_;             // changed since the match began: its lines are others now
    int                            scriptFaultHot_ = 0;        // under the mouse: 1 the strip, 2 its cross
    // --- Names in scripts (EditorScriptNames.cpp, read by logic/ScriptIndex): suggestions while typing, the values of a
    // call, where a name was made, and one list over the text to find functions, lines and scripts ---
    ScriptIndex scriptIndex_;
    uint64_t    scriptIndexRevision_ = ~0ull; // projectRevision_ it was read for, of which project
    std::string scriptIndexOf_;
    size_t      scriptIndexCount_ = 0;
    void        indexScripts();
    ScriptSurroundings scriptSurroundings(bool screen);
    struct ScriptHelp {
        std::string path;                       // the script all of it is about
        unsigned    revision = ~0u;             // ... its text and the caret
        size_t      caret = ~(size_t)0;
        ScriptPlace place;
        bool        open = false;               // the list is shown
        bool        asked = false, quiet = false; // Ctrl+Space; something was just taken: no new list for it
        bool        step = false;               // a step of a test script typed something
        bool        stepped = false, escape = false; // the arrow keys chose; Esc closed something (it does not leave the text then)
        std::vector<ScriptChoice> list;
        int         index = 0;
        float       scroll = 0, mouseX = 0, mouseY = 0;
        bool        tip = false;                // the values of the call are shown
        std::string callee;
        std::vector<std::string> values;
        struct Told {                           // the name at the caret, for the panel beside the text
            std::string title, line, help, where, engine;
        } told;
    } scriptHelp_;
    static constexpr float kListHelpH = 52, kPickHeadH = 30; // units
    void refreshScriptHelp(CodeEdit& code, bool typed);
    bool updateScriptHelp(CodeEdit& code);
    void drawScriptHelp(const CodeEdit& code);
    void scriptListRect(const CodeEdit& code, float& x, float& y, float& w, float& h) const;
    void takeSuggestion(CodeEdit& code, size_t index);
    void goToDefinition(CodeEdit& code, size_t at);
    void noteScriptVisit();
    void scriptGoBack(bool forward);
    std::vector<ScriptSpot> scriptBack_, scriptForward_;
    std::string             scriptRune_;        // a rune to open at the start of the next frame
    struct ScriptPicker {
        enum Kind { None, Functions, AllFunctions, Scripts, Line } kind = None;
        struct Row {
            std::string text, place;
            ScriptSpot  spot;                   // line -1: only its tab
        };
        const Window*    window = nullptr;
        std::string      text;
        TextEdit         edit;
        std::vector<Row> rows;
        int              index = 0;
        float            scroll = 0, mouseX = 0, mouseY = 0;
    } scriptPicker_;
    void openScriptPicker(ScriptPicker::Kind kind, std::string text);
    void findScriptRows();
    void scriptPickerRect(float& x, float& y, float& w, float& h) const;
    void updateScriptPicker();
    void drawScriptPicker();
    void takeScriptRow(int index);
    bool scriptKeys(CodeEdit& code);
    std::string nameAtCaret(const CodeEdit& code) const;
    void openScriptMenu(CodeEdit& code, bool readOnly);
    void searchFromScript(const std::string& text, bool words);
    void                           forgetScripts();      // another project is opened
    void                           applyScreenScripts(); // after saving while a match runs in the editor
    static std::string             faultText(const LogicWatchProblem& fault); // as shown, without its place
    void drawLogicCanvas(float x0, float y0, float x1, float y1);
    void drawLogicPalette(float x, float y, float w, float h);
    void drawLogicInspector(float x, float y, float w, float h);
    void drawNodeValues(LogicGraph& graph, LogicNode& node, float x, float& y, float w, std::span<const int> skip = {});
    void drawLogicStatus(float x, float y, float w, float h);
    void drawTemplatesWorkspace();
    void drawFigurePreview(const AssetTemplate& t); // a race or a figure, in motion
    void addLogicNode(const NodeDef& def);
    // Several nodes at once (EditorLogicSelect.cpp): logicSelected_ is the node the inspector shows, logicAlso_ the
    // others selected with it. They only count while logicSelected_ is still the node they were selected with
    // (logicAlsoFor_) – code that selects a single node sets logicSelected_ alone
    std::vector<uint32_t> logicAlso_;
    uint32_t              logicAlsoFor_ = 0;
    float                 logicFrameX_ = 0, logicFrameY_ = 0; // where the frame was begun (canvas units)
    bool nodeSelected(uint32_t id) const;
    std::vector<uint32_t> selectedNodes() const;          // those that still exist; the one shown last
    void selectNodes(const std::vector<uint32_t>& ids);   // the last becomes the one shown
    void toggleNode(uint32_t id);                         // Shift or Ctrl + click
    void showNode(uint32_t id);                           // one of the selected becomes the one shown
    void deleteSelectedNodes();
    // Copies: the nodes, the links among them and the variables they name as a graph of their own; its text goes to
    // the clipboard of the system, so nodes can be pasted into another rune, project or window
    LogicGraph nodeClipOf(const std::vector<uint32_t>& ids) const;
    LogicGraph nodeClip() const;                          // what the clipboard holds (no nodes: empty)
    LogicGraph selectionClip() const;                     // the selected nodes, or the selected comment with its nodes
    // Its top left corner at x, y (canvas units). Returns the new numbers; leftOut counts nodes that do not belong on
    // the side of the rune shown
    struct NodeInsert {
        std::vector<uint32_t> nodes, comments;
        int                   leftOut = 0;
    };
    NodeInsert insertNodeClip(const LogicGraph& clip, float x, float y);
    void selectInserted(const NodeInsert& made);
    // Comments on the canvas (EditorLogicComments.cpp, logic/LogicGraph.h LogicComment): a frame with a title around
    // nodes. A click on its title selects it (commentSelected_; nodes and a comment are not selected together),
    // dragging there moves it with the nodes and comments that lie in it, the corner at the bottom right resizes it
    struct CanvasFrame { // the canvas in the window (pixels) and pixels per canvas unit
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0, z = 1;
    };
    uint32_t              commentSelected_ = 0;
    std::vector<uint32_t> commentCarry_, commentCarryComments_; // nodes and comments that move along while dragging
    uint32_t              commentClicked_ = 0;                   // (a second click on the title soon after renames it)
    double                commentClickAt_ = -10;
    // The text of the selected node "Formula" while it is typed: the node takes it once it is a whole formula (so a
    // half-typed one does not drop the links at its letters). Taken anew when the node or its text changes elsewhere
    uint32_t              formulaNode_ = 0;
    std::string           formulaRune_;
    void                  commitEventValues();
    std::string           formulaEdit_, formulaSynced_;
    // The same for the start values of the entries of the selected list (numbers separated by spaces)
    std::string           listValuesOf_, listValuesEdit_, listValuesSynced_;
    void drawLogicComments(const CanvasFrame& c);
    uint32_t commentAt(const CanvasFrame& c, float mx, float my, bool& corner) const; // title or corner under the mouse
    std::vector<uint32_t> nodesInComment(const LogicComment& comment) const;          // those that lie in it entirely
    void grabComment(uint32_t id);                    // remember what moves along
    void moveComment(float dx, float dy, bool done);  // canvas units; done: into the grid
    void resizeComment(float dx, float dy, bool done);
    void addComment();                                // around the selected nodes, or at the mouse
    void deleteComment(uint32_t id);                  // its nodes stay
    void drawCommentInspector(float x, float& y, float w);
    bool runCommentScript(const std::vector<std::string>& words);
    void copyNodes();
    void cutNodes();
    void pasteNodes();                                    // at the mouse
    void pasteNodesAt(float x, float y);
    void duplicateNodes();
    bool runNodeSelectScript(const std::vector<std::string>& words);
    std::string nodeClipText_;                            // nodes copied last (if the clipboard holds something else)
    // Suggestions (EditorLogicSuggest.cpp): a link dropped on empty canvas opens a list of the nodes with a fitting
    // pin; choosing one inserts it at that spot, connected. While it is open it takes mouse and keys
    // (Input::swallowFrame), so updateNodeSuggestions runs first in the workspace and drawNodeSuggestions last
    struct NodeSuggestion {
        const NodeDef* def = nullptr;
        std::string    param;   // variable nodes: which variable
        uint8_t        pin = 0; // the pin of the new node the link ends at
        std::string    label;
    };
    // --- Pin "Volume" (EditorRunes.cpp): events and values about volumes name one of the map. The pin is a
    // drop-down list of the volumes (dropField), on top of it "Pick in the scene": the Scene tab opens and a click on a
    // volume there sets the pin, then the rune comes back ---
    std::vector<std::string> volumeNames(std::string& selectedName);
    bool volumesOfOpenScene() const; // the open scene is where the volumes come from (the map, or there is none)
    bool volumePicker(uint32_t node, int pin, std::string_view label, std::string& value, bool anyAllowed, float x,
                      float& y, float w, float rowH, float labelW);
    std::string volumeListId(uint32_t node, int pin) const; // the id of its drop-down list
    void beginVolumePick(uint32_t node, int pin);
    void endVolumePick(const std::string& name, bool take); // take: name goes into the pin
    void updateVolumePick();                                 // in the scene, before the clicks select objects
    struct VolumePick {
        std::string rune;           // empty = not picking
        uint32_t    node = 0;
        int         pin = -1;
        bool        inWindow = false; // the rune is in a tab window: the main window only lends its scene
        uint32_t    hover = 0;        // the volume under the mouse (it glows)
    } volumePick_;
    std::vector<std::string> mapVolumes_;           // volumes of the map file (when it is not the open scene)
    std::string              mapVolumesOf_;
    double                   mapVolumesAt_ = -100;
    PinType logicPinType(const LogicPin& pin) const;
    // --- Runes (EditorRunes.cpp): graphs of visual logic (logic/Project.h Rune), in folders. The asset browser of the
    // scene shows them in the tab "Runes" (folders, new rune, open, run in the project, give it to the scene); a rune
    // opens in a tab of its own (runeOpen_ = the rune of the active tab) ---
    LogicGraph&       logicGraph();          // the graph the active tab shows (an empty one without a rune tab)
    const LogicGraph& logicGraph() const;
    void openRune(const std::string& path);  // in its tab
    // false + message if not possible
    // script: its text, then it is a script instead of a rune
    bool createRune(const std::string& folder, const std::string& name, RuneKind kind = RuneKind::Logic, std::string script = {});
    bool createRuneFolder(const std::string& folder, const std::string& name);
    std::string takePackageRune(const std::string& path); // a rune of a package becomes one of the project
    std::string takePackageTemplate(const std::string& name); // ... a template: one of the project stands in for it
    void takeStandInsInScene();
    // The page of a template of a package: what it says, to read (true: it is the project's own now, or another page)
    bool drawPackageTemplate(const AssetTemplate& t, float x, float& y, float w);
    int  screenBuiltinHud(const Rune& rune) const;        // 0 nothing, 1 messages and chat, 2 all of the built-in HUD
    void setScreenBuiltinHud(Rune& rune, int shows);
    float drawCommandNames(float x, float y, float w);
    float drawProjectTexts(float x, float y, float w);
    const std::vector<std::string>& packageTexts(); // what the screen runes of the packages draw, each text once
    std::vector<std::string> packageTexts_;
    uint64_t                 packageTextsRevision_ = ~0ull; // projectRevision_ they are of
    float drawPackages(float x, float y, float w);        // project page: the packages and their runes
    // --- Tab "Translations" (EditorProjectPage.cpp): the texts of the project in other languages, a table ---
    float drawTranslationsSummary(float x, float y, float w); // project page: how far they are, opens the tab
    void  drawTranslationsWorkspace();
    const std::vector<std::string>& translationTexts();   // all texts there are to translate, each once
    // How many of these texts a language has no word for (neither the project nor its packages)
    int   untranslated(const std::string& code, const std::vector<std::string>& texts) const;
    void  setTranslation(const std::string& code, const std::string& english, const std::string& text); // "" = none
    int   translationLanguage_ = 1;                       // the language shown there (index in languages(): 0 English, 1 the next)
    bool  translationMissing_ = false;                    // only the texts without a translation
    std::string translationSearch_;
    float translationScroll_ = 0;
    int   translationRow_ = -1;                           // the row with the keyboard in the last frame
    std::vector<std::string> translationTexts_;           // the texts and the state of the project they are from ...
    std::vector<std::string> translationExtras_;          // ... of them those only the language files name
    uint64_t translationRevision_ = 0;
    int      translationDocuments_ = -1;
    std::vector<std::string> translationShown_;           // ... those that language, filter and search leave, and
    std::string              translationShownFor_;        // for which (a text just translated stays until this changes)
    std::string newPackageName_, newPackageFolder_;       // ... "New package": its name, the folder of runes it takes
    std::vector<std::string> packageChoices_;             // the packages there are (Project::installedPackages) ...
    double      packageChoicesAt_ = -10;                  // ... and when they were listed last
    void deleteRune(const std::string& path);
    void deleteRuneFolder(const std::string& folder);   // with all runes in it
    bool renameRune(const std::string& path, const std::string& name);
    bool renameRuneFolder(const std::string& folder, const std::string& name); // with everything in it
    // "+ Folder"/"+ Rune"/...: a free name in the folder shown, chosen for renaming
    void newRuneEntry(bool folder, RuneKind kind = RuneKind::Logic, bool script = false);
    // --- Character and camera runes (EditorStyleRunes.cpp): their tab is a form with the values ---
    static Icon runeIcon(RuneKind kind);
    static Icon runeIcon(const Rune& rune) { return rune.isScript() ? Icon::Script : runeIcon(rune.kind); }
    // Choice among the runes of a kind (empty: first level with this text); true = changed
    void drawRuneUses(float x, float& y, float w); // inspector of the open rune: the runes it uses
    bool runeChoice(std::string_view label, std::string& value, RuneKind kind, const char* empty, float x, float& y,
                    float w);
    void renameRuneReferences(const std::string& before, const std::string& after); // project, scene, nodes
    void drawStyleWorkspace();                       // tab of a character rune: its values (styleGraph_: its canvas)
    void drawCameraInspector(float x, float& y, float w); // a camera rune, no node selected
    void drawCharacterInspector(float x, float& y, float w); // a character rune showing its graph, no node selected
    void drawScreenInspector(float x, float& y, float w);       // a screen rune, no node selected
    // The nodes of all runes whose pin pinKey ("volume", "object") names this thing of the scene, as buttons that open
    // the rune at the node (inspector of a volume or live object); ownRune: the rune of the object itself, listed first
    void drawRuneUses(std::string_view pinKey, const std::string& name, const std::string& ownRune, float x, float& y, float w);
    void openRuneAt(const std::string& path, uint32_t node); // open the rune, select the node and show it
    int  gotoRuneUse_ = -1; // script step goto-rune N: click entry N of "Used in runes" in the next frame
    bool styleGraph_ = false; // the tab of a character rune shows its graph instead of its values
    bool runStyleScript(const std::vector<std::string>& words);
    float styleScroll_ = 0, styleHeight_ = 0;
    float templateScroll_ = 0, templateHeight_ = 0; // values of a template: scrolled, height of the column last frame
    float templateListScroll_ = 0; // ... and the list of the templates
    void assignRune(const std::string& path);           // rune of the open scene (empty = none)
    void drawRuneInspector(float x, float& y, float w);          // a chosen rune or folder in the inspector
    bool runRuneScript(const std::vector<std::string>& words);
    void setRunsInProject(const std::string& path, bool runs);
    std::string runeOpen_;                   // path of the rune of the active tab (empty = none)
    LogicGraph  noGraph_;                    // logicGraph() without a rune

    // --- Asset browser (EditorAssets.cpp) in three tabs: "Geometry" and "Gameplay" = the assets of the engine (the
    // same in every project, in the fixed categories of assetCatalog), "Project" = what the project itself consists of,
    // in its folders – runes, templates, scenes, prefabs and model files (logic/Project.h ProjectAsset). In the project
    // the user makes folders, renames, moves and removes entries (right click, dragging a card onto a folder); names are
    // unique within a folder. On the left the folders as a tree ---
    // (Asset: a prefab or a model file of the project – ProjectAsset::key; Scene: a scene of the project, sceneList_ – it
    // can be opened, moved to a folder, made the map, renamed, duplicated and deleted: EditorSceneFiles.cpp;
    // Engine: an asset of the engine, index into assetCatalog, path kEnginePrefix + AssetDef::key)
    enum class EntryKind { Folder, Rune, Template, Asset, Scene, Image, Sound, Engine };
    struct AssetEntry {
        EntryKind   kind = EntryKind::Folder;
        std::string path;     // folder + name
        size_t      index = 0; // into project_.runes, templates, assets, sceneList_ or assetCatalog (kNoIndex: of a package)
    };
    static constexpr size_t kNoIndex = (size_t)-1; // a rune of a package (not in project_.runes)
    // The folders of the packages the project uses directly in this folder ("" : "@NAME" of each; "@NAME/...": the
    // folders of its runes), and whether a folder of the browser is still there (the project's or a package's)
    std::vector<std::string> packageFoldersIn(const std::string& folder) const;
    bool                     assetFolderThere(const std::string& folder) const;
    static constexpr std::string_view kEnginePrefix = "engine:"; // (':' is not allowed in the names of the project)
    enum class AssetTab { Geometry, Gameplay, Project, Favorites, Count };
    static const char* assetTabName(AssetTab tab);  // displayed (English)
    static const char* assetTabKey(AssetTab tab);   // in the settings and the script step asset-tab
    static AssetTab    engineTabOf(const AssetDef& def); // Geometry or Gameplay
    static bool        inEngineTabs(const AssetDef& def); // not the project's own (enemy, model file, road point)
    // Those of the catalog in its order (English keys), then one per type of templates that are not placed as an asset of
    // the catalog (items, recipes, the project's own types ...), as far as the project has any: "type:KEY"
    std::vector<std::string> engineCategories(AssetTab tab) const;
    void                     showPlacedType();
    std::vector<std::string> scenesWithTemplate(const std::string& name, const std::string* renamed);
    std::string              categoryName(const std::string& category) const; // displayed
    std::vector<const BaseTypeDef*> templateTypes() const; // the project's own, then the engine's base types
    std::vector<AssetEntry>  engineEntries() const; // the cards of the engine tab shown (category, search)
    AssetTab    assetTab_ = AssetTab::Geometry;
    std::string engineCategory_[2];          // [0] Geometry, [1] Gameplay: the category shown (English key, empty = all)
    std::string entryName(const AssetEntry& entry) const; // displayed (an asset of the engine: its translated name)
    // Favorites and what was used last (tab "Favorites"): cards of any tab, per project, kept with the settings of the
    // editor (dropUsed_, "asset-favorites:PROJECT" / "asset-recent:PROJECT"; keys as cardChosen_). A card gets a star
    // (click it, or the menu of the card); placing an asset or opening a rune, template or scene notes it as used
    static std::string entryKey(const AssetEntry& entry);         // its path; a folder with a '/' at the end
    std::vector<std::string>& assetList(bool recent);
    bool isFavorite(const std::string& key) const;
    void toggleFavorite(const std::string& key);
    void noteAssetUsed(const std::string& key);                   // to the front of the recently used
    void assetPathChanged(const std::string& before, const std::string& after); // renamed or moved: the lists follow
    std::vector<AssetEntry> favoriteEntries() const;              // of the list shown (favoritesFolder_, search)
    std::string favoritesFolder_;                                 // "" = the favorites, "recent" = used last
    bool renameEntryNow(const AssetEntry& entry, const std::string& name);
    bool moveEntryNow(const AssetEntry& entry, const std::string& folder);
    std::vector<AssetEntry> folderEntries(const std::string& folder) const; // folders first, then by name
    bool findEntry(std::string_view path, AssetEntry& entry) const;         // path of a folder without the '/' at its end
    bool entryNameFree(const std::string& folder, const std::string& name) const;
    std::string freeEntryName(const std::string& folder, const std::string& base) const;
    // Projects saved before the tabs listed the assets of the engine among their own: they leave (and the folders that
    // only held them), the engine tabs show them now. Templates of an older project get a folder of their own
    void dropEngineAssets();
    // Folders of the tab shown as a tree, left of the cards (x, y, w, h in pixels); dropTarget marks a folder row a
    // dragged card can be dropped on. false: it showed another folder (the cards of this frame are stale)
    bool drawAssetTree(float x, float y, float w, float h,
                       const std::function<void(const std::string&, float, float, float, float)>& dropTarget);
    std::unordered_set<std::string> assetTreeFolded_; // folders of the project folded in the tree
    float                           assetTreeScroll_ = 0;
    std::string                     assetTreeRevealed_; // the folder whose folders around it were unfolded last
    bool renameEntry(const AssetEntry& entry, const std::string& name);       // false + message if not possible
    bool moveEntry(const AssetEntry& entry, const std::string& folder);       // into this folder (empty = top level)
    void deleteEntry(const AssetEntry& entry);
    bool moveFolder(const std::string& folder, const std::string& renamed);   // with everything in it
    bool moveRune(const std::string& path, const std::string& renamed);       // references follow
    // Types of templates of the project itself (EditorTypes.cpp): beside the values of a template the table of all of
    // its type or the fields the type has; true = something changed the templates (the caller begins anew)
    bool  drawTypePanel(const std::string& typeKey, float x, float y, float w, float h);
    bool  drawTypeTable(const TemplateType& type, float x, float y, float w, float h);
    bool  drawTypeFields(const TemplateType& type, float x, float y, float w, float h);
    // One value of a template in a field without a label (an entry of the table); own row of the form: its color
    // All templates with a weight (PropertyDef::share) of this name below each other, one list per name of the sum they share:
    // to say how often each one comes. sharesShown_: the name of that field (as in the file), empty = the form of a template
    std::vector<std::string> shareFields() const;
    double shareSum(const std::string& list) const;
    std::string shareText(double value, const std::string& list) const; // "12.5 %"
    void  drawShares(float x, float y, float w, float h);
    std::string                   sharesShown_;
    int                           shareSort_ = 0;   // 0 by type, 1 by the marked choice, 2 by weight
    std::map<std::string, double> shareWeights_;    // ... and the marked choices, as they were when they were sorted: no row moves while one is changed
    std::set<std::string>         shareKept_;       // had a weight since the view was opened: 0 does not hide them at once
    std::set<std::string>         shareZeroShown_;  // lists whose templates with 0 are shown
    float                         shareScroll_ = 0;
    void  openShares(const std::string& field);
    void  drawTypeCell(AssetTemplate& t, const PropertyDef& def, float x, float y, float w, float h);
    float drawTypeImage(const std::string& file, float x, float y, float w, float h); // returns the height it took
    bool  addType(const std::string& name);
    bool  runTypeScript(const std::vector<std::string>& w);
    // The list left of the form: groups by type, folded or not, with a search
    bool  drawTemplateList(float x, float y, float w, float h);
    void  templateMenu(const std::string& name, bool ofPackage);
    void  newTemplateMenu();
    void  duplicateTemplate(const std::string& name);
    std::string           templateSearch_;
    std::set<std::string> templateGroupsFolded_; // their titles
    std::string           templateGroupsOf_;     // the project they are of
    std::string           templateRevealed_;     // the template the list has scrolled to
    // A small field with a magnifier above a list; what is typed there filters it
    void  listSearch(std::string& text, float x, float y, float w);
    bool  typeFieldsShown_ = false; // the fields instead of the table
    int   typeField_ = 0, typeColumn_ = 0; // the field chosen, the first column shown
    float typeScroll_ = 0;
    std::string newField_, typeImagesKey_;
    double      typeImagesAt_ = 0;
    bool renameTemplate(std::string before, const std::string& name); // (a copy: it may be the name that changes)
    bool deleteTemplate(const std::string& name);                              // the last one stays
    // A new template of this base type ("enemy", "structure") in the folder; newTemplate also lets the user name it
    std::string addTemplate(std::string_view base, const std::string& folder = {});
    void newTemplate(const std::string& folder, std::string_view base = "enemy");
    void applyStructurePreset(AssetTemplate& t); // the values that fit its built-in look (a wall, a bed ...)
    // The asset of a scene a template of this base type is placed as ("" = it is not placed: items, recipes), and the
    // base type whose templates an asset of this kind names ("" = none)
    static const char* placedAs(std::string_view base) {
        return base == "enemy" ? "enemy" : base == "structure" ? "structure" : base == "gather" ? "gather"
               : base == "plant" ? "plant" : "";
    }
    // The same for a template of any type: things of a type of the project that is placed are markers
    std::string placedKey(const AssetTemplate& t) const { return t.type ? t.type->placed ? "marker" : "" : placedAs(t.base); }
    std::string markerPicture(const std::string& templateName) const; // (EditorFlat.cpp)
    // The open scene is no map but named by a template (a level): "Play" starts the project, which begins with it
    bool sceneIsPlan() const { return scene_ && !sceneIsMap() && project_.namesScene(scene_->name); }
    std::string tryScene_; // ... while playScene starts it
    static std::string_view baseOf(AssetKind kind) {
        return kind == AssetKind::Enemy ? "enemy" : kind == AssetKind::Structure ? "structure"
               : kind == AssetKind::Resource ? "gather" : kind == AssetKind::Tree ? "plant" : "";
    }
    std::vector<std::string> soundChoices() const; // sounds of the project, then those of the game

    // --- Sounds and images of the project (EditorMedia.cpp). The editor plays a sound with the audio code of the game;
    // the device is opened when the first one is played, the volume is that of the game's settings ---
    struct SoundPreview;
    std::shared_ptr<SoundPreview> preview_; // (made with the first sound; type-erased, the type stays in its file)
    void toggleSound(const std::string& name); // as nodes and templates name it: a file of "sounds" without ".wav",
                                               // or a sound of the engine; the one playing stops
    void stopSound();
    bool soundPlaying(const std::string& name) const;
    void updateSoundPreview(); // per frame
    // A square button that plays or stops this sound
    void playButton(const std::string& name, float x, float y, float size);
    bool runMediaScript(const std::vector<std::string>& words);
    // The files of "images" and "sounds" as cards of the asset browser (and what a built-in example brings: those can
    // only be looked at). Paths as cards have them: ":images/NAME", ":sounds/NAME"
    static constexpr std::string_view kImagesFolder = ":images", kSoundsFolder = ":sounds";
    struct MediaFile {
        std::string name;
        bool        sound = false, ofExample = false;
        uint64_t    stamp = 0; // changes with the file
        uint64_t    bytes = 0;
    };
    std::vector<MediaFile> mediaList_; // sorted by name (refreshMedia)
    std::string            mediaOf_;   // the project of the list
    double                 mediaAt_ = -10;
    uint64_t               mediaStamp_ = 0; // changes with any of these files or a scene of the project
    void refreshMedia();
    const MediaFile*   findMedia(std::string_view path) const;
    static std::string mediaPath(const MediaFile& file);
    bool hasMedia(bool sound) const;
    struct Media;     // the thread that reads them, the thumbnails (EditorMedia.cpp)
    std::shared_ptr<Media> media_;
    Media&           media();
    const MediaData* mediaData(const std::string& name);
    const MediaData* gameIconData();
    void updateMedia();      // per frame: the list, what the thread has made
    void flushMedia();       // before the frame is drawn: new thumbnails into the atlas
    void forgetThumbnails(); // another has written their rows of the atlas
    int  thumbnailSlot(const std::string& name);
    bool drawImageThumb(const std::string& name, float x, float y, float w, float h); // false: none (yet)
    void checkerboard(float x, float y, float w, float h);
    void drawWave(const std::vector<float>& peaks, float x, float y, float w, float h, float played);
    float playedShare(const std::string& file, float seconds) const;
    void cardPlayRect(float cx, float cy, float cardW, float cardH, float& x, float& y, float& size) const;
    void drawMediaCard(const std::string& path, float cx, float cy, float cardW, float cardH, bool hot);
    // The large view (double click): first in the frame / drawn last
    std::string mediaView_; // path of the file shown (empty: closed)
    struct MediaViewLayout {
        float x = 0, y = 0, w = 0, h = 0, head = 0, foot = 0;
        float button[3][4] = {}; // play (a sound), folder, close
    };
    MediaViewLayout mediaViewLayout() const;
    void openMediaView(const std::string& path);
    void closeMediaView();
    void updateMediaView();
    void drawMediaView();
    // Renaming, deleting, who uses a file
    bool renameMedia(const std::string& path, std::string name);
    bool deleteMedia(const std::string& path, bool asked = false); // asks with a second time unless asked
    void mediaChanged(bool images);
    void showMediaFile(const std::string& path); // its card, chosen
    struct TipLine;
    struct PopupItem;
    void mediaTip(const std::string& path, std::vector<TipLine>& lines);
    void mediaMenu(const std::string& path, std::vector<PopupItem>& items); // entries of the right click menu
    // A place that names a file: what to show and the tab it opens (Project = none)
    struct MediaUse {
        std::string text;
        Workspace   kind = Workspace::Project;
        std::string name;
    };
    // after: rename it there; what cannot be written then is named in failed
    std::vector<MediaUse> mediaUses(const MediaFile& file, const std::string* after, std::vector<std::string>* failed = nullptr);
    const std::vector<MediaUse>& usesOf(const MediaFile& file);                      // (cached, for the inspector)
    std::vector<MediaUse> uses_;
    std::string           usesKey_;
    void openUse(const MediaUse& use);
    void usesMenu(const std::string& path);
    void drawMediaInspector(const std::string& path, float x, float& y, float w);
    bool importSoundFile(const std::filesystem::path& file); // false: no sound (then nothing is said)
    // Where a file dropped onto the window goes in this folder: its own name, or the next free one - never over a
    // file of the project with other content. copy: false if that very file is there already
    static std::filesystem::path importTarget(const std::filesystem::path& dir, const std::filesystem::path& source, bool& copy);
    std::vector<std::string> fieldChoices(const PropertyDef& def, const std::string& own);
    void        findModelChoices();
    std::string typeText(const std::string& english) const; // a name of a type of the project, in its own translation
    // The first values that tell a template from a fresh one of its type, a line each ("Health: 260"), for its card
    std::vector<std::string> templateFacts(const AssetTemplate& t) const;
    // Whether a value of a template counts with what its choices say now (PropertyDef::when)
    static bool fieldShown(const AssetTemplate& t, const PropertyDef& def);
    std::string templateKindName(std::string_view base) const; // "Enemy template", "Item template" ... (translated)
    // Linked prefabs (EditorPrefabs.cpp, scene/Prefabs.h): a prefab is placed as an instance – a group that names it,
    // its objects below. Instances follow the prefab when it changes
    void makePrefab();                           // the selected objects become a prefab and its first instance
    std::vector<PrefabSource> prefabSources() const;
    ProjectAsset* findPrefab(std::string_view path);
    std::string prefabTextOf(uint32_t root, const std::string& name) const; // what lies below an instance, as a prefab
    int  syncScenePrefabs(bool force);           // fill the instances of the open scene whose prefab changed
    void placePrefab(const std::string& path, const Vec3& ground);
    void updatePrefabFrom(uint32_t id);          // the instance becomes the prefab, all others follow
    void resetPrefabInstance(uint32_t id);       // discard what was changed in it
    void unlinkPrefab(uint32_t id);              // a plain group from now on
    void prefabPathChanged(const std::string& before, const std::string& after);
    void drawPrefabInspector(SceneEntity& e, float x, float& y, float w);
    bool runPrefabScript(const std::vector<std::string>& words);
    // A model file (.glb) becomes an asset: copied into the folder "models" of the project if it lies elsewhere
    bool importModelFile(const std::filesystem::path& file);
    // An image file (.png, .jpg, .bmp) into the folder "images" of the project, for the node "Draw image" of a screen
    // rune; false if it is no image (then nothing is said)
    bool importImageFile(const std::filesystem::path& file);
    int  importModelFolder();                    // every .glb of that folder that is not an asset yet; returns how many
    void openSceneEntry(const std::string& name); // open this scene (asks before unsaved changes are lost)
    // Scenes as files (EditorSceneFiles.cpp): they work on the folder of the scene right away and are not undone with
    // Ctrl+Z. The map of the project, the folder of the card and the open scene follow a new name
    std::filesystem::path sceneFolderOnDisk(const std::string& name) const; // empty: only the built-in example
    bool sceneNameFree(const std::string& name, const std::string& except = {}) const;
    bool renameScene(const std::string& before, const std::string& name);
    bool duplicateScene(const std::string& name);                 // the open one as it is in the editor
    bool deleteScene(const std::string& name, bool asked = false); // asks with a second click unless asked
    void refreshSceneCards();
    double sceneListAt_ = -100;                  // when sceneList_ was last read (the asset browser shows the scenes)
    void openEntry(const AssetEntry& entry);     // double click: into the folder, the tab of a rune or template
    void armEntry(const AssetEntry& entry);      // an asset or template: placed with the next click into the scene
    void entryMenu(const AssetEntry& entry);     // right click on a card
    void newEntryMenu();                         // right click on empty space, button "+ New"
    bool drawAssetInspector(float x, float& y, float w); // the chosen card in the inspector (false: none chosen)
    bool runAssetScript(const std::vector<std::string>& words);
    // Search and filter of the asset browser: with a text or a kind chosen it shows everything of the project that
    // fits, from all folders, instead of the folder
    enum class AssetFilter { All, Scenes, Runes, Templates, Prefabs, Models, Images, Sounds, Count };
    static const char* assetFilterName(AssetFilter filter); // displayed (English, translated when shown)
    bool entryPasses(const AssetEntry& entry, AssetFilter filter) const;
    std::vector<AssetEntry> searchEntries() const;          // all that fit assetSearch_ and assetFilter_
    // Order of the cards (saved with the options, "asset-sort"): folders always first, as in a file manager
    enum class AssetSort { NameUp, NameDown, Kind, Count };
    static const char* assetSortName(AssetSort sort); // displayed (English)
    static const char* assetSortKey(AssetSort sort);  // in the settings and the script step asset-sort
    void sortEntries(std::vector<AssetEntry>& entries) const;
    AssetSort assetSort_ = AssetSort::NameUp;
    void entryTip(const AssetEntry& entry);                 // explanation of the card under the mouse
    // What the explanation of a scene card tells, read from its file without loading the scene
    struct SceneFacts {
        bool   found = false, custom = false;
        float  halfSize = 0; // custom map: m from the center to the edge
        size_t objects = 0;
    };
    SceneFacts sceneFacts(const std::string& name);
    std::string sceneFactsOf_; // the scene whose facts are kept (one at a time: the card under the mouse)
    SceneFacts  sceneFacts_;
    double      sceneFactsAt_ = -10;
    std::string scriptTip_;    // card whose explanation a script step shows (key as cardChosen_)
    std::string assetSearch_;
    AssetFilter assetFilter_ = AssetFilter::All;
    std::string assetFolder_;                // folder the asset browser shows (empty = top level)
    // The folders shown before, as in a file manager: the side buttons "back" and "forward" of the mouse over the
    // asset browser (or Alt + left/right) go through them. No place that shows another folder reports it – drawAssets
    // notices that the folder is another one than in the frame before
    std::vector<std::string> assetBack_, assetForward_;
    std::string assetFolderSeen_;            // the folder of the frame before
    std::string assetHistoryOf_;             // ... and the project (another one: the history starts anew)
    void assetGo(int direction);             // -1 = back, +1 = forward
    std::string cardChosen_;                 // card selected there: its path; a folder with a '/' at the end
    double      cardClickAt_ = -10;          // last click on a card (a double click opens it)
    std::string cardClicked_;
    std::string cardDrag_;                   // card held with the mouse (as cardChosen_; empty = none)
    float       cardDragX_ = 0, cardDragY_ = 0;
    bool        cardDragging_ = false;       // ... and moved far enough: it is being dragged

    // --- Context menus (ui/EditorPopup.cpp): a list at the mouse, above everything. While it is open it takes mouse and
    // keys (as the menu of the title bar); a row of colors can stand in for a label ---
    struct PopupItem {
        std::string           label;
        std::string           key;       // shortcut shown at the right
        std::function<void()> run;       // nothing to run and no colors: a heading
        bool                  enabled = true, separator = false;
        std::vector<uint32_t> swatches;  // colors to pick from (0 = "none")
        std::function<void(int)> pick;   // ... the index picked
        int                   marked = -1; // the one that applies right now
    };
    static std::string shortcutText(std::string keys); // "Ctrl+S" as the keys are called in the language of the editor
    void openPopup(std::vector<PopupItem> items); // at the mouse
    void updatePopup();                           // first in the frame
    void drawPopup();                             // last
    void popupLayout(float& w, float& h) const;
    std::vector<PopupItem> popup_;
    bool  popupOpen_ = false;
    float popupX_ = 0, popupY_ = 0;
    int   popupHot_ = -1, popupHotSwatch_ = -1;
    // --- Drop-down list (ui/EditorDropList.cpp), a building block as the <select> of a web page: dropField draws a field
    // with the value and an arrow; a click opens the list below it (above it where there is no room), over everything
    // else. On top a search field (typing filters), then entries marked as an action (e.g. "Pick in the scene"), then
    // "Recently used" – the values last chosen in lists of the same usedKey, kept with the settings –, then all
    // values. The arrow keys and Enter choose, the wheel scrolls, Esc or a click beside it closes it. One list is open
    // at a time; while it is open it takes mouse and keys of its window (updateDropList first in the frame,
    // drawDropList last) ---
    struct DropItem {
        std::string value;            // what choosing it gives
        std::string label;            // shown (empty: the value)
        std::string detail;           // dim at the right ("selected in the scene")
        Icon        icon = Icon::Count; // Count = none
        bool        action = false, enabled = true;
        bool        recent = false;   // (set by the list: a copy in "Recently used")
        bool        sound = false;    // its value is the name of a sound: a play button at the right
        std::optional<uint32_t> color = {}; // 0xRRGGBB: a square of this color in front of the label
    };
    // true once when an entry was chosen: chosen = its value. id names the field (unique among those shown); shown is
    // the text in the field, current the value whose entry gets the check mark; empty: a note below the entries;
    // usedKey: lists with the same key share "Recently used" (empty = none)
    bool dropField(const std::string& id, std::string_view shown, const std::string& current, std::vector<DropItem> items,
                   float x, float y, float w, float h, std::string& chosen, bool problem = false, std::string_view empty = {},
                   std::string_view usedKey = {});
    // A row as Ui::choice draws it – framed, the label on the left – whose value is a drop-down field on the right
    // instead of the arrows: for choosing among names (runes, templates, objects, files, looks). Arguments as dropField
    bool dropRow(const std::string& id, std::string_view label, std::string_view shown, const std::string& current,
                 std::vector<DropItem> items, float x, float y, float w, float h, std::string& chosen, bool problem = false,
                 std::string_view empty = {}, std::string_view usedKey = {});
    bool dropOpen(std::string_view id) const { return !dropId_.empty() && dropId_ == id; }
    void openDropList(const std::string& id) { dropRequest_ = id; } // opens with the next frame the field is drawn
    void updateDropList(); // first in the frame of its window
    void drawDropList();   // last
    std::vector<size_t> dropVisible() const; // indices into dropItems_ in the order shown
    struct DropLayout {
        float x = 0, y = 0, w = 0, h = 0;
        float topY = 0;                     // first row below the search field
        float listTop = 0, listBottom = 0;  // the values (they scroll)
        int   actions = 0, recent = 0, top = 0, values = 0, valuesShown = 0;
        float rowY(int k, float rowH, float headingH) const; // a row of the part above the values
    };
    DropLayout dropLayout(const std::vector<size_t>& shown) const;
    struct DropSearchBox {
        float x = 0, y = 0, w = 0, h = 0, textX = 0, textY = 0, room = 0;
    };
    DropSearchBox dropSearchBox(const DropLayout& l) const;
    void dropSearchChanged();
    void chooseDropItem(const DropItem& item);
    void noteDropUsed(const std::string& value);
    bool runDropScript(const std::vector<std::string>& words); // drop-search TEXT, drop-pick TEXT, drop-close
    std::string           dropId_, dropRequest_, dropCurrent_, dropEmpty_, dropUsedKey_;
    std::vector<DropItem> dropItems_;
    const Window*         dropWindow_ = nullptr;
    float                 dropRect_[4] = {};   // the field it belongs to
    std::string           dropSearch_;
    TextEdit              dropEdit_;          // caret and selection of the search field
    int                   dropIndex_ = -1;    // entry of dropVisible() the keys point at
    float                 dropScroll_ = 0, dropMouseX_ = 0, dropMouseY_ = 0;
    std::string           dropChosenId_, dropChosen_; // chosen in updateDropList, handed out by dropField
    uint64_t              dropSeen_ = 0;      // frame its field was drawn last (gone: the list closes)
    std::map<std::string, std::vector<std::string>> dropUsed_; // usedKey -> values, the last chosen first (settings)

    // Renaming in place (a row of the list of the objects, a card of the asset browser): a text field instead of the
    // name. key says what is renamed ("object 12", "card Folder/Name")
    void beginRename(std::string key, std::string text);
    bool renaming(std::string_view key) const { return !renameKey_.empty() && renameKey_ == key; }
    // The field; true once when the name is taken over (Enter, a click elsewhere) – name then holds it. Esc cancels
    bool renameField(std::string_view key, float x, float y, float w, float h, std::string& name);
    std::string renameKey_, renameText_;
    bool        renameFresh_ = false; // just begun: the whole name gets selected

    // A key to choose (ui/EditorPopup.cpp; the standard keys of an action of a character): keyButton shows the key of a
    // place, a click makes it wait – the next key, mouse button or (pad: only) gamepad button pressed becomes it,
    // Backspace means none, Esc leaves it. id names the place. Returns true when code changed.
    // updateKeyWait runs first in the frame of the window the button is in and takes that input before anything else
    bool keyButton(const std::string& id, InputCode& code, bool pad, float x, float y, float w, float h);
    void updateKeyWait();
    std::string   keyWait_;             // the place waiting (empty = none)
    const Window* keyWaitWindow_ = nullptr;
    bool          keyWaitPad_ = false;
    uint64_t      keyWaitSeen_ = 0;     // frame its button was drawn last (gone: nothing waits any more)
    bool          keyWaitDone_ = false; // a key was taken in this frame: keyWaitGot_ (0 = none)
    InputCode     keyWaitGot_ = 0;

    // Explanation at the mouse (EditorPopup.cpp): whoever draws the thing under the mouse calls tip() in every frame
    // the mouse is over it – with a key for the thing, its whole name and lines about it. It appears once the mouse
    // has rested there for a moment (right away when the mouse comes from a thing whose explanation was shown) and
    // is drawn last, above everything. Not while the mouse button is held or a menu is open
    struct TipLine {
        std::string text;
        uint32_t    color = 0; // 0 = the dim text color of the theme
    };
    void tip(std::string_view key, std::string title, std::vector<TipLine> lines = {});
    void drawTip();
    std::string          tipKey_, tipTitle_; // the thing under the mouse in this frame (empty = none)
    std::vector<TipLine> tipLines_;
    std::string          tipOver_;           // ... in the frames before
    double               tipSince_ = 0;      // since when the mouse rests on it (s)
    double               tipShownAt_ = -10;  // when an explanation was drawn last
    float                tipMouseX_ = 0, tipMouseY_ = 0;
    bool                 tipPinned_ = false; // set by a script step: shown at once, at the top left

    // --- Undo and redo (EditorHistory.cpp): Ctrl+Z, Ctrl+Y / Ctrl+Shift+Z. Nothing has to report its changes: whenever
    // input has come to rest the editor compares scene and project with the state before (their text) and remembers
    // the one before as a step – so every tool is covered, also future ones. One drag, one typed name = one step.
    // The heights of a custom map are not in the text: sculpting notes the patch it has changed ---
    struct TerrainPatch {
        int                x0 = 0, z0 = 0, w = 0, h = 0; // grid points
        std::vector<float> before, after;                // heights of the patch, row by row
    };
    struct HistoryState {
        std::shared_ptr<const Scene>   scene;   // (shares the height grid with the open scene)
        std::shared_ptr<const Project> project;
    };
    struct HistoryStep {
        HistoryState state;   // undo: the state before the change; redo: the one after it
        TerrainPatch terrain; // heights the change touched
        pixeledit::Undo ground; // pixels of a ground of pixels it touched (the scenes of the steps hold none)
        std::string  what;    // for the message: "scene", "project" ...
    };
    static constexpr size_t kMaxHistory = 200;
    void noteInput();                  // start of the frame: has the user done anything?
    void updateHistory(bool force = false); // end of the frame: remember a step if something has changed
    void resetHistory();               // another scene or project: nothing to undo
    void undo();
    void redo();
    void restoreHistory(const HistoryStep& step, bool forward);
    void keepTabsAfterRestore();
    std::vector<HistoryStep> undo_, redo_;
    HistoryState       historyNow_;
    std::string        historySceneText_, historyProjectText_; // what historyNow_ looks like as text
    std::string        projectStateText() const;               // ... that of the project now, with its translations
    std::vector<float> historyHeights_;   // heights of the custom map at the last step
    pixeledit::Kept    historyPixels_;    // the pixels of the ground of pixels at the last step
    uint64_t           historyChanges_ = 0; // ... and its number of changes then
    void               snapshotScene();   // historyNow_.scene: the scene without the pixels of its ground
    bool               historyPending_ = false; // input since the last comparison
    bool               terrainTouched_ = false; // sculpted since the last step
    int                documents_ = 0, historyDocuments_ = -1; // counts loaded scenes and projects
    double             historyCheckAt_ = 0;
    void    openNodeSuggestions(const LogicPin& from, float canvasX, float canvasY);
    std::vector<NodeSuggestion> nodeSuggestions() const; // for suggestFrom_, narrowed by suggestSearch_
    void    suggestionRect(size_t count, float& x, float& y, float& w, float& h) const;
    void    updateNodeSuggestions();
    void    drawNodeSuggestions();
    void    insertSuggestedNode(const NodeSuggestion& choice);
    bool    runSuggestScript(const std::vector<std::string>& words);
    bool        suggestOpen_ = false;
    LogicPin    suggestFrom_;                    // the pin the link was dragged from
    float       suggestX_ = 0, suggestY_ = 0;    // where it was dropped (canvas units)
    std::string suggestSearch_;                  // typed while the list is open
    float       suggestScroll_ = 0;
    int         suggestIndex_ = 0;               // chosen row
    float       suggestMouseX_ = 0, suggestMouseY_ = 0;
    Workspace               workspace_ = Workspace::Scene;
    Project                 project_;
    bool                    projectDirty_ = false; // unsaved
    std::vector<std::string> mapChoices_;          // scenes to choose as the project's map (anew every few seconds)
    double                  mapChoicesAt_ = -100;
    std::vector<std::string> playSaves_;           // saved worlds of the project ("Play starts: A save"), the same way
    double                  playSavesAt_ = -100;
    std::string             playSavesProject_;
    LogicProgram            logicProgram_;         // last compilation (size for the display)
    std::vector<LogicError> logicErrors_;
    uint32_t                logicSelected_ = 0;    // selected node
    int                     variableSelected_ = -1, templateSelected_ = 0;
    float                   logicX_ = 0, logicY_ = 0; // top left corner of the section (canvas units)
    float                   logicView_[4] = {};       // the canvas in the window: x0, y0, x1, y1 (pixels)
    int                     logicZoom_ = 8;        // level of the scale (kZooms)
    float                   logicWheel_ = 0;       // turns of the wheel not yet a whole level (smooth wheels, touchpads)
    LogicDrag               logicDrag_ = LogicDrag::None;
    LogicPin                linkFrom_;             // link currently being dragged
    float                   logicMouseX_ = 0, logicMouseY_ = 0;
    std::string             nodeSearch_, newProperty_;
    bool                    sideRulesOpen_ = false; // the logic inspector shows the rules of the side view play style
    // Preview of the chosen template (area "Vorlagen"): the model with its look in front of a plain background, drawn
    // by the real renderer in this section of the window (pixels; width 0 = none)
    MeshData                previewMesh_;
    MeshData                previewToon_;          // the part of it in cel shading (the sprout)
    std::vector<ModelInstance> previewModels_;     // if the template has its own model: this one instead of previewMesh_
    // Materials of the project (templates of the base type "material", models/Materials.h) as the renderer has them,
    // and the surfaces covered with them: the shapes of the scene (anew every frame, like meshes_) and the preview of
    // a material. reloadMaterials is asked every frame and only loads when the templates of the materials changed or
    // one of their image files was written (looked at once a second: a picture painted in another program shows as
    // soon as it is saved there); force: read every file again
    bool reloadMaterials(bool force = false); // true: a material a loaded model file names was loaded anew
    uint64_t                 materialFilesStamp() const; // the write times of the image files the materials name
    MaterialSet              materials_;
    // The ground of the landscape the open scene shows (models/Materials.h loadGround): asked every frame, loads when the
    // templates of the project changed (at once) or, forced, an image file
    void                     reloadGround(bool force = false);
    GroundSet                landLook_;
    uint64_t                 groundRevision_ = UINT64_MAX; // projectRevision_ it was last compared at
    std::string              groundOf_;                    // landscape and project it was loaded for
    std::vector<MaterialDef> materialDefs_;          // what materials_ was loaded from
    std::string              materialsOf_;           // ... and of which project
    uint64_t                 materialsRevision_ = 0; // projectRevision_ the templates were looked at for
    uint64_t                 materialFiles_ = 0;     // materialFilesStamp() when they were loaded
    double                   materialFilesAt_ = 0;   // s: when the files are looked at next
    SurfaceMesh              surfaces_, previewSurfaces_;
    // The names of the materials of the loaded model files: a file shows a material of the project by naming it, so
    // the models are loaded again when such a material changed (reloadMaterials)
    std::vector<std::string> modelMaterialNames_;
    bool                     loadingModels_ = false; // inside reloadProjectModels (it asks for the materials first)
    // Custom models of the templates (project folder "models"): loaded files in the order of their
    // ModelId, and the files to choose from (reread every few seconds)
    std::vector<std::string> sourceFiles_;
    std::vector<ModelData> projectMeshes_; // CPU geometry for picking and resizing, texture pixels discarded
    bool resizeGridModel(SceneEntity& e, CellCounts cells);
    const GridLayout* gridLayout(const SceneEntity& e) const;
    const ModelData* placedMesh(const SceneEntity& e) const;
    std::vector<ModelSpec> projectModelFiles_;
    std::vector<std::string> modelChoices_;
    double                  modelChoicesAt_ = -100;
    void reloadProjectModels(bool force = false);  // after changes to "Modell": load and upload the files
    int  projectModelIndex(const std::string& file) const; // index for drawing, -1 = not loaded
    Camera                  previewCamera_;
    float                   previewX_ = 0, previewY_ = 0, previewW_ = 0, previewH_ = 0;
    float                   paletteScroll_ = 0;

    float s() const; // scale of the UI
    // The scene between the areas of the workspace Scene (pixels)
    float viewLeft() const, viewRight() const, viewTop() const, viewBottom() const;
    float titleBottom() const;      // lower edge of the title bar (pixels) = top of the main bar
    float contentTop() const;       // below the main bar: top of the workspace
    float contentBottom() const;    // above the status bar
    int         titlePressed_ = -1; // button of the title bar the mouse was pressed on (-1 = none)
    std::string windowDocument_;    // what the window's title currently names (project and scene)

    // --- Areas and their sizes: every edge between two areas of a workspace can be dragged with the mouse. Sizes in UI
    // units, saved in userDataDir()/editor/panels.txt by their name (there also theme, language, the project opened
    // last and whether the window was maximized and on which monitor – written on exit, taken over at startup) ---
    enum Size {
        SceneLeft, SceneRight, SceneBottom,                       // scene tree, inspector, asset browser
        LogicLeft, LogicRight, LogicProblems, LogicVariables,     // node list, inspector, error list, variables in the list
        TemplatesList, TemplatesValues,                           // list of the templates, column of the values
        AssetsTree,                                               // folders left of the cards of the asset browser
        SearchPanel, ScriptsList,                                 // search in the project; runes left of a script
        kSizeCount
    };
    static const char* sizeName(Size size);
    // Edge of the area whose size is `which`: vertical line at x = edge (or horizontal at y = edge) between from and to
    // (pixels). grows: +1 if the area gets larger when the edge moves right/down, -1 otherwise. lo/hi: limits (units).
    // Call before the widgets of the areas – a click on the edge then belongs to it
    void divider(Size which, bool vertical, float edge, float from, float to, float grows, float lo, float hi);
    void beginDividers();           // start of the frame
    void drawDividers();            // highlight the edge under the mouse or while dragging (above the areas)
    bool dividerBusy() const { return dividerHot_ >= 0 || dividerDrag_ >= 0; }
    // Scrolling area x, y, w, h (pixels) with `content` pixels of height in it: the mouse wheel over it and the bar at
    // its right edge move `scroll`. The bar can be dragged, a click beside its thumb jumps there. Returns the width of
    // the bar, 0 if everything fits: the content keeps clear of it. Call after the ground, before the content.
    // wheelStep: pixels per notch (0: a fifth of the area, at least three rows)
    float scrollArea(float& scroll, float content, float x, float y, float w, float h, float wheelStep = 0);
    const float* scrollDrag_ = nullptr;       // the scroll value whose bar is held, in which window ...
    const void*  scrollDragWindow_ = nullptr; // (nullptr: the main window)
    float        scrollGrab_ = 0;             // ... and where on the thumb the mouse holds it (pixels)
    void loadSettings();
    void saveSettings() const;
    void  resetSizes();             // the sizes the editor comes with
    float size_[kSizeCount] = {};
    bool        startMaximized_ = false; // from panels.txt: the window opens like this
    std::string startMonitor_;
    int   dividerHot_ = -1, dividerDrag_ = -1;
    bool  dividerVertical_ = true;  // the edge under the mouse runs from top to bottom (shape of the mouse cursor)
    float dividerGrab_ = 0;         // distance of the mouse to the edge when grabbing (pixels)
    float dividerRect_[4] = {};     // highlight of this frame (x, y, w, h)

    EditorOptions options_;
    // The main window with its interface – and what the code draws into right now: window_, overlay_ and ui_ point to
    // the main window's, or to those of a tab window while that one is drawn (EditorWindows.cpp)
    Window        mainWindow_;
    Overlay       mainOverlay_;
    Ui            mainUi_;
    Window*       window_ = &mainWindow_;
    Overlay*      overlay_ = &mainOverlay_;
    Ui*           ui_ = &mainUi_;
    Renderer      renderer_;
    WindModel     wind_;
    GrassField    grass_;
    std::unique_ptr<World> world_;
    std::optional<Scene>   scene_;
    // The plants of the project (world/Plants.h) for the scene shown; the models below belong to them
    void refreshPlants();         // after a change of the project: sets plantsChanged_ if its plants are others now
    std::shared_ptr<const PlantCatalog> plants_;
    std::string   plantsGrowing_; // which of them grow in a landscape from the seed (Project::plantsText)
    bool          plantsChanged_ = false; // the scene still shows the old ones (built anew when it is drawn next)
    // The details of the landscape of the open scene (world/Details.h) as the renderer has them: anew when their templates
    // change, without building the world again
    void        uploadDetails();
    bool        detailsChanged(); // the templates say something else than what is shown
    std::vector<DetailDef>  sceneDetails_;
    uint64_t    detailsRevision_ = 0;  // projectRevision_ when detailsChanged() looked last
    bool        detailModelsChanged_ = false; // a model file was read again
    DetailSet   previewDetail_;        // the one of the preview, with its model file
    std::optional<PlantDef> previewPlant_; // the one the renderer holds instead of the scene's (preview of a template)
    float         previewTall_ = 1, previewWide_ = 1; // m, its height and half the width of its shapes in a row
    TreeData      treeData_;      // models once per seed, placements per change
    uint32_t      treeSeed_ = 0;
    bool          hasTreeData_ = false;
    // Seed mode: where the plants of the landscape leave room for the things of the scene (Scene::treeClearings, as in a
    // match) and how many of its trees stand - the scene's own trees follow them in the uploaded list
    WorldSettings          sceneSettings_; // what the landscape of the open scene was made of (sceneWorldSettings)
    std::vector<GrassBare> treeClearings_;
    uint32_t               worldTrees_ = 0;
    bool                   clearingsChanged(); // computes them anew; true if they differ from those shown
    bool          treeModelsUploaded_ = false; // the renderer has the models of treeData_ (afterwards only placements)

    Camera        camera_;
    float         flySpeed_ = 15.0f; // m/s
    bool          looking_ = false;  // right mouse button held
    double        time_ = 0;

    Tool          tool_ = Tool::Select;
    Brush         brush_ = Brush::Raise;
    float         brushRadius_ = 8.0f, brushStrength_ = 3.0f; // m, m/s
    float         flattenHeight_ = 0;
    bool          terrainDirty_ = false;
    double        lastTerrainUpload_ = 0;

    // --- Selection (EditorSelection.cpp): one object or several (Shift + click in the picture; in the list of the
    // objects Ctrl + click adds one, Shift + click the rows in between). The gizmo sits at selected_ and moves, rotates
    // and scales all of them around it; delete, duplicate and "On the ground" apply to all ---
    uint32_t              selected_ = 0;   // the object the inspector shows (0 = nothing selected)
    std::vector<uint32_t> alsoSelected_;   // the further ones; never contains selected_
    void select(uint32_t id);              // only this one (0 = nothing)
    void toggleSelected(uint32_t id);
    bool isSelected(uint32_t id) const;
    bool selectionCovers(uint32_t id) const;       // selected, or below a selected object in the tree
    std::vector<uint32_t> selection() const;       // all selected, selected_ first
    std::vector<uint32_t> selectionRoots() const;  // without those below another selected object
    void pruneSelection();
    // List of the objects (EditorSceneTree.cpp): rows can be dragged to another place or into another object, renamed
    // in place (F2) and colored (right click)
    void treeMenu(uint32_t id);
    // Rows fold (the arrow in front of an object with children), a field above the list filters by name, and every
    // row has an eye and a lock: hidden objects are not drawn in the editor, locked ones are not selected by a click
    // into the scene – both with everything below them. These are aids of the session: not saved, not undone, and
    // they mean nothing in the game
    void updateTreeFlags();                 // per frame: which objects are hidden or locked (themselves or above them)
    const Scene& shownScene() const;        // the scene the editor draws: without the hidden objects
    bool hiddenInEditor(uint32_t id) const { return hiddenAll_.contains(id); }
    bool lockedInEditor(uint32_t id) const { return lockedAll_.contains(id); }
    void revealInTree(uint32_t id);         // unfold what lies above it, scroll to its row
    std::unordered_set<uint32_t> treeFolded_, hiddenIds_, lockedIds_; // as set by the user
    std::unordered_set<uint32_t> hiddenAll_, lockedAll_;              // ... with everything below them
    Scene       shownScene_;                // copy without the hidden objects (only while something is hidden)
    std::string treeSearch_;
    uint32_t    treeRevealed_ = 0;          // selected object whose row was last brought into view
    float       treeListHeight_ = 0;        // pixels: height of the list last frame
    void dropTreeDrag(uint32_t target, int zone); // zone: -1 in front of target, 0 into it, +1 behind it
    uint32_t treeDrag_ = 0;            // row held with the mouse (0 = none)
    float    treeDragY_ = 0;
    bool     treeDragging_ = false;    // ... and moved far enough
    bool     treeSelectOnRelease_ = false; // a click on one of several selected rows: only it stays, unless dragged
    void deleteSelection();
    void duplicateSelection();
    void groupSelection();
    // Copy, cut, paste (EditorClipboard.cpp; Ctrl+C/X/V): copied objects are a small scene of their own, as text in
    // the clipboard of the system – so they can be pasted into another scene, project or editor window
    Scene clipOf(const std::vector<uint32_t>& roots) const;  // these objects with everything below them
    static Vec3 clipCenter(const Scene& clip);               // middle of its top objects (x, z)
    // Puts the objects of such a scene into the open one, shifted (x, z); returns the new top objects
    std::vector<uint32_t> insertClip(const Scene& clip, const Vec3& shift);
    void copySelection();
    void cutSelection();
    void pasteClipboard();          // at the mouse if it points into the scene
    std::string clipText_;          // the objects copied last (the system's clipboard may hold something else by now)
    // Frame dragged in the scene: selects what lies in it. 0 = none, 1 = the button is held, 2 = dragged far enough
    void updateMarquee();
    int   marquee_ = 0;
    float marqueeX_ = 0, marqueeY_ = 0;
    std::string   placing_;          // asset placed with the next click
    std::string   placingTemplate_;  // ... for an enemy or a structure (assets "enemy", "structure"): its template
    std::string   placingName_;      // ... its name in the project (the new object is called like it; empty: the engine's);
                                     // a prefab: its path in the project
    std::string   placingData_;      // ... a model file of the project: the file (ProjectAsset::data)
    bool          changed_ = false;  // unsaved
    std::string   status_;           // message in the status bar (say)
    ChildProcess  playProcess_;      // started game (play, F5)
    // How "Play" starts the game (chosen at the arrow next to the button; the choice is what F5 does, saved with the
    // options as "play-mode"): a window, the screen in full, or a match of the project online with a local server
    // and two players (each a window). The editor rests while a game it started has the focus (Editor::run)
    enum class PlayMode { Editor, Window, Fullscreen, TwoPlayers, Count };
    static const char* playModeName(PlayMode mode); // displayed (English)
    static const char* playModeKey(PlayMode mode);  // in the settings, script step play-mode
    void playMenu();                                 // the list at the arrow
    std::vector<std::string> playArguments() const; // what the mode adds to the command line of the game
    void stopPlaying();                              // end everything a former "Play" started
    bool playing();                                  // a game started here still runs
    PlayMode     playMode_ = PlayMode::Editor;
    // --- Export of the project as a finished game (EditorExport.cpp, GameExport.h): a window over the workspace. The export
    // runs in a thread of its own; the window can be closed meanwhile ---
    struct ExportRun;
    void  openExport();
    void  startExport();
    void  startExportedGame();
    bool  exporting() const;
    void  updateExport();
    void  drawExportWindow();
    void  closeExport();
    float drawExportResult(float x, float y, float w);  // (these return the y below them)
    float drawGameFields(float x, float y, float w);    // name and icon of the game
    bool  runExportScript(const std::vector<std::string>& words);
    std::filesystem::path exportParent() const;         // the folder that gets the folder of the game
    std::shared_ptr<ExportRun> export_;                 // running, or how the last one ended
    bool         exportOpen_ = false, exportServer_ = false;
    bool         exportHolds_ = false;                  // the steps of a test wait for its end
    float        exportScroll_ = 0, exportHeight_ = 0;  // (of what is in the window, from the picture before)
    std::string  exportFolder_, exportProblem_;         // as typed (kept in panels.txt); why it did not begin
    ChildProcess exportedGame_;                         // started from the page
    static constexpr const char* kGameIconMedia = "*icon"; // drawImageThumb: the icon as the finished game has it

    // --- Search in the project (EditorSearch.cpp): a panel under the workspace of any tab with every place of a text in
    // scripts, templates, types and runes, and another text put in its place. Ctrl+Shift+F, F4 to the next place ---
    struct SearchRow {
        enum Kind : uint8_t { File, Line, Value, Field, Node } kind = File; // File: heading of the ones below it
        std::string path;         // script, rune or template it is in, key of the type
        std::string text;         // as shown
        std::string key;          // Value, Field: of the property ("" = the name of the template)
        int         line = 0, column = 0; // Line: from 0
        uint32_t    node = 0;     // Node: 0 = a variable
        int         places = 1;   // in this line; File: below it
        bool        fixed = false; // only found, not replaced
        Icon        icon = Icon::Count;
    };
    struct ProjectSearch {
        bool                   open = false;
        TextSearch             find, done;           // wanted, and what the rows are of
        std::string            with;
        TextEdit               edit;
        int                    field = -1;           // with the keyboard: 0 find, 1 replace with
        std::vector<SearchRow> rows;
        size_t                 places = 0, files = 0, changeable = 0;
        int                    index = -1;           // the row gone to last
        float                  scroll = 0;
        bool                   reveal = false;       // ... comes into view
        bool                   pressed = false;      // the mouse was pressed in the panel and is still held
        uint64_t               revision = ~0ull;     // projectRevision_ and scriptTypedAt_ the rows are of
        double                 typedAt = 0;
        uint64_t               seen = ~0ull;         // projectRevision_ of the last frame, and since when it is that one
        double                 seenAt = 0;
        bool                   cut = false;          // there are more places than rows
    } search_;
    bool  searchShown() const;
    float searchHeight() const;
    void  openSearch(const std::string& text, bool words = false); // "" = the text looked for last
    void  closeSearch();
    void  findInProject();
    int   rowOf(const SearchRow& wanted) const; // -1: it is gone
    void  goToHit(int index);
    void  stepSearch(int by);
    void  replaceInProject(int only);  // a row, -1 = all of them
    bool  hideInputOfSearch();
    bool  searchField(int which, std::string& text, const std::string& empty, float x, float y, float w, float h);
    void  drawSearch();
    bool  runSearchScript(const std::vector<std::string>& words);
    // A place in the form of a template: the property comes into view and is marked for a moment
    std::string templateJump_;
    double      templateJumpAt_ = -10;
    bool        templateJumps_ = false;

    // --- Playing in the editor (EditorPlay.cpp, PlayMode::Editor): the game runs in this process, in the editor's
    // window and renderer, in the area of the workspace (Game embedded: its own server thread for the rules as in single
    // player). The editor draws only its bars meanwhile; Shift+F5 or "Stop" ends it, then the editor loads its scene
    // into the renderer again and takes back its graphics levels ---
    void startPlayInEditor(bool project);  // project: the match of the project, otherwise the open scene alone
    void stopPlayInEditor();
    void updatePlayInEditor();             // one frame of the game (instead of the workspace)
    // Values of templates act in the running game at once: looked at when the project changed (typed, dragged, table,
    // undo), handed to it at most ten times per second (Game::changeTemplates). What the game cannot take over while
    // it runs is only counted
    void updatePlayedTemplates();
    std::vector<AssetTemplate> playedTemplates_;      // those the running game has
    std::vector<AssetTemplate> playedBegin_;          // ... and those it began with
    enum class PlayedState { Same, Acts, Waits };     // of a value: as it was, changed and in the match, only from the next start on
    PlayedState playedState(const AssetTemplate& t, const TemplateProperty& p) const;
    void        drawPlayedMark(PlayedState state, float x, float y, float h);
    int                        playedLeft_ = 0;       // differences that wait for the next start
    uint64_t                   playedSeen_ = 0;       // projectRevision_ looked at last
    bool                       playedWaits_ = false;  // ... and not handed on yet
    double                     playedAt_ = 0;         // not before this time_
    // The tab of a template while playing: the game goes on in the corner on top at the right, above the look
    bool playsBesideTemplates() const { return game_ && !gameFullscreen_ && !drawingWindow_ && workspace_ == Workspace::Templates; }
    bool playedBeside_ = false; // it did so in the last frame
    void playedCorner(int& x, int& y, int& w, int& h) const;
    bool gameOwnsInput() const;
    std::unique_ptr<Game> game_;
    // PlayMode::Fullscreen plays the same way, with the window of the editor borderless over the whole screen and
    // nothing of the editor drawn - no second program that starts a GPU and a window of its own
    bool gameFullscreen_ = false;
    bool playsInEditor() const { return playMode_ == PlayMode::Editor || playMode_ == PlayMode::Fullscreen; }
    // --- Overview of keys and mouse (EditorHelp.cpp): F1 shows one page above everything, F1, Esc or a click close it ---
    bool helpOpen_ = false;
    void updateHelp(); // first in the frame: while it is open it takes the input
    void drawHelp();   // last, above the pages

    // --- Autosave and recovery (EditorRecovery.cpp): while there is unsaved work, a copy of project and scene is written
    // into userDataDir()/editor/recovery/PROJECT now and then; saving or leaving in the normal way removes it. A project
    // opened with such a copy (the editor crashed) offers to restore it ---
    std::filesystem::path recoveryDir() const;
    void updateAutosave();        // every frame: write the copy when it is due
    void writeRecovery();
    void clearRecovery();
    void recoveryAfterSave();     // nothing unsaved left: the copy goes
    void checkRecovery();         // after opening a project: is there a copy?
    void restoreRecovery();
    void recoveryBannerRect(float& x, float& y, float& w, float& h) const;
    void updateRecoveryBanner();  // its buttons, first in the frame
    void drawRecoveryBanner();
    bool runRecoveryScript(const std::vector<std::string>& words);
    uint64_t    editCount_ = 0, autosavedCount_ = 0; // steps of the history so far, and at the last copy
    double      autosaveAt_ = 0;                     // not before this time
    bool        recoveryFound_ = false;              // a copy waits for the answer of the user
    std::string recoveryTime_, recoveryScene_;       // when it was written, the scene in it
    int         recoveryHot_ = 0;                    // button of the strip under the mouse (1 restore, 2 discard)

    // Watching the match played in the editor (logic/LogicWatch.h): on the canvas of a rune the nodes that just ran
    // light up, a number at each counts the events it ran in, the variables show their values. A rune tab therefore
    // shows its canvas while the game runs (the game plays on behind it without input and picture); a rune in its own
    // window shows it next to the game. After the match the numbers stay until the graph is edited or the next match
    LogicWatchRune watch_;              // what was noted for the rune shown (read anew when it is drawn)
    bool           watchShown_ = false; // ... there is something, and the graph is still the one of that match
    uint64_t       watchRevision_ = 0;  // projectRevision_ when the match began
    void updateLogicWatch();
    bool watchLive() const;             // a match is running and watched right now
    FrameData             gameFrame_;      // its picture of this frame (drawn by the editor's drawFrame)
    bool                  gameFrameReady_ = false;
    int                   gameView_[4] = {}; // the section of the window it is shown in: x, y, w, h (pixels)
    int                   gfxBeforeGame_[kGfxCount] = {}; // graphics levels before the game (its options may change them)
    static constexpr int kPlayServerPort = 8191; // (the last of the ports 8172-8191 the game may use)
    ChildProcess playServer_, playSecond_;           // online test: the local server, the second player
    bool         resting_ = false;                   // the game has the focus: the editor draws only a few pictures
    double       playCheckAt_ = -10;
    double        statusUntil_ = 0;
    float         treeScroll_ = 0;
    float         assetScroll_ = 0; // asset browser: cards in rows, the mouse wheel scrolls

    float         inspectorScroll_ = 0, inspectorHeight_ = 0; // pixels: scrolled, height of its content last frame
    // Inspector: number currently being typed
    std::string   editLabel_, editText_;

    // List of the scenes: form "new scene"
    std::string   newName_;          // set at startup: "New scene" in the language of the user
    int           newMode_ = 0;      // 0 = custom map, 1 = from a landscape of the project + seed, 2 = map in 2D
    int           newSize_ = 1;      // index into kMapSizes
    std::string   newSeed_ = "1337";
    std::string   newLandscape_;     // landscape template of the project for it
    std::vector<std::string> sceneList_;

    MeshData                      meshes_;
    std::vector<ModelInstance>    models_;
    std::vector<PointLight>       lights_;
    std::vector<ParticleInstance> particles_;
    std::vector<FogVolumeInstance> fogVolumes_; // boxes of mist of the scene
    std::vector<std::string>      scriptSteps_;
};
