// Playing in the editor – see Editor.h (PlayMode::Editor, and PlayMode::Fullscreen: the same over the whole screen).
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
    // The game takes the models of the engine from this renderer (Game::begin, embedded): a world can show them
    if (!project || project_.hasWorld()) useEngineModels();
    GameOptions options;
    options.project = project_.name;
    using Start = Project::PlayStart;
    if (project && project_.playStart != Start::Map && tryScene_.empty()) {
        // As a player starts it (the project's "play" line): its title, maybe on a page of its menu, or a save of it
        // continued - the worlds are the player's own ones, not a test world
        options.title = true;
        if (project_.playStart == Start::Title) options.titlePage = project_.playPage;
        else options.continueWorld = project_.playSave;
    } else if (project) {
        // A test world of the project as with "In a window": every trial starts with a new match
        const std::filesystem::path world =
            userDataDir() / "best3dgame" / "editor-testworlds" / projectFolderName(project_.name);
        std::error_code ec;
        std::filesystem::remove_all(world, ec);
        options.hostWorld = pathToUtf8(world);
        options.match = true;
        options.tryScene = tryScene_;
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
    scriptTouched_.clear();
    scriptFaultsKnown_ = 0;
    LogicWatch::begin(); // the server of the match notes which nodes run: the canvas of a rune shows it
    watchRevision_ = projectRevision_;
    playedTemplates_ = playedBegin_ = project_.templates;
    playedSeen_ = projectRevision_;
    playedWaits_ = false;
    playedLeft_ = 0;
    Clock clock;
    game_ = std::make_unique<Game>(*window_, renderer_);
    if (!game_->begin(options)) {
        game_.reset();
        materials_ = {}; // (it may have uploaded those of its match before it gave up)
        landLook_ = {};
        groundOf_.clear();
        reloadMaterials(true);
        LogicWatch::end();
        Project::setInMemory(std::nullopt);
        setSceneInMemory(std::nullopt);
        say(tr("The game cannot be started in the editor"));
        return;
    }
    gameFrameReady_ = false;
    ui_->focus(-1);
    if (scene_ && workspace_ != Workspace::Scene) openTab(Workspace::Scene); // it plays where the scene is shown
    gameFullscreen_ = playMode_ == PlayMode::Fullscreen;
    if (gameFullscreen_) {
        window_->setDisplayMode(DisplayMode::Borderless);
        window_->setTitleBarArea(0, 0, 0); // (no strip that moves the window while the game has all of it)
    }
    logInfo("Editor: playing in the editor ({}), started in {:.0f} ms",
            !project                                  ? "scene alone"
            : !tryScene_.empty()                      ? "scene " + tryScene_ + " with the project"
            : project_.playStart == Start::Title      ? "title of the project"
            : project_.playStart == Start::Save       ? "save of the project"
                                                      : "match of the project",
            clock.tick() * 1000.0f);

}

void Editor::stopPlayInEditor() {
    if (!game_) return;
    Clock clock;
    window_->input().setOrigin(0, 0);
    game_->end();
    game_.reset();
    renderer_.setPixelSize(1);
    flatSpritesFresh_ = false; // (the game had its own images in the atlas)
    typeImagesKey_.clear();
    screenImagesKey_.clear(); // (the camera of the match may have had a pixel look: the editor's view is smooth)
    LogicWatch::end(); // (what was noted stays on the canvases until the graph is edited or the next match)
    Project::setInMemory(std::nullopt);
    setSceneInMemory(std::nullopt);
    gameFrameReady_ = false;
    window_->setMouseCaptured(false);
    if (gameFullscreen_) window_->setDisplayMode(DisplayMode::Windowed);
    gameFullscreen_ = false;
    // The renderer holds the world of the game now: the editor's scene, models and graphics levels again
    for (int g = 0; g < kGfxCount; ++g)
        if (gfxLevel((Gfx)g) != gfxBeforeGame_[g]) setGfxLevel((Gfx)g, gfxBeforeGame_[g]);
    // (the models of the engine stayed in their places: the game only uploads those of its project behind them)
    renderer_.uploadModels({}, (size_t)ModelId::Count);
    projectModelFiles_.clear();
    // (likewise the surfaces of its map and its materials: ours again, read anew - our images left the video memory;
    // before the models, which take the images of the materials their files name)
    renderer_.uploadSurfaces({});
    materials_ = {};
    landLook_ = {};     // (the renderer shows that of the match)
    groundOf_.clear();
    modelMaterialNames_.clear(); // (the models are loaded right below, not by reloadMaterials)
    reloadMaterials(true);
    reloadProjectModels(true);
    treeModelsUploaded_ = false;
    previewPlant_.reset();
    if (scene_ && world_) loadSceneWorld(false);
    logInfo("Editor: stopped playing, the scene is back in {:.0f} ms", clock.tick() * 1000.0f);
    say(tr("Back in the editor"));
}

// Values of templates in the running game – see Editor.h
void Editor::updatePlayedTemplates() {
    if (playedSeen_ != projectRevision_) {
        playedSeen_ = projectRevision_;
        playedWaits_ = true;
        if (ui_->typing()) playedAt_ = time_ + 0.4; // (not every letter of a text)
    }
    if (!playedWaits_ || time_ < playedAt_) return;
    playedWaits_ = false;
    playedAt_ = time_ + 0.1;
    Clock clock;
    const int before = playedLeft_;
    std::vector<TemplateChange> changes = templateChanges(playedTemplates_, project_.templates, playedLeft_);
    // (a value a setting of the world has set is what the player chose there: ours is only what a new world begins with.
    // A file the match has not loaded, neither)
    playedLeft_ += (int)std::erase_if(changes, [&](const TemplateChange& change) {
        const BaseTypeDef* type = project_.templates[(size_t)project_.templateIndex(change.name)].def();
        const bool file = type && std::ranges::any_of(type->properties, [&](const PropertyDef& def) {
            return def.key == change.property && (def.kind == PropertyKind::Image || def.kind == PropertyKind::Model);
        });
        return (file && !change.text.empty() && !game_->hasFile(change.text)) ||
               std::ranges::any_of(project_.settings, [&](const ProjectSetting& s) { return s.sets == change.name + "." + change.property; });
    });
    if (!changes.empty()) {
        applyTemplateChanges(playedTemplates_, changes);
        Project::setTemplatesInMemory(changes); // (another world of this game begins with them too)
        game_->changeTemplates(changes, Project::templateTableOf(playedTemplates_));
        logInfo("Editor: {} values of templates changed in the running game, in {:.1f} ms", changes.size(), clock.tick() * 1000.0f);
    }
    if (playedLeft_ > before) say(tr("This change comes with the next start of the game"), 4);
}

void Editor::playedCorner(int& x, int& y, int& w, int& h) const {
    const float S = s(), top = contentTop() + std::round(kHeaderH * S);
    x = (int)(std::round(size_[TemplatesList] * S) + std::round(size_[TemplatesValues] * S));
    y = (int)top;
    w = std::max(1, window_->clientWidth() - x);
    // (at the shape of a screen, but the rows of the look, or some of the table of the type, stay below it)
    h = std::max(1, (int)std::min((float)w * 9.0f / 16.0f, (contentBottom() - top) * 0.55f));
}

bool Editor::gameOwnsInput() const {
    // Detached rune windows and the live logic canvas still edit the project during play.
    return game_ && !drawingWindow_ && page_ == Page::Editor && !optionsOpen_ &&
           (gameFullscreen_ || (workspace_ != Workspace::Logic && window_->input().isMouseCaptured()));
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
    if (gameFullscreen_) { // the whole window, which lies over the whole screen
        y = 0;
        h = std::max(1, window_->clientHeight());
    } else if (workspace_ == Workspace::Scene && scene_ && !scenesOpen_) {
        x = (int)viewLeft();
        y = (int)viewTop();
        w = std::max(1, (int)(viewRight() - viewLeft()));
        h = std::max(1, (int)(viewBottom() - viewTop()));
    } else if (playsBesideTemplates()) {
        playedCorner(x, y, w, h);
    }
    // A rune tab shows its canvas with what the match does in it (updateLogicWatch): the game plays on behind it in the
    // section it had, without picture and without input – keys and mouse belong to the canvas
    if (workspace_ == Workspace::Logic && !gameFullscreen_) {
        if (gameView_[2] > 0) x = gameView_[0], y = gameView_[1], w = gameView_[2], h = gameView_[3];
        if (in.isMouseCaptured()) window_->setMouseCaptured(false);
        const float textScale = Overlay::textScale();
        Overlay::setTextScale(1.0f);
        const Input kept = in; // (swallowFrame cannot be taken back: the editor gets its input of this frame again)
        in.swallowFrame();
        const bool running = game_->frame({x, y, w, h, false}, gameFrame_);
        in = kept;
        Overlay::setTextScale(textScale);
        gameFrameReady_ = false;
        if (!running) stopPlayInEditor();
        return;
    }
    gameView_[0] = x, gameView_[1] = y, gameView_[2] = w, gameView_[3] = h;
    // The game reads the mouse from the corner of its section, draws its text in its own size and with shadows
    const float textScale = Overlay::textScale();
    Overlay::setTextScale(1.0f);
    // Beside a template keys and mouse are the game's where the mouse is over its picture (or while it has caught it);
    // otherwise somebody types or clicks in the values
    const bool over = in.mouseX() >= (float)x && in.mouseX() < (float)(x + w) && in.mouseY() >= (float)y && in.mouseY() < (float)(y + h);
    // (who comes to the tab, or leaves the picture of a game with a pointer, wants the values: the mouse is free again)
    const bool beside = playsBesideTemplates();
    if (in.isMouseCaptured() && beside && (!playedBeside_ || (in.isPointer() && !over))) window_->setMouseCaptured(false);
    playedBeside_ = beside;
    const bool clicked = over && in.wasMouseClicked();
    if (beside && clicked) ui_->focus(-1); // (no longer typing in a value)
    const bool theirs = beside && !in.isMouseCaptured() && (!over || (ui_->typing() && !clicked) || popupOpen_ || !dropId_.empty());
    const Input kept = in; // (swallowFrame cannot be taken back)
    if (theirs) in.swallowFrame();
    in.setOrigin((float)x, (float)y);
    const bool running = game_->frame({x, y, w, h}, gameFrame_);
    if (theirs && running) {
        if (in.isMouseCaptured()) window_->setMouseCaptured(false); // (a match that begins catches it)
        in = kept;
    }
    in.setOrigin(0, 0);
    Overlay::setTextScale(textScale);
    gameFrameReady_ = true;
    if (gameFrame_.overlay) overlay_->append(*gameFrame_.overlay, (float)x, (float)y);
    if (!running) { // left the match or "Quit" in its menu
        stopPlayInEditor();
        return;
    }
    // the keys and the mouse belong to the game
    if (gameOwnsInput()) in.swallowFrame();
}

// What the match played in the editor did in the rune shown (logic/LogicWatch.h). Only while the graph is the one the
// match was started with: after an edit the numbers of the nodes may mean other nodes
void Editor::updateLogicWatch() {
    watchShown_ = watchRevision_ == projectRevision_ && !runeOpen_.empty() && LogicWatch::read(runeOpen_, watch_);
}

bool Editor::watchLive() const { return game_ != nullptr && LogicWatch::active(); }
