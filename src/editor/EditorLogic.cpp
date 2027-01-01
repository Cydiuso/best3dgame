// Editor: edit a project – runes (visual logic: canvas with nodes you connect, one rune per tab) and templates (assets
// with properties, one per tab). Part of the class Editor (Editor.h); data model in logic/Project.h. The page of the
// project (map, play style, phases, which runes run) is EditorProjectPage.cpp.
//
// Canvas controls: click a node in the list on the left = insert. Drag at a node = move (all selected ones). Drag from
// one pin to another = connect (only the same color = the same type), right-click on a pin disconnects. Drag on empty
// space = a frame that selects the nodes it touches, Shift or Ctrl + click = one more or less (EditorLogicSelect.cpp);
// drag with the right mouse button = move the section, mouse wheel = scale. Del deletes the selected nodes, Ctrl+D
// duplicates them, Ctrl+C/X/V copy, cut and paste them (also into another rune), Ctrl+A selects all, Ctrl+S saves, F5
// plays. C puts a comment around the selected nodes (EditorLogicComments.cpp). After every change the graph is
// compiled anew; errors are shown at the bottom and at the node (red).
#include "editor/Editor.h"
#include "editor/ui/EditorHints.h"
#include "editor/ui/EditorLayout.h"
#include "editor/EditorLogicDetail.h"
#include "logic/LogicFormula.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <sstream>
#include <unordered_map>

#include "audio/SoundBank.h"
#include "core/Log.h"
#include "core/System.h"
#include "core/Text.h"
#include "models/ImportedModels.h"
#include "models/MonsterModel.h"
#include "models/PlayerModel.h"
#include "models/SproutModel.h"
#include "models/TreeModels.h"
#include "platform/Keys.h"
#include "ui/ItemIcons.h"

using namespace logic_ui;

namespace {
std::string utf8Of(const std::filesystem::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Load, save, play the project
// ---------------------------------------------------------------------------------------------------------------------
void Editor::loadProject(const std::string& nameOrPath, const std::string& example) {
    keepOpenRuneViews(runeViews_); // (the runes open now belong to the project before)
    forgetScripts();
    setOpenProject({}, {});
    const std::string name = projectFromArgument(nameOrPath); // (--project with a path: it stays in that folder)
    addedDir_ = name != nameOrPath || isAddedProject(name) ? projectDirFor(name) : std::filesystem::path();
    std::string note;
    project_ = Project::forName(name, note);
    if (!project_.problem.empty()) {
        std::error_code ec;
        if (std::filesystem::exists(projectDirFor(name) / "project.txt", ec)) {
            // Its files are there but unreadable: the editor shows an empty project – say so before anything is saved
            say(tr("This project cannot be loaded (see the log) - saving would replace its files"));
        } else {
            // A name without a project (--project NAME, script step "project NAME"): a new one, empty like every other -
            // or a copy of the example the step names
            note = std::format("Project \"{}\" is new - it begins empty", name);
            if (std::optional<Project> copy = Project::example(example)) {
                project_ = std::move(*copy);
                note = std::format("Project \"{}\" is new - it begins as a copy of the example \"{}\"", name, example);
            } else if (!example.empty()) {
                note += std::format(" (there is no example \"{}\")", example);
            }
        }
        project_.problem.clear();
    }
    logInfo("Editor: {}", note);
    if (std::vector<std::string> missing = project_.missingTemplates(); !missing.empty()) {
        std::string names;
        for (const std::string& gone : missing) names += (names.empty() ? "" : ", ") + gone;
        logInfo("Editor: templates of packages that are not there: {}", names);
        say(trf("This project uses templates of packages that are not there: {}", names), 10);
    }
    project_.name = savedName_ = name; // (its folder may be a copy that still names the original, or new)
    folderNamedBy_.clear();
    followProjectName();
    projectDirty_ = false;
    logicSelected_ = 0;
    variableSelected_ = -1;
    templateSelected_ = 0;
    assetFolder_.clear();
    cardChosen_.clear();
    dropEngineAssets(); // an older project listed the assets of the engine among its own
    ++documents_;        // another project: nothing to undo
    keepValidTabs(); // a rune or template of the same name in the new project stays open (compiles)
    reloadProjectModels(true);
    modelChoicesAt_ = -100; // another folder: reread the model files right away
    checkRecovery();        // unsaved work of a session that did not end properly?
}

std::vector<std::string> Editor::projectNames() const {
    std::vector<std::string> names;
    for (const ExampleProject& example : exampleProjects()) names.push_back(example.name);
    for (const std::string& name : listProjects())
        if (std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
    return names;
}

void Editor::adoptProjectFor(const std::string& sceneName) {
    if (projectDirty_ || project_.map == sceneName) return;
    for (const std::string& name : projectNames()) {
        std::string note;
        if (Project::forName(name, note).map != sceneName) continue;
        keepSession();
        loadProject(name);
        say(trf("Project {} loaded - this scene is its map", name), 6);
        return;
    }
}

void Editor::reloadProjectModels(bool force) {
    if (game_) return; // (the renderer has those of the match: stopPlayInEditor loads ours again)
    // (the materials first: a model takes the images of those its file names from them)
    loadingModels_ = true;
    force |= reloadMaterials(); // (true: one a loaded file names changed - the files are read again)
    loadingModels_ = false;
    // Those the templates name, then those the objects of the open scene name (as a match loads them)
    std::vector<std::string> files = Project::modelFilesOf(project_.templates);
    if (scene_ && !thumbnails())
        for (const std::string& file : scene_->modelFiles())
            if (isModelFileName(file) && std::find(files.begin(), files.end(), file) == files.end()) files.push_back(file);
    if (files.empty() && projectModelFiles_.empty()) {
        projectMeshes_.clear();
        sourceFiles_.clear();
        modelMaterialNames_.clear();
        return;
    }
    const bool reuse = !force && sourceFiles_ == files;
    if (!reuse) {
        sourceFiles_ = files;
        projectMeshes_ = loadProjectModels(projectDirFor(project_.name) / "models", files, &project_, &materials_);
        detailModelsChanged_ = true; // (those of details are part of one mesh: uploadDetails)
        previewDetail_ = {};
        modelMaterialNames_.clear();
        for (const ModelData& model : projectMeshes_)
            modelMaterialNames_.insert(modelMaterialNames_.end(), model.materialNames.begin(), model.materialNames.end());
    }
    auto specs = modelSpecs(files, scene_ && !thumbnails() ? &*scene_ : nullptr, projectMeshes_);
    if (reuse && specs == projectModelFiles_) return;
    // Keep source textures and any unchanged prefix of generated meshes on the GPU.
    size_t first = 0;
    if (reuse) {
        first = files.size();
        while (first < specs.size() && first < projectModelFiles_.size() && specs[first] == projectModelFiles_[first]) ++first;
        projectMeshes_.resize(first);
    }
    projectModelFiles_ = std::move(specs);
    appendGridModels(projectMeshes_, projectModelFiles_);
    renderer_.uploadModels(std::span(projectMeshes_).subspan(first), first);
    for (auto& mesh : projectMeshes_) mesh.parts.clear();
}

uint64_t Editor::materialFilesStamp() const {
    uint64_t stamp = 0;
    std::error_code ec;
    for (const MaterialDef& def : materialDefs_)
        for (const std::string& name : def.images()) {
            const auto written = std::filesystem::last_write_time(projectFilePath(project_, "images", name), ec);
            if (!ec) stamp = stamp * 1099511628211ull + (uint64_t)written.time_since_epoch().count();
        }
    return stamp;
}

bool Editor::reloadMaterials(bool force) {
    if (game_) return false; // (a game played here has uploaded those of its match: stopPlayInEditor loads ours again)
    if (materialsOf_ != project_.name) force = true;
    if (!force && time_ >= materialFilesAt_ && !materialDefs_.empty()) {
        materialFilesAt_ = time_ + 1.0;
        force = materialFilesStamp() != materialFiles_;
    }
    if (!force && materialsRevision_ == projectRevision_) return false;
    materialsRevision_ = projectRevision_;
    std::vector<MaterialDef> defs = Project::materialDefsOf(project_.templates);
    if (!force && defs == materialDefs_) return false;
    // (a model file shows a material by naming it: is one of those that were or are now there named by a file?)
    auto namedByModel = [&] {
        return std::ranges::any_of(materialDefs_, [&](const MaterialDef& def) {
            return std::ranges::find(modelMaterialNames_, def.name) != modelMaterialNames_.end();
        });
    };
    bool models = namedByModel();
    materialDefs_ = std::move(defs);
    models |= namedByModel();
    materialsOf_ = project_.name;
    materialFiles_ = materialFilesStamp();
    materialFilesAt_ = time_ + 1.0;
    if (force) reloadGround(true); // (an image file changed, or another project)
    if (materialDefs_.empty() && materials_.empty()) return false;
    // (a changed value - tile size, tint - reads no file: only an image that is put together anew is read)
    materials_ = loadMaterials(materialDefs_, [&](const std::string& name) { return projectImage(project_, name); },
                               &materials_, !force);
    renderer_.uploadMaterials(materials_.textures);
    materials_.dropPixels();
    // (the models hold the images and values as they were: read again - by reloadProjectModels if it asked)
    if (models && !loadingModels_) reloadProjectModels(true);
    return models;
}

void Editor::reloadGround(bool force) {
    if (game_ || !scene_) return; // (a game played here shows the ground of its match)
    const std::string landscape = project_.groundLandscape(&*scene_);
    if (const std::string of = project_.name + "/" + landscape; of != groundOf_) {
        groundOf_ = of;
        force = true;
    }
    if (!force && groundRevision_ == projectRevision_) return;
    groundRevision_ = projectRevision_;
    const GroundDef def = Project::groundDefOf(shownProject().templates, landscape);
    if (!force && def == landLook_.def) return;
    landLook_ = loadGround(def, [&](const std::string& name) { return projectImage(project_, name); }, &landLook_, !force);
    renderer_.setGround(landLook_.look);
    grass_.setGrowth({def.grassDensity, def.flowers});
    if (world_ && scene_->terrainMode == Scene::TerrainMode::Custom && sceneSettings_.grass != def.grass) {
        sceneSettings_.grass = def.grass; // (a landscape from a seed is made anew instead: followLandscape)
        setGrassBare();
    }
}

const ModelData* Editor::placedMesh(const SceneEntity& e) const {
    for (size_t i = 0; i < projectModelFiles_.size(); ++i)
        if (projectModelFiles_[i].matches(e.model, e.grid.cells) && renderer_.hasModel((ModelId)i))
            return &projectMeshes_[i];
    return nullptr;
}

const GridLayout* Editor::gridLayout(const SceneEntity& e) const {
    const int id = projectModelIndex(e.model);
    if (id < 0) return nullptr;
    const auto& layout = projectMeshes_[(size_t)id].grid;
    return layout.ranges.empty() ? nullptr : &layout;
}

bool Editor::resizeGridModel(SceneEntity& e, CellCounts cells) {
    const auto* grid = gridLayout(e);
    if (!grid) return false;
    for (size_t axis = 0; axis < 3; ++axis)
        cells[axis] = std::clamp(cells[axis], grid->minimum[axis], grid->maximum[axis]);
    if (cells == e.grid.cells) return false;
    const auto previous = e.grid;
    e.grid = {cells, grid->original.pitch};
    reloadProjectModels();
    if (!placedMesh(e)) {
        e.grid = previous;
        reloadProjectModels();
        say(tr("Cannot create this model size. The scene may have too many different models."));
        return false;
    }
    return true;
}

int Editor::projectModelIndex(const std::string& file) const {
    for (size_t i = 0; i < projectModelFiles_.size(); ++i)
        if (projectModelFiles_[i].file == file && renderer_.hasModel((ModelId)i))
            return (int)i;
    return -1;
}

void Editor::compileProject() {
    compiledRevision_ = projectRevision_;
    refreshPlants();
    // The rune shown: its errors at the canvas
    logicProgram_ = {};
    logicErrors_.clear();
    if (const Rune* rune = project_.findRune(runeOpen_)) logicProgram_ = project_.compileRune(*rune, logicErrors_);
    // Every rune of a match (the project's, then the one of the map if the open scene is it): whether it can be played
    matchRuneErrors_.clear();
    runeErrors_.clear();
    matchError_ = {};
    const auto note = [&](const std::string& path, const std::vector<LogicError>& errors) {
        for (const LogicError& e : errors) ++runeErrors_[e.script.empty() ? path : e.script];
    };
    for (const std::string& path : project_.matchRunes(sceneIsMap() ? scene_->rune : std::string())) {
        std::vector<LogicError> errors;
        if (const Rune* rune = project_.findRune(path)) project_.compileRune(*rune, errors);
        matchRuneErrors_.emplace_back(path, project_.findRune(path) ? (int)errors.size() : -1);
        note(path, errors);
        if (!errors.empty() && matchError_.path.empty()) {
            const LogicError& e = errors.front();
            matchError_ = {e.script.empty() ? path : e.script, trText(e.text), e.script.empty() ? e.line : e.scriptLine};
        }
    }
    // (the screen only where the list of the scripts shows what is wrong)
    const Rune* open = project_.findRune(runeOpen_);
    if (const Rune* screen = project_.findRune(project_.screenRune); screen && open && open->isScript()) {
        std::vector<LogicError> errors;
        if (screen->path == runeOpen_) errors = logicErrors_;
        else project_.compileRune(*screen, errors);
        note(screen->path, errors);
    }
    if (open && !runeErrors_.contains(runeOpen_)) note(runeOpen_, logicErrors_); // (nothing of the project runs it)
}

bool Editor::projectPlayable() const {
    if (project_.mode.phases.empty()) return false;
    return std::ranges::all_of(matchRuneErrors_, [](const auto& rune) { return rune.second == 0; });
}

void Editor::projectChanged() {
    project_.refreshParts(); // (the pins of "Run a rune" follow the variables of the rune that is run)
    projectDirty_ = true;
    ++projectRevision_; // (the other windows that show a rune compile when they are drawn next)
    compileProject();
}

void Editor::saveProject() {
    flushScript();
    commitEventValues();
    followProjectName();
    if (nameTaken()) return;
    std::string error;
    if (project_.save(projectDirFor(project_.name), error) && project_.savePackages(error)) {
        projectDirty_ = false;
        if (savedName_ != project_.name) sessions_.erase(savedName_); // (it has another name now)
        savedName_ = project_.name;
        recoveryAfterSave();
        status_ = trf("Project saved: {}", utf8Of(projectDirFor(project_.name)));
    } else {
        status_ = tr("Saving failed: ") + error;
    }
    statusUntil_ = time_ + 4;
    logInfo("Editor: {}", status_);
}

void Editor::playProject() {
    flushScript();
    commitEventValues();
    // Save, then start the game with a test world of this project (single player with a server inside the game – the
    // logic runs there). The test world persists; "neustart" or a new world starts the match over.
    // Save what changed. An unchanged built-in example is not saved: a copy in the user's folder would hide every later
    // version of the example (the game loads the built-in one by its name)
    // In the editor the game takes project and scene as they are, without saving (Project::setInMemory)
    const bool inEditor = playsInEditor();
    if (projectDirty_ && !inEditor) {
        saveProject();
        if (projectDirty_) return;
    }
    // The map of the project is the scene currently being edited: take its state along
    const bool mapOpen = scene_ && !project_.map.empty() && scene_->name == project_.map;
    if (mapOpen && changed_ && !inEditor) {
        saveScene();
        if (changed_) return;
    }
    // in the user's folder or as a built-in example (listScenes names both)
    if (const std::vector<std::string> scenes = listScenes(project_.name, project_.map);
        !project_.map.empty() && !(inEditor && mapOpen) && std::find(scenes.begin(), scenes.end(), project_.map) == scenes.end()) {
        status_ = trf("The map \"{}\" does not exist - save it in the tab Scene or choose another one on the page Project",
                              project_.map);
        statusUntil_ = time_ + 6;
        logInfo("Editor: {}", status_);
        return;
    }
    compileProject();
    if (!projectPlayable()) {
        if (!matchError_.path.empty()) { // to the place that keeps it from starting
            const std::string name = std::format("\"{}\"", matchError_.path); // (a mistake in a script names it already)
            say(trf("The match cannot start: {}", matchError_.text.find(name) != std::string::npos ? matchError_.text : name + ": " + matchError_.text), 8);
            if (matchError_.line > 0) goToScript({matchError_.path, matchError_.line - 1, 0, -1});
            else openRune(matchError_.path);
            return;
        }
        status_ = tr("A rune of the match has errors or there is no phase - see the page Project");
        statusUntil_ = time_ + 5;
        openTab(Workspace::Project);
        return;
    }
    stopPlaying();
    if (playsInEditor()) {
        startPlayInEditor(true);
        return;
    }
#ifdef _WIN32
    const std::filesystem::path program = executableDir() / "best3dgame.exe";
    const std::filesystem::path server = executableDir() / "best3dgame_server.exe";
#else
    const std::filesystem::path program = executableDir() / "best3dgame";
    const std::filesystem::path server = executableDir() / "best3dgame_server";
#endif
    std::string error;
    const std::filesystem::path logs = userDataDir() / "editor";
    const std::filesystem::path world = programDataDir() / "editor-testworlds" / projectFolderName(project_.name);
    std::error_code ec;
    std::filesystem::remove_all(world, ec); // every trial starts with a new match
    if (playMode_ == PlayMode::TwoPlayers) {
        // A server on this machine (as best3dgame_server would run it) and two players connecting to it, each a window
        // of its own – what the others see, the prediction, the content loaded from the server
        const std::string port = std::to_string(kPlayServerPort), address = "127.0.0.1:" + port;
        std::vector<std::string> served{"--world", utf8Of(world), "--port", port, "--mode", "1", "--project", project_.name, "--exit-when-empty"};
        if (!tryScene_.empty()) served.insert(served.end(), {"--try-scene", tryScene_});
        bool started = startProcess(server, served, logs / "play-server.log", playServer_, error);
        auto player = [&](const std::string& name) {
            std::vector<std::string> args{"--connect", address, "--name", name};
            for (std::string& a : playArguments()) args.push_back(std::move(a));
            return args;
        };
        started = started && startProcess(program, player(tr("Player 1")), logs / "play.log", playProcess_, error);
        started = started && startProcess(program, player(tr("Player 2")), logs / "play-2.log", playSecond_, error);
        if (started) status_ = trf("Server and two players are starting with the project {}", project_.name);
        else {
            stopPlaying();
            status_ = tr("The game cannot be started: ") + error;
        }
    } else {
        std::vector<std::string> args{"--world", utf8Of(world), "--match", "--project", project_.name};
        // As a player starts it (the project's "play" line): its title or a save of it, not the test world
        if (!tryScene_.empty()) args.insert(args.end(), {"--try-scene", tryScene_});
        else if (project_.playStart == Project::PlayStart::Title)
            args = {"--project", project_.name, "--title-page", std::to_string(project_.playPage)};
        else if (project_.playStart == Project::PlayStart::Save)
            args = {"--project", project_.name, "--continue", project_.playSave};
        for (std::string& a : playArguments()) args.push_back(std::move(a));
        if (startProcess(program, args, logs / "play.log", playProcess_, error))
            status_ = tr("The game is starting with the project ") + project_.name;
        else status_ = tr("The game cannot be started: ") + error;
    }
    statusUntil_ = time_ + 4;
    logInfo("Editor: {}", status_);
}

void Editor::renameReferences(PinType type, const std::string& before, const std::string& after) {
    // In the game mode and in every rune (they share phases, templates and items)
    std::vector<LogicGraph*> graphs;
    for (Rune& rune : project_.runes) graphs.push_back(&rune.graph);
    for (LogicGraph* graph : graphs)
        for (LogicNode& node : graph->nodes) {
            const std::vector<PinDef> pins = graph->inputs(node);
            for (size_t i = 0; i < pins.size() && i < node.values.size(); ++i)
                if (pins[i].type == type && node.values[i].text == before) node.values[i].text = after;
        }
    // Other templates name it too (properties of the kind template)
    if (type == PinType::Template)
        for (AssetTemplate& t : project_.templates)
            if (t.type)
                for (const PropertyDef& def : t.type->properties)
                    if (def.kind == PropertyKind::Template && !before.empty() && t.text(def.key) == before) t.setText(def.key, after);
    // Placed enemies of the open scene name their template
    if (type == PinType::Template && scene_)
        for (SceneEntity& e : scene_->entities)
            if (!before.empty() && e.templateName == before) {
                if (e.name == shownName(before)) e.name = shownName(after);
                e.templateName = after;
                changed_ = true;
            }
}

void Editor::logProjectSummary() const {
    if (!project_.map.empty()) logInfo("Project \"{}\": map \"{}\"", project_.name, project_.map);
    {
        const PlayStyles styles = project_.playStyles(scene_ ? scene_->character : std::string(), scene_ ? scene_->camera : std::string());
        const CharacterStyle& c = styles.character(0);
        logInfo("Project \"{}\": character \"{}\" ({}{}), camera \"{}\" ({}{}){}", project_.name, project_.characterRune,
                movementKey(c.movement),
                c.movement == Movement::Side ? std::format(", run speed {} m/s, jump height {} m in {} s", c.side.runSpeed,
                                                           c.side.jumpHeight, c.side.jumpSeconds)
                                             : std::format(", speed x{}, jump x{}", c.speed, c.jump),
                project_.cameraRune, cameraViewKey(styles.camera(0).view),
                styles.camera(0).view == CameraView::FirstPerson ? std::string() : std::format(", {} m", styles.camera(0).distance),
                scene_ && (!scene_->character.empty() || !scene_->camera.empty())
                    ? std::format(" - the scene: character \"{}\", camera \"{}\"", scene_->character, scene_->camera)
                    : std::string());
    }
    std::string projectRunes;
    for (const std::string& path : project_.projectRunes) projectRunes += std::format("{}\"{}\"", projectRunes.empty() ? "" : ", ", path);
    logInfo("Project \"{}\": game mode \"{}\" with {} phases, runes of every match: {}{}",
            project_.name, project_.mode.name, project_.mode.phases.size(),
            projectRunes.empty() ? std::string("none") : projectRunes, projectPlayable() ? "" : " - NOT playable");
    for (const ProjectSetting& setting : project_.settings)
        logInfo("  Setting \"{}\": {} (standard {}){}", setting.name, setting.optionsText(), numberText(setting.standardValue()),
                setting.sets.empty() ? std::string() : std::format(" sets \"{}\"", setting.sets));
    logInfo("  Landscape: {}", project_.landscape.empty() ? std::string("none") : std::format("\"{}\"", project_.landscape));
    logInfo("  Player area: {}", project_.findSetting(project_.areaSetting) ? std::format("the setting \"{}\"", project_.areaSetting)
                                 : project_.areaMeters > 0 ? std::format("{} m", project_.areaMeters) : std::string("no border"));
    std::string tabs;
    for (size_t i = 0; i < tabs_.size(); ++i)
        tabs += std::format("{}{}{}", tabs.empty() ? "" : ", ", i == activeTab_ ? "*" : "", tabLabel(tabs_[i]));
    logInfo("Editor tabs: {}", tabs);
    if (workspace_ == Workspace::Translations) { // (as last drawn)
        const std::string& code = languages()[(size_t)translationLanguage_].code;
        logInfo("Translations \"{}\": {} texts, {} missing, {} shown, row {} has the keyboard, scrolled {:.0f}", code, translationTexts_.size(),
                untranslated(code, translationTexts_), translationShown_.size(), translationRow_, translationScroll_ / s());
    }
    for (const auto& window : tabWindows_) logInfo("Tab window: {}", window->rune);
    if (const Rune* shown = project_.findRune(runeOpen_)) {
        if (!logicGraph().comments.empty()) logInfo("Rune \"{}\" shown: {} comments", runeOpen_, logicGraph().comments.size());
        logInfo("Rune \"{}\" shown: {} variables, {} nodes, {} links -> {} words of bytecode, {} rules, {} errors",
                shown->path, shown->graph.variables.size(), shown->graph.nodes.size(), shown->graph.links.size(),
                logicProgram_.code.size(), logicProgram_.entries.size(), logicErrors_.size());
        for (const LogicError& e : logicErrors_) logInfo("  Error (node {}): {}", e.node, plainText(e.text));
    }
    // Runes: folders and graphs; which one the workspace shows and which one the open scene uses
    logInfo("Project \"{}\": {} runes in {} folders{}", project_.name, project_.runes.size(), project_.runeFolders.size(),
            scene_ && !scene_->rune.empty() ? std::format(", rune of the scene: \"{}\"", scene_->rune) : std::string());
    for (const std::string& folder : project_.runeFolders) logInfo("  Folder \"{}\"", folder);
    for (const Rune& rune : project_.runes) {
        std::vector<LogicError> errors;
        const LogicProgram program = project_.compileRune(rune, errors);
        logInfo("  Rune \"{}\": {} nodes, {} variables -> {} rules, {} errors", rune.path, rune.graph.nodes.size(),
                rune.graph.variables.size(), program.entries.size(), errors.size());
    }
    for (const AssetTemplate& t : project_.templates) {
        std::string line;
        const BaseTypeDef* type = t.def();
        for (const TemplateProperty& p : t.properties) {
            std::string value = numberText(p.value);
            if (type)
                for (const PropertyDef& d : type->properties) {
                    if (p.name != d.key) continue;
                    if (d.kind == PropertyKind::Color) value = colorText(p.value);
                    else if (propertyHasText(d.kind)) value = p.text.empty() ? "-" : p.text;
                    else if (d.kind == PropertyKind::Choice && (size_t)p.value < d.options.size())
                        value = d.options[(size_t)p.value].key;
                }
            line += std::format("{}{} {}", line.empty() ? "" : ", ", p.name, value);
        }
        logInfo("  Template \"{}\" ({}): {}", t.name, t.base, line);
    }
}

// Steps of the test script (--script) for the project; true if the step belonged here
bool Editor::runProjectScript(const std::string& step) {
    const std::vector<std::string> w = splitLine(step);
    if (w.empty()) return false;
    // runes (EditorRunes.cpp), tabs (EditorTabs.cpp), asset browser (EditorAssets.cpp)
    if (runScreenScript(w) || runRuneScript(w) || runTabScript(w) || runAssetScript(w) || runRecoveryScript(w) || runPrefabScript(w) || runTypeScript(w) || runMediaScript(w) || runSearchScript(w)) return true;
    LogicGraph& graph = logicGraph();
    auto number = [&](size_t i) {
        double value = 0;
        if (i < w.size()) parseNumberText(w[i], value);
        return value;
    };
    if (w[0] == "project" && w.size() > 1) { // project NAME [EXAMPLE] (load it; a new one begins empty or as a copy)
        loadProject(w[1], w.size() > 2 ? w[2] : std::string());
    } else if (w[0] == "project-name" && w.size() > 1) { // project-name NAME (as typed on the page Project)
        project_.name = w[1];
        projectDirty_ = true;
    } else if (w[0] == "save-project") {
        saveProject();
    } else if (w[0] == "translate" && w.size() > 3) { // translate CODE "ENGLISH" "TEXT" (as in the tab "Translations")
        setTranslation(w[1], w[2], w[3]);
    } else if (w[0] == "project-text" && w.size() > 2) { // project-text "ENGLISH" "OWN" | - (a text of the game in its own words)
        std::erase_if(project_.texts, [&](const ProjectText& t) { return t.english == w[1]; });
        if (w[2] != "-") project_.texts.push_back({.english = w[1], .text = w[2]});
        projectChanged();
    } else if (w[0] == "translations") { // translations [CODE [all|missing ["SEARCH"]]]: opens the tab, filtered like this
        openTab(Workspace::Translations);
        const std::vector<Language>& all = languages();
        if (const auto at = w.size() > 1 ? std::ranges::find(all, w[1], &Language::code) : all.end(); at != all.end())
            translationLanguage_ = (int)(at - all.begin());
        translationMissing_ = w.size() > 2 && w[2] == "missing";
        translationSearch_ = w.size() > 3 ? w[3] : std::string();
        translationScroll_ = 0;
    } else if (w[0] == "map" && w.size() > 1) { // map SCENE: map of the project ("-" = none)
        project_.map = w[1] == "-" ? std::string() : w[1];
        projectDirty_ = true;
    } else if (w[0] == "landscape" && w.size() > 1) { // landscape TEMPLATE | none: the landscape of the project
        project_.landscape = w[1] == "none" ? std::string() : w[1];
        projectChanged();
    } else if (w[0] == "setting" && w.size() > 2) { // setting NAME "TEXT = NUMBER, ..." [STANDARD ["TEMPLATE.field"]]: create or change
        auto it = std::ranges::find_if(project_.settings, [&](const ProjectSetting& s) { return s.name == w[1]; });
        if (it == project_.settings.end() && isSettingName(w[1]) && project_.settings.size() < kMaxProjectSettings) {
            project_.settings.push_back({.name = w[1]});
            it = project_.settings.end() - 1;
        }
        std::string problem;
        if (it == project_.settings.end()) {
            logInfo("Editor script: setting \"{}\": no valid name, or the project has {} already", w[1], kMaxProjectSettings);
        } else if (!it->setOptions(w[2], problem)) {
            logInfo("Editor script: setting \"{}\": {}", w[1], problem);
            if (it->options.empty()) project_.settings.erase(it); // (it was new)
        } else if (w.size() > 3) {
            it->standard = std::max(0, it->optionOf(number(3)));
            if (w.size() > 4) it->sets = w[4] == "-" ? std::string() : w[4];
        }
        projectChanged();
    } else if (w[0] == "rename-setting" && w.size() > 2) { // rename-setting NAME NEW_NAME (as typing into its field)
        const auto it = std::ranges::find_if(project_.settings, [&](const ProjectSetting& s) { return s.name == w[1]; });
        if (it != project_.settings.end() && isSettingName(w[2]) && !project_.findSetting(w[2])) {
            renameReferences(PinType::Setting, it->name, w[2]);
            if (project_.areaSetting == it->name) project_.areaSetting = w[2];
            it->name = w[2];
        }
        projectChanged();
    } else if (w[0] == "area" && w.size() > 1) { // area METRES | SETTING: the player area of the project
        if (project_.findSetting(w[1])) {
            project_.areaSetting = w[1];
        } else {
            project_.areaSetting.clear();
            project_.areaMeters = number(1) < 1 ? 0 : std::clamp((int)number(1), WorldSettings::kMinArea, WorldSettings::kMaxArea);
        }
        projectChanged();
    } else if (w[0] == "content" && w.size() > 1) { // content send|installed: who brings map and files to a player
        project_.sendContent = w[1] != "installed";
        projectChanged();
    } else if (w[0] == "online" && !w.empty()) { // online [PLUGIN NUMBER]: the service for playing with friends
        project_.onlinePlugin = w.size() > 1 ? w[1] : std::string();
        project_.onlineApp = w.size() > 2 ? w[2] : std::string();
        projectChanged();
    } else if (runExportScript(w)) {
        // game, export-page, export, export-wait (EditorExport.cpp)
    } else if (w[0] == "play-start" && w.size() > 1) { // play-start map | title [PAGE] | save NAME: how "Play" starts
        using Start = Project::PlayStart;
        project_.playStart = w[1] == "title" ? Start::Title : w[1] == "save" ? Start::Save : Start::Map;
        project_.playPage = project_.playStart == Start::Title && w.size() > 2 ? std::clamp((int)number(2), 0, 99) : 0;
        project_.playSave = project_.playStart == Start::Save && w.size() > 2 ? w[2] : std::string();
        projectChanged();
    } else if (w[0] == "project-scroll" && w.size() > 1) { // project-scroll UNITS: the page Project, this far down
        projectPageScroll_ = (float)number(1) * s();
    } else if (w[0] == "delete-setting" && w.size() > 1) {
        std::erase_if(project_.settings, [&](const ProjectSetting& s) { return s.name == w[1]; });
        projectChanged();
    } else if (w[0] == "node" && w.size() >= 4) { // node KIND X Y [VARIABLE]
        logicSelected_ = graph.add(w[1], (float)number(2), (float)number(3), w.size() > 4 ? w[4] : std::string());
        if (!logicSelected_) logInfo("Editor script: unknown node kind {}", w[1]);
        projectChanged();
    } else if ((w[0] == "formula" || w[0] == "event-values") && w.size() >= 3) {
        // formula NODE TEXT: new text of a node "Formula" (as typed); event-values NODE TEXT: of a custom event
        if (LogicNode* node = graph.find((uint32_t)number(1));
            node && node->type == (w[0] == "formula" ? "math.formula" : "event.custom")) {
            graph.setPinText(*node, w[2]);
            projectChanged();
        }
    } else if (w[0] == "value" || w[0] == "flow" || w[0] == "data") { // as in a .rune file
        std::string error;
        if (!graph.parseLine(w, error)) logInfo("Editor script: {}", error);
        projectChanged();
    } else if (runSuggestScript(w)) {
        // suggest NODE PIN X Y / suggest-pick TEXT (EditorLogicSuggest.cpp)
    } else if (runNodeSelectScript(w)) {
        // select-nodes, copy-nodes, paste-nodes ... (EditorLogicSelect.cpp)
    } else if (runCommentScript(w)) {
        // comment, comment-around, select-comment ... (EditorLogicComments.cpp)
    } else if (w[0] == "delete-node") {
        graph.remove((uint32_t)number(1));
        projectChanged();
    } else if (w[0] == "select-node") {
        logicSelected_ = (uint32_t)number(1);
        variableSelected_ = -1;
    } else if (w[0] == "select-variable" && w.size() >= 2) { // select-variable NAME: its values in the inspector
        logicSelected_ = 0;
        variableSelected_ = -1;
        for (size_t i = 0; i < graph.variables.size(); ++i)
            if (graph.variables[i].name == w[1]) variableSelected_ = (int)i;
    } else if (w[0] == "volume-list" && w.size() >= 2) { // volume-list NODE: open the list of volumes at its pin
        logicSelected_ = (uint32_t)number(1);
        variableSelected_ = -1;
        if (const LogicNode* n = graph.find(logicSelected_))
            for (size_t i = 0; const PinDef& pin : graph.inputs(*n)) {
                if (std::string_view(pin.key) == "volume") openDropList(volumeListId(logicSelected_, (int)i));
                ++i;
            }
    } else if (w[0] == "volume-pick" && w.size() >= 2) { // volume-pick NODE: "Pick in the scene" for its pin
        if (const LogicNode* n = graph.find((uint32_t)number(1)))
            for (size_t i = 0; const PinDef& pin : graph.inputs(*n)) {
                if (std::string_view(pin.key) == "volume") beginVolumePick(n->id, (int)i);
                ++i;
            }
    } else if (w[0] == "volume-pick-name" && w.size() >= 2) { // as a click on this volume while picking
        endVolumePick(w[1], true);
    } else if (runDropScript(w)) {
        // drop-search, drop-pick, drop-close (EditorPopup.cpp)
    } else if (w[0] == "view" && w.size() >= 4) { // view X Y LEVEL (top left corner, scale 0..12, 10 = 100 %)
        logicX_ = (float)number(1);
        logicY_ = (float)number(2);
        logicZoom_ = std::clamp((int)number(3), 0, (int)std::size(kZooms) - 1);
    } else if (w[0] == "template" && w.size() > 1) { // template NAME [BASE_TYPE]: new template (or select it)
        templateSelected_ = project_.templateIndex(w[1]);
        if (templateSelected_ < 0) {
            const TemplateType type = w.size() > 2 ? project_.findType(w[2]) : nullptr;
            project_.templates.push_back({.name = w[1], .base = type || (w.size() > 2 && findBaseType(w[2])) ? w[2] : "enemy", .type = type});
            project_.templates.back().fillDefaults();
            templateSelected_ = (int)project_.templates.size() - 1;
            projectChanged();
        }
        if (workspace_ == Workspace::Templates) openTab(Workspace::Templates, w[1]); // the tab shows it
    } else if (w[0] == "property" && w.size() >= 4) { // property TEMPLATE KEY VALUE
        const int index = project_.templateIndex(w[1]);
        if (index < 0) logInfo("Editor script: template {} missing", w[1]);
        else {
            // By the kind of the property: a text (model, behavior, cost, station; "-" = empty), a choice by the key
            // of its option, otherwise a number (a color as #RRGGBB, a flag as 0 or 1)
            AssetTemplate& t = project_.templates[(size_t)index];
            const std::string key(t.keyOf(w[2]));
            const PropertyDef* def = nullptr;
            if (const BaseTypeDef* type = t.def())
                for (const PropertyDef& d : type->properties)
                    if (key == d.key) def = &d;
            double value = number(3);
            if (def && def->kind == PropertyKind::Choice)
                for (size_t option = 0; option < def->options.size(); ++option)
                    if (w[3] == def->options[option].key) value = (double)option;
            if (def && propertyHasText(def->kind)) t.setText(key, w[3] == "-" ? std::string() : w[3]);
            else t.set(key, def ? std::clamp(value, def->min, def->max) : value);
            if (w.size() > 4 && w[4] == "preset" && key == "look") // (the values that fit this look, as the button)
                applyStructurePreset(t);
        }
        projectChanged();
        reloadProjectModels();
    } else {
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Canvas of the logic
// ---------------------------------------------------------------------------------------------------------------------
void Editor::drawLogicWorkspace() {
    if (const Rune* rune = project_.findRune(runeOpen_); rune && rune->isScript()) {
        drawScriptWorkspace();
        return;
    }
    // A character: its values as a form (EditorStyleRunes.cpp) or, on request, its graph; cameras and HUDs have the
    // canvas with their own nodes
    if (const Rune* rune = project_.findRune(runeOpen_); rune && rune->kind == RuneKind::Character && !styleGraph_) {
        drawStyleWorkspace();
        return;
    }
    const float S = s(), W = (float)window_->clientWidth();
    const float top = contentTop(), bottom = contentBottom(), unitsW = W / S, unitsH = (bottom - top) / S;
    const bool problems = !logicErrors_.empty(); // the list of the errors only takes room while there are any
    auto layout = [&](float& x0, float& x1, float& y1) {
        x0 = std::round(size_[LogicLeft] * S);
        x1 = W - std::round(size_[LogicRight] * S);
        y1 = problems ? bottom - std::round(size_[LogicProblems] * S) : bottom;
    };
    float x0, x1, y1;
    layout(x0, x1, y1);
    divider(LogicLeft, true, x0, top, bottom, 1, kMinSideW, unitsW - kMinCanvas - size_[LogicRight]);
    divider(LogicRight, true, x1, top, bottom, -1, kMinSideW + 60, unitsW - kMinCanvas - size_[LogicLeft]);
    if (problems) divider(LogicProblems, false, y1, x0, x1, -1, 60, unitsH - 160);
    divider(LogicVariables, false, bottom - std::round(size_[LogicVariables] * S), 0, x0, -1, 70, unitsH - 200);
    layout(x0, x1, y1);
    logicView_[0] = x0, logicView_[1] = top, logicView_[2] = x1, logicView_[3] = y1;

    Input& in = window_->input();
    updateNodeSuggestions(); // an open list of suggestions takes the input of this frame
    updateLogicWatch(); // what a match played in the editor did in this rune
    if (logicAlsoFor_ != logicSelected_) { // a single node was selected elsewhere: the others are no longer selected
        logicAlso_.clear();
        logicAlsoFor_ = logicSelected_;
    }
    // (a comment is selected instead of nodes, never with them; one that is gone – undone, deleted – is not selected)
    if (commentSelected_ && (logicSelected_ || !logicGraph().findComment(commentSelected_))) commentSelected_ = 0;
    if (!ui_->typing() && logicDrag_ == LogicDrag::None) {
        const bool ctrl = in.isKeyHeld(VK_CONTROL), any = logicSelected_ || commentSelected_;
        if (in.wasKeyPressed(VK_DELETE) && logicSelected_) deleteSelectedNodes();
        else if (in.wasKeyPressed(VK_DELETE) && commentSelected_) deleteComment(commentSelected_);
        if (ctrl && in.wasKeyPressed('D') && any) duplicateNodes();
        if (ctrl && in.wasKeyPressed('C') && any) copyNodes();
        if (ctrl && in.wasKeyPressed('X') && any) cutNodes();
        if (ctrl && in.wasKeyPressed('V')) pasteNodes();
        if (!ctrl && in.wasKeyPressed('C') && !runeOpen_.empty()) addComment();
        if (ctrl && in.wasKeyPressed('A')) {
            std::vector<uint32_t> all;
            for (const LogicNode& node : logicGraph().nodes) all.push_back(node.id);
            selectNodes(all);
        }
    }
    drawLogicCanvas(x0, top, x1, y1);
    drawLogicPalette(0, top, x0, bottom - top);
    drawLogicInspector(x1, top, W - x1, bottom - top);
    if (problems) drawLogicStatus(x0, y1, x1 - x0, bottom - y1);
    drawNodeSuggestions();

    hint_ = suggestOpen_ ? tr("Type to search  ·  arrow keys and Enter or a click choose  ·  Esc: no node")
            : logicDrag_ == LogicDrag::Frame
                ? tr("Release: select the nodes the frame touches  ·  Shift: in addition")
                : tr(kHintLogicCanvas);
    if (game_ && !drawingWindow_ && !suggestOpen_) // (in the main window the game is hidden behind this tab)
        hint_ = tr("The match runs on behind this tab: nodes light up when they run, the number counts how often  ·  tab "
                   "Scene: back into the game");
    if (problems) {
        figures_ = trn("{} error in the logic - the project does not run like this", "{} errors in the logic - the project does not run like this",
                       (long long)logicErrors_.size());
        figuresColor_ = th().error;
    } else if (watchLive() && watchRevision_ == projectRevision_) {
        figures_ = watchShown_ ? trn("Watching the match: this rune ran for {} event", "Watching the match: this rune ran for {} events",
                                     (long long)watch_.events)
                               : tr("Watching the match: this rune has not run yet");
        figuresColor_ = th().ok;
    } else {
        figures_ = trf("Logic in order: {} nodes, {} words of bytecode, {} rules", logicGraph().nodes.size(),
                       logicProgram_.code.size(), logicProgram_.entries.size());
        figuresColor_ = th().ok;
    }
}

void Editor::drawLogicCanvas(float x0, float y0, float x1, float y1) {
    LogicGraph& graph = logicGraph();
    Input& in = window_->input();
    const float S = s(), mx = in.mouseX(), my = in.mouseY();
    const bool over = !dividerBusy() && mx >= x0 && mx < x1 && my >= y0 && my < y1;
    // Scale around the mouse – first, so the whole frame is drawn with one scale and one section (changed later in
    // the frame, nodes stood at the new section with the old scale for a frame: flicker). Two levels (~20 %) per notch;
    // a smooth wheel or a touchpad reports fractions of a notch, which add up
    if (!over || logicDrag_ != LogicDrag::None) logicWheel_ = 0;
    else logicWheel_ += in.wheel() * kZoomLevelsPerNotch;
    if (const int steps = std::clamp((int)logicWheel_, -4, 4); steps != 0) {
        logicWheel_ -= (float)steps;
        const float before = kZooms[logicZoom_] * S;
        const float gx = logicX_ + (mx - x0) / before, gy = logicY_ + (my - y0) / before;
        logicZoom_ = std::clamp(logicZoom_ + steps, 0, (int)std::size(kZooms) - 1);
        const float after = kZooms[logicZoom_] * S;
        logicX_ = gx - (mx - x0) / after;
        logicY_ = gy - (my - y0) / after;
    }
    const float z = kZooms[logicZoom_] * S;

    // Background with a grid (a line every 100 units)
    overlay_->rect(x0, y0, x1 - x0, y1 - y0, th().canvas);
    const float cell = 100 * z;
    for (float gx = x0 - std::fmod(logicX_ * z, cell); gx < x1; gx += cell)
        if (gx >= x0) overlay_->rect(gx, y0, 1, y1 - y0, th().gridLine);
    for (float gy = y0 - std::fmod(logicY_ * z, cell); gy < y1; gy += cell)
        if (gy >= y0) overlay_->rect(x0, gy, x1 - x0, 1, th().gridLine);

    auto toScreenX = [&](float x) { return x0 + (x - logicX_) * z; };
    auto toScreenY = [&](float y) { return y0 + (y - logicY_) * z; };

    // Layouts only of the nodes this frame needs (near the view, at a visible link, under the mouse), each made once
    // and found by its number in a table: a rune of thousands of nodes stays smooth (laying out all of them and
    // searching them for every link took a third of a second per frame at 15000 nodes)
    const ConnectedInputs connected(graph);
    std::unordered_map<uint32_t, size_t> nodeIndex;
    nodeIndex.reserve(graph.nodes.size());
    for (size_t i = 0; i < graph.nodes.size(); ++i) nodeIndex.emplace(graph.nodes[i].id, i);
    std::vector<std::optional<NodeLayout>> layouts(graph.nodes.size());
    auto layoutAt = [&](size_t i) -> const NodeLayout& {
        if (!layouts[i]) layouts[i] = layoutOf(graph, graph.nodes[i], &connected);
        return *layouts[i];
    };
    auto layoutFor = [&](uint32_t id) -> const NodeLayout* {
        const auto found = nodeIndex.find(id);
        return found == nodeIndex.end() ? nullptr : &layoutAt(found->second);
    };
    // Can a node at (x, y) reach into this box of canvas units, whatever its size? (kNodeReach)
    auto mayTouch = [](const LogicNode& n, float left, float top, float right, float bottom) {
        return n.x <= right && n.y <= bottom && n.x + kNodeReach >= left && n.y + kNodeReach >= top;
    };
    // The view in canvas units (read when needed: panning moves it during the frame)
    auto mayShow = [&](const LogicNode& n) {
        return mayTouch(n, logicX_, logicY_, logicX_ + (x1 - x0) / z, logicY_ + (y1 - y0) / z);
    };
    auto pinScreen = [&](const NodeLayout& l, const LogicPin& pin, float& px, float& py) {
        px = toScreenX(l.node->x + l.pinX(pin.output));
        py = toScreenY(l.node->y + l.pinY(pin.output, pin.exec, pin.pin));
    };
    LogicPin hotPin;
    uint32_t hotNode = 0;
    if (over)
        for (size_t i = 0; i < graph.nodes.size(); ++i) {
            const float ux = logicX_ + (mx - x0) / z, uy = logicY_ + (my - y0) / z, reach = 9;
            if (!mayTouch(graph.nodes[i], ux - reach, uy, ux + reach, uy)) continue;
            const NodeLayout& l = layoutAt(i);
            if (!l.def) continue;
            const float nx = toScreenX(l.node->x), ny = toScreenY(l.node->y), grab = 9 * z;
            if (mx < nx - grab || mx > nx + l.w * z + grab || my < ny || my > ny + l.h * z) continue;
            if (mx >= nx && mx <= nx + l.w * z) hotNode = l.node->id; // later ones lie on top
            auto test = [&](bool output, bool exec, int count) {
                for (int i = 0; i < count; ++i) {
                    const LogicPin pin{l.node->id, (uint8_t)i, exec, output};
                    float px, py;
                    pinScreen(l, pin, px, py);
                    if (std::abs(mx - px) <= grab && std::abs(my - py) <= kPinH * 0.5f * z) hotPin = pin;
                }
            };
            test(false, true, l.execIn);
            test(false, false, (int)l.in.size());
            test(true, true, (int)l.execOut.size());
            test(true, false, (int)l.out.size());
        }
    // Fixed inputs (filters of an event) cannot be connected
    if (hotPin.valid() && !hotPin.output && !hotPin.exec)
        if (const NodeLayout* l = layoutFor(hotPin.node); l && nodeInputFixed(l->def->kind, hotPin.pin)) hotPin = {};

    // A comment: its title or its corner, where no node lies
    const CanvasFrame canvas{x0, y0, x1, y1, z};
    bool              hotCorner = false;
    const uint32_t    hotComment = over && !hotNode && !hotPin.valid() ? commentAt(canvas, mx, my, hotCorner) : 0;

    // --- Mouse ---
    if (logicDrag_ == LogicDrag::None && over) {
        if (in.wasMouseClicked()) {
            ui_->focus(-1);
            editLabel_.clear();
            if (hotPin.valid()) {
                // At a connected input you grab the existing link (re-plug or detach)
                linkFrom_ = hotPin;
                if (!hotPin.output && !hotPin.exec)
                    if (const LogicLink* link = graph.inputLink(hotPin.node, hotPin.pin)) {
                        linkFrom_ = {link->from, link->fromPin, false, true};
                        graph.disconnectInput(hotPin.node, hotPin.pin, false);
                        projectChanged();
                    }
                logicDrag_ = LogicDrag::Link;
            } else if (hotNode) {
                // Shift or Ctrl: one more or one less. One of several selected: they stay (dragging moves them all)
                if (in.isKeyHeld(VK_SHIFT) || in.isKeyHeld(VK_CONTROL)) toggleNode(hotNode);
                else if (nodeSelected(hotNode)) showNode(hotNode);
                else selectNodes({hotNode});
                variableSelected_ = -1;
                commentSelected_ = 0;
                if (nodeSelected(hotNode)) logicDrag_ = LogicDrag::Node;
            } else if (hotComment) {
                // Its title: select it, drag it with what lies in it; a second click soon after renames it. Its
                // corner: resize
                selectNodes({});
                variableSelected_ = -1;
                commentSelected_ = hotComment;
                if (hotCorner) {
                    logicDrag_ = LogicDrag::CommentSize;
                } else if (commentClicked_ == hotComment && time_ - commentClickAt_ < 0.45) {
                    commentClicked_ = 0;
                    beginRename("comment " + std::to_string(hotComment), graph.findComment(hotComment)->text);
                } else {
                    commentClicked_ = hotComment;
                    commentClickAt_ = time_;
                    grabComment(hotComment);
                    logicDrag_ = LogicDrag::Comment;
                }
            } else {
                commentSelected_ = 0;
                // Empty canvas: a frame that selects what it touches (Shift or Ctrl: in addition)
                if (!in.isKeyHeld(VK_SHIFT) && !in.isKeyHeld(VK_CONTROL)) selectNodes({});
                logicFrameX_ = logicX_ + (mx - x0) / z;
                logicFrameY_ = logicY_ + (my - y0) / z;
                logicDrag_ = LogicDrag::Frame;
            }
        } else if (in.wasRightClicked()) {
            if (hotPin.valid()) {
                if (hotPin.output) graph.disconnectOutput(hotPin.node, hotPin.pin, hotPin.exec);
                else graph.disconnectInput(hotPin.node, hotPin.pin, hotPin.exec);
                projectChanged();
            } else {
                logicDrag_ = LogicDrag::Pan;
            }
        }
    }
    const float dx = mx - logicMouseX_, dy = my - logicMouseY_;
    logicMouseX_ = mx;
    logicMouseY_ = my;
    const bool held = in.isMouseDown() || in.isRightMouseDown();
    if (logicDrag_ == LogicDrag::Pan) {
        logicX_ -= dx / z;
        logicY_ -= dy / z;
        if (!held) logicDrag_ = LogicDrag::None;
    } else if (logicDrag_ == LogicDrag::Node) {
        for (uint32_t id : selectedNodes())
            if (LogicNode* node = graph.find(id)) {
                node->x += dx / z;
                node->y += dy / z;
                if (!held) { // into the grid on release
                    node->x = std::round(node->x / kGridStep) * kGridStep;
                    node->y = std::round(node->y / kGridStep) * kGridStep;
                    projectDirty_ = true;
                }
            }
        if (!held) logicDrag_ = LogicDrag::None;
    } else if (logicDrag_ == LogicDrag::Comment || logicDrag_ == LogicDrag::CommentSize) {
        if (logicDrag_ == LogicDrag::Comment) moveComment(dx / z, dy / z, !held);
        else resizeComment(dx / z, dy / z, !held);
        if (!held) logicDrag_ = LogicDrag::None;
    } else if (logicDrag_ == LogicDrag::Frame && !held) {
        // Released: every node the frame touches (canvas units)
        logicDrag_ = LogicDrag::None;
        const float fx = logicX_ + (mx - x0) / z, fy = logicY_ + (my - y0) / z;
        const float left = std::min(fx, logicFrameX_), right = std::max(fx, logicFrameX_);
        const float up = std::min(fy, logicFrameY_), down = std::max(fy, logicFrameY_);
        if (right - left > 4 / z * S || down - up > 4 / z * S) { // (a click alone selects nothing)
            std::vector<uint32_t> ids = selectedNodes();
            for (size_t i = 0; i < graph.nodes.size(); ++i) {
                if (!mayTouch(graph.nodes[i], left, up, right, down)) continue;
                const NodeLayout& l = layoutAt(i);
                if (l.node->x < right && l.node->x + l.w > left && l.node->y < down && l.node->y + std::max(l.h, kHeadH) > up &&
                    std::ranges::find(ids, l.node->id) == ids.end())
                    ids.push_back(l.node->id);
            }
            selectNodes(ids);
        }
    } else if (logicDrag_ == LogicDrag::Link && !held) {
        logicDrag_ = LogicDrag::None;
        if (hotPin.valid() && hotPin.output != linkFrom_.output && hotPin.exec == linkFrom_.exec) {
            const LogicPin &from = linkFrom_.output ? linkFrom_ : hotPin, &to = linkFrom_.output ? hotPin : linkFrom_;
            const std::string problem = graph.connect({.from = from.node, .to = to.node, .fromPin = from.pin, .toPin = to.pin, .exec = from.exec});
            if (!problem.empty()) {
                status_ = trText(problem);
                statusUntil_ = time_ + 3;
            }
            projectChanged();
        } else if (over && !hotPin.valid() && !hotNode) {
            // Dropped on empty canvas: offer the nodes that fit this pin
            openNodeSuggestions(linkFrom_, logicX_ + (mx - x0) / z, logicY_ + (my - y0) / z);
        }
    }

    // Watching a match (updateLogicWatch): how strongly a node glows – 1 right after it ran, 0 after kGlowSeconds
    constexpr float kGlowSeconds = 1.6f;
    const bool      live = watchShown_ && watchLive();
    const double    watchNow = live ? LogicWatch::now() : 0;
    auto glowOf = [&](uint32_t id) {
        if (!live) return 0.0f;
        const auto ran = watch_.nodes.find(id);
        return ran == watch_.nodes.end() ? 0.0f : std::clamp(1.0f - (float)(watchNow - ran->second.lastRun) / kGlowSeconds, 0.0f, 1.0f);
    };

    // --- Drawing: comments at the bottom, links below the nodes ---
    drawLogicComments(canvas);
    const float lineW = std::max(2.0f, 2.2f * z);
    for (const LogicLink& link : graph.links) {
        // (first by where the two nodes stand, so a link far outside lays out neither of them)
        const auto from = nodeIndex.find(link.from), to = nodeIndex.find(link.to);
        if (from == nodeIndex.end() || to == nodeIndex.end()) continue;
        const LogicNode &na = graph.nodes[from->second], &nb = graph.nodes[to->second];
        const float margin = 60 / z;
        if (std::max(na.x, nb.x) + kNodeReach < logicX_ - margin || std::min(na.x, nb.x) > logicX_ + (x1 - x0) / z + margin ||
            std::max(na.y, nb.y) + kNodeReach < logicY_ || std::min(na.y, nb.y) > logicY_ + (y1 - y0) / z)
            continue;
        const NodeLayout *a = &layoutAt(from->second), *b = &layoutAt(to->second);
        if (!a || !b || !a->def || !b->def) continue;
        float ax, ay, bx, by;
        pinScreen(*a, {link.from, link.fromPin, link.exec, true}, ax, ay);
        pinScreen(*b, {link.to, link.toPin, link.exec, false}, bx, by);
        if (std::max(ax, bx) < x0 - 60 || std::min(ax, bx) > x1 + 60 || std::max(ay, by) < y0 || std::min(ay, by) > y1) continue;
        const PinType type = link.exec || link.fromPin >= a->out.size() ? PinType::Exec : a->out[link.fromPin].type;
        // (the flow that just ran: both ends glow)
        const bool flowing = link.exec && glowOf(link.from) > 0 && glowOf(link.to) > 0;
        drawCurve(*overlay_, ax, ay, bx, by, flowing ? lineW * 1.9f : link.exec ? lineW * 1.3f : lineW,
                  flowing ? th().ok : pinColor(th(), type), x0, y0, x1, y1);
    }
    // The link being dragged; while the suggestions are open it stays hanging at the spot it was dropped
    if (logicDrag_ == LogicDrag::Link || suggestOpen_) {
        const LogicPin& start = suggestOpen_ ? suggestFrom_ : linkFrom_;
        const float     ex = suggestOpen_ ? toScreenX(suggestX_) : mx, ey = suggestOpen_ ? toScreenY(suggestY_) : my;
        if (const NodeLayout* l = layoutFor(start.node)) {
            float px, py;
            pinScreen(*l, start, px, py);
            const PinType type = start.exec ? PinType::Exec : start.output ? l->out[start.pin].type : l->in[start.pin].type;
            if (start.output) drawCurve(*overlay_, px, py, ex, ey, lineW, pinColor(th(), type), x0, y0, x1, y1);
            else drawCurve(*overlay_, ex, ey, px, py, lineW, pinColor(th(), type), x0, y0, x1, y1);
        }
    }

    // --- Nodes ---
    const float text = kZooms[logicZoom_] * S, pinHalf = kPinSize * 0.5f * z;
    for (size_t i = 0; i < graph.nodes.size(); ++i) {
        if (!mayShow(graph.nodes[i])) continue;
        const NodeLayout& l = layoutAt(i);
        const float nx = toScreenX(l.node->x), ny = toScreenY(l.node->y), nw = l.w * z, nh = std::max(l.h, kHeadH) * z;
        if (nx > x1 || nx + nw < x0 || ny > y1 || ny + nh < y0) continue;
        const bool selected = nodeSelected(l.node->id);
        const bool broken = std::ranges::any_of(logicErrors_, [&](const LogicError& e) { return e.node == l.node->id; });
        overlay_->rect(nx, ny, nw, nh, th().nodeBody);
        overlay_->rect(nx, ny, nw, kHeadH * z, l.def ? categoryColor(l.def->category) : th().error);
        overlay_->outline(nx, ny, nw, nh, std::max(1.0f, (selected || broken ? 2.0f : 1.0f) * S),
                         broken ? th().error : selected ? th().accent : th().nodeBorder);
        overlay_->text(nx + 8 * z, ny + (kHeadH * z - Overlay::lineHeight(text)) * 0.5f, l.def ? l.title : l.node->type,
                      th().nodeTitle, text, true, FontStyle::Bold);
        // Watching a match: a glow while it just ran, and above it the number of events it ran in
        if (const auto ran = watchShown_ ? watch_.nodes.find(l.node->id) : watch_.nodes.end(); ran != watch_.nodes.end()) {
            if (const float glow = glowOf(l.node->id); glow > 0) {
                const float t = std::max(2.0f, (1.5f + 2.5f * glow) * S);
                overlay_->outline(nx - t, ny - t, nw + 2 * t, nh + 2 * t, t, (th().ok & 0xFFFFFF00u) | (uint32_t)(70.0f + 185.0f * glow));
            }
            const std::string count = std::format("\u00d7{}", ran->second.runs);
            const float       small = text * 0.9f, countY = ny - Overlay::lineHeight(small) - 2 * z;
            if (countY >= y0)
                overlay_->text(nx + nw - Overlay::textWidth(count, small, FontStyle::Bold), countY, count,
                              live ? th().ok : th().textDim, small, true, FontStyle::Bold);
        }
        if (!l.def) continue;
        auto pinMark = [&](const LogicPin& pin, PinType type, std::string_view label) {
            float px, py;
            pinScreen(l, pin, px, py);
            const bool hot = hotPin.valid() && hotPin.node == pin.node && hotPin.pin == pin.pin && hotPin.exec == pin.exec &&
                             hotPin.output == pin.output;
            const float half = hot ? pinHalf * 1.4f : pinHalf;
            overlay_->rect(px - half, py - half, 2 * half, 2 * half, pinColor(th(), type));
            if (type == PinType::Exec) // flow: light arrowhead instead of a dot
                overlay_->rect(px + half, py - half * 0.5f, half * 0.8f, half, pinColor(th(), type));
            if (label.empty()) return;
            const float ty = py - Overlay::lineHeight(text) * 0.5f;
            if (pin.output) overlay_->text(px - 10 * z - Overlay::textWidth(label, text), ty, label, th().text, text);
            else overlay_->text(px + 10 * z, ty, label, th().text, text);
        };
        if (l.execIn) pinMark({l.node->id, 0, true, false}, PinType::Exec, {});
        for (size_t i = 0; i < l.in.size(); ++i) pinMark({l.node->id, (uint8_t)i, false, false}, l.in[i].type, l.inLabel[i]);
        for (size_t i = 0; i < l.execOut.size(); ++i)
            pinMark({l.node->id, (uint8_t)i, true, true}, PinType::Exec, l.execOut.size() > 1 ? tr(l.execOut[i]) : std::string());
        for (size_t i = 0; i < l.out.size(); ++i) pinMark({l.node->id, (uint8_t)i, false, true}, l.out[i].type, tr(l.out[i].name));
    }
    // The frame being dragged, above the nodes
    if (logicDrag_ == LogicDrag::Frame) {
        const float fx = toScreenX(logicFrameX_), fy = toScreenY(logicFrameY_);
        const float left = std::max(std::min(fx, mx), x0), right = std::min(std::max(fx, mx), x1);
        const float up = std::max(std::min(fy, my), y0), down = std::min(std::max(fy, my), y1);
        if (right > left && down > up) {
            overlay_->rect(left, up, right - left, down - up, (th().accent & 0xFFFFFF00u) | 0x28);
            overlay_->outline(left, up, right - left, down - up, std::max(1.0f, std::round(S)), th().accent);
        }
    }
    if (graph.nodes.empty())
        overlay_->textCentered((x0 + x1) * 0.5f, (y0 + y1) * 0.5f, tr("Choose a node on the left, e.g. an event"), th().textDim, S);
}

void Editor::addLogicNode(const NodeDef& def) {
    const float S = s(), z = kZooms[logicZoom_] * S;
    LogicGraph& graph = logicGraph();
    std::string param;
    const bool usesVariable = nodeUsesVariable(def.kind);
    if (usesVariable) {
        if (graph.variables.empty()) {
            say(tr("First create a variable at the bottom left"), 3);
            return;
        }
        param = graph.variables[(size_t)std::clamp(variableSelected_, 0, (int)graph.variables.size() - 1)].name;
    }
    if (def.kind == NodeKind::Formula) param = "a + b"; // (a formula that works, to type over)
    // Into the middle of the visible section, every further one a bit offset
    const float viewW = (logicView_[2] - logicView_[0]) / z, viewH = (logicView_[3] - logicView_[1]) / z;
    const float shift = (float)(graph.nodes.size() % 6) * 20;
    logicSelected_ = graph.add(def.key, std::round((logicX_ + viewW * 0.4f + shift) / kGridStep) * kGridStep,
                               std::round((logicY_ + viewH * 0.35f + shift) / kGridStep) * kGridStep, param);
    variableSelected_ = -1;
    projectChanged();
}

// Left: node list (with search) and below it the variables of the game mode
void Editor::drawLogicPalette(float x, float y, float w, float h) {
    const float S = s(), rowH = 19 * S;
    LogicGraph& graph = logicGraph();
    const Input& in = window_->input();
    const float line = std::max(1.0f, std::round(S));
    panelGround(x, y, w, h);
    overlay_->rect(x + w - line, y, line, h, th().border);
    const float headBottom = panelHeader(x, y, w - line, tr("Nodes"));
    const float searchW = Overlay::textWidth(tr("Search"), S) + 12 * S;
    ui_->textField(tr("Search"), nodeSearch_, 24, x + kPad * S, headBottom + 6 * S, w - 2 * kPad * S, kRowH * S, searchW);

    const float variablesH = std::round(size_[LogicVariables] * S);
    const float listTop = headBottom + (kRowH + 12) * S, listBottom = y + h - variablesH - 4 * S;
    // Rows: heading per category, its nodes below it
    struct Row {
        const NodeDef* def;
        const char*    heading;
    };
    std::vector<Row> rows;
    const Rune* shown = project_.findRune(runeOpen_);
    const NodeDomain side = shown ? shown->side() : NodeDomain::Match; // a camera rune has other nodes than the rules
    // By category, in the order the catalog first names each (the events of the camera stand at its end in the table)
    std::vector<std::string_view> categories;
    for (const NodeDef& def : nodeCatalog())
        if (std::ranges::find(categories, std::string_view(def.category)) == categories.end()) categories.push_back(def.category);
    for (const std::string_view category : categories) {
        bool headed = false;
        for (const NodeDef& def : nodeCatalog()) {
            if (category != def.category || !nodeFits(def, side)) continue;
            if (!containsIgnoreCase(tr(def.name), nodeSearch_) && !containsIgnoreCase(tr(def.category), nodeSearch_)) continue;
            if (!headed) rows.push_back({nullptr, def.category});
            headed = true;
            rows.push_back({&def, nullptr});
        }
    }
    const float bar = scrollArea(paletteScroll_, (float)rows.size() * rowH, x, listTop, w - kGrip, listBottom - listTop);
    const float rowW = bar > 0 ? w - kGrip - bar : w - line; // (the bar keeps clear of the edge that changes the width)
    const bool overList = !dividerBusy() && !scrollDrag_ && in.mouseX() >= x && in.mouseX() < x + rowW &&
                          in.mouseY() >= listTop && in.mouseY() < listBottom;
    for (size_t i = 0; i < rows.size(); ++i) {
        const float ry = listTop + (float)i * rowH - paletteScroll_;
        if (ry < listTop - 1 || ry + rowH > listBottom + 1) continue;
        if (rows[i].heading) {
            overlay_->rect(x + kPad * S, ry + rowH - 3 * S, 4 * S, 2 * S, categoryColor(rows[i].heading));
            overlay_->text(x + kPad * S + 8 * S, ry + 1 * S, tr(rows[i].heading), th().textDim, S * 0.9f, true, FontStyle::Bold);
            continue;
        }
        const bool hot = overList && in.mouseY() >= ry && in.mouseY() < ry + rowH;
        if (hot) overlay_->rect(x + 2 * S, ry, rowW - 4 * S, rowH, th().hover);
        overlay_->text(x + kPad * S + 14 * S, ry + 1 * S, fitText(tr(rows[i].def->name), rowW - 2 * kPad * S - 14 * S, S), th().text, S);
        if (hot && in.wasMouseClicked()) {
            ui_->focus(-1);
            addLogicNode(*rows[i].def);
        }
    }

    // Variables
    float vy = y + h - variablesH;
    overlay_->rect(x, vy - line, w - line, line, th().border);
    vy = panelHeader(x, vy, w - line, tr("Variables")) + 6 * S;
    const float addW = std::min(w - 2 * kPad * S, Overlay::textWidth(tr("+ Variable"), S, FontStyle::Bold) + 24 * S);
    if (ui_->button(tr("+ Variable"), x + kPad * S, vy, addW, 20 * S)) {
        std::string name;
        for (int n = (int)graph.variables.size() + 1; name.empty() || graph.variable(name); ++n) name = trf("Variable {}", n);
        graph.variables.push_back({.name = name});
        variableSelected_ = (int)graph.variables.size() - 1;
        logicSelected_ = 0;
        projectChanged();
    }
    vy += 24 * S;
    for (size_t i = 0; i < graph.variables.size() && vy + rowH < y + h; ++i, vy += rowH) {
        const LogicVariable& v = graph.variables[i];
        const bool selected = (int)i == variableSelected_;
        const bool hot = !dividerBusy() && in.mouseX() >= x && in.mouseX() < x + w - 2 * S && in.mouseY() >= vy && in.mouseY() < vy + rowH;
        if (selected) overlay_->rect(x + 2 * S, vy, w - 4 * S, rowH, th().selection);
        else if (hot) overlay_->rect(x + 2 * S, vy, w - 4 * S, rowH, th().hover);
        overlay_->rect(x + kPad * S, vy + 6 * S, 7 * S, 7 * S, pinColor(th(), v.type));
        // (while a match played in the editor is watched: what the variable holds there right now)
        double value = v.value;
        bool   watched = false;
        if (watchShown_ && watchLive())
            for (const auto& [name, now] : watch_.variables)
                if (name == v.name) value = now, watched = true;
        // (a player, a place or a vector: its kind, the numbers inside it say nothing)
        const std::string row = pinNeedsLink(v.type) ? std::format("{}: {}", v.name, tr(pinTypeName(v.type)))
                                                     : std::format("{} = {}", v.name, numberText(value));
        overlay_->text(x + kPad * S + 14 * S, vy + 1 * S, row, watched ? th().ok : th().text, S);
        if (hot && in.wasMouseClicked()) {
            variableSelected_ = (int)i;
            logicSelected_ = 0;
            ui_->focus(-1);
            editLabel_.clear();
        }
    }
}

// The fixed values of the unconnected inputs of a node as rows: numbers, switches, texts, names from lists (inspector
// of a rune, page "Screen"). skip: inputs the caller shows itself
void Editor::drawNodeValues(LogicGraph& graph, LogicNode& node, float x, float& y, float w, std::span<const int> skip) {
    const NodeDef* def = findNodeDef(node.type);
    if (!def) return;
    const float S = s(), rowH = kRowH * S, gap = 6 * S, labelW = 96 * S;
    const std::vector<PinDef> pins = graph.inputs(node);
    node.values.resize(pins.size());
    const LogicContext context = project_.context();
    const bool filter = def->kind == NodeKind::Event;
    for (size_t i = 0; i < pins.size(); ++i) {
        if (std::ranges::find(skip, (int)i) != skip.end()) continue;
        const PinDef& pin = pins[i];
        PinValue& value = node.values[i];
        if (graph.inputLink(node.id, (uint8_t)i)) {
            overlay_->text(x, y + 4 * S, trf("{}: connected", tr(pin.name)), th().textDim, S);
            y += rowH + gap;
        } else if (pinNeedsLink(pin.type) && (def->kind == NodeKind::RunRune || nodeHasEventValues(def->kind))) {
            // (open: the rune or the event gets it empty)
            overlay_->text(x, y + 4 * S, trf("{}: empty ({})", tr(pin.name), tr(pinTypeName(pin.type))), th().textDim, S);
            y += rowH + gap;
        } else if (pinNeedsLink(pin.type)) {
            overlay_->text(x, y + 4 * S, trf("{}: connect ({})", tr(pin.name), tr(pinTypeName(pin.type))), th().error, S);
            y += rowH + gap;
        } else if (pin.type == PinType::Number) {
            float number = (float)value.number;
            if (numberField(tr(pin.name), number, x, y, w, rowH, 120)) {
                value.number = number;
                projectChanged();
            }
            y += rowH + gap;
        } else if (pin.type == PinType::Bool) {
            if (ui_->checkbox(tr(pin.name), value.number != 0, x, y, w, rowH)) {
                value.number = value.number != 0 ? 0 : 1;
                projectChanged();
            }
            y += rowH + gap;
        } else if (pin.type == PinType::Text &&
                   (std::string_view(pin.key) == "character" || std::string_view(pin.key) == "camera")) {
            // A character or camera rune of the project: chosen from the list
            if (runeChoice(tr(pin.name), value.text, std::string_view(pin.key) == "character" ? RuneKind::Character : RuneKind::Camera,
                           nullptr, x, y, w))
                projectChanged();
        } else if (pin.type == PinType::Text && std::string_view(pin.key) == "object") {
            // Name of a live object of the open scene: chosen from the list (empty: any, or the object of the rune)
            std::vector<std::string> names;
            if (scene_)
                for (const SceneEntity& e : scene_->entities)
                    if ((e.live || !e.rune.empty()) && std::ranges::find(names, e.name) == names.end()) names.push_back(e.name);
            if (!value.text.empty() && std::ranges::find(names, value.text) == names.end()) names.push_back(value.text);
            const std::string before = value.text;
            pickName(tr(pin.name), value.text, names, filter ? tr("(any / this object)").c_str() : tr("(this object)").c_str(), x, y, w,
                     std::format("node {} {}", node.id, pin.key));
            if (value.text != before) projectChanged();
        } else if (pin.type == PinType::Text && std::string_view(pin.key) == "sound" &&
                   (std::string_view(def->key).starts_with("sound.") || std::string_view(def->key) == "screen.sound" ||
                    std::string_view(def->key) == "screen.music")) {
            // A sound of the project (WAV of its folder "sounds") first, then those of the game: chosen from the list
            std::vector<std::string> names = soundChoices();
            if (!value.text.empty() && std::ranges::find(names, value.text) == names.end()) names.push_back(value.text);
            const std::string before = value.text;
            const float button = rowH, rowY = y; // (play it beside the list)
            pickName(tr(pin.name), value.text, names, nullptr, x, y, w - button - 4 * S,
                     std::format("node {} {}", node.id, pin.key), {}, Icon::Count, false, true);
            playButton(value.text, x + w - button, rowY, button);
            if (value.text != before) projectChanged();
        } else if (pin.type == PinType::Text && std::string_view(pin.key) == "setting" &&
                   std::string_view(def->key).starts_with("screen.")) {
            // Key of a setting of the program ("Draw a setting" ...): chosen from the list, or one of the project
            // for a new world ("world:NAME", on its title screen)
            std::vector<std::string> names(std::begin(ScreenSettings::kKeys), std::end(ScreenSettings::kKeys));
            for (const ProjectSetting& setting : project_.settings) names.push_back("world:" + setting.name);
            if (!value.text.empty() && std::ranges::find(names, value.text) == names.end()) names.push_back(value.text);
            const std::string before = value.text;
            pickName(tr(pin.name), value.text, names, nullptr, x, y, w, std::format("node {} {}", node.id, pin.key));
            if (value.text != before) projectChanged();
        } else if (pin.type == PinType::Text && def->kind == NodeKind::Table) {
            // A type of templates, or a property: of the chosen template if there is one, otherwise of all types
            std::vector<std::string> names;
            auto offer = [&](const std::string& name) {
                if (std::ranges::find(names, name) == names.end()) names.push_back(name);
            };
            if (std::string_view(pin.key) == "type") {
                for (const TemplateType& type : project_.types) offer(type->key);
                for (const AssetTemplate& t : project_.templates) offer(t.base);
            } else {
                const std::string& chosen = node.values.empty() ? std::string() : node.values[0].text;
                const bool linked = graph.inputLink(node.id, 0) != nullptr;
                for (const AssetTemplate& t : project_.templates) {
                    const BaseTypeDef* type = t.def();
                    if (!type || (!linked && !chosen.empty() && t.name != chosen)) continue;
                    for (const TemplateProperty& p : t.properties) {
                        const auto known = std::ranges::find_if(type->properties, [&](const PropertyDef& d) { return d.key == p.name; });
                        const PropertyKind kind = known != type->properties.end() ? known->kind : PropertyKind::Number;
                        if (node.type == "template.link" ? kind == PropertyKind::Template
                                                         : propertyHasText(kind) == (node.type == "template.text"))
                            offer(p.name);
                    }
                }
            }
            if (!value.text.empty()) offer(value.text);
            const std::string before = value.text;
            pickName(tr(pin.name), value.text, names, node.type == "template.text" ? tr("(its name)").c_str() : nullptr, x, y, w,
                     std::format("node {} {}", node.id, pin.key));
            if (value.text != before) projectChanged();
        } else if (pin.type == PinType::Text && std::string_view(pin.key) == "scene") { // a scene of the project
            const std::string before = value.text;
            pickName(tr(pin.name), value.text, listScenes(project_.name, project_.map), nullptr, x, y, w, std::format("node {} scene", node.id));
            if (value.text != before) projectChanged();
        } else if (pin.type == PinType::Text && std::string_view(pin.key) == "volume") {
            // Name of a volume of the map: chosen from the list instead of typed
            if (volumePicker(node.id, (int)i, tr(pin.name), value.text, filter, x, y, w, rowH, labelW)) projectChanged();
        } else if (pin.type == PinType::Text) {
            const std::string before = value.text;
            ui_->textField(tr(pin.name), value.text, 90, x, y, w, rowH, labelW);
            if (value.text != before) projectChanged();
            y += rowH + gap;
        } else {
            std::vector<std::string> names = pin.type == PinType::Phase     ? context.phases
                                             : pin.type == PinType::Setting ? context.settings
                                                                            : context.templates;
            if (pin.type == PinType::Item) {
                names.clear();
                for (const auto& item : context.items) names.push_back(item.first);
            }
            // Items are stored by their English name and shown in the language of the user
            if (pickName(tr(pin.name), value.text, names, filter ? tr("(any)").c_str() : nullptr, x, y, w,
                         std::format("node {} {}", node.id, tr(pin.name)), {}, Icon::Count, pin.type == PinType::Item))
                projectChanged();
        }
    }
}

// Right: the selected node (fixed values of its inputs), the selected variable or the game mode with its phases
// The values typed into the inspector for a custom event, into its node
void Editor::commitEventValues() {
    if (formulaEdit_ == formulaSynced_) return;
    Rune*      rune = project_.findRune(formulaRune_);
    LogicNode* node = rune ? rune->graph.find(formulaNode_) : nullptr;
    if (!node || node->type != "event.custom" || node->param != formulaSynced_ || !parseEventValues(formulaEdit_).error.empty()) return;
    rune->graph.setPinText(*node, formulaEdit_);
    formulaSynced_ = node->param;
    projectChanged();
}

void Editor::drawLogicInspector(float x0, float y0, float w0, float h0) {
    if (formulaNode_ != logicSelected_ || formulaRune_ != runeOpen_) commitEventValues(); // (left without Enter)
    const float S = s();
    LogicGraph& graph = logicGraph();
    const float line = std::max(1.0f, std::round(S));
    panelGround(x0, y0, w0, h0);
    overlay_->rect(x0, y0, line, h0, th().border);
    const float x = x0 + line + kPad * S, w = w0 - line - 2 * kPad * S, rowH = kRowH * S, gap = 6 * S, labelW = 96 * S;
    float y = panelHeader(x0 + line, y0, w0 - line, tr("Inspector")) + 8 * S;
    auto heading = [&](std::string_view text) {
        overlay_->text(x, y, text, th().accent, S, true, FontStyle::Bold);
        y += 22 * S;
    };
    // Choice from a list of names (a drop-down row) for a value of the selected node; empty: first entry with this text
    // translate: the names are English texts of the game (items) – shown translated, stored as they are
    auto pick = [&](std::string_view label, std::string& value, const std::vector<std::string>& names, const char* empty,
                    bool translate = false) {
        return pickName(label, value, names, empty, x, y, w, std::format("node {} {}", logicSelected_, label), {},
                        Icon::Count, translate);
    };

    if (!graph.find(logicSelected_) && graph.findComment(commentSelected_)) {
        drawCommentInspector(x, y, w);
        return;
    }
    if (LogicNode* node = graph.find(logicSelected_)) {
        const NodeDef* def = findNodeDef(node->type);
        if (!def) return;
        heading(tr(def->name));
        overlay_->text(x, y, trf("{}  ·  node {}", tr(def->category), node->id), th().textDim, S * 0.9f);
        y += 20 * S;
        if (const size_t count = selectedNodes().size(); count > 1) { // the others move, copy and go with it
            y += wrappedText(*overlay_, x, y, w,
                             trf("{} nodes selected - dragging moves them, Ctrl+C copies, Del deletes them all", count),
                             th().accent, S * 0.9f) + gap;
        }
        if (def->help[0]) y += wrappedText(*overlay_, x, y, w, tr(def->help), th().textDim, S * 0.9f) + gap;
        const bool usesVariable = nodeUsesVariable(def->kind);
        if (usesVariable) {
            std::vector<std::string> names;
            for (const LogicVariable& v : graph.variables) names.push_back(v.name);
            if (pick(tr("Variable"), node->param, names, nullptr)) {
                // another type: links at this node may no longer fit – the compiler reports it
                projectChanged();
            }
        }
        if (def->kind == NodeKind::RunRune) { // the rune it runs: another one of this kind, or one of a package
            const Rune* open = project_.findRune(runeOpen_);
            const std::vector<std::string> runes = project_.usableRunes(open ? open->kind : RuneKind::Logic, runeOpen_);
            if (pick(tr("Rune"), node->param, runes, nullptr)) {
                // other pins: what was connected or typed in for the old ones does not fit them
                const uint32_t id = node->id;
                std::erase_if(graph.links, [&](const LogicLink& l) { // (the flows at its exits too; "Out" stays)
                    return l.exec ? l.from == id && l.fromPin > 0 : l.from == id || l.to == id;
                });
                node->values.clear();
                projectChanged(); // (fills in the start values of the new pins)
                return;
            }
        }
        if (def->kind == NodeKind::CallScript && pick(tr("Function"), node->param, offeredFunctions(), nullptr)) {
            const uint32_t id = node->id; // (other pins, as above)
            std::erase_if(graph.links, [&](const LogicLink& l) { return !l.exec && (l.from == id || l.to == id); });
            node->values.clear();
            projectChanged();
            return;
        }
        // The text its pins follow from: a line of arithmetic, or what a custom event takes and gives back (the nodes
        // that trigger it follow their event, Project::refreshParts)
        if (const bool event = def->kind == NodeKind::CustomEvent; event || def->kind == NodeKind::Formula) {
            if (formulaNode_ != node->id || formulaRune_ != runeOpen_ || formulaSynced_ != node->param)
                formulaNode_ = node->id, formulaRune_ = runeOpen_, formulaEdit_ = formulaSynced_ = node->param;
            const bool enter = ui_->textField(event ? tr("Values##event") : tr("Formula"), formulaEdit_, 400, x, y, w, rowH, labelW);
            y += rowH + gap;
            if (const std::string wrong = event ? parseEventValues(formulaEdit_).error : parseFormula(formulaEdit_).error;
                !wrong.empty()) {
                y += wrappedText(*overlay_, x, y, w, trText(wrong), th().error, S * 0.9f) + gap;
            } else if (event) { // (once it is typed: half a name would be another value and lose the links of the old one)
                if (enter || !ui_->typing()) commitEventValues();
            } else if (formulaEdit_ != node->param) {
                graph.setPinText(*node, formulaEdit_);
                formulaSynced_ = node->param;
                projectChanged();
            }
        }
        drawNodeValues(graph, *node, x, y, w);
        y += gap;
        if (ui_->button(tr("Duplicate (Ctrl+D)"), x, y, w, rowH)) {
            duplicateNodes();
            return; // (the nodes have moved in memory)
        }
        y += rowH + gap;
        if (ui_->button(tr("Comment around the selection (C)"), x, y, w, rowH)) {
            addComment();
            return;
        }
        y += rowH + gap;
        if (ui_->button(tr("Delete (Del)"), x, y, w, rowH)) deleteSelectedNodes();
        return;
    }

    if (variableSelected_ >= 0 && (size_t)variableSelected_ < graph.variables.size()) {
        LogicVariable& v = graph.variables[(size_t)variableSelected_];
        heading(tr("Variable"));
        const std::string before = v.name;
        ui_->textField(tr("Name"), v.name, 32, x, y, w, rowH, labelW);
        if (v.name != before) { // nodes that use it follow along
            for (LogicNode& n : graph.nodes)
                if (n.param == before && findNodeDef(n.type) && findNodeDef(n.type)->category == std::string_view("Variables"))
                    n.param = v.name;
            projectChanged();
        }
        y += rowH + gap;
        // Number, truth or text (a text, a color, the name of an image: what a text pin takes); a player, a place or a
        // vector to hand to a rune that runs this one and back (they start empty and are neither saved nor shown)
        static constexpr PinType kKinds[] = {PinType::Number, PinType::Bool,  PinType::Text,  PinType::Player,
                                             PinType::Enemy,  PinType::Place, PinType::Vector};
        constexpr int kKindCount = (int)std::size(kKinds);
        const int kindAt = (int)(std::ranges::find(kKinds, v.type) - std::begin(kKinds)) % kKindCount;
        if (const int step = ui_->choice(tr("Kind"), tr(pinTypeName(v.type)), x, y, w, rowH, kindAt, kKindCount);
            step != 0) {
            v.type = kKinds[std::clamp(kindAt + step, 0, kKindCount - 1)];
            if (pinNeedsLink(v.type)) v.value = 0, v.saved = v.kept = false, v.show = LogicVariable::Show::None;
            if (pinSlots(v.type) > 1) v.size = 1;
            projectChanged();
        }
        y += rowH + gap;
        const bool plain = v.type == PinType::Number || v.type == PinType::Bool;
        if (pinNeedsLink(v.type)) {
            overlay_->text(x, y + rowH * 0.2f, tr("Starts empty"), th().textDim, S * 0.9f);
        } else if (v.type == PinType::Text) {
            const std::string before = v.text;
            ui_->textField(tr("Start value"), v.text, 80, x, y, w, rowH, labelW);
            if (v.text != before) projectChanged();
        } else if (v.type == PinType::Bool) {
            if (ui_->checkbox(tr("Start value"), v.value != 0, x, y, w, rowH)) {
                v.value = v.value != 0 ? 0 : 1;
                projectChanged();
            }
        } else {
            float number = (float)v.value;
            if (numberField(tr("Start value"), number, x, y, w, rowH)) {
                v.value = number;
                projectChanged();
            }
        }
        y += rowH + gap;
        // More than one entry: a list (the fields of a board); its nodes are "Entry of a list" and "Set entry of a list"
        float entries = (float)v.size;
        if (pinSlots(v.type) == 1 && numberField(tr("Entries"), entries, x, y, w, rowH)) { // (no list of places)
            v.size = std::clamp((int)std::lround(entries), 1, kMaxListEntries);
            projectChanged();
        }
        if (pinSlots(v.type) == 1) y += rowH + gap;
        // A list of numbers or truths may start with a value of its own in each entry (a table): typed one after the
        // other, separated by spaces; the entries after them start with the start value
        if (v.size > 1 && plain) {
            std::string shown;
            for (size_t i = 0; i < v.values.size(); ++i) shown += (i ? " " : "") + numberText(v.values[i]);
            if (listValuesOf_ != v.name || listValuesSynced_ != shown) listValuesOf_ = v.name, listValuesEdit_ = listValuesSynced_ = shown;
            ui_->textField(tr("Entries' values"), listValuesEdit_, 4096, x, y, w, rowH, labelW);
            y += rowH + gap;
            std::vector<double> values;
            bool                whole = true;
            std::istringstream  words(listValuesEdit_);
            for (std::string word; words >> word && values.size() < (size_t)v.size;) {
                double value = 0;
                whole = whole && parseNumberText(word, value);
                values.push_back(value);
            }
            if (!whole) {
                overlay_->text(x, y, tr("Numbers separated by spaces"), th().error, S * 0.9f);
                y += 18 * S + gap;
            } else if (values != v.values) {
                v.values = std::move(values);
                std::string now;
                for (size_t i = 0; i < v.values.size(); ++i) now += (i ? " " : "") + numberText(v.values[i]);
                listValuesSynced_ = now;
                projectChanged();
            }
        }
        // A pin of this rune for a rune that runs it (node "Run a rune")
        static constexpr const char* kPins[] = {trKey("no"), trKey("Input##pin"), trKey("Output##pin")};
        if (const int step = ui_->choice(tr("Pin of the rune"), tr(kPins[(int)v.pin]), x, y, w, rowH, (int)v.pin, 3); step != 0) {
            v.pin = (LogicVariable::Pin)std::clamp((int)v.pin + step, 0, 2);
            projectChanged();
        }
        y += rowH + gap;
        if (plain) { // (a text, a player, a place: their numbers mean nothing outside the run)
            if (ui_->checkbox(tr("Save with the match"), v.saved, x, y, w, rowH)) {
                v.saved = !v.saved;
                projectChanged();
            }
            y += rowH + gap;
            if (ui_->checkbox(tr("Keep for new worlds"), v.kept, x, y, w, rowH)) {
                v.kept = !v.kept;
                projectChanged();
            }
            y += rowH + gap;
            if (ui_->checkbox(tr("For a screen rune"), v.show == LogicVariable::Show::Screen, x, y, w, rowH)) {
                v.show = v.show == LogicVariable::Show::Screen ? LogicVariable::Show::None : LogicVariable::Show::Screen;
                projectChanged();
            }
            y += rowH + gap;
        }
        y += gap;
        const float third = (w - 2 * gap) / 3;
        const bool list = v.size > 1;
        const char* kNodes[] = {list ? "list.get" : "variable.get", list ? "list.set" : "variable.set",
                                list ? "variable.set" : "variable.change"};
        const char* kLabels[] = {trKey("Get"), trKey("Set"), list ? trKey("Set all") : trKey("Change")};
        for (int i = 0; i < 3; ++i)
            if (ui_->button(tr(kLabels[i]), x + (float)i * (third + gap), y, third, rowH))
                if (const NodeDef* def = findNodeDef(kNodes[i])) {
                    const int keep = variableSelected_;
                    addLogicNode(*def);
                    variableSelected_ = keep;
                    logicSelected_ = 0;
                }
        y += rowH + gap;
        if (ui_->button(tr("Delete variable"), x, y, w, rowH)) {
            graph.variables.erase(graph.variables.begin() + variableSelected_);
            variableSelected_ = -1;
            projectChanged();
        }
        return;
    }

    // Nothing selected: the rune – its name, where it runs
    Rune* rune = project_.findRune(runeOpen_);
    if (rune && runeOpen_.starts_with(kPackageMark)) { // a rune of a package: what it is, and how to change it
        const std::string package = runeOpen_.substr(1, runeOpen_.find('/') == std::string::npos ? std::string::npos : runeOpen_.find('/') - 1);
        const bool mine = Project::packageHasFolder(package);
        heading(tr("Rune of a package"));
        overlay_->text(x, y, fitText(runeOpen_, w, S), th().text, S);
        y += 22 * S;
        y += wrappedText(*overlay_, x, y, w,
                         mine ? trf("It belongs to the package {}: what you change here is saved with the package and "
                                    "changes every project that uses it.", package)
                              : trf("It belongs to the package {}, which is built into the program: changes here are "
                                    "not saved. Make it your own to change it.", package),
                         mine ? th().textDim : th().accent, S * 0.9f) + gap;
        if (ui_->button(tr("Make it my own"), x, y, w, rowH)) {
            if (const std::string copy = takePackageRune(runeOpen_); !copy.empty()) openRune(copy);
            return;
        }
        y += rowH + gap;
        y += wrappedText(*overlay_, x, y, w,
                         tr("\"Make it my own\" copies the rune into the project; the runes of the project then use the "
                            "copy instead."),
                         th().textDim, S * 0.9f);
        return;
    }
    if (rune && rune->kind == RuneKind::Camera) { // a camera: its view and values (EditorStyleRunes.cpp)
        drawCameraInspector(x, y, w);
        y += 2 * gap;
        drawRuneUses(x, y, w);
        return;
    }
    if (rune && rune->kind == RuneKind::Character) {
        drawCharacterInspector(x, y, w);
        y += 2 * gap;
        drawRuneUses(x, y, w);
        return;
    }
    if (rune && rune->kind == RuneKind::Screen) {
        drawScreenInspector(x, y, w);
        y += 2 * gap;
        drawRuneUses(x, y, w);
        return;
    }
    if (!rune) {
        y += wrappedText(*overlay_, x, y, w, tr("No rune open: double click one in the asset browser (tab Runes)."),
                         th().textDim, S * 0.9f);
        return;
    }
    heading(tr("Rune"));
    std::string name = rune->name();
    const std::string path = rune->path;
    ui_->textField(tr("Name"), name, 40, x, y, w, rowH, labelW);
    if (name != rune->name()) renameRune(path, name); // only valid and free names take
    y += rowH + gap;
    overlay_->text(x, y, fitText(trf("Folder: {}", rune->folder().empty() ? tr("(top level)") : rune->folder()), w, S),
                  th().textDim, S);
    y += 22 * S;
    y += wrappedText(*overlay_, x, y, w,
                     tr("A rune is a graph of visual logic: nodes, links and its own variables. The project runs its "
                        "runes in every match, a scene can add one of its own for when it is the map; every event "
                        "reaches all of them."),
                     th().textDim, S * 0.9f) + gap;
    const std::string current = project_.findRune(runeOpen_) ? runeOpen_ : path; // (renaming changes it)
    const bool inProject = project_.runsInProject(current);
    if (ui_->checkbox(tr("Runs in every match of the project"), inProject, x, y, w, rowH))
        setRunsInProject(current, !inProject);
    y += rowH + 2 * gap;
    drawRuneUses(x, y, w);
    if (scene_) {
        const bool used = scene_->rune == current;
        overlay_->text(x, y, fitText(used ? trf("Used by the scene {}", scene_->name) : trf("Not used by the scene {}", scene_->name), w, S),
                      used ? th().ok : th().textDim, S);
        y += 22 * S;
        if (ui_->button(used ? tr("Remove from the scene") : tr("Use in the open scene"), x, y, w, rowH))
            assignRune(used ? std::string() : current);
        y += rowH + gap;
    }
    if (ui_->button(tr("Project settings"), x, y, w, rowH)) openTab(Workspace::Project);
}

// Bottom, only while the logic has errors: their list; clicking one jumps to its node
void Editor::drawLogicStatus(float x, float y, float w, float h) {
    const float S = s(), line = std::max(1.0f, std::round(S));
    panelGround(x, y, w, h);
    overlay_->rect(x, y, w, line, th().border);
    const float top = panelHeader(x, y + line, w, trn("{} problem", "{} problems", (long long)logicErrors_.size())) + 3 * S;
    const Input& in = window_->input();
    const float rowH = 19 * S;
    for (size_t i = 0; i < logicErrors_.size(); ++i) {
        const LogicError& e = logicErrors_[i];
        const float ry = top + (float)i * rowH;
        if (ry + rowH > y + h) break;
        const bool hot = !dividerBusy() && in.mouseX() >= x && in.mouseX() < x + w && in.mouseY() >= ry && in.mouseY() < ry + rowH;
        if (hot) overlay_->rect(x + 2 * S, ry, w - 4 * S, rowH, th().hover);
        overlay_->rect(x + kPad * S, ry + 6 * S, 6 * S, 6 * S, th().error);
        overlay_->text(x + kPad * S + 14 * S, ry + 1 * S,
                      fitText(e.node ? trf("Node {}: {}", e.node, trText(e.text)) : trText(e.text), w - 2 * kPad * S - 14 * S, S), th().text, S);
        if (const Rune* rune = project_.findRune(runeOpen_); hot && in.wasMouseClicked() && e.line > 0 && rune && rune->isScript()) openCode().goTo(e.line - 1);
        if (hot && in.wasMouseClicked() && e.node) {
            if (const LogicNode* node = logicGraph().find(e.node)) {
                logicSelected_ = e.node;
                logicX_ = node->x - 200;
                logicY_ = node->y - 150;
            }
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Templates
// ---------------------------------------------------------------------------------------------------------------------
// The values that fit the built-in look of a structure template (Project::structurePreset): everything the base type
// knows except what the user chose about its look – name, folder, size, colors, model and custom properties stay
void Editor::applyStructurePreset(AssetTemplate& t) {
    const AssetTemplate preset =
        Project::structurePreset(t.name, (StructureLook)std::clamp((int)t.value("look"), 0, kStructureLooks - 1));
    for (const TemplateProperty& p : preset.properties) {
        if (p.name == "size" || p.name == "glow_color" || p.name == "model" || p.name == "look") continue;
        t.set(p.name, p.value);
        t.setText(p.name, p.text);
    }
    projectChanged();
}

// A template of a package: its values to read, and how to change it. The preview beside it is that of any template
bool Editor::drawPackageTemplate(const AssetTemplate& t, float x, float& y, float w) {
    const float S = s(), rowH = kRowH * S, gap = 6 * S, labelW = 170 * S;
    const std::string name = t.name, package = name.substr(1, name.find('/') - 1);
    overlay_->text(x, y, fitText(name, w, S), th().text, S, true, FontStyle::Bold);
    y += 24 * S;
    y += wrappedText(*overlay_, x, y, w,
                     trf("It belongs to the package {} and is only shown here. \"Make it my own\" puts one into the project that "
                         "stands in for it: it says only what you change, and everything that names this one - also in the "
                         "package - means yours.", package),
                     th().textDim, S * 0.9f) + gap;
    if (ui_->button(tr("Make it my own"), x, y, w, rowH)) {
        if (const std::string own = takePackageTemplate(name); !own.empty()) openTab(Workspace::Templates, own);
        return true;
    }
    y += rowH + gap;
    const BaseTypeDef* type = t.def();
    auto word = [&](const std::string& english) { return t.type ? typeText(english) : tr(english); };
    auto row = [&](const std::string& label, const std::string& value) {
        overlay_->text(x, y, fitText(label, labelW - gap, S), th().textDim, S);
        overlay_->text(x + labelW, y, fitText(value, w - labelW, S), th().text, S);
        y += 20 * S;
    };
    std::string heading; // of the next value shown
    for (const TemplateProperty& p : t.properties) {
        const PropertyDef* def = nullptr;
        for (const PropertyDef& d : type ? std::span<const PropertyDef>(type->properties) : std::span<const PropertyDef>())
            if (d.key == p.name) def = &d;
        if (def && !def->section.empty()) heading = def->section;
        if (def && !fieldShown(t, *def)) continue;
        if (def && !heading.empty()) {
            y += gap;
            overlay_->text(x, y, word(std::exchange(heading, {})), th().text, S, true, FontStyle::Bold);
            y += 22 * S;
        }
        if (!def) row(p.name, numberText(p.value));
        else if (propertyHasText(def->kind) && Overlay::textWidth(p.text, S) > w - labelW) { // (longer than a row: all of it)
            overlay_->text(x, y, fitText(word(def->name), labelW - gap, S), th().textDim, S);
            y += std::max(20 * S, wrappedText(*overlay_, x + labelW, y, w - labelW, p.text, th().text, S));
        } else if (propertyHasText(def->kind)) row(word(def->name), p.text.empty() ? "-" : p.text);
        else if (def->kind == PropertyKind::Flag) row(word(def->name), p.value != 0 ? tr("Yes") : tr("No"));
        else if (def->kind == PropertyKind::Choice && !def->options.empty())
            row(word(def->name), word(def->options[std::min((size_t)std::max(p.value, 0.0), def->options.size() - 1)].name));
        else if (def->kind == PropertyKind::Color) {
            const uint32_t rgb = (uint32_t)std::clamp(p.value, 0.0, 16777215.0);
            overlay_->rect(x + labelW + 70 * S, y + 2 * S, 34 * S, 14 * S, rgb << 8 | 0xFF);
            row(word(def->name), colorText(rgb));
        } else row(word(def->name), numberText(p.value) + (def->unit.empty() ? "" : " " + def->unit));
    }
    return false;
}

// Preview of a race or a figure: it stands, walks, runs, strikes and jumps in turn, in the shirts of the players one
// after the other (so all its colors are seen); a vehicle stands with its driver. The camera circles slowly
void Editor::drawFigurePreview(const AssetTemplate& t) {
    previewMesh_ = {};
    previewToon_ = {};
    previewModels_.clear();
    const auto figures = t.base == "figure" ? Project::figureCatalogOf({&t, 1}) : nullptr;
    const auto races = t.base == "race" ? Project::raceCatalogOf({&t, 1}) : nullptr;
    if (!figures && !races) return;
    const FigureShape& shape = figures ? figures->figures.front().shape : races->races.front().shape;
    const uint8_t look = figures ? figures->figures.front().look : kFigurePerson;
    constexpr float kRound = 11.0f; // s until it begins anew
    const float at = std::fmod((float)time_, kRound);
    PlayerPose pose;
    pose.shape = &shape;
    pose.look = (uint8_t)((long long)(time_ / kRound) % kPlayerColorCount);
    pose.shirtColor = kPlayerColors[pose.look];
    PlayerAnimation& a = pose.animation;
    a.time = (float)time_;
    if (at >= 2.0f && at < 7.5f) { // (steps per second as a player walks and runs)
        const float running = smoothstep(4.8f, 5.2f, at);
        a.move = std::min(smoothstep(2.0f, 2.3f, at), 1.0f - smoothstep(7.2f, 7.5f, at));
        a.run = running;
        a.phase = std::remainder((at - 2.0f) * 13.6f + std::max(0.0f, at - 5.0f) * 3.4f, 2.0f * kPi);
    } else if (at >= 8.0f && at < 8.0f + kChopInterval)
        a.chop = at - 8.0f;
    else if (at >= 9.6f && at < 10.4f)
        a.air = std::sin((at - 9.6f) / 0.8f * kPi);
    pose.feet = {0, a.air * 0.45f, 0};
    float tall = nameTagHeight(shape), wide = 0.75f * tall;
    const std::string file = t.base == "figure" ? t.text("model") : std::string();
    if (const int index = file.empty() ? -1 : projectModelIndex(file); index >= 0 && look == kFigurePerson) {
        MonsterPose still; // (a model of its own: at rest, its joints move in the game)
        still.style.modelIndex = index;
        previewModels_.push_back(monsterModelInstance(still));
    } else if (isVehicleFigure(look)) {
        CarLook wheels;
        wheels.steer = 0.35f * std::sin((float)time_ * 0.8f);
        pose.feet = {};
        appendVehicleModel(previewMesh_, &previewToon_, look, {}, 0, pose.shirtColor, wheels, pose);
        tall = 1.6f, wide = look == kFigureCar ? 4.4f : 3.0f;
    } else if (look == kFigureSprout) {
        appendSproutFigure(previewToon_, pose.feet, 0, a);
        tall = 1.7f, wide = 1.3f;
    } else
        appendPlayerModel(previewMesh_, pose);
    const float angle = 0.5f + (float)time_ * 0.25f, half = std::max(0.62f * tall, 0.55f * wide * previewH_ / previewW_);
    const float distance = half * std::max(1.0f, previewH_ / previewW_ * 0.75f) / std::tan(radians(17.5f)) + 0.2f * wide;
    const Vec3 target{0, 0.5f * tall, 0};
    previewCamera_ = {};
    previewCamera_.position = target + Vec3{std::sin(angle) * distance, 0.12f * distance, -std::cos(angle) * distance};
    const Vec3 dir = target - previewCamera_.position;
    previewCamera_.yaw = std::atan2(dir.x, -dir.z);
    previewCamera_.pitch = std::atan2(dir.y, std::hypot(dir.x, dir.z));
    previewCamera_.fovYDegrees = 35.0f;
}

void Editor::drawTemplatesWorkspace() {
    const float S = s(), W = (float)window_->clientWidth();
    const float top = contentTop(), H = contentBottom(), rowH = kRowH * S, gap = 6 * S;
    const float line = std::max(1.0f, std::round(S)), unitsW = W / S;
    const Input& in = window_->input();
    // The template of the active tab (its name may have changed in another way, e.g. by a script)
    if (activeTab_ < tabs_.size() && tabs_[activeTab_].kind == Workspace::Templates)
        templateSelected_ = project_.templateIndex(tabs_[activeTab_].name);
    // Three areas side by side: list of the templates | values | look with the preview (if there is room). The edges
    // between them can be dragged. The renderer draws the preview – the UI area stays free there
    divider(TemplatesList, true, std::round(size_[TemplatesList] * S), top, H, 1, 170, unitsW - 620);
    const float listW = std::round(size_[TemplatesList] * S);
    const float y0 = top + std::round(kHeaderH * S); // below the title strips
    if (const std::vector<std::string> fields = shareFields(); std::ranges::find(fields, sharesShown_) == fields.end()) sharesShown_.clear();
    if (!sharesShown_.empty()) { // the weights of all templates instead of the form of one
        previewW_ = previewH_ = 0;
        previewSurfaces_.clear();
        int gameX = (int)W, gameY = 0, gameW = 0, gameH = 0;
        if (playsBesideTemplates()) playedCorner(gameX, gameY, gameW, gameH);
        overlay_->rect(0, y0, (float)gameX, H - y0, th().panel);
        overlay_->rect((float)gameX, (float)(gameY + gameH), W - (float)gameX, H - (float)(gameY + gameH), th().panel);
        panelHeader(listW, top, W - listW, trf("Overview: {}", typeText(sharesShown_)));
        overlay_->rect(listW - line, top, line, H - top, th().border);
        if (drawTemplateList(0, top, listW - line, H - top)) return;
        drawShares(listW + 20 * S, y0 + 14 * S, std::min((float)gameX - listW - 40 * S, 1040 * S), H - y0 - 24 * S);
        return;
    }
    divider(TemplatesValues, true, std::round((size_[TemplatesList] + size_[TemplatesValues]) * S), top, H, 1, 300,
            unitsW - size_[TemplatesList] - 290);
    const float valuesEnd = listW + std::round(size_[TemplatesValues] * S);
    const float x = listW + 20 * S, fieldW = valuesEnd - x - 56 * S;
    const float lookX = valuesEnd + 20 * S, lookW = W - lookX - 20 * S;
    const bool chosen = templateSelected_ >= 0 && (size_t)templateSelected_ < project_.templates.size();
    const BaseTypeDef* type = chosen ? project_.templates[(size_t)templateSelected_].def() : nullptr;
    int lookRows = 0;
    if (type)
        for (const PropertyDef& d : type->properties) lookRows += d.look ? 1 : 0;
    const bool ownType = chosen && project_.templates[(size_t)templateSelected_].type; // (no look the engine knows: its table)
    auto word = [&](const std::string& english) { return ownType ? typeText(english) : tr(english); };
    const bool twoColumns = !ownType && lookRows > 0 && lookW >= 250 * S;
    previewW_ = previewH_ = 0;
    previewSurfaces_.clear();
    previewToon_ = {};
    int gameX = 0, gameY = 0, gameW = 0, gameH = 0;
    const bool besideGame = playsBesideTemplates(); // (played in the editor: the game where the preview is)
    if (besideGame) playedCorner(gameX, gameY, gameW, gameH);
    const float lookTop = (float)(gameY + gameH); // (only beside the game)
    if (twoColumns && !besideGame) {
        previewX_ = std::round(lookX);
        previewY_ = std::round(y0 + 16 * S);
        previewW_ = std::round(lookW);
        previewH_ = std::round(std::clamp(H - previewY_ - (float)(lookRows + 1) * (rowH + gap) - 70 * S, 120 * S, lookW * 1.15f));
    }
    if (previewW_ > 0) { // ground around the preview
        overlay_->rect(0, y0, previewX_, H - y0, th().panel);
        overlay_->rect(previewX_ + previewW_, y0, W - previewX_ - previewW_, H - y0, th().panel);
        overlay_->rect(previewX_, y0, previewW_, previewY_ - y0, th().panel);
        overlay_->rect(previewX_, previewY_ + previewH_, previewW_, H - previewY_ - previewH_, th().panel);
        const float b = std::max(1.0f, S); // frame
        overlay_->rect(previewX_ - b, previewY_ - b, previewW_ + 2 * b, b, th().border);
        overlay_->rect(previewX_ - b, previewY_ + previewH_, previewW_ + 2 * b, b, th().border);
        overlay_->rect(previewX_ - b, previewY_, b, previewH_, th().border);
        overlay_->rect(previewX_ + previewW_, previewY_, b, previewH_, th().border);
    } else if (besideGame) { // ground around its picture
        overlay_->rect(0, y0, (float)gameX, H - y0, th().panel);
        overlay_->rect((float)gameX, lookTop, W - (float)gameX, H - lookTop, th().panel);
        overlay_->rect((float)gameX, lookTop, W - (float)gameX, line, th().border);
    } else {
        overlay_->rect(0, y0, W, H - y0, th().panel);
    }
    panelHeader(0, top, listW - line, tr("Templates"));
    panelHeader(listW, top, valuesEnd - listW - line, tr("Properties"));
    panelHeader(valuesEnd, top, W - valuesEnd, besideGame ? tr("The running game") : ownType ? typeText(type->name) : tr("Look"));
    overlay_->rect(listW - line, top, line, H - top, th().border);
    overlay_->rect(valuesEnd - line, top, line, H - top, th().border);

    // Left: list of the templates (a click opens one in its tab)
    if (drawTemplateList(0, top, listW - line, H - top)) return;

    // Right: properties of the selected template
    if (!chosen) return;
    AssetTemplate& t = project_.templates[(size_t)templateSelected_];
    float y = y0 + 14 * S;
    // Longer than the area (a structure has many values, a large interface shows few rows): it scrolls.
    // The title strip is drawn once more at the end, above what has scrolled under it; the status bar covers the bottom
    const float valuesTop = y;
    scrollArea(templateScroll_, templateHeight_ + (valuesTop - y0) + 8 * S, listW, y0, valuesEnd - listW - kGrip, H - y0);
    y -= templateScroll_;
    struct Finish { // on every way out: remember the height, cover the strip
        Editor& editor;
        const float& y;
        float top, scroll, x, yStrip, w;
        ~Finish() {
            editor.templateHeight_ = y + scroll - top + 40 * editor.s();
            editor.panelHeader(x, yStrip, w, tr("Properties"));
        }
    } finish{*this, y, valuesTop, templateScroll_, listW, top, valuesEnd - listW - line};
    overlay_->text(x, y, trf("Template ({})", type ? word(type->name) : t.base), th().text, 1.2f * S, true, FontStyle::Bold);
    y += 32 * S;
    const bool theirs = t.ofPackage(); // (one of a package: only to read)
    if (theirs && drawPackageTemplate(t, x, y, fieldW)) return;
    if (!t.replaces.empty())
        y += wrappedText(*overlay_, x, y, fieldW,
                         t.theirs ? trf("Stands in for {}: whoever names that one means this template. What is not changed here "
                                        "stays as in the package.", t.replaces)
                                  : trf("Stands in for {}, which is missing in the packages of this project.", t.replaces),
                         t.theirs ? th().textDim : th().error, S * 0.9f) + 2 * gap;
    // (taken over with Enter or when leaving the field; nodes that name it follow along, and its tab)
    if (std::string name; !theirs && nameField(tr("Name"), t.name, name, x, y, fieldW, rowH, 150 * S)) {
        renameTemplate(t.name, name);
        return;
    }
    if (!theirs) y += rowH + 2 * gap;
    if (ownType && !theirs) { // its picture on top, if it has one
        for (const PropertyDef& d : type->properties)
            if (const std::string image = d.kind == PropertyKind::Image ? t.text(d.key) : std::string(); !image.empty()) {
                if (const float shown = drawTypeImage(image, x, y, fieldW, 120 * S); shown > 0) y += shown + 2 * gap;
                break;
            }
    }
    if (!theirs) {
        overlay_->text(x, y, ownType ? tr("Values (read by the runes and scripts of the project)") : tr("Properties of the base type (used by the engine)"),
                       th().text, S, true, FontStyle::Bold);
        y += 24 * S;
    }
    auto defOf = [&](const TemplateProperty& p) -> const PropertyDef* {
        if (type)
            for (const PropertyDef& d : type->properties)
                if (p.name == d.key) return &d;
        return nullptr;
    };
    // Number with the unit behind it; the explanation appears when the mouse is on the row (drawn at the bottom)
    const PropertyDef* hint = nullptr;
    float hintX = 0, hintY = 0;
    auto numberRow = [&](TemplateProperty& p, const PropertyDef* def, float rx, float ry, float rw, float labelUnits) {
        float number = (float)p.value;
        // (remembered by template and property: a base type may have several "Length", each below its own heading)
        if (numberField(def ? word(def->name) : p.name, number, rx, ry, rw, rowH, labelUnits, t.name + "/" + p.name)) {
            p.value = def ? std::clamp((double)number, def->min, def->max) : (double)number;
            projectChanged();
        }
        if (def && !def->share.empty()) overlay_->text(rx + rw + 8 * S, ry + 4 * S, shareText(p.value, def->share), th().textDim, S * 0.9f);
        else if (def && def->unit[0]) overlay_->text(rx + rw + 8 * S, ry + 4 * S, def->unit, th().textDim, S * 0.9f);
        if (def && in.mouseX() >= rx && in.mouseX() < rx + rw && in.mouseY() >= ry && in.mouseY() < ry + rowH) {
            hint = def;
            hintX = rx;
            hintY = ry + rowH + 2 * S;
        }
    };
    // One of the options of a property (a look, the grid ...): a drop-down row. Returns true when another was chosen
    auto optionRow = [&](TemplateProperty& p, const PropertyDef& def, float rx, float ry, float rw) {
        const int at = std::clamp((int)p.value, 0, (int)def.options.size() - 1);
        std::vector<DropItem> options;
        for (size_t k = 0; k < def.options.size(); ++k)
            options.push_back({.value = std::to_string(k), .label = word(def.options[k].name)});
        std::string chosen;
        if (!dropRow(std::format("option {} {}", t.name, def.key), word(def.name), word(def.options[(size_t)at].name),
                     std::to_string(at), std::move(options), rx, ry, rw, rowH, chosen) ||
            chosen == std::to_string(at))
            return false;
        p.value = std::clamp(std::stoi(chosen), 0, (int)def.options.size() - 1);
        projectChanged();
        return true;
    };
    // Colors a player may have (PropertyKind::Colors): a text field and behind it the colors read from it
    auto colorsRow = [&](TemplateProperty& p, const PropertyDef& def, float rx, float ry, float rw, float labelUnits) {
        const std::string key = t.name + "/" + p.name;
        const bool editing = editLabel_ == key;
        const FigureColors colors = figureColorsOf(editing ? editText_ : p.text);
        const float cell = 16 * S, swatches = 4 * (cell + 3 * S);
        std::string text = editing ? editText_ : p.text;
        const std::string shown = text;
        const bool enter = ui_->textField(word(def.name), text, 90, rx, ry, rw - swatches, rowH, labelUnits * S);
        if (text != shown) {
            editLabel_ = key;
            editText_ = text;
        }
        // (taken over with Enter or when leaving the field, written as colors are written everywhere)
        if (editLabel_ == key && (enter || (!ui_->fieldFocused() && editing))) {
            const std::string typed = figureColorsText(figureColorsOf(std::exchange(editText_, std::string())));
            editLabel_.clear();
            if (!typed.empty() && typed != p.text) p.text = typed, projectChanged();
        }
        for (int i = 0; i < colors.count; ++i) { // (eight at most: two rows of four)
            const float size = colors.count > 4 ? (rowH - 3 * S) * 0.5f : cell;
            const float cx = rx + rw - swatches + 6 * S + (float)(i % 4) * (cell + 3 * S);
            const float cy = colors.count > 4 ? ry + (float)(i / 4) * (size + 3 * S) : ry + (rowH - cell) * 0.5f;
            overlay_->rect(cx, cy, cell, size, (colors.colors[(size_t)i] << 8) | 0xFF);
        }
        if (in.mouseX() >= rx && in.mouseX() < rx + rw && in.mouseY() >= ry && in.mouseY() < ry + rowH) {
            hint = &def;
            hintX = rx;
            hintY = ry + rowH + 2 * S;
        }
    };
    // Beside a value: the search has led here (for a moment), and while a match runs whether it acts there
    auto markRow = [&](const TemplateProperty& p, float rx, float ry, float rw) {
        if (templateJump_ == p.name && time_ - templateJumpAt_ < 2.0) {
            if (std::exchange(templateJumps_, false) && rx < valuesEnd) templateScroll_ = std::max(0.0f, ry + templateScroll_ - valuesTop - (H - y0) * 0.3f);
            const float gone = (float)std::clamp((time_ - templateJumpAt_ - 1.2) / 0.8, 0.0, 1.0);
            overlay_->rect(rx - 6 * S, ry - 3 * S, rw + 12 * S, rowH + 6 * S, (th().accent & 0xFFFFFF00u) | (uint32_t)(0x60 * (1 - gone)));
        }
        drawPlayedMark(playedState(t, p), rx - 12 * S, ry, rowH);
    };
    std::string heading; // of the next value shown (PropertyDef::section)
    int removeProperty = -1;
    bool own = false;
    for (size_t i = 0; !theirs && i < t.properties.size(); ++i) {
        TemplateProperty& p = t.properties[i];
        const PropertyDef* def = defOf(p);
        if (def && !def->section.empty()) heading = def->section;
        if (def && def->look && twoColumns) continue; // stands next to the preview
        if (def && !fieldShown(t, *def)) continue;
        if (def && !heading.empty()) {
            y += gap;
            overlay_->text(x, y, word(heading), th().textDim, S, true, FontStyle::Bold);
            y += 22 * S;
            heading.clear();
        }
        if (!def && !own) { // the custom ones from here
            own = true;
            y += gap;
            overlay_->text(x, y, tr("Custom properties (read by the logic)"), th().text, S, true,
                          FontStyle::Bold);
            y += 24 * S;
        }
        markRow(p, x, y, fieldW);
        auto hover = [&](float rowY) {
            if (in.mouseX() >= x && in.mouseX() < x + fieldW && in.mouseY() >= rowY && in.mouseY() < rowY + rowH) {
                hint = def;
                hintX = x;
                hintY = rowY + rowH + 2 * S;
            }
        };
        if (def && def->kind == PropertyKind::Color && (ownType || !def->look)) {
            uint32_t rgb = (uint32_t)std::clamp(p.value, 0.0, 16777215.0);
            if (colorField(word(def->name), rgb, x, y, fieldW, rowH, 150)) p.value = rgb, projectChanged();
            hover(y);
            y += rowH + gap;
            continue;
        }
        if (def && def->kind == PropertyKind::Choice) { // one of its options
            optionRow(p, *def, x, y, fieldW);
            hover(y);
            y += rowH + gap;
            continue;
        }
        if (def && def->kind == PropertyKind::Flag) { // yes or no
            if (ui_->checkbox(word(def->name), p.value != 0, x, y, fieldW, rowH)) {
                p.value = p.value != 0 ? 0 : 1;
                projectChanged();
            }
            hover(y);
            y += rowH + gap;
            continue;
        }
        if (def && def->kind == PropertyKind::Colors) {
            colorsRow(p, *def, x, y, fieldW, 150);
            y += rowH + gap;
            continue;
        }
        if (def && def->kind == PropertyKind::Text) { // free text (what it costs, what it serves as)
            std::string text = p.text;
            ui_->textField(word(def->name), text, 120, x, y, fieldW, rowH, 150 * S);
            if (text != p.text) {
                p.text = text;
                projectChanged();
            }
            // What names items: say so if one does not exist in the project
            std::string problem;
            const std::string_view key(def->key);
            const auto items = project_.itemNames();
            if (key == "cost" || key == "needs") Project::parseIngredients(p.text, items, key == "cost" ? 2 : kMaxRecipeNeeds, &problem);
            else if ((key == "result" || key == "item") && !p.text.empty() &&
                     std::ranges::none_of(items, [&](const auto& item) { return item.first == p.text; }))
                problem = std::format("the item \"{}\" does not exist", p.text);
            if (!problem.empty()) overlay_->text(x, y + rowH, problem, th().error, S * 0.85f), y += 16 * S;
            hover(y);
            y += rowH + gap;
            continue;
        }
        if (def && def->kind == PropertyKind::Image) { // an image file of the project (its folder "images")
            std::vector<DropItem> options;
            options.push_back({.value = std::string(), .label = tr("(none)")});
            bool known = p.text.empty();
            for (const std::string& name : projectImages()) {
                if (name.ends_with(".pix")) continue; // (pixel pictures are for maps in 2D)
                options.push_back({.value = name});
                known |= name == p.text;
            }
            std::string chosen;
            if (dropRow(std::format("image {} {}", t.name, def->key), word(def->name),
                        p.text.empty() ? tr("(none)") : known ? p.text : p.text + " ?", p.text, std::move(options), x, y, fieldW,
                        rowH, chosen, !known, {}, "images " + project_.name) &&
                chosen != p.text) {
                p.text = chosen;
                projectChanged();
            }
            // A small picture beside the row; a click looks at it large
            if (const float tx = x + fieldW + 8 * S; !p.text.empty() && drawImageThumb(p.text, tx, y, rowH, rowH) &&
                                                     in.mouseX() >= tx && in.mouseX() < tx + rowH && in.mouseY() >= y &&
                                                     in.mouseY() < y + rowH && in.wasMouseClicked())
                openMediaView(std::string(kImagesFolder) + "/" + p.text);
            hover(y);
            y += rowH + gap;
            continue;
        }
        if (def && (def->kind == PropertyKind::Template ||
                    (ownType && (def->kind == PropertyKind::Sound || def->kind == PropertyKind::Model || def->kind == PropertyKind::Scene)))) {
            // A sound, a model file or another template: chosen from what there is
            float rowY = y;
            const bool sound = def->kind == PropertyKind::Sound;
            if (pickName(word(def->name), p.text, fieldChoices(*def, t.name), tr("(none)").c_str(), x, rowY, fieldW,
                         std::format("field {} {}", t.name, def->key), {}, Icon::Count, false, sound))
                projectChanged();
            if (sound) playButton(p.text, x + fieldW + 8 * S, y, rowH);
            hover(y);
            y = rowY;
            continue;
        }
        if (def && def->kind == PropertyKind::Rune) {
            // The behavior of these enemies: a logic rune of the project (empty = as usual)
            float rowY = y;
            // (as wide as the fields above it: the column ends behind their units)
            if (runeChoice(word(def->name), p.text, RuneKind::Logic, tr("(as usual)").c_str(), x, rowY, fieldW)) projectChanged();
            if (in.mouseX() >= x && in.mouseX() < x + fieldW && in.mouseY() >= y && in.mouseY() < rowY) {
                hint = def;
                hintX = x;
                hintY = rowY;
            }
            y = rowY;
            continue;
        }
        numberRow(p, def, x, y, fieldW, 150);
        if (!def && ui_->button("x", x + fieldW + 8 * S, y, 24 * S, rowH)) removeProperty = (int)i;
        y += rowH + gap;
    }
    if (removeProperty >= 0) {
        t.properties.erase(t.properties.begin() + removeProperty);
        projectChanged();
    }
    if (!own && !theirs) {
        y += gap;
        overlay_->text(x, y, tr("Custom properties (read by the logic)"), th().text, S, true,
                      FontStyle::Bold);
        y += 24 * S;
    }
    if (!theirs) ui_->textField(tr("New"), newProperty_, 24, x, y, fieldW - 118 * S, rowH, 150 * S);
    if (!theirs && ui_->button(tr("Add"), x + fieldW - 110 * S, y, 110 * S, rowH) && !newProperty_.empty() && !t.find(newProperty_)) {
        t.set(newProperty_, 0);
        newProperty_.clear();
        projectChanged();
    }
    y += rowH + 3 * gap;
    if (!theirs && project_.templates.size() > 1 && ui_->button(tr("Delete template"), x, y, 160 * S, rowH)) {
        deleteTemplate(std::string(t.name)); // (nodes that name it now show an error)
        return;
    }

    // Next to it, for a type of the project: the table of all its templates or its fields
    const float tableY = (besideGame ? lookTop : y0) + 14 * S;
    if (ownType && type->package.empty() && lookW >= 200 * S && drawTypePanel(t.base, lookX, tableY, lookW, H - tableY - 26 * S)) return;

    // Next to it: preview (drawn by the renderer, see run) and the properties for the look
    if (twoColumns) {
        float ly = besideGame ? lookTop + 14 * S : previewY_ + previewH_ + 2 * gap;
        // Colors that fit the style (strong, not garish) – one click takes them over
        static constexpr uint32_t kSwatches[] = {0x4A3626, 0x2B2B30, 0x6B5A4A, 0x7A2E22, 0x4E6A2A, 0x2E4A5A, 0x8A7A3A,
                                                 0xC9C2B0, 0x5A3A6A, 0xF2B83E, 0x6FD8E8, 0xE0483A};
        const float labelW = 110 * S, hexW = labelW + 78 * S;
        for (TemplateProperty& p : t.properties) {
            const PropertyDef* def = defOf(p);
            if (!def || !def->look || theirs || !fieldShown(t, *def)) continue;
            markRow(p, lookX, ly, std::min(lookW, 330 * S));
            if (def->kind == PropertyKind::Colors) {
                colorsRow(p, *def, lookX, ly, std::min(lookW, 420 * S), 110);
                ly += rowH + gap;
                continue;
            }
            if (t.base == "enemy") { // only what the chosen look reads
                const std::string_view key(def->key);
                const bool brute = t.value("look", 0.0) > 0.5;
                if (brute ? key == "stoop" || key == "skin_color" || key == "hair_color" || key == "glowing_eyes"
                          : key == "antlers" || key == "growth_color")
                    continue;
            }
            if (def->kind == PropertyKind::Flag) {
                const float flagW = std::min(lookW, 330 * S);
                if (ui_->checkbox(word(def->name), p.value != 0, lookX, ly, flagW, rowH)) {
                    p.value = p.value != 0 ? 0 : 1;
                    projectChanged();
                }
                if (in.mouseX() >= lookX && in.mouseX() < lookX + flagW && in.mouseY() >= ly && in.mouseY() < ly + rowH) {
                    hint = def;
                    hintX = lookX;
                    hintY = ly + rowH + 2 * S;
                }
                ly += rowH + gap;
                continue;
            }
            if (def->kind == PropertyKind::Text) {
                std::string text = p.text;
                ui_->textField(word(def->name), text, 120, lookX, ly, std::min(lookW, 330 * S), rowH, 110 * S);
                if (text != p.text) {
                    p.text = text;
                    projectChanged();
                }
                if (in.mouseX() >= lookX && in.mouseX() < lookX + 110 * S && in.mouseY() >= ly && in.mouseY() < ly + rowH) {
                    hint = def;
                    hintX = lookX;
                    hintY = ly + rowH + 2 * S;
                }
                ly += rowH + gap;
                continue;
            }
            if (def->kind == PropertyKind::Model) {
                // Custom model: one of the .glb files in the project's "models" folder (empty = the built-in look)
                const std::filesystem::path dir = projectDirFor(project_.name) / "models";
                findModelChoices();
                // (without a file: the built-in model of the base type)
                const std::string builtIn = tr("(built-in)");
                std::vector<DropItem> options{{.value = std::string(), .label = builtIn}};
                for (const std::string& file : modelChoices_)
                    options.push_back({.value = file, .icon = kindIcon(AssetKind::ModelFile)});
                const bool known = p.text.empty() || std::ranges::find(modelChoices_, p.text) != modelChoices_.end();
                const std::string shown = p.text.empty() ? builtIn : known ? p.text : p.text + " ?";
                std::string chosen;
                if (dropRow(std::format("model {}", t.name), tr("Model"), shown, p.text, std::move(options), lookX, ly,
                            std::min(lookW, 330 * S), rowH, chosen, !known) &&
                    chosen != p.text) {
                    p.text = chosen;
                    projectChanged();
                    reloadProjectModels();
                }
                ly += rowH + gap;
                if (modelChoices_.empty() || (!p.text.empty() && projectModelIndex(p.text) < 0)) {
                    // Where the files belong (the path on its own line: it cannot be wrapped)
                    const bool missing = !p.text.empty();
                    ly += wrappedText(*overlay_, lookX, ly, lookW,
                                      missing ? trf("{} cannot be loaded. Is the file in this folder?", p.text)
                                              : tr("Custom models: put .glb files from Blender (glTF Binary, 1 = 1 m, foot "
                                                   "point at the origin, front = -Y in Blender) into this folder:"),
                                      missing ? th().error : th().textDim, S * 0.9f);
                    overlay_->text(lookX, ly, fitPath(utf8Of(dir), lookW, S * 0.8f), th().text, S * 0.8f);
                    ly += 18 * S + gap;
                } else if (!p.text.empty() && t.base != "detail")
                    ly += wrappedText(*overlay_, lookX, ly, lookW,
                                      tr("The model moves as a whole (without a skeleton); width, antlers and colors only "
                                         "apply to the built-in looks."), th().textDim, S * 0.9f) + gap;
                continue;
            }
            if (def->kind == PropertyKind::Choice) {
                // The built-in model, and a button that fills in what fits it: grid, box, cost ... (a wall, a bed)
                const float choiceW = std::min(lookW, 330 * S);
                optionRow(p, *def, lookX, ly, choiceW);
                ly += rowH + gap;
                if (std::string_view(def->key) == "look" && t.base == "structure") {
                    if (ui_->button(tr("Use the values that fit this look"), lookX, ly, choiceW, rowH)) {
                        applyStructurePreset(t);
                        return;
                    }
                    if (in.mouseX() >= lookX && in.mouseX() < lookX + choiceW && in.mouseY() >= ly && in.mouseY() < ly + rowH)
                        tip("structure-preset", tr("Use the values that fit this look"),
                            {{tr("Fills in what such a thing usually is: a wall stands on an edge of the grid with a box, "
                                 "health and a cost and players place it; a bed stands free, belongs to who placed it, "
                                 "they start at it and can lie in it. Name, size, colors and your own properties stay.")}});
                    ly += rowH + gap;
                }
                continue;
            }
            if (def->kind != PropertyKind::Color) {
                numberRow(p, def, lookX, ly, std::min(lookW, 230 * S), 110);
                ly += rowH + gap;
                continue;
            }
            // Color: "#RRGGBB" as a text field (typing goes into editText_ as with numberField), color field,
            // suggestions
            const uint32_t rgb = (uint32_t)std::clamp(p.value, 0.0, 16777215.0);
            const std::string& label = word(def->name);
            const bool editing = editLabel_ == label;
            std::string text = editing ? editText_ : colorText(rgb);
            const std::string shown = text;
            const bool enter = ui_->textField(label, text, 7, lookX, ly, hexW, rowH, labelW);
            if (text != shown) {
                editLabel_ = label;
                editText_ = text;
            }
            if (editLabel_ == label && (enter || (!ui_->fieldFocused() && editing))) {
                double parsed = 0;
                const std::string typed = editText_.starts_with('#') ? editText_ : "#" + editText_;
                editLabel_.clear();
                if (parseNumberText(typed, parsed) && parsed != p.value) {
                    p.value = parsed;
                    projectChanged();
                }
            }
            float sx = lookX + hexW + 6 * S;
            overlay_->rect(sx, ly, rowH, rowH, th().border);
            overlay_->rect(sx + S, ly + S, rowH - 2 * S, rowH - 2 * S, (rgb << 8) | 0xFF);
            sx += rowH + 10 * S;
            const float cell = 16 * S;
            for (uint32_t swatch : kSwatches) {
                if (sx + cell > lookX + lookW) break;
                const float cy = ly + (rowH - cell) * 0.5f;
                const bool hot = in.mouseX() >= sx && in.mouseX() < sx + cell && in.mouseY() >= cy && in.mouseY() < cy + cell;
                if (hot) overlay_->rect(sx - S, cy - S, cell + 2 * S, cell + 2 * S, th().accent);
                overlay_->rect(sx, cy, cell, cell, (swatch << 8) | 0xFF);
                if (hot && in.wasMouseClicked() && swatch != rgb) {
                    p.value = swatch;
                    editLabel_.clear();
                    projectChanged();
                }
                sx += cell + 3 * S;
            }
            if (in.mouseX() >= lookX && in.mouseX() < lookX + hexW && in.mouseY() >= ly && in.mouseY() < ly + rowH) {
                hint = def;
                hintX = lookX;
                hintY = ly + rowH + 2 * S;
            }
            ly += rowH + gap;
        }

        if (besideGame) { // (no preview: the renderer shows the game)
        } else if (t.base == "structure") { // a structure: it stands, the camera circles
            StructureDef look = Project::structureDefsOf({&t, 1}).front();
            look.modelIndex = look.model.empty() ? -1 : projectModelIndex(look.model);
            previewMesh_ = {};
            previewModels_.clear();
            // (the health of the preview falls and rises where the built-in crystal shows the damage)
            const bool  crystal = look.modelIndex < 0 && look.look == StructureLook::Crystal;
            const float health = crystal ? 0.5f + 0.5f * std::cos((float)time_ * 0.4f) : 1.0f;
            StructureView shown; // at the origin of the studio, on flat ground
            shown.maxHealth = (uint16_t)look.health;
            shown.health = (uint16_t)std::lround((look.health > 0 ? health : 1.0f) * (float)look.health);
            shown.grid = look.inGrid();
            appendStructure(previewMesh_, previewModels_, look, shown, nullptr,
                            {.time = (float)time_, .owner = linearColorFromHex(0xB8402C)});
            const float tall = std::max(look.height, 1.0f);
            const float angle = 0.5f + (float)time_ * 0.25f;
            const float distance = (2.2f * tall + 2.0f * look.radius) * std::max(1.0f, previewH_ / previewW_);
            const Vec3 target{0, tall * 0.45f, 0};
            previewCamera_ = {};
            previewCamera_.position = target + Vec3{std::sin(angle) * distance, tall * 0.25f, -std::cos(angle) * distance};
            const Vec3 dir = target - previewCamera_.position;
            previewCamera_.yaw = std::atan2(dir.x, -dir.z);
            previewCamera_.pitch = std::atan2(dir.y, std::hypot(dir.x, dir.z));
            previewCamera_.fovYDegrees = 35.0f;
        } else if (t.base == "plant") {
            // A plant: all the shapes its values grow side by side, the camera circles. They take the place of the trees
            // of the scene in the renderer until that is shown again (treeModelsUploaded_)
            previewMesh_ = {};
            previewModels_.clear();
            PlantDef plant = Project::plantDefOf(t);
            if (previewPlant_ != plant) {
                PlantCatalog one;
                one.plants = {plant};
                one.finish();
                TreeData grown = buildTreeData({}, one, scene_ ? scene_->seed : 1337u);
                const float apart = 1.6f * std::ranges::max(grown.models, {}, &TreeModelRanges::crownRadius).crownRadius + 0.5f;
                previewTall_ = std::ranges::max(grown.models, {}, &TreeModelRanges::height).height;
                previewWide_ = 0.5f * apart * (float)grown.models.size();
                for (size_t i = 0; i < grown.models.size(); ++i)
                    grown.trees.push_back({((float)i - 0.5f * (float)(grown.models.size() - 1)) * apart, 0, 0, 0, 1, 0.5f, (uint32_t)i});
                renderer_.uploadTrees(grown);
                previewPlant_ = std::move(plant);
                treeModelsUploaded_ = false;
            }
            const float aspect = previewW_ / std::max(previewH_, 1.0f), fov = 35.0f;
            const float half = std::max(0.55f * previewTall_, std::max(previewWide_, 1.0f) / aspect);
            const float angle = 0.35f * std::sin((float)time_ * 0.3f), distance = half / std::tan(radians(fov * 0.5f)) + previewWide_ * 0.4f;
            const Vec3 target{0, 0.5f * previewTall_, 0};
            previewCamera_ = {};
            previewCamera_.position = target + Vec3{std::sin(angle) * distance, 0.1f * distance, -std::cos(angle) * distance};
            const Vec3 dir = target - previewCamera_.position;
            previewCamera_.yaw = std::atan2(dir.x, -dir.z);
            previewCamera_.pitch = std::atan2(dir.y, std::hypot(dir.x, dir.z));
            previewCamera_.fovYDegrees = fov;
        } else if (t.base == "detail") {
            // A detail: some pieces side by side, from the smallest to the largest
            previewMesh_ = {};
            previewModels_.clear();
            const DetailDef detail = Project::detailDefOf(t);
            if (previewDetail_.empty() || previewDetail_.details[0].model != detail.model)
                previewDetail_ = loadDetails({detail}, projectDirFor(project_.name) / "models", &materials_, &project_);
            appendDetailPreview(previewMesh_, detail, &previewDetail_.models[0]);
            float wide = 0.1f, tall = 0.1f; // m from the middle, above the ground
            for (const Vertex& v : previewMesh_.vertices)
                wide = std::max(wide, std::abs(v.position.x)), tall = std::max(tall, v.position.y);
            const float fov = 35.0f, half = std::max(0.7f * tall, 1.1f * wide / (previewW_ / std::max(previewH_, 1.0f)));
            const float distance = half / std::tan(radians(fov * 0.5f)) + detail.sizeMax;
            const float angle = 0.35f * std::sin((float)time_ * 0.3f);
            const Vec3 target{0, 0.45f * tall, 0};
            previewCamera_ = {};
            previewCamera_.position = target + Vec3{std::sin(angle) * distance, 0.35f * distance, -std::cos(angle) * distance};
            const Vec3 dir = target - previewCamera_.position;
            previewCamera_.yaw = std::atan2(dir.x, -dir.z);
            previewCamera_.pitch = std::atan2(dir.y, std::hypot(dir.x, dir.z));
            previewCamera_.fovYDegrees = fov;
        } else if (t.base == "material") {
            // A material: a block of 2 m with a ball on it, both covered with it, the camera circles. A plate of the
            // tile size shows there as large as on any shape of a map
            previewMesh_ = {};
            previewModels_.clear();
            if (const int index = materials_.find(t.name); index >= 0) {
                const MaterialLook& look = materials_.looks[(size_t)index];
                appendSurfaceShape(previewSurfaces_, {.halfWidth = 1, .halfLength = 1, .bottom = 0, .top = {2, 2, 2, 2}}, look, {});
                appendSurfaceShape(previewSurfaces_, {.bottom = 2, .radius = 0.6f}, look, {});
                previewSurfaces_.parts.push_back({(uint32_t)index, 0, (uint32_t)previewSurfaces_.indices.size()});
            }
            const float angle = 0.5f + (float)time_ * 0.25f, distance = 9.0f * std::max(1.0f, previewH_ / previewW_);
            const Vec3 target{0, 1.5f, 0};
            previewCamera_ = {};
            previewCamera_.position = target + Vec3{std::sin(angle) * distance, 1.6f, -std::cos(angle) * distance};
            const Vec3 dir = target - previewCamera_.position;
            previewCamera_.yaw = std::atan2(dir.x, -dir.z);
            previewCamera_.pitch = std::atan2(dir.y, std::hypot(dir.x, dir.z));
            previewCamera_.fovYDegrees = 35.0f;
            if (t.text("color_map").empty() && projectImages().empty())
                overlay_->textCentered(previewX_ + previewW_ * 0.5f, previewY_ + 8 * S,
                                       fitText(tr("Drop image files (PNG, JPG) onto the window to add them to the project"),
                                               previewW_ - 16 * S, S * 0.9f),
                                       th().textDim, S * 0.9f);
        } else if (t.base == "item") {
            // An item: no scene – its icon as in the bag, large, in the area of the preview
            overlay_->rect(previewX_, previewY_, previewW_, previewH_, th().ui.field);
            const float px = std::max(1.0f, std::floor(std::min(previewW_, previewH_) * 0.5f / (float)kItemIconPixels));
            const float size = px * (float)kItemIconPixels;
            drawItemIcon(*overlay_, Project::itemDefOf(t), std::round(previewX_ + (previewW_ - size) * 0.5f),
                         std::round(previewY_ + (previewH_ - size) * 0.5f), px);
            previewW_ = previewH_ = 0; // (the renderer draws nothing there)
        } else if (t.base == "race" || t.base == "figure") {
            drawFigurePreview(t);
        } else if (t.base == "enemy") {
        // Model of the preview: walks a few steps, winds up and strikes – so you see it in motion
        MonsterDef look = Project::monsterDefsOf({&t, 1}).front();
        look.style.modelIndex = look.style.model.empty() ? -1 : projectModelIndex(look.style.model);
        MonsterPose pose;
        pose.style = look.style;
        pose.time = (float)time_;
        const float cycle = std::fmod((float)time_, 6.5f);
        pose.move = cycle < 3.6f ? 1.0f : 0.0f;
        pose.walk = cycle * 4.2f;
        pose.attack = cycle >= 4.2f && cycle < 4.2f + kMonsterAttackSeconds ? cycle - 4.2f : -1.0f;
        previewMesh_ = {};
        previewModels_.clear();
        if (pose.style.modelIndex >= 0) previewModels_.push_back(monsterModelInstance(pose));
        else appendMonsterModel(previewMesh_, pose);
        // The camera circles slowly; distance so that wide and large enemies fit into the picture too
        const float size = look.style.scale;
        const float reach = std::max(1.0f, 0.6f + 0.4f * look.style.width) * std::max(1.0f, 0.8f + 0.2f * look.style.antlers);
        const float angle = 0.5f + (float)time_ * 0.25f, distance = 4.3f * size * reach * std::max(1.0f, previewH_ / previewW_);
        const Vec3 target{0, 1.15f * size, 0};
        previewCamera_ = {};
        previewCamera_.position = target + Vec3{std::sin(angle) * distance, 0.5f * size, -std::cos(angle) * distance};
        const Vec3 dir = target - previewCamera_.position;
        previewCamera_.yaw = std::atan2(dir.x, -dir.z);
        previewCamera_.pitch = std::atan2(dir.y, std::hypot(dir.x, dir.z));
        previewCamera_.fovYDegrees = 35.0f;
        } // (enemy)
    }

    hint_ = !besideGame ? tr("The preview shows the template as it looks in the game  ·  mouse on a value: what it does")
            : playedLeft_ > 0
                ? trn("Values act in the running game at once  ·  {} change comes with the next start of the game",
                      "Values act in the running game at once  ·  {} changes come with the next start of the game", (long long)playedLeft_)
                : tr("Values act in the running game at once  ·  it has keys and mouse while the mouse is over its picture");
    figures_ = trn("{} template", "{} templates", (long long)project_.templates.size());
    // Explanation of the row under the mouse (above everything)
    if (hint && hint->help[0]) {
        // (a number: with the range it may have)
        const std::string help = trf("{} ({} to {})", word(hint->help), numberText(hint->min), numberText(hint->max));
        const std::string shownHelp = hint->kind != PropertyKind::Number ? word(hint->help) : help;
        const float tw = Overlay::textWidth(shownHelp, S * 0.9f) + 12 * S;
        hintX = std::min(hintX, W - tw - 4 * S);
        overlay_->rect(hintX, hintY, tw, 20 * S, th().tooltip);
        overlay_->outline(hintX, hintY, tw, 20 * S, line, th().ui.fieldBorder);
        overlay_->text(hintX + 6 * S, hintY + 3 * S, shownHelp, th().text, S * 0.9f);
    }
}
