#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/System.h"
#include "game/GrassField.h"
#include "logic/Project.h"
#include "platform/Window.h"
#include "renderer/Camera.h"
#include "renderer/MeshData.h"
#include "renderer/Renderer.h"
#include "renderer/TreeData.h"
#include "renderer/overlay/Overlay.h"
#include "scene/Scene.h"
#include "ui/Ui.h"
#include "world/Wind.h"
#include "world/World.h"

// Command line of the editor (EditorMain.cpp)
struct EditorOptions {
    int         maxFrames = 0;      // > 0: test run, exit after this many frames
    std::string screenshotPath;     // test run: last image as BMP
    std::string openScene;          // --scene NAME: open right away
    std::string newScene;           // --new eigen|seed: create a new scene right away
    std::string script;             // --script "...": editing steps for tests (see Editor::runScript)
    std::string project;            // --project NAME: edit this project (otherwise the example "Verteidigung")
    std::string workspace;          // --workspace szene|logik|vorlagen: start with it
    std::optional<Camera> camera;   // --cam X Y Z YAW PITCH
    float       hours = -1;         // --time
    bool        rebuildThumbnails = false; // --new-thumbnails: create the thumbnails anew (otherwise from the cache)
    bool        vsync = true;
    std::string language;           // --lang CODE: language of the interface (test runs are English without it)
};

// Scene editor (best3dgame_editor): build maps as in Unreal/Unity – with the real renderer of the game.
//
// Window: at the top the toolbar (new, open, save, tool, time of day), on the left the scene tree, on the right the
// inspector of the selected object (or of the brush), at the bottom the asset browser, in the middle the scene.
// Viewport controls: hold the right mouse button = look around, meanwhile fly with WASD/Q/E (Shift faster, mouse wheel
// changes the speed); otherwise mouse wheel = forward/back. Left click selects an object, dragging moves it on the
// ground.
// Click an asset in the browser, then click into the scene = place (Shift: several in a row). Tool "Gelände": painting
// with the left button raises/lowers/smooths/levels (custom map). Del deletes, Ctrl+D duplicates, F brings the camera
// to the object, Ctrl+S saves, Esc cancels.
//
// Areas (tabs at the top left): "Szene" as described; "Logik" = rules of the game mode as a graph of nodes you connect;
// "Vorlagen" = assets with properties (e.g. an enemy with this much health). Both belong to the project
// (logic/Project.h) and need no open scene – see EditorLogic.cpp.
//
// Performance: after painting the terrain is uploaded completely anew (~1 million grid points, throttled to at most
// every 0.3 s) – later only the painted section. Trees: only the placements change, the models stay.
class Editor {
public:
    int run(const EditorOptions& options);

private:
    enum class Tool { Select, Sculpt };
    enum class Brush { Raise, Lower, Smooth, Flatten };

    // --- Scene ---
    void newCustomScene(const std::string& name, float halfSize);
    void newSeedScene(const std::string& name, uint32_t seed, const WorldSettings& settings);
    // adoptProject: if the scene belongs as a map to another project, load that one along (adoptProjectFor)
    bool openScene(const std::string& name, bool adoptProject = true);
    void saveScene();
    void playScene();               // save and start in the game (F5)
    void loadSceneWorld();          // build and upload world, terrain, trees, grass for scene_
    void uploadTerrain();           // upload the terrain anew (after painting)
    void uploadTrees();             // trees of the world + placed trees
    void markChanged(bool trees);   // scene changed (trees: set up anew)

    // --- Frame ---
    void updateCamera(float dt);
    void updateViewport(float dt);
    void sculpt(const Vec3& at, float dt);
    void buildSceneMeshes();        // objects without a dedicated renderer, markers, torches
    void drawToolbar();
    void drawTitleBar();            // own title bar with the window buttons (the window has no system frame)
    void nextLanguage();            // button in the title bar
    std::string language_;          // language of the interface as saved in panels.txt (code; empty = the game's)
    void drawSceneTree();
    void drawInspector();
    void drawAssets();
    void drawStartPage();
    // labelWidth: width of the label in UI units
    bool numberField(std::string_view label, float& value, float x, float y, float w, float h, float labelWidth = 70);

    // --- Viewport ---
    bool     overViewport() const;
    bool     cursorRay(Vec3& origin, Vec3& dir) const;
    bool     groundUnderCursor(Vec3& out) const;  // terrain or a block of the scene (the nearer hit)
    bool     terrainUnderCursor(Vec3& out, float& distance) const;
    uint32_t pickEntity() const;
    // templateName: template of an enemy (asset "enemy")
    void     placeAsset(const std::string& key, const Vec3& ground, const std::string& templateName = {});
    // Enemy kinds of the project for drawing in the scene (with the indices of their loaded models)
    std::vector<MonsterDef> sceneEnemyDefs() const;
    void     drawTemplateIcon(float x, float y, float size, const MonsterStyle& style); // card in the asset browser
    void     focusSelected();
    void     runScript(int frame);

    // --- Thumbnails of the assets: at startup render every asset individually on a small map with the real renderer (a
    // few frames per asset, then fetch the image), shrunk into the image atlas of the UI ---
    static constexpr int kThumbSize = 128; // pixels per thumbnail in the atlas
    static constexpr int kThumbFrames = 5; // frames per asset (shadows, clouds and light settle)
    void stageThumbnail(int asset);        // set up the asset, camera in front of it
    void storeThumbnail(int asset, const std::vector<uint32_t>& rgba, uint32_t w, uint32_t h);
    bool thumbnails() const { return thumbAsset_ >= 0; } // are being created right now
    // Cache userDataDir()/editor/thumbnails.bin: valid as long as the key matches (catalog and kThumbVersion – increase
    // after changed models, or --new-thumbnails)
    static constexpr uint32_t kThumbVersion = 1;
    uint64_t thumbKey() const;
    bool     loadThumbnails();
    void     saveThumbnails() const;
    void     drawThumbnailProgress();
    int                   thumbAsset_ = -1, thumbFrame_ = 0;
    std::vector<uint32_t> thumbAtlas_;
    std::vector<bool>     hasThumb_;       // per asset (index into assetCatalog)

    // --- Gizmo at the selected object (EditorGizmo.cpp), drawn in screen space over the scene (always visible, the
    // same size at every distance): move (arrows x/y/z, square in the middle = free on the ground), rotate (ring around
    // the vertical axis), scale (uniform, cubes at the axes). W/E/R switch, Shift snaps (1 m, 15°, 0.1).
    enum class GizmoMode { Move, Rotate, Scale };
    enum class Handle { None, X, Y, Z, Ground, Ring, Scale };
    struct GizmoFrame {          // position of the gizmo in this frame
        bool  valid = false;
        Vec3  pivot;             // foot point of the object (world)
        float length = 1;        // m: axis length that is kGizmoPixels long in the picture
        float cx = 0, cy = 0;    // pivot on the screen (pixels)
    };
    GizmoFrame gizmoFrame() const;
    bool       project(const Vec3& p, float& x, float& y) const; // world -> pixels in the window (false: behind the camera)
    Handle     gizmoHandleAt(const GizmoFrame& g) const;          // handle under the mouse
    void       beginGizmoDrag(Handle handle);
    void       updateGizmoDrag();                                  // while the mouse is pressed
    void       drawGizmo();
    GizmoMode  gizmoMode_ = GizmoMode::Move;
    Handle     gizmoHot_ = Handle::None, gizmoDrag_ = Handle::None;
    // State when grabbing: world position, height above the ground, rotation (degrees), size; handle value (axis
    // parameter in m, angle in radians or mouse distance in pixels) and offset ground -> foot point when moving freely
    Vec3       grabPos_, grabOffset_;
    float      grabHeight_ = 0, grabYaw_ = 0, grabScale_ = 1, grabValue_ = 0;
    void       buildDragMotions();    // dragged trees at the new spot for this frame (TreeMotion::placed)
    std::vector<TreeMotion> treeMotions_;
    bool       treesPending_ = false; // slider in the inspector dragged: upload the trees on release

    // --- Project: visual logic and templates (EditorLogic.cpp) ---
    enum class Workspace { Scene, Logic, Templates };
    enum class LogicDrag { None, Pan, Node, Link };
    struct LogicPin { // one pin of a node
        uint32_t node = 0;
        uint8_t  pin = 0;
        bool     exec = false, output = false;
        bool     valid() const { return node != 0; }
    };
    void loadProject(const std::string& name);
    // All projects to choose from: the built-in examples and those in the user's folder
    std::vector<std::string> projectNames() const;
    // If the scene is the map of another project, load that one – then "Spielen (F5)" plays it with its rules and play
    // style (e.g. the level of the example "Sprunglauf" in side view). Not with an unsaved project
    void adoptProjectFor(const std::string& sceneName);
    std::vector<std::string> projectChoices_; // for the choice in the toolbar (anew every few seconds)
    double                   projectChoicesAt_ = -100;
    void saveProject();
    void playProject();          // save and try it in the game (F5): test world with this project
    void compileProject();       // compile like the game: errors for the display
    void projectChanged();       // unsaved + compile anew
    void renameReferences(PinType type, const std::string& before, const std::string& after);
    void logProjectSummary() const;
    bool runProjectScript(const std::string& step);
    void drawLogicWorkspace();
    void drawLogicCanvas(float x0, float y0, float x1, float y1);
    void drawLogicPalette(float x, float y, float w, float h);
    void drawLogicInspector(float x, float y, float w, float h);
    void drawLogicStatus(float x, float y, float w, float h);
    void drawTemplatesWorkspace();
    void addLogicNode(const NodeDef& def);
    void duplicateLogicNode();
    Workspace               workspace_ = Workspace::Scene;
    Project                 project_;
    bool                    projectDirty_ = false; // unsaved
    std::vector<std::string> mapChoices_;          // scenes to choose as the project's map (anew every few seconds)
    double                  mapChoicesAt_ = -100;
    LogicProgram            logicProgram_;         // last compilation (size for the display)
    std::vector<LogicError> logicErrors_;
    uint32_t                logicSelected_ = 0;    // selected node
    int                     variableSelected_ = -1, templateSelected_ = 0;
    float                   logicX_ = 0, logicY_ = 0; // top left corner of the section (canvas units)
    int                     logicZoom_ = 3;        // level of the scale
    LogicDrag               logicDrag_ = LogicDrag::None;
    LogicPin                linkFrom_;             // link currently being dragged
    float                   logicMouseX_ = 0, logicMouseY_ = 0;
    std::string             nodeSearch_, newProperty_;
    bool                    sideRulesOpen_ = false; // the logic inspector shows the rules of the side view play style
    // Preview of the chosen template (area "Vorlagen"): the model with its look in front of a plain background, drawn
    // by the real renderer in this section of the window (pixels; width 0 = none)
    MeshData                previewMesh_;
    std::vector<ModelInstance> previewModels_;     // if the template has its own model: this one instead of previewMesh_
    // Custom models of the templates (project folder "models"): loaded files in the order of their indices from
    // ModelId::Count, and the files to choose from (reread every few seconds)
    std::vector<std::string> projectModelFiles_;
    std::vector<std::string> modelChoices_;
    double                  modelChoicesAt_ = -100;
    void reloadProjectModels(bool force = false);  // after changes to "Modell": load and upload the files
    int  projectModelIndex(const std::string& file) const; // index for drawing, -1 = not loaded
    Camera                  previewCamera_;
    float                   previewX_ = 0, previewY_ = 0, previewW_ = 0, previewH_ = 0;
    float                   paletteScroll_ = 0;

    float s() const; // scale of the UI
    float viewLeft() const, viewRight() const, viewTop() const, viewBottom() const;
    float titleBottom() const;      // lower edge of the title bar (pixels) = top of the toolbar
    int         titlePressed_ = -1; // button of the title bar the mouse was pressed on (0..2, -1 = none)
    std::string windowDocument_;    // what the window's title currently names (scene or project)

    // --- Panels: drag the left (scene tree), right (inspector) and bottom (assets) panel larger or smaller at their
    // edge with the mouse. Dimensions in UI units, saved in userDataDir()/editor/panels.txt (also whether the window
    // was maximized and on which monitor – written on exit, taken over at startup) ---
    enum class Split { None, Left, Right, Bottom };
    void  updateSplitters();        // dragging at the edges (before the viewport: the click then belongs to the edge)
    void  clampPanels();            // limit the dimensions so panels and scene fit into the window
    void  drawSplitters();          // highlight the edge under the mouse or while dragging
    Split splitterAt(float x, float y) const;
    void  loadPanels();
    void  savePanels() const;
    float leftW_ = 230, rightW_ = 270, bottomH_ = 132;
    bool        startMaximized_ = false; // from panels.txt: the window opens like this
    std::string startMonitor_;
    Split splitHot_ = Split::None, splitDrag_ = Split::None;
    float splitGrab_ = 0;           // distance of the mouse to the edge when grabbing (pixels)

    EditorOptions options_;
    Window        window_;
    Renderer      renderer_;
    Overlay       overlay_;
    Ui            ui_;
    WindModel     wind_;
    GrassField    grass_;
    std::unique_ptr<World> world_;
    std::optional<Scene>   scene_;
    TreeData      treeData_;      // models once per seed, placements per change
    uint32_t      treeSeed_ = 0;
    bool          hasTreeData_ = false;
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

    uint32_t      selected_ = 0;
    std::string   placing_;          // asset placed with the next click
    std::string   placingTemplate_;  // ... for an enemy (asset "enemy"): its template
    bool          changed_ = false;  // unsaved
    std::string   status_;           // message in the toolbar
    ChildProcess  playProcess_;      // started game (play, F5)
    double        statusUntil_ = 0;
    std::string   assetCategory_ = "Trees"; // English key of the catalog (scene/Scene.cpp)
    float         treeScroll_ = 0;
    float         assetScroll_ = 0; // asset browser: cards in rows, the mouse wheel scrolls

    // Inspector: number currently being typed
    std::string   editLabel_, editText_;

    // Start page (new scene)
    std::string   newName_;          // set at startup: "New scene" in the language of the user
    int           newMode_ = 0;      // 0 = custom map, 1 = seed
    int           newSize_ = 1;      // index into kMapSizes
    std::string   newSeed_ = "1337";
    WorldSettings newSettings_;
    std::vector<std::string> sceneList_;

    MeshData                      meshes_;
    std::vector<ModelInstance>    models_;
    std::vector<PointLight>       lights_;
    std::vector<ParticleInstance> particles_;
    std::vector<std::string>      scriptSteps_;
};
