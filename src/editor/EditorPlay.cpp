// Playing in the editor – see Editor.h (PlayMode::Editor).
//
// As "Play in Editor" in Unreal: no second program. The game (Game, embedded) runs in this process with the editor's
// window and renderer and is shown in the area of the workspace; the rules of a match run on a server in a thread of
// its own, as in single player (Game::startHosting solo, over 127.0.0.1). So shaders, textures and models are there
// already and the game starts within a moment.
//
// While it runs the editor only draws its bars (title, tabs with "Stop", status). The game fills the renderer with its
// world; when it ends the editor puts its own scene, models and graphics levels back.
#include <algorithm>
#include <cmath>

#include "core/Log.h"
#include "core/System.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/ui/EditorLayout.h"
#include "models/ImportedModels.h"
#include "platform/Keys.h"

void Editor::startPlayInEditor(bool project) {
    if (game_) stopPlayInEditor();
    GameOptions options;
    options.project = project_.name;
    if (project) {
        // A test world of the project as with "In a window": every trial starts with a new match
        const std::filesystem::path world =
            userDataDir() / "best3dgame" / "editor-testworlds" / projectDirFor(project_.name).filename();
        std::error_code ec;
        std::filesystem::remove_all(world, ec);
        options.hostWorld = pathToUtf8(world);
        options.defense = true;
    } else {
        options.sceneName = scene_->name;
    }
    // A test run of the editor plays as a test run of the game (new player key, nothing saved)
    if (options_.maxFrames > 0) options.maxFrames = 1 << 30;
    for (int g = 0; g < kGfxCount; ++g) gfxBeforeGame_[g] = gfxLevel((Gfx)g);
    // Project and open scene as they are in the editor, unsaved changes included: the game and its server (both in
    // this process) take them instead of the files
    Project::setInMemory(project_);
    setSceneInMemory(scene_ ? std::optional<Scene>(*scene_) : std::nullopt);
    Clock clock;
    game_ = std::make_unique<Game>(*window_, renderer_);
    if (!game_->begin(options)) {
        game_.reset();
        Project::setInMemory(std::nullopt);
        setSceneInMemory(std::nullopt);
        say(tr("The game cannot be started in the editor"));
        return;
    }
    gameFrameReady_ = false;
    ui_->focus(-1);
    if (scene_ && workspace_ != Workspace::Scene) openTab(Workspace::Scene); // it plays where the scene is shown
    logInfo("Editor: playing in the editor ({}), started in {:.0f} ms", project ? "match of the project" : "scene alone",
            clock.tick() * 1000.0f);

}

void Editor::stopPlayInEditor() {
    if (!game_) return;
    Clock clock;
    window_->input().setOrigin(0, 0);
    game_->end();
    game_.reset();
    Project::setInMemory(std::nullopt);
    setSceneInMemory(std::nullopt);
    gameFrameReady_ = false;
    window_->setMouseCaptured(false);
    // The renderer holds the world of the game now: the editor's scene, models and graphics levels again
    for (int g = 0; g < kGfxCount; ++g)
        if (gfxLevel((Gfx)g) != gfxBeforeGame_[g]) setGfxLevel((Gfx)g, gfxBeforeGame_[g]);
    renderer_.uploadModels(loadImportedModels());
    reloadProjectModels(true);
    treeModelsUploaded_ = false;
    if (scene_ && world_) loadSceneWorld(false);
    logInfo("Editor: stopped playing, the scene is back in {:.0f} ms", clock.tick() * 1000.0f);
    say(tr("Back in the editor"));
}

// One frame of the game – in the area of the scene where it is shown in the editor (another tab: the whole workspace).
// First in the frame: while the game has the mouse, the editor around it sees no input
void Editor::updatePlayInEditor() {
    Input& in = window_->input();
    if (in.wasKeyPressed(VK_F1 + 4) && in.isKeyHeld(VK_SHIFT)) { // Shift+F5: stop, as in a debugger
        stopPlayInEditor();
        return;
    }
    int x = 0, y = (int)contentTop(), w = window_->clientWidth(), h = std::max(1, (int)contentBottom() - y);
    if (workspace_ == Workspace::Scene && scene_ && !scenesOpen_) {
        x = (int)viewLeft();
        y = (int)viewTop();
        w = std::max(1, (int)(viewRight() - viewLeft()));
        h = std::max(1, (int)(viewBottom() - viewTop()));
    }
    gameView_[0] = x, gameView_[1] = y, gameView_[2] = w, gameView_[3] = h;
    // The game reads the mouse from the corner of its section, draws its text in its own size and with shadows
    const float textScale = Overlay::textScale();
    Overlay::setTextScale(1.0f);
    in.setOrigin((float)x, (float)y);
    const bool running = game_->frame({x, y, w, h}, gameFrame_);
    in.setOrigin(0, 0);
    Overlay::setTextScale(textScale);
    gameFrameReady_ = true;
    if (gameFrame_.overlay) overlay_->append(*gameFrame_.overlay, (float)x, (float)y);
    if (!running) { // left the match or "Quit" in its menu
        stopPlayInEditor();
        return;
    }
    if (window_->input().isMouseCaptured()) in.swallowFrame(); // the keys and the mouse belong to the game
}
