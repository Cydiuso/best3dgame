// Project selection (the page the editor starts with, in a small window of its own like the launchers of other
// engines), the pictures of the projects, and the list of the scenes of the workspace Scene.
//
// As in the project browsers of Unreal, Unity Hub and Godot: first you choose what you work on, everything else –
// scenes, logic, templates – belongs to the open project. The projects are cards with a picture and their name; a
// right click on one offers what can be done with it, an image file dropped onto it becomes its picture. A folder dropped
// onto the window is added to the list if it holds a project, otherwise it becomes the folder of the projects.
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>

#include "core/Log.h"
#include "core/System.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/ui/EditorIcons.h"
#include "editor/ui/EditorLayout.h"
#include "game/Launcher.h"
#include "net/Content.h"
#include "platform/Keys.h"
#include "renderer/image/ImageFile.h"
#include "renderer/passes/HudRenderer.h"
#include "world/WorldSettings.h"

namespace fs = std::filesystem;

namespace {
constexpr float kMapSizes[] = {64.0f, 128.0f, 256.0f, 512.0f}; // half edge length (m) of a new custom map
constexpr const char* kMapSizeNames[] = {"128 m", "256 m", "512 m", "1024 m"};
constexpr int kPreviewsPerRow = (int)HudRenderer::kImageAtlasSize / kPreviewW;
constexpr int kPreviewCells = kPreviewsPerRow * (((int)HudRenderer::kImageAtlasSize - kPreviewStripTop) / kPreviewH);
constexpr int kSoftW = 32, kSoftH = 18;  // pixels of the ground of the loading screen
constexpr int kPictureWaitFrames = 12; // a picture that does not come by then is given up

std::string utf8Of(const fs::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

fs::path pathOfUtf8(std::string_view utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }

std::string trimmed(std::string text) {
    text.erase(0, text.find_first_not_of(' '));
    text.erase(text.find_last_not_of(' ') + 1);
    return text;
}

std::string lowered(std::string text) {
    for (char& c : text) c = (char)std::tolower((unsigned char)c);
    return text;
}

bool isPictureFile(const fs::path& file) {
    const std::string ext = lowered(utf8Of(file.extension()));
    return std::find(std::begin(kPictureExtensions), std::end(kPictureExtensions), ext) != std::end(kPictureExtensions);
}

// The section x, y, w, h of an RGBA image (rows from the top) into a cell of kPreviewW x kPreviewH
void fillCell(std::vector<uint32_t>& atlas, int cell, const uint32_t* rgba, int stride, int x, int y, int w, int h) {
    const int cx = (cell % kPreviewsPerRow) * kPreviewW, cy = kPreviewStripTop + (cell / kPreviewsPerRow) * kPreviewH;
    constexpr int kAtlas = (int)HudRenderer::kImageAtlasSize;
    shrinkPicture(rgba, stride, x, y, w, h, atlas.data() + (size_t)cy * kAtlas + (size_t)cx, kAtlas, kPreviewW, kPreviewH);
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Projects
// ---------------------------------------------------------------------------------------------------------------------
void Editor::refreshProjects() {
    const std::string selected =
        projectSelected_ >= 0 && (size_t)projectSelected_ < projectList_.size() ? projectList_[(size_t)projectSelected_].name
                                                                               : lastProject_;
    const std::vector<std::string> own = listProjects();
    projectList_.clear();
    for (const std::string& name : projectNames()) {
        ProjectEntry e;
        e.name = name;
        e.example = std::find(own.begin(), own.end(), name) == own.end();
        std::error_code ec;
        for (const char* file : {"project.txt", "templates.txt"}) {
            const auto time = fs::last_write_time(projectDirFor(name) / file, ec);
            if (!ec) e.time = std::max(e.time, time);
        }
        projectList_.push_back(std::move(e));
    }
    // The ones opened last first (in that order), then the own ones (newest first), then the untouched examples
    auto recentRank = [&](const std::string& name) {
        const auto at = std::find(recent_.begin(), recent_.end(), name);
        return at == recent_.end() ? (int)recent_.size() : (int)(at - recent_.begin());
    };
    std::stable_sort(projectList_.begin(), projectList_.end(), [&](const ProjectEntry& a, const ProjectEntry& b) {
        if (recentRank(a.name) != recentRank(b.name)) return recentRank(a.name) < recentRank(b.name);
        if (a.example != b.example) return !a.example;
        return a.time > b.time;
    });
    projectSelected_ = 0;
    for (size_t i = 0; i < projectList_.size(); ++i)
        if (projectList_[i].name == selected) projectSelected_ = (int)i;
    loadProjectPictures();
}

void Editor::loadProjectPictures() {
    if (thumbAtlas_.size() != (size_t)HudRenderer::kImageAtlasSize * HudRenderer::kImageAtlasSize) return;
    int cell = 0;
    for (ProjectEntry& e : projectList_) {
        e.preview = -1;
        if (cell >= kPreviewCells) continue;
        const ImageFile image = decodeImageFile(projectPicture(e.name), 4);
        if (!image.valid()) continue;
        std::vector<uint32_t> rgba((size_t)image.width * (size_t)image.height);
        std::memcpy(rgba.data(), image.pixels.data(), rgba.size() * 4);
        fillCell(thumbAtlas_, cell, rgba.data(), image.width, 0, 0, image.width, image.height);
        e.preview = cell++;
    }
    forgetThumbnails(); // (their rows of the atlas held the thumbnails of a project's images)
    renderer_.uploadUiImages(thumbAtlas_);
}

bool Editor::setOwnPicture(const std::string& project, const fs::path& image) {
    if (!loadImageFile(image, 4).valid()) {
        say(trf("{} is no image the editor can read (PNG, JPG or BMP)", utf8Of(image.filename())));
        return false;
    }
    removeOwnPicture(project);
    const fs::path target = projectDirFor(project) / ("preview" + lowered(utf8Of(image.extension())));
    std::error_code ec;
    fs::create_directories(target.parent_path(), ec);
    fs::copy_file(image, target, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        say(trf("Cannot copy the picture: {}", ec.message()));
        return false;
    }
    say(trf("{} has a picture of its own now", project));
    return true;
}

void Editor::removeOwnPicture(const std::string& project) {
    std::error_code ec;
    for (const char* ext : kPictureExtensions) fs::remove(projectDirFor(project) / (std::string("preview") + ext), ec);
}

void Editor::wishPicture(PictureWish wish) {
    if (pictureWish_ == PictureWish::Own) return; // (the user's wish stays)
    pictureWish_ = wish;
    pictureFrames_ = 0;
    pictureRequested_ = false;
}

void Editor::updatePicture(bool sceneShown) {
    if (pictureWish_ == PictureWish::None) return;
    auto done = [&] {
        pictureWish_ = PictureWish::None;
        pictureRequested_ = false;
        if (std::exchange(closeAfterPicture_, false)) leaveProject();
    };
    // A project that is all screen has no scene: its page "Screen" shows it with the values it starts with. The picture
    // the game took while it was played is the better one and stays
    std::error_code ec;
    const bool screen = !sceneShown && screenPictureRect_[2] > 0 &&
                        (pictureWish_ == PictureWish::Own || !fs::exists(autoProjectPicture(project_.name), ec));
    if (++pictureFrames_ > kPictureWaitFrames || (!pictureRequested_ && !sceneShown && !screen)) { // nothing to take
        if (pictureWish_ == PictureWish::Own) say(tr("Only the view of a scene can become the picture - open the scene"));
        done();
        return;
    }
    // (a map in 2D leaves its grid and frames out while a picture is wished: from the frame after the wish on)
    if (!pictureRequested_ && !screen && flatScene() && pictureFrames_ == 1) return;
    if (!pictureRequested_) { // grab this frame (without the interface); the section of the scene in it
        renderer_.requestCapture();
        pictureRequested_ = true;
        pictureRect_[0] = (int)viewLeft(), pictureRect_[1] = (int)viewTop();
        pictureRect_[2] = (int)(viewRight() - viewLeft()), pictureRect_[3] = (int)(viewBottom() - viewTop());
        if (screen) std::ranges::copy(screenPictureRect_, pictureRect_);
        return;
    }
    std::vector<uint32_t> rgba;
    uint32_t w = 0, h = 0;
    if (!renderer_.takeCapture(rgba, w, h)) return;
    const int x = std::clamp(pictureRect_[0], 0, (int)w), y = std::clamp(pictureRect_[1], 0, (int)h);
    const int cw = std::min(pictureRect_[2], (int)w - x), ch = std::min(pictureRect_[3], (int)h - y);
    const bool own = pictureWish_ == PictureWish::Own;
    const fs::path file = own ? projectDirFor(project_.name) / "preview.bmp" : autoProjectPicture(project_.name);
    if (own) removeOwnPicture(project_.name);
    if (!writeProjectPicture(file, rgba.data(), (int)w, x, y, cw, ch)) logInfo("Editor: cannot write the picture {}", utf8Of(file));
    else if (own) say(tr("The current view is the picture of the project now"));
    done();
}

void Editor::fitWindowToPage() {
    const bool launcher = page_ == Page::Projects;
    if (launcher == launcherShown_ || (launcher && startingInProject_) || opening()) return;
    const bool testRun = options_.maxFrames > 0;
    window_->holdBack(true); // (until a picture of the new size is there: run)
    heldFrames_ = 3;
    if (launcher) { // remember how the editor had its window
        editorMaximized_ = window_->isMaximized();
        if (!editorMaximized_ && !testRun) editorSize_[0] = window_->clientWidth(), editorSize_[1] = window_->clientHeight();
        resizeToLauncher();
    } else {
        // First the editor's size, then maximized: otherwise "restore" would give back the small window of the selection
        window_->resize(testRun ? 1600 : editorSize_[0], testRun ? 900 : editorSize_[1], false);
        if (!testRun && editorMaximized_) window_->resize(editorSize_[0], editorSize_[1], true);
    }
    launcherShown_ = launcher;
}

void Editor::resizeToLauncher() {
    const bool testRun = options_.maxFrames > 0;
    const float scale = testRun ? 1.0f : window_->displayScale() * (float)uiScalePercent_ / 100.0f;
    window_->resize((int)std::lround(kLauncherW * scale), (int)std::lround(kLauncherH * scale), false);
}

void Editor::beginOpening(const std::string& name, std::vector<OpeningStep> steps) {
    openingSteps_ = std::move(steps);
    openingAt_ = 0;
    openingName_ = name;
    openingClock_.tick();
    openingPicture_[0] = openingPicture_[1] = 0;
    menuOpen_ = false;
    ui_->focus(-1);
    // Its picture, larger than on its card if the file is, where the cards (or the thumbnails of images) lay
    constexpr int kAtlas = (int)HudRenderer::kImageAtlasSize;
    if (thumbAtlas_.size() != (size_t)kAtlas * kAtlas) return;
    const ImageFile image = decodeImageFile(projectPicture(name), 4);
    if (!image.valid()) return;
    const int w = std::clamp(image.width, kPreviewW, 960), h = w * kPreviewH / kPreviewW;
    std::vector<uint32_t> rgba((size_t)image.width * (size_t)image.height);
    std::memcpy(rgba.data(), image.pixels.data(), rgba.size() * 4);
    forgetThumbnails();
    shrinkPicture(rgba.data(), image.width, 0, 0, image.width, image.height,
                  thumbAtlas_.data() + (size_t)kPreviewStripTop * kAtlas, kAtlas, w, h);
    // ... and tiny below it: drawn over the whole window it is only soft colors, no words to read behind the name
    shrinkPicture(rgba.data(), image.width, 0, 0, image.width, image.height,
                  thumbAtlas_.data() + (size_t)(kPreviewStripTop + h) * kAtlas, kAtlas, kSoftW, kSoftH);
    renderer_.uploadUiImageRows(thumbAtlas_, kPreviewStripTop, h + kSoftH);
    openingPicture_[0] = w, openingPicture_[1] = h;
}

void Editor::updateOpening() {
    if (!opening() || openingHeld_) return;
    if (openingAt_ >= 1 && !openingUnseen()) openingSteps_[(size_t)openingAt_ - 1].run(); // (its text is on the screen)
    if (++openingAt_ <= (int)openingSteps_.size() + kUnseenFrames) return;
    openingAt_ = -1;
    openingSteps_.clear();
}

// The whole window below the title bar: the colors of its picture as a soft ground, the picture in the middle, its name
void Editor::drawOpening() {
    const float S = s(), W = (float)window_->clientWidth(), H = (float)window_->clientHeight(), top = titleBottom();
    const uint32_t ground = th().window & 0xFFFFFF00u;
    overlay_->rect(0, 0, W, H, th().window);
    constexpr float kAtlas = (float)HudRenderer::kImageAtlasSize, kHalf = 0.5f / kAtlas, kV = (float)kPreviewStripTop / kAtlas;
    const float u1 = (float)openingPicture_[0] / kAtlas, v1 = (float)openingPicture_[1] / kAtlas;
    const bool picture = openingPicture_[0] > 0;
    if (picture) {
        overlay_->image(0, top, W, H - top, kHalf, kV + v1 + kHalf, (float)kSoftW / kAtlas - kHalf, kV + v1 + (float)kSoftH / kAtlas - kHalf);
        overlay_->gradientV(0, top, W, H - top, ground | 0x90, ground | 0xE8, 64);
    }
    const float w = std::round(std::min(W * 0.46f, 520 * S)), h = std::round(w * (float)kPreviewH / (float)kPreviewW);
    const float x = std::round((W - w) * 0.5f), below = 92 * S, y = std::round(top + std::max(12 * S, (H - top - h - below) * 0.5f));
    const float line = std::max(1.0f, std::round(S));
    overlay_->rect(x - line, y - line, w + 2 * line, h + 2 * line, th().border);
    if (picture) {
        overlay_->image(x, y, w, h, kHalf, kV + kHalf, u1 - kHalf, kV + v1 - kHalf);
    } else {
        overlay_->rect(x, y, w, h, th().panel);
        iconCentered(Icon::Project, W * 0.5f, y + h * 0.5f, th().textDim, true);
    }
    overlay_->textCentered(W * 0.5f, y + h + 16 * S, fitText(openingName_, W - 48 * S, 1.6f * S, FontStyle::Bold), th().text, 1.6f * S,
                           true, FontStyle::Bold);
    const int steps = (int)openingSteps_.size();
    const char* text = openingUnseen() || steps == 0 ? trKey("Preparing the view ...") : openingSteps_[(size_t)std::max(0, openingAt_ - 1)].text;
    const float barY = y + h + 54 * S, barH = std::max(3.0f, std::round(4 * S)), radius = barH * 0.5f;
    const float share = std::clamp((float)(openingAt_ + 1) / (float)(steps + kUnseenFrames), 0.05f, 1.0f);
    overlay_->roundedRect(x, barY, w, barH, radius, th().ui.fieldBorder);
    overlay_->roundedRect(x, barY, w * share, barH, radius, th().accent);
    overlay_->textCentered(W * 0.5f, barY + 12 * S, tr(text), th().textDim, S);
}

void Editor::openProject(const std::string& name) {
    whenReady([this, name] {
        beginOpening(name, {{trKey("Reading the project ..."), [this, name] { readProject(name); }},
                            {trKey("Building the scene ..."), [this] { showProject(); }}});
    });
}

void Editor::readProject(const std::string& name) {
    // (another project straight from the open one: the copy of its unsaved work is not needed, EditorRecovery.cpp)
    if (page_ == Page::Editor && options_.maxFrames <= 0 && !recoveryFound_) clearRecovery();
    rememberSceneView();
    keepSession();
    scene_.reset(); // (the scene of the project before is not one of this)
    world_.reset();
    changed_ = false;
    select(0);
    placing_.clear();
    loadProject(name);
    checkRecovery(); // (by this name)
    lastProject_ = name;
}

void Editor::showProject() {
    page_ = Page::Editor;
    resetTabs(); // the tabs of the project before go
    tool_ = Tool::Select;
    std::erase(recent_, lastProject_);
    recent_.insert(recent_.begin(), lastProject_);
    if (recent_.size() > 8) recent_.resize(8);
    const auto     kept = sessions_.find(project_.name);
    const Session  session = kept != sessions_.end() ? kept->second : Session{};
    openSessionScene(session);
    showSession(session);
    scenesOpen_ = false;
    saveSettings();
    sceneList_ = listScenes(project_.name, project_.map);
    ui_->focus(-1);
}

void Editor::closeProject() {
    if (closeAfterPicture_) return; // (on its way already)
    if ((projectDirty_ || (scene_ && changed_)) &&
        !confirmed("close-project", tr("Unsaved changes - save first (Ctrl+S), or click again to discard them")))
        return;
    // First the picture of the project: its scene as it is shown right now (if it is shown), then back to the selection
    wishPicture(PictureWish::Auto);
    closeAfterPicture_ = true;
}

void Editor::leaveProject() {
    rememberSceneView();
    keepSession();
    saveSettings();
    if (!recoveryFound_) clearRecovery(); // (left in the normal way: the copy of the unsaved work is not needed)
    recoveryFound_ = false;
    scene_.reset();
    world_.reset();
    changed_ = projectDirty_ = false;
    select(0);
    placing_.clear();
    setOpenProject({}, {});
    page_ = Page::Projects;
    projectSelected_ = -1; // select the one just closed
    refreshProjects();
    ui_->focus(-1);
}

// The maps of an example beside the one it plays, into the project `name` made of it
static void copyOtherScenes(const Project& p, const std::string& name) {
    std::error_code ec;
    if (p.exampleDir.empty()) return;
    for (fs::directory_iterator it(p.exampleDir / "scenes", ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code copied;
        if (it->path().filename() == sceneDirFor(p.map).filename()) continue;
        fs::create_directories(scenesDirOf(name), copied);
        fs::copy(it->path(), scenesDirOf(name) / it->path().filename(), fs::copy_options::recursive | fs::copy_options::skip_existing, copied);
    }
}

void Editor::createProject() {
    const std::string name = trimmed(newProjectName_);
    if (name.empty()) {
        say(tr("Give the new project a name"));
        return;
    }
    for (const ProjectEntry& e : projectList_)
        if (e.name == name || projectDirFor(e.name) == projectDirFor(name)) {
            say(trf("A project named {} exists already", name));
            return;
        }
    Project p = Project::empty(name);
    if (newProjectBase_ > 0) {
        const std::string& base = exampleProjects()[(size_t)newProjectBase_ - 1].name;
        std::optional<Project> example = Project::example(base);
        if (!example) {
            say(trf("The example {} cannot be read", base));
            return;
        }
        p = std::move(*example);
    }
    p.name = name;
    if (newProjectBase_ == 0) { // an empty project says where its menu comes from: a screen rune of its own that
        // uses the menu of the package "Standard" ("Make it my own" there turns it into a rune of the project)
        p.packages.assign(1, std::string(kStandardPackage));
        Rune screen{.path = "Screen", .kind = RuneKind::Screen};
        screen.uses.push_back(std::format("{}{}/Menu", kPackageMark, kStandardPackage));
        // (nothing of the built-in HUD: an empty project has no world and so no figure whose health it would show)
        p.runes.push_back(std::move(screen));
        p.screenRune = "Screen";
        p.sortRunes();
    }
    std::string error;
    // The example brings its map: the new project gets a copy of its own, otherwise both would edit the same scene
    if (!p.map.empty()) {
        const std::vector<std::string> scenes = listScenes(name);
        if (std::find(scenes.begin(), scenes.end(), name) != scenes.end()) {
            p.map = name; // a scene of this name is there already: it becomes the map
        } else if (std::optional<Scene> scene = loadSceneNamed(p.map, error)) {
            scene->name = name;
            copyOtherScenes(p, name);
            if (scene->save(sceneDirFor(name, name), error)) p.map = name; // (in the folder of the new project)
        }
    }
    if (!p.save(projectDirFor(name), error)) {
        say(tr("Saving failed: ") + error);
        return;
    }
    newProjectName_.clear();
    openProject(name);
}

void Editor::duplicateProject(const std::string& name) {
    std::string copy;
    for (int n = 2; copy.empty() || std::any_of(projectList_.begin(), projectList_.end(), [&](const ProjectEntry& e) {
                        return e.name == copy || projectDirFor(e.name) == projectDirFor(copy);
                    });
         ++n)
        copy = std::format("{} {}", name, n);
    // A project on disk: its whole folder (scenes, models, picture), then its name in it. An example: as "Create"
    std::error_code ec;
    const fs::path from = projectDirFor(name), to = projectDirFor(copy);
    if (fs::exists(from / "project.txt", ec)) fs::copy(from, to, fs::copy_options::recursive, ec);
    std::string note, error;
    Project p = Project::forName(ec ? name : copy, note);
    if (!fs::exists(to / "project.txt", ec)) p = Project::forName(name, note);
    p.name = copy;
    if (!p.map.empty() && !fs::exists(sceneDirFor(p.map, copy), ec)) // the map of an example: a copy of its own
        if (std::optional<Scene> scene = loadSceneNamed(p.map, error)) {
            scene->name = copy;
            copyOtherScenes(p, copy);
            if (scene->save(sceneDirFor(copy, copy), error)) p.map = copy;
        }
    if (!p.save(to, error)) {
        say(tr("Saving failed: ") + error);
        return;
    }
    projectSelected_ = -1;
    templatesOpen_ = false; // (the copy of a template is a project)
    lastProject_ = copy;
    refreshProjects();
    for (size_t i = 0; i < projectList_.size(); ++i)
        if (projectList_[i].name == copy) projectSelected_ = (int)i;
    say(trf("Copied as {}", copy));
}

void Editor::deleteProject(const std::string& name) {
    // Only a folder directly below the projects folder that holds a project
    const fs::path dir = projectDirFor(name);
    std::error_code ec;
    if (dir.parent_path() != projectsDir() || !fs::exists(dir / "project.txt", ec)) return;
    fs::remove_all(dir, ec);
    fs::remove(autoProjectPicture(name), ec);
    std::erase_if(sceneViews_, [&](const auto& entry) { return entry.first.starts_with(name + '\t'); });
    sessions_.erase(name);
    std::erase(recent_, name);
    say(ec ? trf("Cannot delete: {}", ec.message()) : trf("Project {} deleted", name));
    refreshProjects();
}

void Editor::changeProjectsFolder(const fs::path& dir) {
    std::error_code ec;
    if (!dir.empty() && !fs::is_directory(dir, ec)) {
        fs::create_directories(dir, ec);
        if (ec) {
            say(trf("Cannot use {}: {}", utf8Of(dir), ec.message()));
            return;
        }
    }
    setProjectsDir(dir);
    folderEditing_ = false;
    projectSelected_ = -1;
    refreshProjects();
    say(trf("Projects folder: {}", utf8Of(projectsDir())));
}

void Editor::addProject(fs::path dir) {
    std::error_code ec;
    if (dir.filename() == "project.txt") dir = dir.parent_path();
    dir = fs::absolute(dir, ec).lexically_normal();
    if (!dir.has_filename()) dir = dir.parent_path(); // (a slash at the end)
    const std::string named = projectNameIn(dir);
    if (ec || named.empty()) {
        say(trf("There is no project in {} (no file project.txt)", utf8Of(dir)));
        return;
    }
    // (a folder of the projects folder goes by the name of the folder and is in the list)
    const bool inside = fs::equivalent(dir.parent_path(), projectsDir(), ec);
    const std::string name = inside ? utf8Of(dir.filename()) : named;
    const std::vector<std::string> names = projectNames();
    if (std::find(names.begin(), names.end(), name) == names.end()) {
        if (!addProjectFolder(dir)) {
            say(tr("The list of the projects cannot be written"));
            return;
        }
        say(trf("Project {} added - its files stay in {}", name, utf8Of(dir)));
    } else if (fs::equivalent(projectDirFor(name), dir, ec)) {
        say(trf("The project {} is in the list already", name));
    } else { // (projects are found by their name: worlds and servers could not tell the two apart)
        say(trf("A project named {} exists already", name));
        return;
    }
    folderEditing_ = false;
    projectSearch_.clear();
    templatesOpen_ = false;
    projectSelected_ = -1;
    refreshProjects();
    for (size_t i = 0; i < projectList_.size(); ++i)
        if (projectList_[i].name == name) projectSelected_ = (int)i;
}

void Editor::forgetProject(const std::string& name) {
    if (!isAddedProject(name)) return;
    const std::string where = utf8Of(projectDirFor(name));
    if (!removeAddedProject(name)) {
        say(tr("The list of the projects cannot be written"));
        return;
    }
    std::erase(recent_, name);
    saveSettings();
    refreshProjects();
    say(trf("Project {} is no longer in the list - its files are still in {}", name, where));
}

void Editor::followProjectName() {
    if (project_.name.empty() || project_.name == folderNamedBy_) return;
    folderNamedBy_ = project_.name;
    setOpenProject(folderNamedBy_, addedDir_.empty() ? projectsDir() / pathOfUtf8(projectFolderName(folderNamedBy_)) : addedDir_);
}

bool Editor::nameTaken() {
    if (project_.name == savedName_) return false;
    std::error_code ec;
    const fs::path inFolder = projectsDir() / pathOfUtf8(projectFolderName(project_.name));
    const fs::path own = addedDir_.empty() ? projectsDir() / pathOfUtf8(projectFolderName(savedName_)) : addedDir_;
    // (the same folder: only upper and lower case changed, on Windows)
    bool taken = fs::exists(inFolder / "project.txt", ec) && !fs::equivalent(inFolder, own, ec);
    for (const AddedProject& p : addedProjects()) taken |= p.name == project_.name && p.dir != addedDir_;
    if (taken) say(trf("A project named {} exists already", project_.name));
    return taken;
}

void Editor::openTemplates(bool open) {
    templatesOpen_ = open;
    projectScroll_ = 0;
    projectSearch_.clear();
    ui_->focus(-1);
}

std::vector<size_t> Editor::shownProjects() const {
    std::vector<size_t> shown;
    const std::string search = lowered(trimmed(projectSearch_));
    for (size_t i = 0; i < projectList_.size(); ++i)
        if (search.empty() ? projectList_[i].example == templatesOpen_
                           : lowered(projectList_[i].name).find(search) != std::string::npos)
            shown.push_back(i);
    return shown;
}

void Editor::openFolderField(bool adds) {
    folderEditing_ = folderFresh_ = true;
    folderAdds_ = adds;
    folderText_ = adds ? std::string() : utf8Of(projectsDir());
    statusUntil_ = 0; // (a message would cover the field)
}

void Editor::chooseProject() {
    if (!window_->chooseFolder(tr("Folder of the project"))) openFolderField(true); // (test run: no dialog)
}

void Editor::updateFolderChoice() {
    std::string folder;
    switch (window_->takeFolderAnswer(folder)) {
    case Window::FolderAnswer::Chosen:
        if (page_ == Page::Projects) addProject(pathOfUtf8(folder));
        else if (exportOpen_) exportFolder_ = folder;
        break;
    case Window::FolderAnswer::Failed: // no such dialog here: type it (the page of the export shows a field anyway)
        if (page_ == Page::Projects) openFolderField(true);
        break;
    case Window::FolderAnswer::None: break;
    }
}

// A folder with a project is added to the list, any other becomes the folder of the projects, an image the picture of
// the card under the mouse (or the selected one)
void Editor::dropOnProjects(const fs::path& file) {
    std::error_code ec;
    if (file.filename() == "project.txt" || fs::exists(file / "project.txt", ec)) {
        addProject(file);
        return;
    }
    if (fs::is_directory(file, ec)) {
        changeProjectsFolder(file);
        return;
    }
    std::string name = projectHot_;
    if (name.empty() && projectSelected_ >= 0 && (size_t)projectSelected_ < projectList_.size())
        name = projectList_[(size_t)projectSelected_].name;
    if (name.empty() || !isPictureFile(file)) {
        say(tr("Drop an image file onto a project to make it its picture, the folder of a project to add it, or another "
               "folder to keep the projects there"));
        return;
    }
    if (setOwnPicture(name, file)) refreshProjects();
}

void Editor::projectMenu(const std::string& name) {
    const auto at = std::find_if(projectList_.begin(), projectList_.end(), [&](const ProjectEntry& e) { return e.name == name; });
    if (at == projectList_.end()) return;
    const bool example = at->example, builtIn = findExample(name) != nullptr;
    std::vector<PopupItem> items;
    items.push_back({.label = name});
    items.push_back({.label = tr("Open"), .key = "Enter", .run = [this, name] { openProject(name); }});
    items.push_back({.label = tr("Show the folder"), .run = [this, name] { showFolder(projectDirFor(name)); }, .enabled = !example});
    items.push_back({.label = tr("Duplicate"), .run = [this, name] { duplicateProject(name); }});
    items.push_back({.separator = true});
    items.push_back({.label = tr("Picture: drop an image file onto the card")});
    items.push_back({.label = tr("Remove its own picture"),
                     .run = [this, name] {
                         removeOwnPicture(name);
                         refreshProjects();
                     },
                     .enabled = !ownProjectPicture(name).empty()});
    if (isAddedProject(name)) { // (it lies elsewhere: its files are not the editor's to delete)
        items.push_back({.separator = true});
        items.push_back({.label = tr("Remove from the list (the files stay)"), .run = [this, name] { forgetProject(name); }});
    } else if (!example) {
        items.push_back({.separator = true});
        items.push_back({.label = builtIn ? tr("Reset to the example") : tr("Delete project"), .run = [this, name, builtIn] {
                             if (confirmed("delete-project " + name,
                                           builtIn ? trf("Click again to throw away your changes to {}", name)
                                                   : trf("Click again to delete the files of the project {} for good", name)))
                                 deleteProject(name);
                         }});
    }
    openPopup(std::move(items));
}

void Editor::drawProjectsPage() {
    const float S = s(), W = (float)window_->clientWidth(), H = (float)window_->clientHeight();
    const Input& in = window_->input();
    overlay_->rect(0, 0, W, H, th().window);
    const float pad = 20 * S, gap = 14 * S, rh = kRowH * 1.15f * S, rg = 8 * S;
    const float x0 = pad, top = titleBottom() + 14 * S, footH = rh + 16 * S, bottom = H - footH;
    const float sideW = std::clamp((W - 2 * pad) * 0.3f, 250 * S, 330 * S), listW = W - 2 * pad - sideW - gap;

    // --- Left: title, search, the cards ---
    float titleX = x0;
    if (templatesOpen_) { // in the folder of the templates: the way back before its name
        const std::string back = "\xC2\xAB " + tr("Projects");
        const float bw = Overlay::textWidth(back, S, FontStyle::Bold) + 24 * S;
        if (ui_->button(back, x0, top, bw, rh) || (!ui_->typing() && !folderEditing_ && in.wasKeyPressed(VK_ESCAPE))) openTemplates(false);
        titleX += bw + 14 * S;
    }
    overlay_->text(titleX, top, templatesOpen_ ? tr("Templates##projects") : tr("Projects"), th().text, 1.5f * S, true, FontStyle::Bold);
    const float searchW = std::min(listW * 0.5f, 260 * S);
    ui_->textField(tr("Search"), projectSearch_, 60, x0 + listW - searchW, top, searchW, rh, 60 * S);
    std::string open;
    const float cardsTop = top + rh + 12 * S;
    // Only a card that is shown can be the selected one
    if (const std::vector<size_t> shown = shownProjects(); std::find(shown.begin(), shown.end(), (size_t)projectSelected_) == shown.end())
        projectSelected_ = shown.empty() ? -1 : (int)shown.front();
    drawProjectCards(x0, cardsTop, listW, bottom - cardsTop, open);
    if (!ui_->typing() && in.wasKeyPressed(VK_RETURN) && projectSelected_ >= 0 && (size_t)projectSelected_ < projectList_.size())
        open = projectList_[(size_t)projectSelected_].name;

    // --- Right: new project, the one selected, the options ---
    const float sx = x0 + listW + gap, inner = sideW - 24 * S, line = std::max(1.0f, std::round(S));
    float y = cardsTop;
    auto section = [&](std::string_view title, float height) { // framed block, returns the y of its content
        panelGround(sx, y, sideW, height);
        overlay_->outline(sx, y, sideW, height, line, th().border);
        const float content = panelHeader(sx + line, y + line, sideW - 2 * line, title) + 10 * S;
        y += height + gap;
        return content;
    };
    const float headH = std::round(kHeaderH * S) + 20 * S;
    {
        float cy = section(tr("New project"), headH + 3 * (rh + rg));
        ui_->textField(tr("Name"), newProjectName_, 40, sx + 12 * S, cy, inner, rh, 74 * S);
        cy += rh + rg;
        // Empty (nothing of the built-in game: everything comes from its runes), or a copy of a built-in example (their
        // names are content: not translated)
        const int baseCount = 1 + (int)exampleProjects().size();
        const std::string base = newProjectBase_ == 0 ? tr("Empty##project") : exampleProjects()[(size_t)newProjectBase_ - 1].name;
        if (const int step = ui_->choice(tr("Start from"), base, sx + 12 * S, cy, inner, rh, newProjectBase_, baseCount))
            newProjectBase_ = std::clamp(newProjectBase_ + step, 0, baseCount - 1);
        cy += rh + rg;
        if (ui_->button(tr("Create project"), sx + 12 * S, cy, inner, rh, true)) createProject();
    }
    if (projectSelected_ >= 0 && (size_t)projectSelected_ < projectList_.size()) {
        const std::string name = projectList_[(size_t)projectSelected_].name;
        const bool added = isAddedProject(name);
        float cy = section(name, headH + (added ? 3 : 2) * (rh + rg) - rg);
        if (ui_->button(tr("Open"), sx + 12 * S, cy, inner, rh, true)) open = name;
        cy += rh + rg;
        if (ui_->button(tr("More ..."), sx + 12 * S, cy, inner, rh)) projectMenu(name);
        cy += rh + rg;
        if (added && ui_->button(tr("Remove from the list"), sx + 12 * S, cy, inner, rh)) forgetProject(name); // (its files stay)
    }
    // A project that lies elsewhere: its folder is chosen in the dialog of the system (or dropped onto the window)
    if (ui_->button(tr("Add project"), sx, y, sideW, rh)) chooseProject();
    y += rh + rg;
    // Theme, language, sizes, graphics of the preview: the options (also in the menu of the title bar)
    if (ui_->button(tr("Options ..."), sx, y, sideW, rh)) {
        optionsOpen_ = true;
        optionsScroll_ = 0;
        ui_->focus(-1);
    }

    // --- Bottom: the folder of the projects; while the thumbnails are rendered, how far they are ---
    drawProjectsFolder(x0, H - footH + 8 * S, W - 2 * pad);
    if (!open.empty()) openProject(open);
}

void Editor::drawProjectCards(float x0, float y0, float w, float h, std::string& open) {
    const float S = s(), line = std::max(1.0f, std::round(S));
    const Input& in = window_->input();
    panelGround(x0, y0, w, h);
    overlay_->outline(x0, y0, w, h, line, th().border);
    // Cards in columns as wide as fit (about 210 units), the picture 16:9 above the name
    const float pad = 12 * S, gap = 12 * S;
    const int columns = std::max(1, (int)((w - 2 * pad + gap) / (210 * S + gap)));
    const float cardW = std::floor((w - 2 * pad - gap * (float)(columns - 1)) / (float)columns);
    const float picH = std::round(cardW * (float)kPreviewH / (float)kPreviewW), cardH = picH + 30 * S;
    const std::vector<size_t> shown = shownProjects();
    const bool searching = !trimmed(projectSearch_).empty();
    const int folder = !templatesOpen_ && !searching ? 1 : 0; // the first card: the folder of the templates
    const int rows = ((int)shown.size() + folder + columns - 1) / columns;
    const bool over = in.mouseX() >= x0 && in.mouseX() < x0 + w && in.mouseY() >= y0 && in.mouseY() < y0 + h;
    scrollArea(projectScroll_, (float)rows * (cardH + gap) + 2 * pad - gap, x0, y0 + line, w - line, h - 2 * line,
               (cardH + gap) * 0.5f); // (the bar lies in the padding)
    if (shown.empty() && !folder)
        overlay_->text(x0 + pad, y0 + pad, searching ? tr("No project fits the search") : tr("No projects in this folder yet"),
                       th().textDim, S);
    projectHot_.clear();
    const float atlas = (float)HudRenderer::kImageAtlasSize;
    overlay_->setClip(x0 + line, y0 + line, w - 2 * line, h - 2 * line); // (a card at the edge shows in part)
    if (folder) {
        const float cx = x0 + pad, cy = y0 + pad - projectScroll_;
        const bool hot = over && in.mouseX() >= cx && in.mouseX() < cx + cardW && in.mouseY() >= cy && in.mouseY() < cy + cardH;
        overlay_->rect(cx, cy, cardW, cardH, hot ? th().hover : th().panel);
        overlay_->rect(cx + 4 * S, cy + 4 * S, cardW - 8 * S, picH - 8 * S, th().window);
        iconCentered(Icon::Folder, cx + cardW * 0.5f, cy + picH * 0.5f, th().accent, true);
        overlay_->text(cx + 8 * S, cy + picH + 5 * S, tr("Templates##projects"), th().text, 1.05f * S, true, FontStyle::Bold);
        if (hot && in.wasMouseClicked()) openTemplates(true); // (from the next frame on)
    }
    for (size_t k = 0; k < shown.size(); ++k) {
        const ProjectEntry& e = projectList_[shown[k]];
        const int place = (int)k + folder;
        const float cx = x0 + pad + (float)(place % columns) * (cardW + gap);
        const float cy = y0 + pad + (float)(place / columns) * (cardH + gap) - projectScroll_;
        if (cy + cardH < y0 || cy > y0 + h) continue;
        const bool selected = (int)shown[k] == projectSelected_;
        const bool hot = over && in.mouseX() >= cx && in.mouseX() < cx + cardW && in.mouseY() >= cy && in.mouseY() < cy + cardH;
        if (hot) projectHot_ = e.name;
        overlay_->rect(cx, cy, cardW, cardH, selected ? th().selection : hot ? th().hover : th().panel);
        if (e.preview >= 0) {
            const float u = (float)((e.preview % kPreviewsPerRow) * kPreviewW) / atlas;
            const float v = (float)(kPreviewStripTop + (e.preview / kPreviewsPerRow) * kPreviewH) / atlas;
            overlay_->image(cx + 4 * S, cy + 4 * S, cardW - 8 * S, picH - 8 * S, u, v, u + (float)kPreviewW / atlas,
                            v + (float)kPreviewH / atlas, selected || hot ? 0xFFFFFFFF : 0xE6E6E6FF);
        } else {
            overlay_->rect(cx + 4 * S, cy + 4 * S, cardW - 8 * S, picH - 8 * S, th().window);
            iconCentered(Icon::Project, cx + cardW * 0.5f, cy + picH * 0.5f, th().textDim, true);
        }
        overlay_->text(cx + 8 * S, cy + picH + 5 * S, fitText(e.name, cardW - 16 * S, 1.05f * S, FontStyle::Bold), th().text,
                       1.05f * S, true, FontStyle::Bold);
        if (hot && in.wasMouseClicked()) { // a second click on the same card soon after opens it
            if (selected && time_ - projectClickAt_ < 0.45) open = e.name;
            projectClickAt_ = time_;
            projectSelected_ = (int)shown[k];
            ui_->focus(-1);
        }
        if (hot && in.wasRightClicked()) {
            projectSelected_ = (int)shown[k];
            projectMenu(e.name);
        }
    }
    overlay_->noClip();
}

void Editor::drawProjectsFolder(float x0, float y, float w) {
    const float S = s(), rh = kRowH * 1.15f * S;
    if (thumbnailsPending() && thumbTotal_ > 0) { // the previews of the assets are being rendered behind this page
        const int done = thumbTotal_ - (int)thumbQueue_.size();
        const std::string text = waiting_.empty() ? trf("Rendering the previews of the assets: {} of {}", done, thumbTotal_)
                                                  : trf("Opening as soon as the previews are rendered: {} of {}", done, thumbTotal_);
        const float tw = overlay_->text(x0, y + 4 * S, text, th().accent, S * 0.9f);
        const float barX = x0 + tw + 14 * S, barW = 160 * S, barH = std::max(2.0f, 4 * S);
        overlay_->rect(barX, y + 11 * S, barW, barH, th().ui.fieldBorder);
        overlay_->rect(barX, y + 11 * S, barW * (float)done / (float)thumbTotal_, barH, th().accent);
        return;
    }
    if (time_ < statusUntil_ && !status_.empty()) {
        overlay_->text(x0, y + 4 * S, fitText(status_, w, S, FontStyle::Bold), th().accent, S, true, FontStyle::Bold);
        return;
    }
    const std::string useLabel = tr("Use"), standardLabel = tr("Standard folder"), changeLabel = tr("Change ...");
    auto bw = [&](const std::string& label) { return Overlay::textWidth(label, S, FontStyle::Bold) + 28 * S; };
    if (folderEditing_ && std::exchange(folderFresh_, false)) ui_->focusNextText(true);
    if (folderEditing_ && folderAdds_) { // the folder of a project to add
        const std::string addLabel = tr("Add"), cancelLabel = tr("Cancel");
        const float buttons = bw(addLabel) + bw(cancelLabel) + 16 * S;
        ui_->textField(tr("Folder of the project"), folderText_, 400, x0, y, w - buttons, rh, 160 * S);
        float bx = x0 + w - buttons + 8 * S;
        if (ui_->button(addLabel, bx, y, bw(addLabel), rh, true)) {
            std::string path = trimmed(folderText_);
            std::erase(path, '"'); // (Explorer copies a path in quotes)
            if (!path.empty()) addProject(pathOfUtf8(path));
        }
        bx += bw(addLabel) + 8 * S;
        if (ui_->button(cancelLabel, bx, y, bw(cancelLabel), rh) || window_->input().wasKeyPressed(VK_ESCAPE)) folderEditing_ = false;
        return;
    }
    if (folderEditing_) { // a path typed in (or a folder dropped onto the window)
        const float buttons = bw(useLabel) + bw(standardLabel) + 16 * S;
        ui_->textField(tr("Folder"), folderText_, 400, x0, y, w - buttons, rh, 60 * S);
        float bx = x0 + w - buttons + 8 * S;
        if (ui_->button(useLabel, bx, y, bw(useLabel), rh, true)) changeProjectsFolder(pathOfUtf8(trimmed(folderText_)));
        bx += bw(useLabel) + 8 * S;
        if (ui_->button(standardLabel, bx, y, bw(standardLabel), rh)) changeProjectsFolder({});
        if (window_->input().wasKeyPressed(VK_ESCAPE)) folderEditing_ = false;
        return;
    }
    const float button = bw(changeLabel);
    overlay_->text(x0, y + 4 * S, fitText(trf("Projects folder: {}", utf8Of(projectsDir())), w - button - 12 * S, S * 0.9f),
                   th().textDim, S * 0.9f);
    if (ui_->button(changeLabel, x0 + w - button, y, button, rh)) openFolderField(false);
}

// ---------------------------------------------------------------------------------------------------------------------
// Scenes of the workspace Scene: open one, create a new one. Shown when no scene is open or via the button
// "Scene: NAME" above the scene.
// ---------------------------------------------------------------------------------------------------------------------
void Editor::closeScene() {
    scenesOpen_ = true;
    sceneList_ = listScenes(project_.name, project_.map);
    sceneListScroll_ = 0;
    ui_->focus(-1);
}

// A game in 2D has no scene: the workspace Scene shows the page "Screen" instead (EditorScreen.cpp)
bool Editor::screenProject() const { return !project_.hasWorld(); }

void Editor::drawScenesPage(float px0, float py0, float px1, float py1) {
    const float S = s();
    const Input& in = window_->input();
    overlay_->rect(px0, py0, px1 - px0, py1 - py0, th().window);
    const float w = std::min(px1 - px0 - 48 * S, 1000 * S), x0 = std::round(px0 + (px1 - px0 - w) * 0.5f), y0 = py0 + 22 * S;
    const float line = std::max(1.0f, std::round(S)), gap = 16 * S;
    overlay_->text(x0, y0, tr("Scenes"), th().text, 1.5f * S, true, FontStyle::Bold);
    const std::string mapText =
        !project_.map.empty()   ? trf("The project {} plays on the scene {} - its map.", project_.name, project_.map)
        : project_.hasWorld()   ? trf("The project {} has no map: its matches play in its landscape, made from the seed of the world.", project_.name)
                                : trf("The project {} has no world yet: make a scene and choose it as the map on the page Project.", project_.name);
    overlay_->text(x0, y0 + 32 * S, fitText(mapText, w, S), th().textDim, S);
    const float top = y0 + 62 * S, bottom = py1 - 20 * S;
    const float sideW = std::clamp(w * 0.42f, 300 * S, 430 * S), listW = w - sideW - gap;
    const float rh = kRowH * 1.15f * S, rg = 8 * S;

    // --- Left: existing scenes ---
    float listTop = top;
    if (!scene_ && screenProject() && !thumbnails()) { // a project without a world: back to its screen
        const std::string back = "\xC2\xAB " + tr("Back to the screen");
        const float bw = std::min(listW, Overlay::textWidth(back, S, FontStyle::Bold) + 28 * S);
        if (ui_->button(back, x0, listTop, bw, rh)) scenesOpen_ = false;
        listTop += rh + rg;
    }
    if (scene_ && !thumbnails()) { // back to the open one
        const std::string back = "\xC2\xAB " + trf("Back to {}", scene_->name);
        const float bw = std::min(listW, Overlay::textWidth(back, S, FontStyle::Bold) + 28 * S);
        if (ui_->button(back, x0, listTop, bw, rh)) scenesOpen_ = false;
        listTop += rh + rg;
    }
    panelGround(x0, listTop, listW, bottom - listTop);
    overlay_->outline(x0, listTop, listW, bottom - listTop, line, th().border);
    const float rowsTop = panelHeader(x0 + line, listTop + line, listW - 2 * line, tr("Open a scene")), rowsBottom = bottom - line;
    const float rowH = 34 * S;
    const float bar = scrollArea(sceneListScroll_, (float)sceneList_.size() * rowH, x0, rowsTop, listW - line, rowsBottom - rowsTop);
    const bool overList = !scrollDrag_ && in.mouseX() >= x0 && in.mouseX() < x0 + listW - bar && in.mouseY() >= rowsTop && in.mouseY() < rowsBottom;
    if (sceneList_.empty()) overlay_->text(x0 + 14 * S, rowsTop + 10 * S, tr("(none saved yet)"), th().textDim, S);
    std::string open;
    for (size_t i = 0; i < sceneList_.size(); ++i) {
        const std::string& name = sceneList_[i];
        const float ry = rowsTop + (float)i * rowH - sceneListScroll_;
        if (ry < rowsTop - 1 || ry + rowH > rowsBottom + 1) continue;
        const bool current = scene_ && !thumbnails() && scene_->name == name;
        const bool hot = overList && in.mouseY() >= ry && in.mouseY() < ry + rowH;
        if (current) overlay_->rect(x0 + line, ry, listW - bar - 2 * line, rowH, th().selection);
        else if (hot) overlay_->rect(x0 + line, ry, listW - bar - 2 * line, rowH, th().hover);
        overlay_->rect(x0 + line, ry + rowH - line, listW - bar - 2 * line, line, th().border);
        const float textY = ry + (rowH - Overlay::lineHeight(S)) * 0.5f;
        float right = x0 + listW - bar - 14 * S;
        if (name == project_.map) {
            const std::string& badge = tr("Map of the project");
            right -= Overlay::textWidth(badge, S * 0.9f);
            overlay_->text(right, textY + S, badge, th().ok, S * 0.9f);
            right -= 14 * S;
        }
        overlay_->text(x0 + 14 * S, textY, fitText(name, right - x0 - 14 * S, S, FontStyle::Bold), th().text, S, true, FontStyle::Bold);
        if (hot && in.wasMouseClicked()) open = name;
    }
    if (!open.empty()) {
        if (scene_ && scene_->name == open) {
            scenesOpen_ = false;
        } else if (!(scene_ && changed_) ||
                   confirmed("open-scene " + open, trf("{} has unsaved changes - save first (Ctrl+S), or click again to discard them", scene_->name))) {
            if (openScene(open, false)) scenesOpen_ = false;
        }
        ui_->focus(-1);
    }

    // --- Right: new scene ---
    const float sx = x0 + listW + gap, inner = sideW - 24 * S, fx = sx + 12 * S;
    std::vector<std::string> landscapes; // (templates of the project: only with one there is a scene from a seed)
    for (const AssetTemplate& t : project_.templates)
        if (t.base == "landscape") landscapes.push_back(t.name);
    if (landscapes.empty() && newMode_ == 1) newMode_ = 0;
    if (std::ranges::find(landscapes, newLandscape_) == landscapes.end()) newLandscape_ = project_.firstLandscape();
    const int rows = newMode_ == 0 ? 5 : newMode_ == 1 ? 6 : 4;
    const float formH = std::min(bottom - top, std::round(kHeaderH * S) + 20 * S + (float)rows * (rh + rg));
    panelGround(sx, top, sideW, formH);
    overlay_->outline(sx, top, sideW, formH, line, th().border);
    float y = panelHeader(sx + line, top + line, sideW - 2 * line, tr("New scene")) + 10 * S;
    ui_->textField(tr("Name"), newName_, 48, fx, y, inner, rh, 84 * S);
    y += rh + rg;
    static const char* kModes[] = {trKey("Custom map"), trKey("From a landscape"), trKey("Map in 2D")};
    const std::vector<int> modes = landscapes.empty() ? std::vector<int>{0, 2} : std::vector<int>{0, 1, 2};
    const int modeAt = (int)(std::ranges::find(modes, newMode_) - modes.begin());
    if (const int st = ui_->choice(tr("Terrain"), tr(kModes[newMode_]), fx, y, inner, rh, modeAt, (int)modes.size()))
        newMode_ = modes[(size_t)std::clamp(modeAt + st, 0, (int)modes.size() - 1)];
    y += rh + rg;
    if (newMode_ == 2) {
        // (a map in 2D: a level seen from the side, drawn of pixel pictures - nothing more to choose)
    } else if (newMode_ == 0) {
        if (const int st = ui_->choice(tr("Size"), kMapSizeNames[newSize_], fx, y, inner, rh, newSize_, 4))
            newSize_ = std::clamp(newSize_ + st, 0, 3);
        y += rh + rg;
    } else {
        const int at = (int)(std::ranges::find(landscapes, newLandscape_) - landscapes.begin());
        if (const int st = ui_->choice(tr("Landscape"), newLandscape_, fx, y, inner, rh, at, (int)landscapes.size()))
            newLandscape_ = landscapes[(size_t)std::clamp(at + st, 0, (int)landscapes.size() - 1)];
        y += rh + rg;
        ui_->textField(tr("Seed"), newSeed_, 10, fx, y, inner, rh, 84 * S);
        y += rh + rg;
    }
    if (ui_->checkbox(tr("Use as the map of the project"), newSceneAsMap_, fx, y, inner, rh)) newSceneAsMap_ = !newSceneAsMap_;
    y += rh + rg;
    if (ui_->button(tr("Create scene"), fx, y, inner, rh, true)) {
        const std::string name = trimmed(newName_).empty() ? tr("New scene") : trimmed(newName_);
        if (std::find(sceneList_.begin(), sceneList_.end(), name) != sceneList_.end()) {
            say(trf("A scene named {} exists already", name));
        } else if (!(scene_ && changed_) ||
                   confirmed("new-scene", trf("{} has unsaved changes - save first (Ctrl+S), or click again to discard them", scene_->name))) {
            if (newMode_ == 0) newCustomScene(name, kMapSizes[newSize_]);
            else if (newMode_ == 2) newFlatScene(name);
            else newSeedScene(name, (uint32_t)std::strtoul(newSeed_.c_str(), nullptr, 10), newLandscape_);
            if (newSceneAsMap_) {
                project_.map = name;
                projectDirty_ = true;
            }
            scenesOpen_ = false;
            say(newSceneAsMap_ ? trf("Scene {} created as the map of the project - save with Ctrl+S", name)
                               : trf("Scene {} created - save with Ctrl+S", name));
            ui_->focus(-1);
        }
    }
    hint_ = trf("Scenes lie in {}", utf8Of(scenesDirOf(project_.name)));
}
