// Asset browser of the editor – see Editor.h and logic/Project.h (ProjectAsset).
//
// Everything a project consists of lies in the folders of the project, as in the content browser of other engines:
// its runes, its templates and the assets of the engine it uses (trees, models, shapes ...). There are no fixed
// categories – the user makes the folders, and a new project starts with the assets of the engine sorted into some.
// A strip at the top shows the folder (each part of the path is a button) and "+ New"; below it the cards of the folder.
//   click          select the card (the inspector shows it); an asset or template is placed with the next click into
//                  the scene
//   double click   open: into the folder, the tab of a rune or template
//   right click    rename, move to another folder, delete; on empty space: new folder, rune, template ...
//   dragging       a card onto a folder (card or part of the path) moves it there; into the scene places it
//   F2, Del        rename, delete the chosen card
#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <sstream>

#include "core/Log.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/ui/EditorLayout.h"
#include "platform/Keys.h"
#include "renderer/passes/HudRenderer.h"

namespace {
constexpr double kDoubleClick = 0.45; // s between two clicks on the same card that open it
constexpr float  kStripH = 24;        // units: strip with the path above the cards
constexpr int    kF2 = VK_F1 + 1;
constexpr size_t kFolderHistory = 50; // folders to go back through

std::string renameKeyOf(std::string_view path) { return "card " + std::string(path); }

// What an asset of the engine is for, in one line (explanation of its card)
const char* assetKindHelp(AssetKind kind) {
    switch (kind) {
    case AssetKind::Group: return trKey("Empty object that holds others together");
    case AssetKind::Tree: return trKey("Tree of the forest - players can fell it");
    case AssetKind::Model:
    case AssetKind::Banner: return trKey("Model of the engine");
    case AssetKind::Light: return trKey("Point light with a flame");
    case AssetKind::Spawn: return trKey("Where players enter the match");
    case AssetKind::Resource: return trKey("Gathering spot - players collect resources there");
    case AssetKind::Piece: return trKey("Building piece on the 2 m grid, can be destroyed");
    case AssetKind::Nexus: return trKey("What the enemies attack; the goal in jump and run");
    case AssetKind::Village: return trKey("Enemy village - the enemies of a wave come from here");
    case AssetKind::Enemy: return trKey("Enemy of a template of the project, guards its spot");
    case AssetKind::Block: return trKey("Block of 2 m on the grid, with collision");
    case AssetKind::Pickup: return trKey("Players pick it up by touching it");
    case AssetKind::Volume: return trKey("Invisible box - the rules ask who stands in it");
    case AssetKind::Shape: return trKey("Body of any size for blocking out a level");
    case AssetKind::Road: return trKey("Road along its points - driving beside it is slower");
    case AssetKind::RoadPoint: return trKey("Point of a road: the road runs through its points in order");
    case AssetKind::Loose: return trKey("Loose object - vehicles and figures shove it away");
    case AssetKind::ModelFile: break;
    }
    return "";
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Entries
// ---------------------------------------------------------------------------------------------------------------------
std::vector<Editor::AssetEntry> Editor::folderEntries(const std::string& folder) const {
    std::vector<AssetEntry> entries, rest;
    for (const std::string& f : project_.runeFolders)
        if (pathFolder(f) == folder) entries.push_back({EntryKind::Folder, f, 0});
    for (size_t i = 0; i < project_.runes.size(); ++i)
        if (pathFolder(project_.runes[i].path) == folder) rest.push_back({EntryKind::Rune, project_.runes[i].path, i});
    for (size_t i = 0; i < project_.templates.size(); ++i)
        if (project_.templates[i].folder == folder)
            rest.push_back({EntryKind::Template, runePath(folder, project_.templates[i].name), i});
    for (size_t i = 0; i < project_.assets.size(); ++i)
        if (pathFolder(project_.assets[i].path) == folder) rest.push_back({EntryKind::Asset, project_.assets[i].path, i});
    for (size_t i = 0; i < sceneList_.size(); ++i)
        if (project_.sceneFolder(sceneList_[i]) == folder) rest.push_back({EntryKind::Scene, runePath(folder, sceneList_[i]), i});
    std::sort(rest.begin(), rest.end(), [](const AssetEntry& a, const AssetEntry& b) { return a.path < b.path; });
    entries.insert(entries.end(), rest.begin(), rest.end());
    return entries;
}

const char* Editor::assetFilterName(AssetFilter filter) {
    static const char* const kNames[(int)AssetFilter::Count] = {trKey("All"),       trKey("Scenes"),         trKey("Runes"),
                                                                trKey("Templates"), trKey("Engine assets"), trKey("Prefabs"),
                                                                trKey("Model files")};
    return kNames[(int)filter];
}

bool Editor::entryPasses(const AssetEntry& entry, AssetFilter filter) const {
    const std::string_view key = entry.kind == EntryKind::Asset ? std::string_view(project_.assets[entry.index].key) : std::string_view();
    switch (filter) {
    case AssetFilter::All: return true;
    case AssetFilter::Scenes: return entry.kind == EntryKind::Scene;
    case AssetFilter::Runes: return entry.kind == EntryKind::Rune;
    case AssetFilter::Templates: return entry.kind == EntryKind::Template;
    case AssetFilter::Engine: return entry.kind == EntryKind::Asset && key != kPrefabKey && key != kModelFileKey;
    case AssetFilter::Prefabs: return key == kPrefabKey;
    case AssetFilter::Models: return key == kModelFileKey;
    case AssetFilter::Count: break;
    }
    return true;
}

// Everything of the project whose name contains the text of the search field (upper and lower case alike) and that is
// of the kind chosen – from all folders, sorted by name. Folders themselves only count for a search without a kind
const char* Editor::assetSortName(AssetSort sort) {
    static const char* const kNames[(int)AssetSort::Count] = {trKey("Name A-Z"), trKey("Name Z-A"), trKey("Kind")};
    return kNames[(int)sort];
}

const char* Editor::assetSortKey(AssetSort sort) {
    static const char* const kKeys[(int)AssetSort::Count] = {"name", "name-down", "kind"};
    return kKeys[(int)sort];
}

void Editor::sortEntries(std::vector<AssetEntry>& entries) const {
    // Rank of a kind: what is opened (scenes, runes, templates) before what is placed (prefabs, model files, engine)
    auto rank = [&](const AssetEntry& e) {
        if (e.kind == EntryKind::Folder) return 0;
        if (assetSort_ != AssetSort::Kind) return 1;
        if (e.kind == EntryKind::Scene) return 1;
        if (e.kind == EntryKind::Rune) return 2;
        if (e.kind == EntryKind::Template) return 3;
        const std::string& key = project_.assets[e.index].key;
        return key == kPrefabKey ? 4 : key == kModelFileKey ? 5 : 6;
    };
    // Key to compare names by: lower case, and the accented letters of Latin-1 (all the font knows) next to their
    // base letter – "Äste" with the A, not after the Z (UTF-8 bytes)
    auto lower = [](const std::string& text) {
        static constexpr const char* kFold = "aaaaaaaceeeeiiiidnooooo*ouuuuyts"; // U+00C0..U+00DF (and lower case +0x20)
        std::string key;
        for (size_t i = 0; i < text.size(); ++i) {
            const unsigned char c = (unsigned char)text[i];
            if (c == 0xC3 && i + 1 < text.size()) { // U+00C0..U+00FF
                const unsigned code = 0xC0u + ((unsigned char)text[++i] & 0x3Fu);
                if (code == 0xDF) key += "ss";
                else key += kFold[(code - 0xC0u) & 0x1Fu];
            } else {
                key += c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : (char)c;
            }
        }
        return key;
    };
    const bool down = assetSort_ == AssetSort::NameDown;
    std::stable_sort(entries.begin(), entries.end(), [&](const AssetEntry& a, const AssetEntry& b) {
        if (const int ra = rank(a), rb = rank(b); ra != rb) return ra < rb;
        const std::string an = lower(pathName(a.path)), bn = lower(pathName(b.path));
        if (an != bn) return down ? an > bn : an < bn; // (case does not count: "baum" next to "Baum")
        return a.path < b.path;
    });
}

std::vector<Editor::AssetEntry> Editor::searchEntries() const {
    auto lower = [](std::string text) {
        for (char& c : text)
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        return text;
    };
    const std::string wanted = lower(assetSearch_);
    std::vector<AssetEntry> found;
    std::vector<std::string> folders{std::string()};
    folders.insert(folders.end(), project_.runeFolders.begin(), project_.runeFolders.end());
    for (const std::string& folder : folders)
        for (const AssetEntry& entry : folderEntries(folder)) {
            if (entry.kind == EntryKind::Folder && assetFilter_ != AssetFilter::All) continue;
            if (!entryPasses(entry, assetFilter_)) continue;
            if (!wanted.empty() && lower(pathName(entry.path)).find(wanted) == std::string::npos) continue;
            found.push_back(entry);
        }
    sortEntries(found);
    return found;
}

bool Editor::findEntry(std::string_view path, AssetEntry& entry) const {
    if (path.empty()) return false;
    for (const std::string& f : project_.runeFolders)
        if (f == path) return entry = {EntryKind::Folder, f, 0}, true;
    for (size_t i = 0; i < project_.runes.size(); ++i)
        if (project_.runes[i].path == path) return entry = {EntryKind::Rune, std::string(path), i}, true;
    for (size_t i = 0; i < project_.templates.size(); ++i)
        if (runePath(project_.templates[i].folder, project_.templates[i].name) == path)
            return entry = {EntryKind::Template, std::string(path), i}, true;
    for (size_t i = 0; i < project_.assets.size(); ++i)
        if (project_.assets[i].path == path) return entry = {EntryKind::Asset, std::string(path), i}, true;
    for (size_t i = 0; i < sceneList_.size(); ++i)
        if (runePath(project_.sceneFolder(sceneList_[i]), sceneList_[i]) == path)
            return entry = {EntryKind::Scene, std::string(path), i}, true;
    return false;
}

bool Editor::entryNameFree(const std::string& folder, const std::string& name) const {
    AssetEntry taken;
    return !findEntry(runePath(folder, name), taken);
}

std::string Editor::freeEntryName(const std::string& folder, const std::string& base) const {
    std::string name = base;
    for (int n = 2; !entryNameFree(folder, name); ++n) name = std::format("{} {}", base, n);
    return name;
}

// A project that does not list its assets yet (an older one, the built-in examples): it gets all assets of the engine,
// sorted into folders by what they are, and its templates a folder of their own. Named in the language of the user –
// from then on they are content of the project like its runes
void Editor::fillProjectAssets() {
    if (project_.assetsListed) return;
    project_.assetsListed = true;
    restoreEngineAssets();
    for (AssetTemplate& t : project_.templates)
        if (t.folder.empty() && entryNameFree(tr("Templates"), t.name)) t.folder = tr("Templates");
    project_.sortRunes();
}

int Editor::restoreEngineAssets() {
    int added = 0;
    for (const AssetDef& def : assetCatalog()) {
        // (enemies are the templates of the project, model files its own files: "+ New" lists them)
        // (road points belong to a road: "Add point" there makes them)
        if (def.kind == AssetKind::Enemy || def.kind == AssetKind::ModelFile || def.kind == AssetKind::RoadPoint) continue;
        if (std::ranges::any_of(project_.assets, [&](const ProjectAsset& a) { return a.key == def.key; })) continue;
        const std::string folder = tr(def.category);
        project_.assets.push_back({runePath(folder, freeEntryName(folder, tr(def.name))), def.key});
        ++added;
    }
    project_.sortRunes();
    return added;
}

// ---------------------------------------------------------------------------------------------------------------------
// Rename, move, delete
// ---------------------------------------------------------------------------------------------------------------------
bool Editor::moveFolder(const std::string& folder, const std::string& renamed) {
    AssetEntry taken;
    if (renamed == folder || renamed.starts_with(folder + "/") || findEntry(renamed, taken)) return false;
    // The folder, its subfolders and everything below it get the new beginning of their path
    auto moved = [&](const std::string& path) -> std::optional<std::string> {
        if (path == folder) return renamed;
        if (path.starts_with(folder + "/")) return renamed + path.substr(folder.size());
        return std::nullopt;
    };
    for (std::string& f : project_.runeFolders)
        if (auto to = moved(f)) f = *to;
    for (Rune& r : project_.runes)
        if (auto to = moved(r.path)) {
            if (scene_ && scene_->rune == r.path) {
                scene_->rune = *to;
                changed_ = true;
            }
            renameTabs(Workspace::Logic, r.path, *to);
            renameRuneReferences(r.path, *to);
            r.path = *to;
        }
    for (std::string& path : project_.projectRunes)
        if (auto to = moved(path)) path = *to;
    for (ProjectAsset& a : project_.assets)
        if (auto to = moved(a.path)) a.path = *to;
    for (AssetTemplate& t : project_.templates)
        if (auto to = moved(t.folder)) t.folder = *to;
    for (auto& [scene, sceneFolder] : project_.sceneFolders)
        if (auto to = moved(sceneFolder)) sceneFolder = *to;
    if (auto to = moved(assetFolder_)) assetFolder_ = *to;
    if (cardChosen_ == folder + "/") cardChosen_ = renamed + "/";
    else if (auto to = moved(cardChosen_)) cardChosen_ = *to;
    project_.sortRunes();
    projectChanged();
    return true;
}

bool Editor::moveRune(const std::string& path, const std::string& renamed) {
    Rune* rune = project_.findRune(path);
    AssetEntry taken;
    if (!rune || renamed == path || findEntry(renamed, taken)) return false;
    rune->path = renamed;
    renameTabs(Workspace::Logic, path, renamed);
    renameRuneReferences(path, renamed);
    std::ranges::replace(project_.projectRunes, path, renamed);
    if (cardChosen_ == path) cardChosen_ = renamed;
    if (scene_ && scene_->rune == path) { // the open scene names it: take the new name along
        scene_->rune = renamed;
        changed_ = true;
    }
    project_.sortRunes();
    projectChanged();
    return true;
}

bool Editor::renameTemplate(const std::string& before, const std::string& name) {
    const int index = project_.templateIndex(before);
    // (the logic names a template by its name alone: it must be the only one of that name in the whole project)
    if (index < 0 || !isRuneName(name) || project_.templateIndex(name) >= 0 ||
        !entryNameFree(project_.templates[(size_t)index].folder, name))
        return false;
    AssetTemplate& t = project_.templates[(size_t)index];
    if (cardChosen_ == runePath(t.folder, before)) cardChosen_ = runePath(t.folder, name);
    t.name = name;
    renameReferences(PinType::Template, before, name); // nodes and placed enemies follow along
    renameTabs(Workspace::Templates, before, name);
    if (placingTemplate_ == before) placingTemplate_ = name;
    projectChanged();
    return true;
}

bool Editor::deleteTemplate(const std::string& name) {
    const int index = project_.templateIndex(name);
    if (index < 0) return false;
    if (project_.templates.size() <= 1) {
        say(tr("The last template stays - a project needs one"));
        return false;
    }
    closeTabsOf(Workspace::Templates, name);
    project_.templates.erase(project_.templates.begin() + index);
    templateSelected_ = std::clamp(templateSelected_, 0, (int)project_.templates.size() - 1);
    if (placingTemplate_ == name) placing_.clear();
    projectChanged(); // nodes that name it now show an error
    return true;
}

void Editor::newTemplate(const std::string& folder) {
    std::string name;
    for (int n = (int)project_.templates.size() + 1;
         name.empty() || project_.templateIndex(name) >= 0 || !entryNameFree(folder, name); ++n)
        name = trf("Enemy {}", n);
    project_.templates.push_back({.name = name, .base = "enemy"});
    project_.templates.back().fillDefaults();
    project_.templates.back().folder = folder;
    project_.sortRunes();
    projectChanged();
    select(0);
    cardChosen_ = runePath(folder, name);
    beginRename(renameKeyOf(cardChosen_), name);
}

bool Editor::renameEntry(const AssetEntry& entry, const std::string& name) {
    const std::string folder = pathFolder(entry.path), before = pathName(entry.path);
    if (name == before) return true;
    if (entry.kind == EntryKind::Scene) {
        say(tr("A scene keeps its name here - rename its folder in the file manager (project menu: show the folder)"), 6);
        return false;
    }
    if (!isRuneName(name)) {
        say(tr("Not a valid name (no / \\ : * ? \" < > |)"));
        return false;
    }
    if (!entryNameFree(folder, name) || (entry.kind == EntryKind::Template && project_.templateIndex(name) >= 0)) {
        say(trf("\"{}\" exists already", name));
        return false;
    }
    const std::string renamed = runePath(folder, name);
    switch (entry.kind) {
    case EntryKind::Folder: return moveFolder(entry.path, renamed);
    case EntryKind::Rune: return moveRune(entry.path, renamed);
    case EntryKind::Template: return renameTemplate(before, name);
    case EntryKind::Asset:
        project_.assets[entry.index].path = renamed;
        if (cardChosen_ == entry.path) cardChosen_ = renamed;
        if (placingName_ == before) placingName_ = name;
        project_.sortRunes();
        projectChanged();
        return true;
    case EntryKind::Scene: break; // (above)
    }
    return false;
}

bool Editor::moveEntry(const AssetEntry& entry, const std::string& folder) {
    const std::string name = pathName(entry.path);
    if (pathFolder(entry.path) == folder) return true;
    if (entry.kind == EntryKind::Folder && (folder == entry.path || folder.starts_with(entry.path + "/"))) {
        say(tr("A folder cannot be moved into itself"));
        return false;
    }
    if (!entryNameFree(folder, name)) {
        say(trf("\"{}\" exists already in that folder", name));
        return false;
    }
    const std::string renamed = runePath(folder, name);
    switch (entry.kind) {
    case EntryKind::Folder: moveFolder(entry.path, renamed); break;
    case EntryKind::Rune: moveRune(entry.path, renamed); break;
    case EntryKind::Template: project_.templates[entry.index].folder = folder; break;
    case EntryKind::Asset: project_.assets[entry.index].path = renamed; break;
    case EntryKind::Scene: project_.setSceneFolder(name, folder); break;
    }
    if (cardChosen_ == entry.path) cardChosen_.clear(); // it is no longer in the folder shown
    project_.sortRunes();
    projectChanged();
    say(folder.empty() ? trf("{} moved to the top level", name) : trf("{} moved to {}", name, folder), 3);
    return true;
}

void Editor::deleteEntry(const AssetEntry& entry) {
    const std::string name = pathName(entry.path);
    switch (entry.kind) {
    case EntryKind::Folder: {
        // With everything in it. A template the project cannot do without moves to the top level instead
        const std::string prefix = entry.path + "/";
        std::vector<std::string> runes, templates;
        for (const Rune& r : project_.runes)
            if (r.path.starts_with(prefix)) runes.push_back(r.path);
        for (const AssetTemplate& t : project_.templates)
            if (t.folder == entry.path || t.folder.starts_with(prefix)) templates.push_back(t.name);
        for (const std::string& path : runes) deleteRune(path);
        for (const std::string& t : templates)
            if (!deleteTemplate(t)) project_.templates[(size_t)project_.templateIndex(t)].folder.clear();
        std::erase_if(project_.assets, [&](const ProjectAsset& a) { return a.path.starts_with(prefix); });
        // (scenes are not deleted with a folder: they come back to the top level)
        std::erase_if(project_.sceneFolders, [&](const auto& s) { return s.second == entry.path || s.second.starts_with(prefix); });
        std::erase_if(project_.runeFolders, [&](const std::string& f) { return f == entry.path || f.starts_with(prefix); });
        if (assetFolder_ == entry.path || assetFolder_.starts_with(prefix)) assetFolder_ = pathFolder(entry.path);
        break;
    }
    case EntryKind::Rune: deleteRune(entry.path); break;
    case EntryKind::Template:
        if (!deleteTemplate(name)) return;
        break;
    case EntryKind::Asset:
        if (placing_ == project_.assets[entry.index].key) placing_.clear();
        project_.assets.erase(project_.assets.begin() + (std::ptrdiff_t)entry.index);
        break;
    case EntryKind::Scene:
        say(tr("A scene is not deleted here - remove its folder in the file manager (project menu: show the folder)"), 6);
        return;
    }
    cardChosen_.clear();
    project_.sortRunes();
    projectChanged();
    say(trf("{} deleted - Ctrl+Z brings it back", name), 4);
}

void Editor::openEntry(const AssetEntry& entry) {
    switch (entry.kind) {
    case EntryKind::Folder:
        assetFolder_ = entry.path;
        assetScroll_ = 0;
        cardChosen_.clear();
        assetSearch_.clear(); // (found by the search: now its content is shown)
        assetFilter_ = AssetFilter::All;
        break;
    case EntryKind::Rune: openRune(entry.path); break;
    case EntryKind::Template:
        placing_.clear();
        openTab(Workspace::Templates, project_.templates[entry.index].name);
        break;
    case EntryKind::Asset: armEntry(entry); break;
    case EntryKind::Scene: openSceneEntry(sceneList_[entry.index]); break;
    }
}

void Editor::openSceneEntry(const std::string& name) {
    if (scene_ && scene_->name == name && !scenesOpen_) return; // it is the open one
    if (scene_ && changed_ &&
        !confirmed("open-scene " + name, trf("{} has unsaved changes - save first (Ctrl+S), or open it again to discard them", scene_->name)))
        return;
    if (openScene(name, false)) scenesOpen_ = false;
}

void Editor::armEntry(const AssetEntry& entry) {
    if (entry.kind == EntryKind::Asset) {
        const ProjectAsset& asset = project_.assets[entry.index];
        placing_ = asset.key;
        placingTemplate_.clear();
        placingName_ = asset.key == kPrefabKey ? entry.path : pathName(entry.path); // (a prefab is found by its path)
        placingData_ = asset.data;
    } else if (entry.kind == EntryKind::Template) {
        placing_ = "enemy";
        placingTemplate_ = project_.templates[entry.index].name;
        placingName_.clear();
    } else {
        return;
    }
    tool_ = Tool::Select;
}

// ---------------------------------------------------------------------------------------------------------------------
// Assets of the project itself: prefabs and model files
// ---------------------------------------------------------------------------------------------------------------------
// A prefab: the selected objects with everything below them as an asset (their text as a small scene, around their
// middle). Placing it puts copies into the scene – they are not linked to the prefab
void Editor::makePrefab() {
    const std::vector<uint32_t> roots = selectionRoots();
    if (roots.empty() || !scene_) {
        say(tr("Select the objects that should become a prefab first"));
        return;
    }
    Scene clip = clipOf(roots);
    const Vec3 center = clipCenter(clip);
    std::string name = tr("Prefab");
    for (SceneEntity& e : clip.entities)
        if (e.parent == 0) {
            e.position.x -= center.x;
            e.position.z -= center.z;
            if (roots.size() == 1) name = e.name; // one object: the prefab is called like it
        }
    if (!isRuneName(name)) name = tr("Prefab");
    name = freeEntryName(assetFolder_, name);
    clip.name = name;
    project_.assets.push_back({runePath(assetFolder_, name), std::string(kPrefabKey), clip.text()});
    project_.sortRunes();
    projectChanged();
    const std::string path = runePath(assetFolder_, name);
    select(0);
    cardChosen_ = path;
    say(trn("{} object is now the prefab {} - click its card, then into the scene",
            "{} objects are now the prefab {} - click its card, then into the scene", (long long)clip.entities.size(), name), 5);
}

bool Editor::importModelFile(const std::filesystem::path& file) {
    const std::u8string wide = file.filename().u8string();
    const std::string name(wide.begin(), wide.end());
    if (!isModelFileName(name)) {
        say(trf("{} is not a model the editor reads - export it as glTF binary (.glb)", name), 6);
        return false;
    }
    // Into the folder "models" of the project, unless it lies there already
    const std::filesystem::path dir = projectDirFor(project_.name) / "models", target = dir / file.filename();
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (!std::filesystem::equivalent(file, target, ec)) {
        ec.clear();
        std::filesystem::copy_file(file, target, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) {
            say(trf("Cannot copy {} into the project: {}", name, ec.message()), 6);
            return false;
        }
    }
    if (std::filesystem::file_size(target, ec) > kMaxModelFileBytes)
        say(trf("{} is larger than {} MB: a server does not send it to the players", name, kMaxModelFileBytes >> 20), 8);
    modelChoicesAt_ = -100; // the lists of model files read the folder anew
    if (std::ranges::any_of(project_.assets, [&](const ProjectAsset& a) { return a.key == kModelFileKey && a.data == name; })) {
        reloadProjectModels(true); // the file is new: load it again
        return true;
    }
    const std::string stem = name.substr(0, name.size() - 4), entry = freeEntryName(assetFolder_, isRuneName(stem) ? stem : tr("Model"));
    project_.assets.push_back({runePath(assetFolder_, entry), std::string(kModelFileKey), name});
    project_.sortRunes();
    projectChanged();
    select(0);
    cardChosen_ = runePath(assetFolder_, entry);
    return true;
}

int Editor::importModelFolder() {
    int added = 0;
    std::error_code ec;
    std::vector<std::filesystem::path> files;
    for (const auto& item : std::filesystem::directory_iterator(projectDirFor(project_.name) / "models", ec))
        if (item.is_regular_file(ec)) files.push_back(item.path());
    std::sort(files.begin(), files.end());
    for (const std::filesystem::path& file : files) {
        const std::u8string wide = file.filename().u8string();
        const std::string name(wide.begin(), wide.end());
        if (!isModelFileName(name) ||
            std::ranges::any_of(project_.assets, [&](const ProjectAsset& a) { return a.key == kModelFileKey && a.data == name; }))
            continue;
        if (importModelFile(file)) ++added;
    }
    return added;
}

// ---------------------------------------------------------------------------------------------------------------------
// Explanation of a card (Editor::tip): its whole name – a card shortens it – and what it is
// ---------------------------------------------------------------------------------------------------------------------
// Kind of map and number of objects of a scene, read from its scene.txt without loading it (the open scene is asked
// directly). Kept for the one scene asked last, for a few seconds – the mouse rests on one card at a time
Editor::SceneFacts Editor::sceneFacts(const std::string& name) {
    if (scene_ && scene_->name == name)
        return {.found = true, .custom = scene_->grid != nullptr, .halfSize = scene_->grid ? scene_->grid->halfSize : 0,
                .objects = scene_->entities.size()};
    if (sceneFactsOf_ == name && time_ - sceneFactsAt_ < 3) return sceneFacts_;
    sceneFactsOf_ = name;
    sceneFactsAt_ = time_;
    sceneFacts_ = {};
    std::error_code ec;
    std::filesystem::path file = sceneDirFor(name, project_.name) / "scene.txt";
    if (!std::filesystem::exists(file, ec)) file = sceneDirFor(name) / "scene.txt"; // the older shared folder
    std::ifstream in(file);
    if (!in) return sceneFacts_; // (a built-in example has no file)
    sceneFacts_.found = true;
    for (std::string row; std::getline(in, row);) {
        if (row.starts_with("object ")) {
            ++sceneFacts_.objects;
        } else if (row.starts_with("terrain custom ")) {
            sceneFacts_.custom = true;
            sceneFacts_.halfSize = std::strtof(row.c_str() + 15, nullptr);
        }
    }
    return sceneFacts_;
}

void Editor::entryTip(const AssetEntry& entry) {
    const std::string name = pathName(entry.path), folder = pathFolder(entry.path);
    std::vector<TipLine> lines;
    auto add = [&](std::string text, uint32_t color = 0) { lines.push_back({std::move(text), color}); };
    switch (entry.kind) {
    case EntryKind::Folder: {
        add(tr("Folder"));
        // What lies in it (not in the folders below it), one line per kind
        size_t count[5] = {};
        for (const AssetEntry& inside : folderEntries(entry.path)) ++count[(int)inside.kind];
        if (const size_t n = count[(int)EntryKind::Folder]) add(trn("{} folder", "{} folders", (long long)n));
        if (const size_t n = count[(int)EntryKind::Scene]) add(trn("{} scene", "{} scenes", (long long)n));
        if (const size_t n = count[(int)EntryKind::Rune]) add(trn("{} rune", "{} runes", (long long)n));
        if (const size_t n = count[(int)EntryKind::Template]) add(trn("{} template", "{} templates", (long long)n));
        if (const size_t n = count[(int)EntryKind::Asset]) add(trn("{} asset", "{} assets", (long long)n));
        if (lines.size() == 1) add(tr("Empty##folder"));
        break;
    }
    case EntryKind::Rune: {
        const Rune& rune = project_.runes[entry.index];
        add(tr(runeKindName(rune.kind)));
        if (rune.kind == RuneKind::Character)
            add(trf("Movement: {}", rune.character.movement == Movement::Side ? tr("Jump and run") : tr("Free (3D)")));
        if (rune.kind == RuneKind::Camera) add(trf("View: {}", tr(cameraViewName(rune.camera.view))));
        if (rune.kind == RuneKind::Logic || !rune.graph.nodes.empty())
            add(trn("{} node", "{} nodes", (long long)rune.graph.nodes.size()));
        if (!rune.graph.variables.empty()) add(trn("{} variable", "{} variables", (long long)rune.graph.variables.size()));
        // Who uses it: the project, the open scene
        const size_t before = lines.size();
        if (project_.runsInProject(rune.path)) add(tr("Runs in every match of the project"), th().accent);
        if (project_.characterRune == rune.path) add(tr("Character of the project"), th().accent);
        if (project_.cameraRune == rune.path) add(tr("Camera of the project"), th().accent);
        if (project_.hudRune == rune.path) add(tr("HUD of the project"), th().accent);
        if (scene_ && (scene_->rune == rune.path || scene_->character == rune.path || scene_->camera == rune.path))
            add(trf("In the scene {}", scene_->name), th().accent);
        if (lines.size() == before && rune.kind == RuneKind::Logic) add(tr("Runs in no match yet"));
        for (const auto& [path, errors] : matchRuneErrors_)
            if (path == rune.path && errors > 0) add(trn("{} error", "{} errors", (long long)errors), th().error);
        break;
    }
    case EntryKind::Template: {
        const AssetTemplate& tmpl = project_.templates[entry.index];
        const BaseTypeDef* base = findBaseType(tmpl.base);
        add(tr("Enemy template"));
        // The values a level designer compares enemies by
        for (const char* key : {"health", "damage", "speed"})
            for (const PropertyDef& def : base ? std::span<const PropertyDef>(base->properties) : std::span<const PropertyDef>())
                if (std::string_view(def.key) == key)
                    add(trf("{}: {}", tr(def.name), numberText(tmpl.value(def.key, def.value))));
        if (const std::string model = tmpl.text("model"); !model.empty()) add(trf("Model file: {}", model));
        if (const std::string rune = tmpl.text("behavior"); !rune.empty()) add(trf("Behavior: {}", rune));
        break;
    }
    case EntryKind::Asset: {
        const ProjectAsset& asset = project_.assets[entry.index];
        if (asset.key == kPrefabKey) {
            size_t objects = 0; // (their lines in its text)
            for (size_t at = asset.data.find("\nobject "); at != std::string::npos; at = asset.data.find("\nobject ", at + 1)) ++objects;
            add(tr("Prefab"));
            add(trn("{} object", "{} objects", (long long)objects));
        } else if (asset.key == kModelFileKey) {
            add(trf("Model file: {}", asset.data));
            std::error_code ec;
            const std::u8string file(asset.data.begin(), asset.data.end());
            const auto bytes = std::filesystem::file_size(projectDirFor(project_.name) / "models" / file, ec);
            if (ec) add(tr("The file is missing in the folder \"models\" of the project"), th().error);
            else add(trf("{} KB", (bytes + 1023) / 1024));
        } else if (const AssetDef* def = findAsset(asset.key)) {
            if (name != tr(def->name)) add(tr(def->name)); // (renamed in the project: what it is)
            if (const char* help = assetKindHelp(def->kind); help[0]) add(tr(help));
            add(trf("Asset of the engine: {}", asset.key));
        } else {
            add(trf("Asset of the engine: {}", asset.key));
            add(tr("This version of the engine does not know it"), th().error);
        }
        break;
    }
    case EntryKind::Scene: {
        add(tr("Scene"));
        if (const SceneFacts facts = sceneFacts(name); facts.found) {
            const long long edge = std::llround(2 * facts.halfSize);
            add(facts.custom ? trf("Custom map, {} x {} m", edge, edge) : tr("Valley from seed"));
            add(trn("{} object", "{} objects", (long long)facts.objects));
        }
        if (project_.map == name) add(tr("Map of the project"), th().accent);
        if (scene_ && scene_->name == name) add(tr("Open##state"), th().accent);
        break;
    }
    }
    // Where it lies – when the cards are not those of its folder (results of a search)
    if (folder != assetFolder_) add(trf("Folder: {}", folder.empty() ? tr("(top level)") : folder));
    tip("card " + entry.path, name, std::move(lines));
}

// ---------------------------------------------------------------------------------------------------------------------
// Menus
// ---------------------------------------------------------------------------------------------------------------------
void Editor::entryMenu(const AssetEntry& entry) {
    // (the entry by its path: until the click the lists may have changed)
    const std::string path = entry.path;
    auto with = [this, path](void (Editor::*action)(const AssetEntry&)) {
        return [this, path, action] {
            AssetEntry now;
            if (findEntry(path, now)) (this->*action)(now);
        };
    };
    std::vector<PopupItem> items;
    if (entry.kind != EntryKind::Asset) items.push_back({.label = tr("Open"), .run = with(&Editor::openEntry)});
    if (entry.kind == EntryKind::Asset || entry.kind == EntryKind::Template)
        items.push_back({.label = tr("Place in the scene"), .run = with(&Editor::armEntry)});
    if (entry.kind == EntryKind::Scene) {
        const std::string scene = sceneList_[entry.index];
        items.push_back({.label = tr("Use as the map of the project"), .run = [this, scene] {
                             project_.map = scene;
                             projectChanged();
                             say(trf("{} is now the map of the project {} - save with Ctrl+S", scene, project_.name));
                         }, .enabled = project_.map != scene});
    } else {
        items.push_back({.label = tr("Rename"), .key = "F2", .run = [this, path] { beginRename(renameKeyOf(path), pathName(path)); }});
    }
    items.push_back({.label = tr("Move to ..."), .run = [this, path] {
                         // The folders to choose from: all but the one it lies in and, for a folder, itself and below
                         AssetEntry now;
                         if (!findEntry(path, now)) return;
                         std::vector<PopupItem> folders;
                         folders.push_back({.label = tr("Move to")});
                         std::vector<std::string> all{std::string()};
                         all.insert(all.end(), project_.runeFolders.begin(), project_.runeFolders.end());
                         for (const std::string& folder : all) {
                             if (folder == pathFolder(path)) continue;
                             if (now.kind == EntryKind::Folder && (folder == path || folder.starts_with(path + "/"))) continue;
                             folders.push_back({.label = folder.empty() ? tr("(top level)") : folder, .run = [this, path, folder] {
                                                    AssetEntry moving;
                                                    if (findEntry(path, moving)) moveEntry(moving, folder);
                                                }});
                         }
                         if (folders.size() == 1) say(tr("There is no other folder - make one first (right click on empty space)"));
                         else openPopup(std::move(folders));
                     }});
    if (entry.kind != EntryKind::Scene) {
        items.push_back({.separator = true});
        items.push_back({.label = tr("Delete"), .key = "Del", .run = with(&Editor::deleteEntry)});
    }
    openPopup(std::move(items));
}

void Editor::newEntryMenu() {
    std::vector<PopupItem> items;
    items.push_back({.label = tr("New in this folder")});
    items.push_back({.label = tr("Folder"), .run = [this] { newRuneEntry(true); }});
    items.push_back({.label = tr("Rune"), .run = [this] { newRuneEntry(false); }});
    items.push_back({.label = tr("Character"), .run = [this] { newRuneEntry(false, RuneKind::Character); }});
    items.push_back({.label = tr("Camera"), .run = [this] { newRuneEntry(false, RuneKind::Camera); }});
    items.push_back({.label = tr("HUD"), .run = [this] { newRuneEntry(false, RuneKind::Hud); }});
    items.push_back({.label = tr("Enemy template"), .run = [this] { newTemplate(assetFolder_); }});
    items.push_back({.label = tr("Scene ..."), .run = [this] { closeScene(); }}); // the page with the form "New scene"
    items.push_back({.separator = true});
    items.push_back({.label = tr("Prefab from the selected objects"), .run = [this] { makePrefab(); },
                     .enabled = scene_ && selected_ != 0});
    items.push_back({.label = tr("Model files of the project (.glb)"), .run = [this] {
                         const int added = importModelFolder();
                         say(added > 0 ? trn("{} model file added as an asset", "{} model files added as assets", added)
                                       : tr("No new .glb file in the folder \"models\" of the project - put files there, or "
                                            "drag them onto the window"),
                             6);
                     }});
    items.push_back({.label = tr("Restore the assets of the engine"), .run = [this] {
                         const int added = restoreEngineAssets();
                         if (added > 0) projectChanged();
                         say(added > 0 ? trn("{} asset of the engine added again", "{} assets of the engine added again", added)
                                       : tr("The project has all assets of the engine"));
                     }});
    openPopup(std::move(items));
}

// ---------------------------------------------------------------------------------------------------------------------
// The area
// ---------------------------------------------------------------------------------------------------------------------
// One step through the folders shown before (-1) or back again (+1). Folders that are gone meanwhile are left out
void Editor::assetGo(int direction) {
    std::vector<std::string>& from = direction < 0 ? assetBack_ : assetForward_;
    std::vector<std::string>& to = direction < 0 ? assetForward_ : assetBack_;
    auto shown = [&](const std::string& folder) {
        return folder != assetFolder_ &&
               (folder.empty() || std::ranges::find(project_.runeFolders, folder) != project_.runeFolders.end());
    };
    while (!from.empty() && !shown(from.back())) from.pop_back();
    if (from.empty()) return;
    to.push_back(assetFolder_);
    assetFolder_ = assetFolderSeen_ = from.back();
    from.pop_back();
    assetScroll_ = 0;
    cardChosen_.clear();
}

void Editor::drawAssets() {
    const float S = s(), x0 = viewLeft(), y0 = viewBottom(), w0 = viewRight() - viewLeft(), h0 = contentBottom() - y0;
    const float line = std::max(1.0f, std::round(S)), stripH = std::round(kStripH * S), pad = 6 * S;
    const Input& in = window_->input();
    panelGround(x0, y0, w0, h0);
    overlay_->rect(x0, y0, w0, stripH, th().header);
    overlay_->rect(x0, y0, w0, line, th().border);
    overlay_->rect(x0, y0 + stripH - line, w0, line, th().border);
    if (!assetFolder_.empty() && std::ranges::find(project_.runeFolders, assetFolder_) == project_.runeFolders.end())
        assetFolder_.clear(); // the folder shown is gone (deleted, undone)

    // History of the folders: whatever showed another folder since the frame before (a double click, the path, a
    // script, renaming) made a step one can go back
    if (assetHistoryOf_ != project_.name) {
        assetHistoryOf_ = project_.name;
        assetBack_.clear();
        assetForward_.clear();
        assetFolderSeen_ = assetFolder_;
    }
    if (assetFolder_ != assetFolderSeen_) {
        assetBack_.push_back(assetFolderSeen_);
        if (assetBack_.size() > kFolderHistory) assetBack_.erase(assetBack_.begin());
        assetForward_.clear();
        assetFolderSeen_ = assetFolder_;
    }
    // The side buttons of the mouse over the area, or Alt + left/right: back and forward. While the cards are the
    // results of a search, "back" leaves the search (the folder it was started in shows again)
    if (!dividerBusy() && in.mouseX() >= x0 && in.mouseX() < x0 + w0 && in.mouseY() >= y0 && in.mouseY() < y0 + h0) {
        const bool alt = in.isKeyHeld(VK_MENU) && !ui_->typing();
        const bool back = in.wasKeyPressed(VK_XBUTTON1) || (alt && in.wasKeyPressed(VK_LEFT));
        const bool forward = in.wasKeyPressed(VK_XBUTTON2) || (alt && in.wasKeyPressed(VK_RIGHT));
        if (back && (!assetSearch_.empty() || assetFilter_ != AssetFilter::All)) {
            assetSearch_.clear();
            assetFilter_ = AssetFilter::All;
            assetScroll_ = 0;
            ui_->focus(-1);
        } else if (back || forward) {
            assetGo(back ? -1 : 1);
        }
    }

    if (time_ - sceneListAt_ > 3) { // the scenes of the project are cards too (their folders may change outside)
        sceneList_ = listScenes(project_.name);
        sceneListAt_ = time_;
    }
    // A card being dragged lands in the folder under the mouse: a part of the path or a folder card
    std::string dropFolder;
    bool        dropHere = false;
    const std::string dragPath = cardDrag_.ends_with('/') ? cardDrag_.substr(0, cardDrag_.size() - 1) : cardDrag_;
    auto dropTarget = [&](const std::string& folder, float x, float y, float w, float h) {
        if (!cardDragging_ || in.mouseX() < x || in.mouseX() >= x + w || in.mouseY() < y || in.mouseY() >= y + h) return;
        if (folder == dragPath || folder == pathFolder(dragPath) || folder.starts_with(dragPath + "/")) return;
        dropFolder = folder;
        dropHere = true;
        overlay_->outline(x, y, w, h, std::max(2.0f, 2 * S), th().accent);
    };

    // Strip: "+ New" on the right, before it the path – every part leads to that folder
    const float buttonY = y0 + line + 2 * S, buttonH = stripH - 2 * line - 4 * S;
    const std::string newLabel = tr("+ New");
    const float newW = Overlay::textWidth(newLabel, S, FontStyle::Bold) + 16 * S;
    if (ui_->button(newLabel, x0 + w0 - pad - newW, buttonY, newW, buttonH)) newEntryMenu();
    // Left of it: the search field and the kind to show (both leave when the strip is too narrow for the path)
    float toolsLeft = x0 + w0 - pad - newW;
    if (w0 > 420 * S) {
        const float searchW = std::min(170 * S, w0 * 0.22f), iconW = iconSize();
        toolsLeft -= searchW + 4 * S;
        ui_->textField("", assetSearch_, 40, toolsLeft, buttonY, searchW, buttonH, iconW + 5 * S);
        iconCentered(Icon::Search, toolsLeft + iconW * 0.5f, buttonY + buttonH * 0.5f, th().textDim);
        if (assetSearch_.empty())
            overlay_->text(toolsLeft + iconW + 11 * S, buttonY + (buttonH - Overlay::lineHeight(S)) * 0.5f, tr("Search"), th().textDim, S);
        float filterW = 0;
        const std::string filterLabel = tr(assetFilterName(assetFilter_));
        const float filterMax = 130 * S, filterNeed = Overlay::textWidth(filterLabel, S, FontStyle::Bold) + 2 * kButtonPad * S + iconW;
        toolsLeft -= std::min(filterMax, filterNeed) + 4 * S;
        if (dropButton(filterLabel, toolsLeft, buttonY, filterMax, buttonH, filterW)) {
            std::vector<PopupItem> kinds;
            kinds.push_back({.label = tr("Show")});
            for (int i = 0; i < (int)AssetFilter::Count; ++i)
                kinds.push_back({.label = tr(assetFilterName((AssetFilter)i)), .run = [this, i] {
                                     assetFilter_ = (AssetFilter)i;
                                     assetScroll_ = 0;
                                 }});
            openPopup(std::move(kinds));
        }
        if (assetFilter_ != AssetFilter::All) // a filter is on: mark the button
            overlay_->rect(toolsLeft, buttonY + buttonH - std::max(2.0f, 2 * S), filterW, std::max(2.0f, 2 * S), th().accent);
        // Order of the cards
        const std::string sortLabel = tr(assetSortName(assetSort_));
        const float sortNeed = Overlay::textWidth(sortLabel, S, FontStyle::Bold) + 2 * kButtonPad * S + iconW;
        toolsLeft -= std::min(filterMax, sortNeed) + 4 * S;
        float sortW = 0;
        if (dropButton(sortLabel, toolsLeft, buttonY, filterMax, buttonH, sortW)) {
            std::vector<PopupItem> orders;
            orders.push_back({.label = tr("Sort by")});
            for (int i = 0; i < (int)AssetSort::Count; ++i)
                orders.push_back({.label = tr(assetSortName((AssetSort)i)), .run = [this, i] {
                                      assetSort_ = (AssetSort)i;
                                      assetScroll_ = 0;
                                      saveSettings();
                                  }});
            openPopup(std::move(orders));
        }
    }
    const bool searching = !assetSearch_.empty() || assetFilter_ != AssetFilter::All;
    struct Crumb {
        std::string label, folder;
    };
    std::vector<Crumb> crumbs{{tr("Assets"), {}}};
    for (size_t start = 0; start < assetFolder_.size();) {
        const size_t slash = assetFolder_.find('/', start);
        const size_t end = slash == std::string::npos ? assetFolder_.size() : slash;
        crumbs.push_back({assetFolder_.substr(start, end - start), assetFolder_.substr(0, end)});
        start = end + 1;
    }
    auto crumbWidth = [&](const Crumb& c) { return Overlay::textWidth(c.label, S, FontStyle::Bold) + 10 * S; };
    const float sepW = Overlay::textWidth("/", S) + 4 * S, room = toolsLeft - x0 - 2 * pad;
    size_t first = 0; // too long for the strip: the parts at the front are left out
    auto total = [&] {
        float sum = 0;
        for (size_t i = first; i < crumbs.size(); ++i) sum += crumbWidth(crumbs[i]) + (i > first ? sepW : 0);
        return sum;
    };
    while (first + 1 < crumbs.size() && total() > room) ++first;
    float x = x0 + pad;
    const float textY = y0 + (stripH - Overlay::lineHeight(S)) * 0.5f;
    for (size_t i = first; i < crumbs.size(); ++i) {
        if (i > first) {
            overlay_->text(x + 2 * S, textY, "/", th().textDim, S);
            x += sepW;
        }
        const float cw = std::min(crumbWidth(crumbs[i]), std::max(room, 40 * S));
        const bool last = i + 1 == crumbs.size();
        const bool hot = !dividerBusy() && in.mouseX() >= x && in.mouseX() < x + cw && in.mouseY() >= buttonY &&
                         in.mouseY() < buttonY + buttonH;
        if (hot && !last) overlay_->rect(x, buttonY, cw, buttonH, th().hover);
        overlay_->text(x + 5 * S, textY, fitText(crumbs[i].label, cw - 10 * S, S, FontStyle::Bold),
                      last ? th().text : hot ? th().text : th().textDim, S, true, FontStyle::Bold);
        dropTarget(crumbs[i].folder, x, buttonY, cw, buttonH);
        if (hot && !last && in.wasMouseClicked()) {
            assetFolder_ = crumbs[i].folder;
            assetScroll_ = 0;
            cardChosen_.clear();
            return;
        }
        x += cw;
    }

    // Cards of the folder in rows (a taller area shows more of them); the mouse wheel over the cards scrolls
    // (searching or filtering: everything of the project that fits, from all folders)
    std::vector<AssetEntry> entries = searching ? searchEntries() : folderEntries(assetFolder_);
    if (!searching) sortEntries(entries);
    const float gridTop = y0 + stripH + pad, gridBottom = y0 + h0 - 4 * S, gap = 5 * S;
    const float cardH = std::min(gridBottom - gridTop, 104 * S), cardW = std::max(92 * S, cardH - 12 * S);
    const bool overGrid = !dividerBusy() && in.mouseX() >= x0 && in.mouseX() < x0 + w0 && in.mouseY() >= gridTop &&
                          in.mouseY() < y0 + h0;
    bool overCard = false;
    if (cardH >= 40 * S) { // (a lower area has no room for cards)
        const int perRow = std::max(1, (int)((w0 - 2 * pad + gap) / (cardW + gap)));
        const int rows = ((int)entries.size() + perRow - 1) / perRow;
        if (overGrid && in.wheel() != 0) assetScroll_ -= in.wheel() * (cardH + gap);
        assetScroll_ = std::clamp(assetScroll_, 0.0f, std::max(0.0f, (float)rows * (cardH + gap) - gap - (gridBottom - gridTop)));
        if (entries.empty())
            overlay_->text(x0 + pad + 2 * S, gridTop + 2 * S,
                          fitText(searching ? tr("Nothing in the project fits the search.")
                                            : tr("This folder is empty. Right click: new folder, rune, template ..."),
                                  w0 - 2 * pad, S),
                          th().textDim, S);
        for (size_t i = 0; i < entries.size(); ++i) {
            const AssetEntry& entry = entries[i];
            const int col = (int)i % perRow, row = (int)i / perRow;
            const float cx = x0 + pad + (float)col * (cardW + gap), cy = gridTop + (float)row * (cardH + gap) - assetScroll_;
            if (cy < gridTop - 1 || cy + cardH > gridBottom + 1) continue; // only whole cards
            const std::string key = entry.kind == EntryKind::Folder ? entry.path + "/" : entry.path;
            const std::string name = pathName(entry.path);
            const Rune* rune = entry.kind == EntryKind::Rune ? &project_.runes[entry.index] : nullptr;
            const AssetTemplate* tmpl = entry.kind == EntryKind::Template ? &project_.templates[entry.index] : nullptr;
            const ProjectAsset* asset = entry.kind == EntryKind::Asset ? &project_.assets[entry.index] : nullptr;
            const AssetDef* def = asset ? findAsset(asset->key) : nullptr;
            const bool prefab = asset && asset->key == kPrefabKey, modelFile = asset && asset->key == kModelFileKey;
            const bool sceneCard = entry.kind == EntryKind::Scene;
            const bool armed = (prefab && placing_ == kPrefabKey && placingName_ == entry.path) ||
                               (def && placing_ == def->key && placingName_ == name) ||
                               (tmpl && placing_ == "enemy" && placingTemplate_ == tmpl->name);
            const bool selected = cardChosen_ == key;
            const bool hot = overGrid && in.mouseX() >= cx && in.mouseX() < cx + cardW && in.mouseY() >= cy && in.mouseY() < cy + cardH;
            overCard |= hot;
            const bool clicked = ui_->card(cx, cy, cardW, cardH, selected || armed) && !renaming(renameKeyOf(entry.path));
            if (clicked) {
                const bool twice = cardClicked_ == key && time_ - cardClickAt_ < kDoubleClick;
                select(0); // the inspector shows the card (like the details of an asset)
                cardChosen_ = key;
                cardClicked_ = twice ? std::string() : key;
                cardClickAt_ = time_;
                if (twice) {
                    openEntry(entry);
                    return; // another folder or tab is shown now
                }
                // An asset or template: the next click into the scene places it; a second click on the card takes that back
                if (armed) placing_.clear();
                else armEntry(entry);
                cardDrag_ = key; // held: dragging moves it
                cardDragX_ = in.mouseX();
                cardDragY_ = in.mouseY();
                cardDragging_ = false;
            }
            if (hot && in.wasRightClicked()) {
                select(0);
                cardChosen_ = key;
                entryMenu(entry);
            }
            // Picture: thumbnail of an asset, the drawn figure of a template, otherwise the icon of its kind
            const float pic = std::min(cardW - 8 * S, cardH - 24 * S);
            if (tmpl) {
                const MonsterDef look = Project::monsterDefsOf({tmpl, 1}).front();
                drawTemplateIcon(cx + (cardW - pic) * 0.5f, cy + 3 * S, pic, look.style);
                if (!look.style.model.empty())
                    overlay_->textCentered(cx + cardW * 0.5f, cy + 4 * S, fitText(look.style.model, cardW - 8 * S, S * 0.8f),
                                          th().textDim, S * 0.8f);
            } else if (const size_t index = def ? (size_t)(def - assetCatalog().data()) : 0;
                       def && !modelFile && index < hasThumb_.size() && hasThumb_[index]) {
                const int atlasRow = (int)HudRenderer::kImageAtlasSize / kThumbSize;
                const float cell = (float)kThumbSize / (float)HudRenderer::kImageAtlasSize;
                const float u = (float)((int)index % atlasRow) * cell, v = (float)((int)index / atlasRow) * cell;
                overlay_->image(cx + (cardW - pic) * 0.5f, cy + 3 * S, pic, pic, u, v, u + cell, v + cell,
                               armed || selected ? 0xFFFFFFFF : 0xE6E6E6FF);
            } else {
                // Where a rune is used: by the open scene (rune, character, camera), by the project (runs, default)
                const bool used = rune && ((scene_ && (scene_->rune == rune->path || scene_->character == rune->path ||
                                                       scene_->camera == rune->path)) ||
                                           project_.runsInProject(rune->path) || project_.characterRune == rune->path ||
                                           project_.cameraRune == rune->path || project_.hudRune == rune->path);
                // A scene: the map of the project in the accent color; the open one says so
                const bool map = sceneCard && project_.map == name, open = sceneCard && scene_ && scene_->name == name;
                const Icon picture = entry.kind == EntryKind::Folder               ? Icon::Folder
                                     : rune                                        ? runeIcon(rune->kind)
                                     : sceneCard                                   ? Icon::Scene
                                     : prefab                                      ? Icon::Prefab
                                     : modelFile                                   ? Icon::Model
                                     : def && def->kind == AssetKind::Group        ? Icon::Folder
                                                                                   : Icon::Project; // (a body without a picture)
                iconCentered(picture, cx + cardW * 0.5f, cy + (cardH - 20 * S) * 0.5f,
                             entry.kind == EntryKind::Folder ? th().textDim : used || map ? th().accent : th().text, true);
                if ((map || open) && cardH >= 96 * S)
                    overlay_->textCentered(cx + cardW * 0.5f, cy + 4 * S,
                                          fitText(map && open ? tr("Map, open") : map ? tr("Map") : tr("Open##state"), cardW - 8 * S,
                                                  S * 0.85f, FontStyle::Bold),
                                          th().accent, S * 0.85f, true, FontStyle::Bold);
            }
            // A result of the search: the folder it lies in, small at the top of the card
            if (searching && !pathFolder(entry.path).empty() && cardH >= 96 * S && !tmpl)
                overlay_->textCentered(cx + cardW * 0.5f, cy + 3 * S, fitPath(pathFolder(entry.path), cardW - 8 * S, S * 0.8f),
                                      th().textDim, S * 0.8f, false);
            // Name – or the field to type a new one
            const float labelY = cy + cardH - 20 * S;
            if (renaming(renameKeyOf(entry.path))) {
                std::string typed;
                if (renameField(renameKeyOf(entry.path), cx + 3 * S, labelY - 1 * S, cardW - 6 * S, 18 * S, typed)) {
                    renameEntry(entry, typed);
                    return; // the lists have changed
                }
                continue;
            }
            overlay_->textCentered(cx + cardW * 0.5f, labelY, fitText(name, cardW - 8 * S, S, FontStyle::Bold), th().text, S,
                                  true, FontStyle::Bold);
            if (hot && !cardDragging_) entryTip(entry); // its whole name and what it is, once the mouse rests on it
            if (armed) overlay_->outline(cx, cy, cardW, cardH, std::max(2.0f, 2 * S), th().accent);
            if (entry.kind == EntryKind::Folder) dropTarget(entry.path, cx, cy, cardW, cardH);
        }
    }
    if (AssetEntry shown; !scriptTip_.empty() && // (a test run looks at the explanation of a card)
                          findEntry(scriptTip_.ends_with('/') ? scriptTip_.substr(0, scriptTip_.size() - 1) : scriptTip_, shown)) {
        entryTip(shown);
        tipPinned_ = true;
    }
    if (overGrid && !overCard && in.wasRightClicked()) newEntryMenu();
    if (overGrid && !overCard && in.wasMouseClicked()) cardChosen_.clear(); // a click on empty space: no card chosen

    // Keys for the chosen card (no object is selected then)
    AssetEntry chosen;
    const std::string chosenPath = cardChosen_.ends_with('/') ? cardChosen_.substr(0, cardChosen_.size() - 1) : cardChosen_;
    if (!ui_->typing() && selected_ == 0 && findEntry(chosenPath, chosen)) {
        if (in.wasKeyPressed(kF2) && chosen.kind != EntryKind::Scene) beginRename(renameKeyOf(chosenPath), pathName(chosenPath));
        else if (in.wasKeyPressed(VK_DELETE) && in.mouseY() >= y0) deleteEntry(chosen);
    }

    // Dragging a card: released over a folder it moves there, released over the scene an asset is placed
    if (!cardDrag_.empty()) {
        AssetEntry dragged;
        if (!findEntry(dragPath, dragged)) {
            cardDrag_.clear();
            cardDragging_ = false;
        } else if (!in.isMouseDown()) {
            Vec3 ground;
            if (cardDragging_ && dropHere) {
                moveEntry(dragged, dropFolder);
            } else if (cardDragging_ && overViewport() && groundUnderCursor(ground) &&
                       (dragged.kind == EntryKind::Asset || dragged.kind == EntryKind::Template)) {
                armEntry(dragged);
                placeAsset(placing_, ground, placingTemplate_);
                placing_.clear();
            }
            cardDrag_.clear();
            cardDragging_ = false;
        } else if (!cardDragging_ && std::hypot(in.mouseX() - cardDragX_, in.mouseY() - cardDragY_) > 6 * S) {
            cardDragging_ = true;
            placing_.clear(); // dragged instead of clicked: it is not placed by the next click
        }
        if (cardDragging_) { // its name travels with the mouse
            const std::string label = pathName(dragPath);
            const float lw = Overlay::textWidth(label, S, FontStyle::Bold) + 12 * S;
            overlay_->rect(in.mouseX() + 12 * S, in.mouseY() + 8 * S, lw, 20 * S, th().header);
            overlay_->outline(in.mouseX() + 12 * S, in.mouseY() + 8 * S, lw, 20 * S, line, th().accent);
            overlay_->text(in.mouseX() + 18 * S, in.mouseY() + 8 * S + (20 * S - Overlay::lineHeight(S)) * 0.5f, label,
                          th().text, S, false, FontStyle::Bold);
            panelHint_ = tr("Drop on a folder: move it there  ·  drop into the scene: place it");
        }
    }
    if (panelHint_.empty() && overGrid)
        panelHint_ = tr("Click: select, place with the next click into the scene  ·  double click: open  ·  right click: "
                        "rename, move, delete, new  ·  drag onto a folder: move");
}

// The chosen card in the inspector: a rune or folder (EditorRunes.cpp), a template, an asset of the engine
bool Editor::drawAssetInspector(float x, float& y, float w) {
    const float S = s(), rowH = kRowH * S, gap = 6 * S, labelW = 70 * S;
    AssetEntry entry;
    const std::string path = cardChosen_.ends_with('/') ? cardChosen_.substr(0, cardChosen_.size() - 1) : cardChosen_;
    if (!findEntry(path, entry) || (entry.kind == EntryKind::Folder) != cardChosen_.ends_with('/')) return false;
    if (entry.kind == EntryKind::Folder || entry.kind == EntryKind::Rune) {
        drawRuneInspector(x, y, w);
        return true;
    }
    auto heading = [&](std::string_view text) {
        overlay_->text(x, y, text, th().accent, S, true, FontStyle::Bold);
        y += 22 * S;
    };
    const std::string before = pathName(path), folder = pathFolder(path);
    if (entry.kind == EntryKind::Scene) { // a scene of the project: open it, make it the map
        heading(tr("Scene"));
        overlay_->text(x, y, fitText(before, w, S, FontStyle::Bold), th().text, S, true, FontStyle::Bold);
        y += 22 * S;
        overlay_->text(x, y, fitText(trf("Folder: {}", folder.empty() ? tr("(top level)") : folder), w, S), th().textDim, S);
        y += 26 * S;
        if (ui_->button(tr("Open (double click)"), x, y, w, rowH, true)) {
            openEntry(entry);
            return true;
        }
        y += rowH + gap;
        if (project_.map == before) {
            overlay_->text(x, y, fitText(tr("Map of the project"), w, S), th().ok, S);
            y += 22 * S;
        } else if (ui_->button(tr("Use as the map of the project"), x, y, w, rowH)) {
            project_.map = before;
            projectChanged();
        }
        return true;
    }
    const ProjectAsset* asset = entry.kind == EntryKind::Asset ? &project_.assets[entry.index] : nullptr;
    const AssetDef* def = asset ? findAsset(asset->key) : nullptr;
    const bool prefab = asset && asset->key == kPrefabKey, modelFile = asset && asset->key == kModelFileKey;
    heading(entry.kind == EntryKind::Template ? tr("Template") : prefab ? tr("Prefab") : def ? tr(def->name) : tr("Asset"));
    if (std::string name; nameField(tr("Name"), before, name, x, y, w, rowH, labelW)) renameEntry(entry, name);
    y += rowH + gap;
    overlay_->text(x, y, fitText(trf("Folder: {}", folder.empty() ? tr("(top level)") : folder), w, S), th().textDim, S);
    y += 20 * S;
    if (!findEntry(cardChosen_, entry)) return true; // renamed: the indices may have moved
    if (entry.kind == EntryKind::Template) {
        y += 6 * S;
        if (ui_->button(tr("Open (double click)"), x, y, w, rowH, true)) {
            openEntry(entry);
            return true;
        }
        y += rowH + gap;
        y += wrappedText(*overlay_, x, y, w, tr("An enemy of this template: click into the scene to place it there."),
                         th().textDim, S * 0.9f) + gap;
        if (ui_->button(tr("Delete"), x, y, w, rowH)) deleteEntry(entry);
        y += rowH + gap;
        return true;
    }
    asset = &project_.assets[entry.index];
    if (prefab) {
        // How many objects it holds (their lines in its text)
        size_t objects = 0;
        for (size_t at = asset->data.find("\nobject "); at != std::string::npos; at = asset->data.find("\nobject ", at + 1)) ++objects;
        overlay_->text(x, y, fitText(trn("{} object", "{} objects", (long long)objects), w, S), th().textDim, S);
        y += 26 * S;
        y += wrappedText(*overlay_, x, y, w,
                         tr("Click into the scene to place copies of its objects (Shift: several in a row), or drag the card "
                            "there. The copies are objects of their own: changing them does not change the prefab."),
                         th().textDim, S * 0.9f) + gap;
    } else {
        overlay_->text(x, y,
                      fitText(modelFile ? trf("Model file: {}", asset->data) : trf("Asset of the engine: {}", asset->key), w, S),
                      th().textDim, S);
        y += 26 * S;
        y += wrappedText(*overlay_, x, y, w,
                         tr("Click into the scene to place it (Shift: several in a row), or drag the card there. Objects "
                            "placed from it get its name."),
                         th().textDim, S * 0.9f) + gap;
    }
    if (ui_->button(tr("Remove from the project"), x, y, w, rowH)) {
        deleteEntry(entry);
        return true;
    }
    y += rowH + gap;
    y += wrappedText(*overlay_, x, y, w,
                     tr("Objects already placed stay. \"+ New\" brings removed assets of the engine back."),
                     th().textDim, S * 0.9f) + gap;
    return true;
}

// Script steps for the asset browser (--script): browse [FOLDER] (show this folder; category FOLDER means the same),
// asset-folder PATH (new folder), asset-choose PATH (select a card; a folder with '/' at the end), asset-rename PATH
// NAME, asset-move PATH FOLDER (- = top level), asset-delete PATH, asset-template FOLDER (new enemy template, - = top
// level), asset-restore, asset-menu [PATH], asset-rename-field PATH (to look at the menus and the field),
// asset-prefab (the selection becomes a prefab), asset-models (the .glb files of the project folder become assets),
// asset-import FILE.glb, asset-place PATH X Z (place an asset, template or prefab of the browser),
// asset-search [TEXT], asset-filter all|scenes|runes|templates|engine|prefabs|models, asset-tip [PATH] (the explanation
// of a card as under the resting mouse, at the top left), asset-back, asset-forward (the folder shown before / after),
// asset-sort name|name-down|kind
bool Editor::runAssetScript(const std::vector<std::string>& w) {
    auto entryAt = [&](const std::string& path, AssetEntry& entry) {
        if (findEntry(path.ends_with('/') ? path.substr(0, path.size() - 1) : path, entry)) return true;
        say(trf("\"{}\" does not exist", path));
        return false;
    };
    AssetEntry entry;
    if (w[0] == "browse" || w[0] == "category") {
        std::string folder;
        for (size_t i = 1; i < w.size(); ++i) folder += (i > 1 ? " " : "") + w[i]; // names with spaces
        openTab(Workspace::Scene);
        // (as named, or as the folder of the engine's assets is called in the language of the user)
        const auto known = [&](const std::string& f) { return std::ranges::find(project_.runeFolders, f) != project_.runeFolders.end(); };
        assetFolder_ = known(folder) ? folder : known(tr(folder)) ? tr(folder) : std::string();
        assetScroll_ = 0;
    } else if (w[0] == "asset-folder" && w.size() > 1) {
        createRuneFolder(pathFolder(w[1]), pathName(w[1]));
    } else if (w[0] == "asset-choose" && w.size() > 1) {
        select(0);
        cardChosen_ = w[1];
    } else if (w[0] == "asset-rename" && w.size() > 2) {
        if (entryAt(w[1], entry)) renameEntry(entry, w[2]);
    } else if (w[0] == "asset-move" && w.size() > 2) {
        if (entryAt(w[1], entry)) moveEntry(entry, w[2] == "-" ? std::string() : w[2]);
    } else if (w[0] == "asset-delete" && w.size() > 1) {
        if (entryAt(w[1], entry)) deleteEntry(entry);
    } else if (w[0] == "asset-template" && w.size() > 1) {
        newTemplate(w[1] == "-" ? std::string() : w[1]);
        renameKey_.clear();
    } else if (w[0] == "asset-search") { // asset-search [TEXT]: the search field of the asset browser
        assetSearch_.clear();
        for (size_t i = 1; i < w.size(); ++i) assetSearch_ += (i > 1 ? " " : "") + w[i];
        assetScroll_ = 0;
    } else if (w[0] == "asset-filter" && w.size() > 1) { // asset-filter all|scenes|runes|templates|engine|prefabs|models
        static const char* const kKeys[(int)AssetFilter::Count] = {"all", "scenes", "runes", "templates", "engine", "prefabs", "models"};
        for (int i = 0; i < (int)AssetFilter::Count; ++i)
            if (w[1] == kKeys[i]) assetFilter_ = (AssetFilter)i;
        assetScroll_ = 0;
    } else if (w[0] == "asset-restore") {
        if (restoreEngineAssets() > 0) projectChanged();
    } else if (w[0] == "asset-prefab") { // the selected objects become a prefab (in the folder shown)
        makePrefab();
    } else if (w[0] == "asset-models") { // every .glb of the project's folder "models" becomes an asset
        importModelFolder();
    } else if (w[0] == "asset-import" && w.size() > 1) { // asset-import FILE.glb (as dropping it onto the window)
        importModelFile(std::filesystem::path(std::u8string(w[1].begin(), w[1].end())));
    } else if (w[0] == "asset-place" && w.size() > 3) { // asset-place PATH X Z: as clicking the card, then into the scene
        if (entryAt(w[1], entry) && world_) {
            const float px = std::strtof(w[2].c_str(), nullptr), pz = std::strtof(w[3].c_str(), nullptr);
            armEntry(entry);
            placeAsset(placing_, {px, world_->terrain().heightAt(px, pz), pz}, placingTemplate_);
            placing_.clear();
        }
    } else if (w[0] == "asset-menu") { // asset-menu [PATH]: the right click menu of a card, or of empty space
        if (w.size() < 2) newEntryMenu();
        else if (entryAt(w[1], entry)) entryMenu(entry);
    } else if (w[0] == "asset-sort" && w.size() > 1) { // asset-sort name|name-down|kind
        for (int i = 0; i < (int)AssetSort::Count; ++i)
            if (w[1] == assetSortKey((AssetSort)i)) assetSort_ = (AssetSort)i;
    } else if (w[0] == "asset-back" || w[0] == "asset-forward") { // as the side buttons of the mouse over the area
        assetGo(w[0] == "asset-back" ? -1 : 1);
    } else if (w[0] == "asset-tip") { // asset-tip [PATH]: the explanation of a card as under the resting mouse
        scriptTip_.clear();
        for (size_t i = 1; i < w.size(); ++i) scriptTip_ += (i > 1 ? " " : "") + w[i]; // names with spaces
    } else if (w[0] == "asset-rename-field" && w.size() > 1) { // the field of "Rename" (F2), without typing into it
        if (entryAt(w[1], entry)) beginRename(renameKeyOf(entry.path), pathName(entry.path));
    } else {
        return false;
    }
    return true;
}
