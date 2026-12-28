// Asset browser of the editor – see Editor.h and logic/Project.h (ProjectAsset).
//
// Three tabs in the strip at the top: "Geometry" (what the world is built of – trees, models, light,
// blocks, shapes, roads ...) and "Gameplay" (what the match is played with – spawn points, volumes, enemy spawn points,
// enemies and structures of the templates, pickups) are the assets of the engine, the same in every project and sorted into
// fixed categories (AssetDef::category). "Project" is what the project itself consists of, in its folders as in the
// content browser of other engines: runes, templates, scenes, prefabs and model files – the user makes the folders.
// On the left the folders (categories) of the tab as a tree, right of it the cards of the one chosen; the strip shows
// its path (each part is a button), the search and in the project "+ New".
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
#include "editor/ui/EditorHints.h"
#include "editor/ui/EditorLayout.h"
#include "platform/Keys.h"
#include "renderer/passes/HudRenderer.h"
#include "ui/ItemIcons.h"

namespace {
constexpr double kDoubleClick = 0.45; // s between two clicks on the same card that open it
constexpr float  kStripH = 24;        // units: strip with the path above the cards
constexpr int    kF2 = VK_F1 + 1;
constexpr size_t kFolderHistory = 50; // folders to go back through
constexpr float  kTreeRowH = 20, kTreeIndent = 14; // units: rows of the tree of the folders
constexpr size_t kRecentAssets = 24;  // cards the list "Recently used" keeps
constexpr uint32_t kStarColor = 0xE8BE6AFF; // star of a favorite (reads on dark and light cards)

std::string renameKeyOf(std::string_view path) { return "card " + std::string(path); }
// The two folders of the files of a project (Editor::kImagesFolder, kSoundsFolder) and what lies in them: ':' is in no
// name of a user
bool isMedia(std::string_view path) { return path.starts_with(':'); }

// What an asset of the engine is for, in one line (explanation of its card)
const char* assetKindHelp(const AssetDef& def) {
    switch (def.kind) {
    case AssetKind::Group: return trKey("Empty object that holds others together");
    case AssetKind::Tree: return trKey("Plant of a template of the project - it stands, casts shade and can be felled if the template says so");
    case AssetKind::Model:
    case AssetKind::Banner: return trKey("Model of the engine");
    case AssetKind::Light: return def.sub == 1 ? trKey("Point light") : trKey("Point light with a flame");
    case AssetKind::Spawn: return trKey("Where players enter the match");
    case AssetKind::Resource: return trKey("Gathering spot of a template of the project - players get items there");
    case AssetKind::Crystal: return trKey("A crystal above a stone base - only to look at");
    case AssetKind::Structure:
        return trKey("Structure of a template of the project - a thing with health, a wall, a bed: what its template says");
    case AssetKind::EnemySpawn: return trKey("Enemy spawn point - the enemies of a wave come from here");
    case AssetKind::Enemy: return trKey("Enemy of a template of the project, guards its spot");
    case AssetKind::Block: return trKey("Block of 2 m on the grid, with collision");
    case AssetKind::Pickup: return trKey("Players pick it up by touching it");
    case AssetKind::Volume: return trKey("Invisible box - the rules ask who stands in it");
    case AssetKind::Fog: return trKey("Box of mist, thick at the bottom - an abyss whose end nobody sees");
    case AssetKind::Shape: return trKey("Body of any size for blocking out a level");
    case AssetKind::Road: return trKey("Road along its points - driving beside it is slower");
    case AssetKind::RoadPoint: return trKey("Point of a road: the road runs through its points in order");
    case AssetKind::Loose: return trKey("Loose object - vehicles and figures shove it away");
    case AssetKind::Marker: return trKey("Thing of a template of the project - the rules decide what it is");
    case AssetKind::ModelFile: break;
    }
    return "";
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Entries
// ---------------------------------------------------------------------------------------------------------------------
const char* Editor::assetTabName(AssetTab tab) {
    static const char* const kNames[(int)AssetTab::Count] = {trKey("Geometry"), trKey("Gameplay"), trKey("Project"),
                                                             trKey("Favorites")};
    return kNames[(int)tab];
}

const char* Editor::assetTabKey(AssetTab tab) {
    static const char* const kKeys[(int)AssetTab::Count] = {"geometry", "gameplay", "project", "favorites"};
    return kKeys[(int)tab];
}

// What the match is played with goes to "Gameplay", what the world is built of to "Geometry"
Editor::AssetTab Editor::engineTabOf(const AssetDef& def) {
    switch (def.kind) {
    case AssetKind::Group:
    case AssetKind::Spawn:
    case AssetKind::EnemySpawn:
    case AssetKind::Volume:
    case AssetKind::Enemy:
    case AssetKind::Structure:
    case AssetKind::Pickup: return AssetTab::Gameplay;
    default: return AssetTab::Geometry;
    }
}

// (model files are the project's own; road points are made at their road with "Add point". The enemy stands for the
// templates of the project: its category shows one card per template. A marker stands for a template of a type of the
// project: those have a category of their own)
bool Editor::inEngineTabs(const AssetDef& def) { return def.kind != AssetKind::ModelFile && def.kind != AssetKind::RoadPoint && def.kind != AssetKind::Marker; }

std::vector<const BaseTypeDef*> Editor::templateTypes() const {
    std::vector<const BaseTypeDef*> types;
    for (const TemplateType& type : project_.types) types.push_back(type.get());
    for (const BaseTypeDef& type : baseTypes()) types.push_back(&type);
    return types;
}

namespace {
constexpr std::string_view kTypeCategory = "type:"; // a category of the browser: the templates of one type
// Templates of these types say what the land and its surfaces are made of, all others what a match is played with
bool buildsWorld(const BaseTypeDef& type) { return type.key == "landscape" || type.key == "detail" || type.key == "material"; }
} // namespace

std::string Editor::categoryName(const std::string& category) const {
    if (!category.starts_with(kTypeCategory)) return tr(category);
    for (const BaseTypeDef* type : templateTypes())
        if (type->key == category.substr(kTypeCategory.size())) return findBaseType(type->key) ? tr(type->name) : typeText(type->name);
    return category;
}

std::vector<std::string> Editor::engineCategories(AssetTab tab) const {
    std::vector<std::string> categories;
    int placed = 0; // types whose templates stand on maps, so far
    for (const AssetDef& def : assetCatalog())
        if (inEngineTabs(def) && engineTabOf(def) == tab && std::ranges::find(categories, def.category) == categories.end() &&
            (def.kind != AssetKind::Tree || plants_)) // (a project without plants has no such category)
            categories.push_back(def.category);
    for (const BaseTypeDef* type : templateTypes())
        if (!*placedAs(type->key) && buildsWorld(*type) == (tab == AssetTab::Geometry) &&
            std::ranges::find(project_.templates, type->key, &AssetTemplate::base) != project_.templates.end())
            // (what the project puts on its maps comes first: that is what one looks for here)
            categories.insert(type->placed ? categories.begin() + placed++ : categories.end(), std::string(kTypeCategory) + type->key);
    return categories;
}

// A scene of things of the project (markers) opens with the cards of their type below it, ready to be put down
void Editor::showPlacedType() {
    for (const SceneEntity& e : scene_->entities) {
        const AssetDef* def = findAsset(e.asset);
        const int at = def && def->kind == AssetKind::Marker ? project_.templateIndex(e.templateName) : -1;
        if (at < 0) continue;
        assetTab_ = AssetTab::Gameplay;
        engineCategory_[1] = std::string(kTypeCategory) + project_.templates[(size_t)at].base;
        return;
    }
}

// In the order of the catalog (it groups what belongs together: the trees by size, the shapes from simple to round)
std::vector<Editor::AssetEntry> Editor::engineEntries() const {
    auto lower = [](std::string text) {
        for (char& c : text)
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        return text;
    };
    const std::string wanted = lower(assetSearch_);
    auto fits = [&](const std::string& name) { return wanted.empty() || lower(name).find(wanted) != std::string::npos; };
    const std::string& category = engineCategory_[assetTab_ == AssetTab::Gameplay];
    const std::span<const AssetDef> catalog = assetCatalog();
    std::vector<AssetEntry> entries;
    for (size_t i = 0; i < catalog.size(); ++i) {
        const AssetDef& def = catalog[i];
        if (!inEngineTabs(def) || engineTabOf(def) != assetTab_) continue;
        if (wanted.empty() && !category.empty() && category != def.category) continue; // (a search looks at all)
        if (const std::string_view base = baseOf(def.kind); !base.empty()) { // the templates of its base type
            for (size_t t = 0; t < project_.templates.size(); ++t)
                if (project_.templates[t].base == base && fits(project_.templates[t].name))
                    entries.push_back({EntryKind::Template, runePath(project_.templates[t].folder, project_.templates[t].name), t});
        } else if (fits(tr(def.name))) {
            entries.push_back({EntryKind::Engine, std::string(kEnginePrefix) + def.key, i});
        }
    }
    for (const BaseTypeDef* type : templateTypes()) { // the templates that are not placed, by their type
        if (*placedAs(type->key) || buildsWorld(*type) != (assetTab_ == AssetTab::Geometry)) continue;
        if (wanted.empty() && !category.empty() && category != std::string(kTypeCategory) + type->key) continue;
        for (size_t t = 0; t < project_.templates.size(); ++t)
            if (project_.templates[t].base == type->key && fits(project_.templates[t].name))
                entries.push_back({EntryKind::Template, runePath(project_.templates[t].folder, project_.templates[t].name), t});
    }
    return entries;
}

// ---------------------------------------------------------------------------------------------------------------------
// Favorites and recently used
// ---------------------------------------------------------------------------------------------------------------------
std::string Editor::entryKey(const AssetEntry& entry) { return entry.kind == EntryKind::Folder ? entry.path + "/" : entry.path; }

std::vector<std::string>& Editor::assetList(bool recent) {
    return dropUsed_[(recent ? "asset-recent:" : "asset-favorites:") + project_.name];
}

bool Editor::isFavorite(const std::string& key) const {
    const auto list = dropUsed_.find("asset-favorites:" + project_.name);
    return list != dropUsed_.end() && std::ranges::find(list->second, key) != list->second.end();
}

void Editor::toggleFavorite(const std::string& key) {
    std::vector<std::string>& list = assetList(false);
    if (std::erase(list, key) == 0) list.push_back(key);
    saveSettings();
}

void Editor::noteAssetUsed(const std::string& key) {
    std::vector<std::string>& list = assetList(true);
    if (!list.empty() && list.front() == key) return;
    std::erase(list, key);
    list.insert(list.begin(), key);
    if (list.size() > kRecentAssets) list.resize(kRecentAssets);
}

// A card was renamed or moved (a folder: everything in it too): favorites and recently used follow
void Editor::assetPathChanged(const std::string& before, const std::string& after) {
    if (before == after) return;
    prefabPathChanged(before, after); // (the instances of the open scene name a prefab by its path)
    for (const bool recent : {false, true})
        for (std::string& key : assetList(recent)) {
            if (key == before) key = after;
            else if (before.ends_with('/') && key.starts_with(before)) key = after + key.substr(before.size());
        }
}

// The cards of the list shown; what no longer exists (deleted, another version of the project) is left out
std::vector<Editor::AssetEntry> Editor::favoriteEntries() const {
    auto lower = [](std::string text) {
        for (char& c : text)
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        return text;
    };
    const std::string wanted = lower(assetSearch_);
    std::vector<AssetEntry> entries;
    const auto list = dropUsed_.find((favoritesFolder_ == "recent" ? "asset-recent:" : "asset-favorites:") + project_.name);
    if (list == dropUsed_.end()) return entries;
    for (const std::string& key : list->second) {
        AssetEntry entry;
        const bool folder = key.ends_with('/');
        if (!findEntry(folder ? std::string_view(key).substr(0, key.size() - 1) : std::string_view(key), entry)) continue;
        if ((entry.kind == EntryKind::Folder) != folder) continue;
        if (!wanted.empty() && lower(entryName(entry)).find(wanted) == std::string::npos) continue;
        entries.push_back(entry);
    }
    return entries;
}

std::string Editor::entryName(const AssetEntry& entry) const {
    if (entry.path == kImagesFolder) return tr("Images");
    if (entry.path == kSoundsFolder) return tr("Sounds");
    return entry.kind == EntryKind::Engine ? tr(assetCatalog()[entry.index].name) : pathName(entry.path);
}

std::vector<std::string> Editor::packageFoldersIn(const std::string& folder) const {
    std::vector<std::string> folders;
    if (folder.empty()) {
        for (const std::string& name : project_.packages) folders.push_back(kPackageMark + name);
        return folders;
    }
    if (!folder.starts_with(kPackageMark)) return folders;
    for (const Rune& rune : project_.packageRunes) // (a rune "@P/a/b/R" makes the folders "@P/a" and "@P/a/b")
        for (std::string f = pathFolder(rune.path); f.size() > folder.size(); f = pathFolder(f))
            if (pathFolder(f) == folder && std::ranges::find(folders, f) == folders.end()) folders.push_back(f);
    std::ranges::sort(folders);
    return folders;
}

bool Editor::assetFolderThere(const std::string& folder) const {
    if (folder == kImagesFolder || folder == kSoundsFolder) return hasMedia(folder == kSoundsFolder);
    if (folder.empty() || std::ranges::find(project_.runeFolders, folder) != project_.runeFolders.end()) return true;
    if (!folder.starts_with(kPackageMark)) return false;
    const std::string package = folder.substr(1, folder.find('/') - 1);
    return std::ranges::find(project_.packages, package) != project_.packages.end() &&
           (folder.find('/') == std::string::npos ||
            std::ranges::any_of(project_.packageRunes, [&](const Rune& r) { return r.path.starts_with(folder + "/"); }));
}

std::vector<Editor::AssetEntry> Editor::folderEntries(const std::string& folder) const {
    std::vector<AssetEntry> entries, rest;
    // The packages the project uses: a folder "@NAME" at the top with their runes and templates (to open them; they are
    // changed in the package, not moved or renamed here - Project::loadPackages names them "@NAME/PATH")
    for (const std::string& f : packageFoldersIn(folder)) entries.push_back({EntryKind::Folder, f, 0});
    if (folder.starts_with(kPackageMark)) {
        for (const Rune& rune : project_.packageRunes)
            if (pathFolder(rune.path) == folder) rest.push_back({EntryKind::Rune, rune.path, kNoIndex});
        for (size_t i = 0; i < project_.templates.size(); ++i) // (named "@NAME/TEMPLATE")
            if (project_.templates[i].ofPackage() && pathFolder(project_.templates[i].name) == folder)
                rest.push_back({EntryKind::Template, project_.templates[i].name, i});
        std::sort(rest.begin(), rest.end(), [](const AssetEntry& a, const AssetEntry& b) { return a.path < b.path; });
        entries.insert(entries.end(), rest.begin(), rest.end());
        return entries;
    }
    if (isMedia(folder)) { // the files of "images" or "sounds"
        const bool sound = folder == kSoundsFolder;
        for (const MediaFile& file : mediaList_)
            if (file.sound == sound) entries.push_back({sound ? EntryKind::Sound : EntryKind::Image, mediaPath(file), kNoIndex});
        return entries;
    }
    if (folder.empty()) // their folders at the top, if the project has any
        for (const std::string_view media : {kImagesFolder, kSoundsFolder})
            if (hasMedia(media == kSoundsFolder)) entries.push_back({EntryKind::Folder, std::string(media), 0});
    for (const std::string& f : project_.runeFolders)
        if (pathFolder(f) == folder) entries.push_back({EntryKind::Folder, f, 0});
    for (size_t i = 0; i < project_.runes.size(); ++i)
        if (pathFolder(project_.runes[i].path) == folder) rest.push_back({EntryKind::Rune, project_.runes[i].path, i});
    for (size_t i = 0; i < project_.templates.size(); ++i)
        if (project_.templates[i].folder == folder && !project_.templates[i].ofPackage())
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
    static const char* const kNames[(int)AssetFilter::Count] = {trKey("All"),       trKey("Scenes"),  trKey("Runes"),
                                                                trKey("Templates"), trKey("Prefabs"), trKey("Model files"),
                                                                trKey("Images"),    trKey("Sounds")};
    return kNames[(int)filter];
}

bool Editor::entryPasses(const AssetEntry& entry, AssetFilter filter) const {
    const std::string_view key = entry.kind == EntryKind::Asset ? std::string_view(project_.assets[entry.index].key) : std::string_view();
    switch (filter) {
    case AssetFilter::All: return true;
    case AssetFilter::Scenes: return entry.kind == EntryKind::Scene;
    case AssetFilter::Runes: return entry.kind == EntryKind::Rune;
    case AssetFilter::Templates: return entry.kind == EntryKind::Template;
    case AssetFilter::Prefabs: return key == kPrefabKey;
    case AssetFilter::Models: return key == kModelFileKey;
    case AssetFilter::Images: return entry.kind == EntryKind::Image;
    case AssetFilter::Sounds: return entry.kind == EntryKind::Sound;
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
        if (e.kind == EntryKind::Image) return 7;
        if (e.kind == EntryKind::Sound) return 8;
        if (e.kind == EntryKind::Scene) return 1;
        if (e.kind == EntryKind::Rune) return 2;
        if (e.kind == EntryKind::Template) return 3;
        if (e.kind == EntryKind::Engine) return 6;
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
    // (by kind: the templates of one type together, in the order of the types)
    const std::vector<const BaseTypeDef*> types = templateTypes();
    auto typeRank = [&](const AssetEntry& e) {
        if (e.kind != EntryKind::Template || assetSort_ != AssetSort::Kind) return (ptrdiff_t)0;
        return std::ranges::find(types, project_.templates[e.index].base, &BaseTypeDef::key) - types.begin();
    };
    const bool down = assetSort_ == AssetSort::NameDown;
    std::stable_sort(entries.begin(), entries.end(), [&](const AssetEntry& a, const AssetEntry& b) {
        if (const int ra = rank(a), rb = rank(b); ra != rb) return ra < rb;
        if (const ptrdiff_t ta = typeRank(a), tb = typeRank(b); ta != tb) return ta < tb;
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
    for (const std::string& package : project_.packages) folders.push_back(kPackageMark + package);
    folders.emplace_back(kImagesFolder);
    folders.emplace_back(kSoundsFolder);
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
    if (path.starts_with(kEnginePrefix)) { // an asset of the engine
        const AssetDef* def = findAsset(path.substr(kEnginePrefix.size()));
        if (!def || !inEngineTabs(*def) || def->kind == AssetKind::Enemy) return false;
        return entry = {EntryKind::Engine, std::string(path), (size_t)(def - assetCatalog().data())}, true;
    }
    if (isMedia(path)) {
        if (path == kImagesFolder || path == kSoundsFolder)
            return hasMedia(path == kSoundsFolder) && (entry = {EntryKind::Folder, std::string(path), 0}, true);
        const MediaFile* file = findMedia(path);
        return file && (entry = {file->sound ? EntryKind::Sound : EntryKind::Image, std::string(path), kNoIndex}, true);
    }
    for (const std::string& f : project_.runeFolders)
        if (f == path) return entry = {EntryKind::Folder, f, 0}, true;
    if (path.starts_with(kPackageMark)) { // a package, one of its runes or templates
        if (std::ranges::find(project_.packages, path.substr(1)) != project_.packages.end())
            return entry = {EntryKind::Folder, std::string(path), 0}, true;
        for (const Rune& rune : project_.packageRunes)
            if (rune.path == path) return entry = {EntryKind::Rune, std::string(path), kNoIndex}, true;
        for (size_t i = 0; i < project_.templates.size(); ++i)
            if (project_.templates[i].name == path) return entry = {EntryKind::Template, std::string(path), i}, true;
        return false;
    }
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

// The assets of the engine are not the project's any more (the tabs "Geometry" and "Gameplay" show them in every
// project): an older project.txt listed them in folders of the project. They leave, and with them the folders nothing
// else lies in. Not marked as a change – the next save writes the project without them
void Editor::dropEngineAssets() {
    std::vector<std::string> held; // folders they lay in, and the folders around those
    std::erase_if(project_.assets, [&](const ProjectAsset& a) {
        if (a.key == kPrefabKey || a.key == kModelFileKey) return false;
        for (std::string f = pathFolder(a.path); !f.empty(); f = pathFolder(f)) held.push_back(f);
        return true;
    });
    std::sort(held.begin(), held.end(), [](const std::string& a, const std::string& b) {
        return a.size() != b.size() ? a.size() > b.size() : a < b; // the deepest first
    });
    held.erase(std::unique(held.begin(), held.end()), held.end());
    auto holds = [&](const std::string& folder) { // something lies right in it (the deeper ones are done already)
        return std::ranges::any_of(project_.runes, [&](const Rune& r) { return pathFolder(r.path) == folder; }) ||
               std::ranges::any_of(project_.templates, [&](const AssetTemplate& t) { return t.folder == folder; }) ||
               std::ranges::any_of(project_.assets, [&](const ProjectAsset& a) { return pathFolder(a.path) == folder; }) ||
               std::ranges::any_of(project_.sceneFolders, [&](const auto& sf) { return sf.second == folder; }) ||
               std::ranges::any_of(project_.runeFolders, [&](const std::string& f) { return pathFolder(f) == folder; });
    };
    for (const std::string& folder : held)
        if (!holds(folder)) std::erase(project_.runeFolders, folder);
    // A project that never listed its assets (an older one, the built-in examples): its templates get a folder
    if (!project_.assetsListed) {
        project_.assetsListed = true;
        for (AssetTemplate& t : project_.templates)
            if (t.folder.empty() && !t.ofPackage() && entryNameFree(tr("Templates"), t.name)) t.folder = tr("Templates");
    }
    project_.sortRunes();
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
    if (path.starts_with(kPackageMark) || renamed.starts_with(kPackageMark)) return false; // (a package's stay in it)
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

// The other scenes of the project (not the open one) with objects of this template; `renamed` gives those its new name
std::vector<std::string> Editor::scenesWithTemplate(const std::string& name, const std::string* renamed) {
    std::vector<std::string> found;
    for (const std::string& other : listScenes(project_.name, project_.map)) {
        std::error_code missing;
        const std::filesystem::path dir = sceneDirFor(other, project_.name); // (only its own: others may use a shared one)
        if ((scene_ && scene_->name == other) || !std::filesystem::exists(dir / "scene.txt", missing)) continue;
        std::string error;
        std::optional<Scene> scene = Scene::load(dir, error);
        if (!scene || std::ranges::find(scene->entities, name, &SceneEntity::templateName) == scene->entities.end()) continue;
        found.push_back(other);
        if (!renamed) continue;
        for (SceneEntity& e : scene->entities)
            if (e.templateName == name) {
                if (e.name == shownName(name)) e.name = shownName(*renamed);
                e.templateName = *renamed;
            }
        if (!scene->save(dir, error)) logInfo("Editor: cannot save the scene {}: {}", other, error);
    }
    return found;
}

bool Editor::renameTemplate(std::string before, const std::string& name) {
    const int index = project_.templateIndex(before);
    // (the logic names a template by its name alone: it must be the only one of that name in the whole project)
    if (index < 0 || project_.templates[(size_t)index].ofPackage() || !isRuneName(name) || project_.templateIndex(name) >= 0 ||
        !entryNameFree(project_.templates[(size_t)index].folder, name)) {
        say(trf("\"{}\" does not work as a name: not valid, or taken already", name));
        return false;
    }
    // Other maps have things of it: their files change at once, and so the project with them
    const size_t maps = scenesWithTemplate(before, nullptr).size();
    if (maps > 0 && !confirmed("rename-template " + before + " " + name,
                               trf("{} stands on other maps of the project ({}). Renaming changes them and saves the project; this cannot be undone - rename again",
                                   before, maps))) {
        confirmUntil_ = time_ + 20; // (the name has to be typed once more)
        return false;
    }
    if (maps > 0) scenesWithTemplate(before, &name);
    AssetTemplate& t = project_.templates[(size_t)index];
    if (cardChosen_ == runePath(t.folder, before)) cardChosen_ = runePath(t.folder, name);
    t.name = name;
    renameReferences(PinType::Template, before, name); // nodes and placed enemies follow along
    project_.renameTemplateReferences(before, name);   // ... the landscape of the project and what its settings set
    if (scene_ && scene_->landscape == before) {
        scene_->landscape = name;
        changed_ = true;
    }
    renameTabs(Workspace::Templates, before, name);
    if (placingTemplate_ == before) placingTemplate_ = name;
    projectChanged();
    if (maps > 0) {
        ++documents_; // (a step to undo would bring the old name back while the other maps have the new one)
        saveProject();
        if (changed_ && scene_ && !sceneFolderOnDisk(scene_->name).empty()) saveScene();
    }
    return true;
}

bool Editor::deleteTemplate(const std::string& name) {
    const int index = project_.templateIndex(name);
    if (index < 0 || project_.templates[(size_t)index].ofPackage()) return false; // (one of a package stays in it)
    if (project_.templates.size() <= 1) {
        say(tr("The last template stays - a project needs one"));
        return false;
    }
    const std::string gone = name; // (`name` may be that of the template itself)
    // What a map is made of stays as long as a map has it: the rules would silently find nothing there
    if (const AssetTemplate& t = project_.templates[(size_t)index]; t.type && t.type->placed && !t.theirs) {
        std::vector<std::string> maps = scenesWithTemplate(gone, nullptr);
        if (scene_ && std::ranges::find(scene_->entities, gone, &SceneEntity::templateName) != scene_->entities.end())
            maps.insert(maps.begin(), scene_->name);
        if (!maps.empty()) {
            say(trf("{} stands on the map {} - delete it there first", gone, maps.front()), 6);
            return false;
        }
    }
    const std::string theirs = project_.templates[(size_t)index].theirs ? project_.templates[(size_t)index].replaces : std::string();
    closeTabsOf(Workspace::Templates, gone);
    project_.templates.erase(project_.templates.begin() + index);
    if (!theirs.empty()) { // it stood in for one of a package: that one is back
        renameReferences(PinType::Template, gone, theirs);
        project_.renameTemplateReferences(gone, theirs);
        if (scene_ && scene_->landscape == gone) scene_->landscape = theirs, changed_ = true;
        project_.loadPackages();
    }
    templateSelected_ = std::clamp(templateSelected_, 0, (int)project_.templates.size() - 1);
    if (placingTemplate_ == gone) placing_.clear();
    projectChanged(); // nodes that name it now show an error
    return true;
}

bool Editor::fieldShown(const AssetTemplate& t, const PropertyDef& def) {
    const size_t equals = def.when.find('=');
    const BaseTypeDef* type = t.def();
    if (equals == std::string::npos || !type) return true;
    for (const PropertyDef& choice : type->properties)
        if (choice.key == def.when.substr(0, equals)) {
            const size_t at = (size_t)std::max(t.value(choice.key), 0.0);
            return at < choice.options.size() &&
                   ("|" + def.when.substr(equals + 1) + "|").find("|" + choice.options[at].key + "|") != std::string::npos;
        }
    return true;
}

std::vector<std::string> Editor::templateFacts(const AssetTemplate& t) const {
    constexpr size_t kMost = 6;     // lines
    constexpr size_t kLongest = 60; // bytes of a text
    std::vector<std::string> facts;
    const BaseTypeDef* type = t.def();
    if (!type) return facts;
    auto word = [&](const std::string& english) { return t.type ? typeText(english) : tr(english); };
    for (const PropertyDef& def : type->properties) {
        if (facts.size() == kMost) break;
        if (def.look || !fieldShown(t, def)) continue; // (the picture of the card shows the look)
        std::string shown;
        if (def.kind == PropertyKind::Number || def.kind == PropertyKind::Choice) {
            const double value = t.value(def.key, def.value);
            if (value == def.value) continue;
            if (def.kind == PropertyKind::Number) shown = numberText(value) + (def.unit.empty() ? "" : " " + def.unit);
            else if (value >= 0 && value < (double)def.options.size()) shown = word(def.options[(size_t)value].name);
        } else if (def.kind == PropertyKind::Text || def.kind == PropertyKind::Template || def.kind == PropertyKind::Model ||
                   def.kind == PropertyKind::Scene ||
                   def.kind == PropertyKind::Rune) {
            if (const std::string text = t.text(def.key); text != def.standard) shown = text;
            if (shown.size() > kLongest) {
                size_t end = kLongest;
                while (end > 0 && ((unsigned char)shown[end] & 0xC0) == 0x80) --end; // (not in the middle of a letter)
                shown = shown.substr(0, end) + " ...";
            }
        }
        if (!shown.empty()) facts.push_back(trf("{}: {}", word(def.name), shown));
    }
    return facts;
}

std::string Editor::templateKindName(std::string_view base) const {
    if (const TemplateType type = project_.findType(base)) return typeText(type->name);
    return base == "structure" ? tr("Structure template") : base == "item" ? tr("Item template")
           : base == "plant"   ? tr("Plant template") : base == "detail" ? tr("Detail template")
           : base == "recipe"  ? tr("Recipe template") : base == "gather" ? tr("Gathering spot template")
           : base == "race"    ? tr("Race template") : base == "figure" ? tr("Figure template") : base == "faction" ? tr("Faction template")
           : base == "material" ? tr("Material") : base == "landscape" ? tr("Landscape template")
                               : tr("Enemy template");
}

std::string Editor::addTemplate(std::string_view base, const std::string& folder) {
    std::string name;
    const TemplateType type = project_.findType(base);
    for (int n = (int)project_.templates.size() + 1;
         name.empty() || project_.templateIndex(name) >= 0 || !entryNameFree(folder, name); ++n)
        name = type ? std::format("{} {}", typeText(type->name), n) : base == "structure" ? trf("Structure {}", n) : base == "item" ? trf("Item {}", n)
               : base == "plant"   ? trf("Plant {}", n) : base == "detail" ? trf("Detail {}", n)
               : base == "recipe"  ? trf("Recipe {}", n) : base == "gather" ? trf("Gathering spot {}", n)
               : base == "race"    ? trf("Race {}", n) : base == "figure" ? trf("Figure {}", n) : base == "faction" ? trf("Faction {}", n)
               : base == "material" ? trf("Material {}", n) : base == "landscape" ? trf("Landscape {}", n)
                                   : trf("Enemy {}", n);
    project_.templates.push_back({.name = name, .base = std::string(base), .folder = folder, .type = type});
    project_.templates.back().fillDefaults();
    project_.sortRunes();
    projectChanged();
    return name;
}

void Editor::newTemplate(const std::string& folder, std::string_view base) {
    const std::string name = addTemplate(base, folder);
    select(0);
    cardChosen_ = runePath(folder, name);
    beginRename(renameKeyOf(cardChosen_), name);
}

bool Editor::renameEntry(const AssetEntry& entry, const std::string& name) {
    if (entry.kind == EntryKind::Image || entry.kind == EntryKind::Sound) return renameMedia(std::string(entry.path), name);
    if (isMedia(entry.path)) return false; // (the folders "images" and "sounds")
    const AssetEntry before = entry; // (the lists change while renaming)
    if (!renameEntryNow(before, name)) return false;
    const std::string slash = before.kind == EntryKind::Folder ? "/" : "";
    assetPathChanged(entryKey(before), runePath(pathFolder(before.path), name) + slash);
    return true;
}

bool Editor::renameEntryNow(const AssetEntry& entry, const std::string& name) {
    const std::string folder = pathFolder(entry.path), before = pathName(entry.path);
    if (name == before) return true;
    if (entry.path.starts_with(kPackageMark)) {
        say(tr("A package and what is in it are not renamed here"));
        return false;
    }
    if (entry.kind == EntryKind::Scene) return renameScene(before, name); // (its folder on disk: EditorSceneFiles.cpp)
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
    case EntryKind::Image:
    case EntryKind::Sound: break; // (renameEntry)
    case EntryKind::Engine: break; // (the same in every project: it keeps its name)
    }
    return false;
}

bool Editor::moveEntry(const AssetEntry& entry, const std::string& folder) {
    const AssetEntry before = entry;
    if (!moveEntryNow(before, folder)) return false;
    const std::string slash = before.kind == EntryKind::Folder ? "/" : "";
    assetPathChanged(entryKey(before), runePath(folder, pathName(before.path)) + slash);
    return true;
}

bool Editor::moveEntryNow(const AssetEntry& entry, const std::string& folder) {
    if (entry.kind == EntryKind::Engine) return false; // (it lies in its category)
    if (isMedia(entry.path) || isMedia(folder)) {
        say(tr("Images and sounds lie in their folders \"images\" and \"sounds\""));
        return false;
    }
    if (entry.path.starts_with(kPackageMark) || folder.starts_with(kPackageMark)) {
        say(tr("What is in a package stays in it: \"Make it my own\" on the project page copies one"));
        return false;
    }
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
    case EntryKind::Image:
    case EntryKind::Sound:
    case EntryKind::Engine: break;
    }
    if (cardChosen_ == entry.path) cardChosen_.clear(); // it is no longer in the folder shown
    project_.sortRunes();
    projectChanged();
    say(folder.empty() ? trf("{} moved to the top level", name) : trf("{} moved to {}", name, folder), 3);
    return true;
}

void Editor::deleteEntry(const AssetEntry& entry) {
    if (entry.kind == EntryKind::Engine) return; // (it belongs to the engine, not to the project)
    if (entry.kind == EntryKind::Image || entry.kind == EntryKind::Sound) { // the file (a second time confirms)
        deleteMedia(std::string(entry.path));
        return;
    }
    if (isMedia(entry.path)) return;
    if (entry.path.starts_with(kPackageMark)) { // (a package is switched off on the project page, not deleted here)
        say(tr("A package is switched off on the project page; nothing in it is deleted here"));
        return;
    }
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
        deleteScene(name); // (its files, after a second click – not undone with Ctrl+Z)
        return;
    case EntryKind::Image:
    case EntryKind::Sound:
    case EntryKind::Engine: return;
    }
    cardChosen_.clear();
    project_.sortRunes();
    projectChanged();
    say(trf("{} deleted - Ctrl+Z brings it back", name), 4);
}

void Editor::openEntry(const AssetEntry& entry) {
    switch (entry.kind) {
    case EntryKind::Folder:
        assetTab_ = AssetTab::Project;
        assetFolder_ = entry.path;
        assetScroll_ = 0;
        cardChosen_.clear();
        assetSearch_.clear(); // (found by the search: now its content is shown)
        assetFilter_ = AssetFilter::All;
        break;
    case EntryKind::Rune:
        noteAssetUsed(entry.path);
        openRune(entry.path);
        break;
    case EntryKind::Template:
        noteAssetUsed(entry.path);
        placing_.clear();
        openTab(Workspace::Templates, project_.templates[entry.index].name);
        break;
    case EntryKind::Asset:
    case EntryKind::Engine: armEntry(entry); break;
    case EntryKind::Image:
    case EntryKind::Sound:
        noteAssetUsed(entry.path);
        openMediaView(entry.path);
        break;
    case EntryKind::Scene:
        noteAssetUsed(entry.path);
        openSceneEntry(sceneList_[entry.index]);
        break;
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
    } else if (entry.kind == EntryKind::Engine) {
        const AssetDef& def = assetCatalog()[entry.index];
        placing_ = def.key;
        placingTemplate_.clear();
        placingName_ = tr(def.name); // (objects placed from it are called like it)
        placingData_.clear();
    } else if (entry.kind == EntryKind::Template) {
        // (items and recipes are not placed: their card is only chosen)
        placing_ = placedKey(project_.templates[entry.index]);
        if (placing_.empty()) return;
        placingTemplate_ = project_.templates[entry.index].name;
        placingName_.clear();
    } else {
        return;
    }
    noteAssetUsed(entry.path);
    tool_ = Tool::Select;
}

// ---------------------------------------------------------------------------------------------------------------------
// Assets of the project itself: prefabs and model files
// ---------------------------------------------------------------------------------------------------------------------
// (prefabs: EditorPrefabs.cpp)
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
    assetTab_ = AssetTab::Project;
    return true;
}

bool Editor::importImageFile(const std::filesystem::path& file) {
    const std::u8string wide = file.filename().u8string();
    const std::string name(wide.begin(), wide.end());
    if (!isImageFileName(name)) return false;
    const std::filesystem::path dir = projectDirFor(project_.name) / "images";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    bool copy = true;
    const std::filesystem::path target = importTarget(dir, file, copy);
    const std::u8string keptWide = target.filename().u8string();
    const std::string kept(keptWide.begin(), keptWide.end());
    if (copy) {
        ec.clear();
        std::filesystem::copy_file(file, target, ec);
        if (ec) {
            say(trf("Cannot copy {} into the project: {}", name, ec.message()), 6);
            return true;
        }
    }
    if (std::filesystem::file_size(target, ec) > kMaxImageFileBytes)
        say(trf("{} is larger than {} MB: a server does not send it to the players", kept, kMaxImageFileBytes >> 20), 8);
    else if (kept != name)
        say(trf("{} exists already in the project: the new one is called {}", name, kept), 8);
    else
        say(trf("{} is now an image of the project: a material or the node \"Draw image\" of a screen rune names it", name), 8);
    mediaChanged(true);    // (... the lists of images to choose from, the materials that name it)
    showMediaFile(std::string(kImagesFolder) + "/" + kept);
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
    const std::string name = entryName(entry), folder = entry.kind == EntryKind::Engine ? std::string() : pathFolder(entry.path);
    std::vector<TipLine> lines;
    auto add = [&](std::string text, uint32_t color = 0) { lines.push_back({std::move(text), color}); };
    switch (entry.kind) {
    case EntryKind::Image:
    case EntryKind::Sound: mediaTip(entry.path, lines); break;
    case EntryKind::Folder: {
        add(tr("Folder"));
        // What lies in it (not in the folders below it), one line per kind
        size_t count[(int)EntryKind::Engine + 1] = {};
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
        const Rune* found = project_.findRune(entry.path);
        if (!found) break;
        const Rune& rune = *found;
        add(rune.isScript() ? tr("Script") : tr(runeKindName(rune.kind)));
        if (rune.path.starts_with(kPackageMark)) add(tr("Of a package: changed there (\"Open\")"), th().textDim);
        if (rune.kind == RuneKind::Character)
            add(trf("Movement: {}", rune.character.movement == Movement::Side ? tr("Jump and run") : tr("Free (3D)")));
        if (rune.kind == RuneKind::Camera) add(trf("View: {}", tr(cameraViewName(rune.camera.view))));
        if (rune.isScript()) add(trn("{} line", "{} lines", (long long)std::ranges::count(rune.script, '\n')));
        else if (rune.kind == RuneKind::Logic || !rune.graph.nodes.empty())
            add(trn("{} node", "{} nodes", (long long)rune.graph.nodes.size()));
        if (!rune.graph.variables.empty()) add(trn("{} variable", "{} variables", (long long)rune.graph.variables.size()));
        // Who uses it: the project, the open scene
        const size_t before = lines.size();
        if (project_.runsInProject(rune.path)) add(tr("Runs in every match of the project"), th().accent);
        if (project_.characterRune == rune.path) add(tr("Character of the project"), th().accent);
        if (project_.cameraRune == rune.path) add(tr("Camera of the project"), th().accent);
        if (project_.screenRune == rune.path) add(tr("Screen of the project"), th().accent);
        if (scene_ && (scene_->rune == rune.path || scene_->character == rune.path || scene_->camera == rune.path))
            add(trf("In the scene {}", scene_->name), th().accent);
        if (lines.size() == before && rune.kind == RuneKind::Logic) add(tr("Runs in no match yet"));
        for (const auto& [path, errors] : matchRuneErrors_)
            if (path == rune.path && errors > 0) add(trn("{} error", "{} errors", (long long)errors), th().error);
        break;
    }
    case EntryKind::Template: {
        const AssetTemplate& tmpl = project_.templates[entry.index];
        add(templateKindName(tmpl.base));
        if (tmpl.ofPackage()) add(tr("Of a package: \"Make it my own\" to change it"), th().textDim);
        if (!tmpl.replaces.empty()) add(trf("Stands in for {}", tmpl.replaces), th().textDim);
        for (std::string& fact : templateFacts(tmpl)) add(std::move(fact));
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
            const auto embedded = project_.embeddedModel(asset.data);
            const auto bytes = embedded.empty() ? std::filesystem::file_size(projectFilePath(project_.name, "models", asset.data), ec)
                                                : embedded.size();
            if (ec) add(tr("The file is missing in the folder \"models\" of the project"), th().error);
            else add(trf("{} KB", (bytes + 1023) / 1024));
        }
        break;
    }
    case EntryKind::Engine: {
        const AssetDef& def = assetCatalog()[entry.index];
        if (const char* help = assetKindHelp(def); help[0]) add(tr(help));
        add(trf("Asset of the engine: {}", def.key));
        if (!assetSearch_.empty()) add(trf("Category: {}", tr(def.category))); // (a result of the search)
        break;
    }
    case EntryKind::Scene: {
        add(tr("Scene"));
        if (const SceneFacts facts = sceneFacts(name); facts.found) {
            const long long edge = std::llround(2 * facts.halfSize);
            add(facts.custom ? trf("Custom map, {} x {} m", edge, edge) : tr("Landscape from a seed"));
            add(trn("{} object", "{} objects", (long long)facts.objects));
        }
        if (project_.map == name) add(tr("Map of the project"), th().accent);
        if (scene_ && scene_->name == name) add(tr("Open##state"), th().accent);
        break;
    }
    }
    // Where it lies – when the cards are not those of its folder (results of a search)
    if (assetTab_ == AssetTab::Project && entry.kind != EntryKind::Engine && folder != assetFolder_)
        add(trf("Folder: {}", folder.empty() ? tr("(top level)") : folder));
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
    if (entry.kind != EntryKind::Asset && entry.kind != EntryKind::Engine)
        items.push_back({.label = tr("Open"), .run = with(&Editor::openEntry)});
    if (isMedia(path)) {
        items.push_back({.label = isFavorite(entryKey(entry)) ? tr("Remove from the favorites") : tr("Add to the favorites"),
                         .run = [this, key = entryKey(entry)] { toggleFavorite(key); }});
        if (entry.kind != EntryKind::Folder) mediaMenu(path, items);
        openPopup(std::move(items));
        return;
    }
    if (entry.kind == EntryKind::Asset || entry.kind == EntryKind::Template || entry.kind == EntryKind::Engine)
        items.push_back({.label = tr("Place in the scene"), .run = with(&Editor::armEntry)});
    if (entry.kind == EntryKind::Template && path.starts_with(kPackageMark))
        items.push_back({.label = tr("Make it my own"), .run = [this, path] {
                             if (const std::string own = takePackageTemplate(path); !own.empty()) openTab(Workspace::Templates, own);
                         }});
    const std::string key = entryKey(entry);
    items.push_back({.label = isFavorite(key) ? tr("Remove from the favorites") : tr("Add to the favorites"),
                     .run = [this, key] { toggleFavorite(key); }});
    if (entry.kind == EntryKind::Engine) { // (the same in every project: nothing to rename, move or delete)
        openPopup(std::move(items));
        return;
    }
    if (entry.kind == EntryKind::Scene) {
        const std::string scene = sceneList_[entry.index];
        items.push_back({.label = tr("Use as the map of the project"), .run = [this, scene] {
                             project_.map = scene;
                             projectChanged();
                             say(trf("{} is now the map of the project {} - save with Ctrl+S", scene, project_.name));
                         }, .enabled = project_.map != scene});
        items.push_back({.label = tr("Duplicate"), .run = [this, scene] { duplicateScene(scene); }});
    }
    items.push_back({.label = tr("Rename"), .key = "F2", .run = [this, path] { beginRename(renameKeyOf(path), pathName(path)); }});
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
    items.push_back({.separator = true});
    items.push_back({.label = tr("Delete"), .key = "Del", .run = with(&Editor::deleteEntry)});
    openPopup(std::move(items));
}

void Editor::newEntryMenu() {
    if (isMedia(assetFolder_)) { // (nothing is made there: files come in by dropping them onto the window)
        std::vector<PopupItem> items;
        items.push_back({.label = assetFolder_ == kImagesFolder ? tr("Images") : tr("Sounds")});
        items.push_back({.label = tr("Show the folder"), .run = [this, sound = assetFolder_ == kSoundsFolder] {
                             showFolder(projectDirFor(project_.name) / (sound ? "sounds" : "images"));
                         }});
        openPopup(std::move(items));
        return;
    }
    if (assetFolder_.starts_with(kPackageMark)) assetFolder_.clear(); // (nothing new goes into a package: the top level)
    std::vector<PopupItem> items;
    items.push_back({.label = tr("New in this folder")});
    items.push_back({.label = tr("Folder"), .run = [this] { newRuneEntry(true); }});
    items.push_back({.label = tr("Rune"), .run = [this] { newRuneEntry(false); }});
    items.push_back({.label = tr("Script (rules as text)"), .run = [this] { newRuneEntry(false, RuneKind::Logic, true); }});
    items.push_back({.label = tr("Script (screen as text)"), .run = [this] { newRuneEntry(false, RuneKind::Screen, true); }});
    items.push_back({.label = tr("Character"), .run = [this] { newRuneEntry(false, RuneKind::Character); }});
    items.push_back({.label = tr("Camera"), .run = [this] { newRuneEntry(false, RuneKind::Camera); }});
    items.push_back({.label = tr("Screen"), .run = [this] { newRuneEntry(false, RuneKind::Screen); }});
    items.push_back({.label = tr("Enemy template"), .run = [this] { newTemplate(assetFolder_); }});
    items.push_back({.label = tr("Structure template"), .run = [this] { newTemplate(assetFolder_, "structure"); }});
    items.push_back({.label = tr("Item template"), .run = [this] { newTemplate(assetFolder_, "item"); }});
    items.push_back({.label = tr("Recipe template"), .run = [this] { newTemplate(assetFolder_, "recipe"); }});
    items.push_back({.label = tr("Gathering spot template"), .run = [this] { newTemplate(assetFolder_, "gather"); }});
    items.push_back({.label = tr("Plant template"), .run = [this] { newTemplate(assetFolder_, "plant"); }});
    items.push_back({.label = tr("Detail template"), .run = [this] { newTemplate(assetFolder_, "detail"); }});
    items.push_back({.label = tr("Race template"), .run = [this] { newTemplate(assetFolder_, "race"); }});
    items.push_back({.label = tr("Figure template"), .run = [this] { newTemplate(assetFolder_, "figure"); }});
    items.push_back({.label = tr("Faction template"), .run = [this] { newTemplate(assetFolder_, "faction"); }});
    items.push_back({.label = tr("Material"), .run = [this] { newTemplate(assetFolder_, "material"); }});
    items.push_back({.label = tr("Landscape template"), .run = [this] { newTemplate(assetFolder_, "landscape"); }});
    for (const TemplateType& type : project_.types)
        items.push_back({.label = typeText(type->name), .run = [this, key = type->key] { newTemplate(assetFolder_, key); }});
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
        return folder != assetFolder_ && assetFolderThere(folder);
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
    const bool inProject = assetTab_ == AssetTab::Project;
    // The folders as a tree on the left (a narrow area leaves it out); its edge to the cards can be dragged
    const bool withTree = w0 > 360 * S;
    if (withTree)
        divider(AssetsTree, true, x0 + std::round(size_[AssetsTree] * S), y0 + stripH, y0 + h0, 1, 110,
                std::max(110.0f, w0 / S - 220));
    const float treeW = withTree ? std::round(size_[AssetsTree] * S) : 0;
    panelGround(x0, y0, w0, h0);
    overlay_->rect(x0, y0, w0, stripH, th().header);
    overlay_->rect(x0, y0, w0, line, th().border);
    overlay_->rect(x0, y0 + stripH - line, w0, line, th().border);
    if (!assetFolderThere(assetFolder_)) assetFolder_.clear(); // the folder shown is gone (deleted, undone)
    const bool inFavorites = assetTab_ == AssetTab::Favorites;
    // (the category of the engine tab shown; in the tab of the favorites which of its two lists)
    std::string& category = inFavorites ? favoritesFolder_ : engineCategory_[assetTab_ == AssetTab::Gameplay];
    if ((assetTab_ == AssetTab::Geometry || assetTab_ == AssetTab::Gameplay) && !category.empty()) {
        const std::vector<std::string> there = engineCategories(assetTab_);
        if (std::ranges::find(there, category) == there.end()) category.clear(); // its last template is gone, or another project
    }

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
    // The side buttons of the mouse over the area, or Alt + left/right: back and forward (through the folders of the
    // project). While the cards are the results of a search, "back" leaves the search (the folder it was started in
    // shows again)
    if (!dividerBusy() && in.mouseX() >= x0 && in.mouseX() < x0 + w0 && in.mouseY() >= y0 && in.mouseY() < y0 + h0) {
        const bool alt = in.isKeyHeld(VK_MENU) && !ui_->typing();
        const bool back = in.wasKeyPressed(VK_XBUTTON1) || (alt && in.wasKeyPressed(VK_LEFT));
        const bool forward = in.wasKeyPressed(VK_XBUTTON2) || (alt && in.wasKeyPressed(VK_RIGHT));
        if (back && (!assetSearch_.empty() || assetFilter_ != AssetFilter::All)) {
            assetSearch_.clear();
            assetFilter_ = AssetFilter::All;
            assetScroll_ = 0;
            ui_->focus(-1);
        } else if ((back || forward) && inProject) {
            assetGo(back ? -1 : 1);
        }
    }

    if (time_ - sceneListAt_ > 3) { // the scenes of the project are cards too (their folders may change outside)
        sceneList_ = listScenes(project_.name, project_.map);
        sceneListAt_ = time_;
    }
    // A card being dragged lands in the folder under the mouse: a part of the path, a folder card or a row of the tree
    // (only in the project: the engine's assets lie in their categories)
    std::string dropFolder;
    bool        dropHere = false;
    const std::string dragPath = cardDrag_.ends_with('/') ? cardDrag_.substr(0, cardDrag_.size() - 1) : cardDrag_;
    auto dropTarget = [&](const std::string& folder, float x, float y, float w, float h) {
        if (!inProject || !cardDragging_ || in.mouseX() < x || in.mouseX() >= x + w || in.mouseY() < y || in.mouseY() >= y + h)
            return;
        if (dragPath.starts_with(kEnginePrefix) || isMedia(dragPath) || isMedia(folder)) return;
        if (folder == dragPath || folder == pathFolder(dragPath) || folder.starts_with(dragPath + "/")) return;
        dropFolder = folder;
        dropHere = true;
        overlay_->outline(x, y, w, h, std::max(2.0f, 2 * S), th().accent);
    };

    // Strip: the tabs on the left, then the path – every part leads to that folder; on the right the search and in the
    // project the kind to show, the order and "+ New"
    const float buttonY = y0 + line + 2 * S, buttonH = stripH - 2 * line - 4 * S;
    const float textY = y0 + (stripH - Overlay::lineHeight(S)) * 0.5f;
    float x = x0 + pad;
    for (int t = 0; t < (int)AssetTab::Count; ++t) {
        const std::string label = tr(assetTabName((AssetTab)t));
        const float tw = Overlay::textWidth(label, S, FontStyle::Bold) + 2 * kButtonPad * S;
        const bool on = (int)assetTab_ == t;
        const bool hot = !dividerBusy() && in.mouseX() >= x && in.mouseX() < x + tw && in.mouseY() >= y0 && in.mouseY() < y0 + stripH;
        if (on) {
            overlay_->rect(x, y0 + line, tw, stripH - 2 * line, th().panel);
            overlay_->rect(x, y0 + stripH - line - std::max(2.0f, 2 * S), tw, std::max(2.0f, 2 * S), th().accent);
        } else if (hot) {
            overlay_->rect(x, y0 + line, tw, stripH - 2 * line, th().hover);
        }
        overlay_->text(x + kButtonPad * S, textY, label, on || hot ? th().text : th().textDim, S, true, FontStyle::Bold);
        if (hot && !on && in.wasMouseClicked()) {
            assetTab_ = (AssetTab)t;
            assetSearch_.clear();
            assetFilter_ = AssetFilter::All;
            assetScroll_ = assetTreeScroll_ = 0;
            cardChosen_.clear();
            ui_->focus(-1);
            saveSettings();
            return;
        }
        x += tw;
    }
    overlay_->rect(x + 5 * S, buttonY + 2 * S, line, buttonH - 4 * S, th().border);
    x += 11 * S;

    float toolsLeft = x0 + w0 - pad;
    if (inProject) {
        const std::string newLabel = tr("+ New");
        const float newW = Overlay::textWidth(newLabel, S, FontStyle::Bold) + 16 * S;
        toolsLeft -= newW;
        if (ui_->button(newLabel, toolsLeft, buttonY, newW, buttonH)) newEntryMenu();
    }
    // Left of it: the search field and (in the project) the kind to show and the order – they leave when the strip is
    // too narrow for the path
    if (w0 > 520 * S) {
        const float searchW = std::min(170 * S, w0 * 0.22f), iconW = iconSize();
        toolsLeft -= searchW + 4 * S;
        ui_->textField("", assetSearch_, 40, toolsLeft, buttonY, searchW, buttonH, iconW + 5 * S);
        iconCentered(Icon::Search, toolsLeft + iconW * 0.5f, buttonY + buttonH * 0.5f, th().textDim);
        if (assetSearch_.empty())
            overlay_->text(toolsLeft + iconW + 11 * S, buttonY + (buttonH - Overlay::lineHeight(S)) * 0.5f, tr("Search"), th().textDim, S);
    }
    if (inProject && w0 > 620 * S) {
        const float iconW = iconSize();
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
    const bool searching = !assetSearch_.empty() || (inProject && assetFilter_ != AssetFilter::All);
    struct Crumb {
        std::string label, folder;
    };
    std::vector<Crumb> crumbs;
    if (inProject) {
        crumbs.push_back({project_.name, {}});
        if (isMedia(assetFolder_))
            crumbs.push_back({assetFolder_ == kImagesFolder ? tr("Images") : tr("Sounds"), assetFolder_});
        for (size_t start = 0; !isMedia(assetFolder_) && start < assetFolder_.size();) {
            const size_t slash = assetFolder_.find('/', start);
            const size_t end = slash == std::string::npos ? assetFolder_.size() : slash;
            crumbs.push_back({assetFolder_.substr(start, end - start), assetFolder_.substr(0, end)});
            start = end + 1;
        }
    } else {
        crumbs.push_back({inFavorites ? tr("Favorites") : tr("All"), {}});
        if (!category.empty()) crumbs.push_back({inFavorites ? tr("Recently used") : categoryName(category), category});
    }
    auto crumbWidth = [&](const Crumb& c) { return Overlay::textWidth(c.label, S, FontStyle::Bold) + 10 * S; };
    const float sepW = Overlay::textWidth("/", S) + 4 * S, room = toolsLeft - x - pad;
    size_t first = 0; // too long for the strip: the parts at the front are left out
    auto total = [&] {
        float sum = 0;
        for (size_t i = first; i < crumbs.size(); ++i) sum += crumbWidth(crumbs[i]) + (i > first ? sepW : 0);
        return sum;
    };
    while (first + 1 < crumbs.size() && total() > room) ++first;
    for (size_t i = first; i < crumbs.size() && room > 20 * S; ++i) {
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
            (inProject ? assetFolder_ : category) = crumbs[i].folder;
            assetScroll_ = 0;
            cardChosen_.clear();
            return;
        }
        x += cw;
    }

    // The tree of the folders; a click there shows another folder (the cards of this frame would be those of the old)
    const float bodyTop = y0 + stripH;
    if (withTree && !drawAssetTree(x0, bodyTop, treeW, y0 + h0 - bodyTop, dropTarget)) return;

    // Cards of the folder in rows right of the tree (a taller area shows more of them); the mouse wheel over the cards
    // scrolls (searching or filtering: everything of the tab that fits – in the project from all folders)
    std::vector<AssetEntry> entries = inFavorites  ? favoriteEntries()
                                      : !inProject ? engineEntries()
                                      : searching  ? searchEntries()
                                                   : folderEntries(assetFolder_);
    if (inProject && !searching) sortEntries(entries);
    const float gx = x0 + treeW, gw = w0 - treeW;
    const float gridTop = bodyTop + pad, gridBottom = y0 + h0 - 4 * S, gap = 5 * S;
    const float cardH = std::min(gridBottom - gridTop, 104 * S), cardW = std::max(92 * S, cardH - 12 * S);
    const bool overGrid = !dividerBusy() && in.mouseX() >= gx && in.mouseX() < gx + gw && in.mouseY() >= gridTop &&
                          in.mouseY() < y0 + h0;
    bool overCard = false;
    if (cardH >= 40 * S) { // (a lower area has no room for cards)
        auto columns = [&](float room) { return std::max(1, (int)((room - 2 * pad + gap) / (cardW + gap))); };
        auto contentOf = [&](int perRow) { return (float)(((int)entries.size() + perRow - 1) / perRow) * (cardH + gap) - gap; };
        int perRow = columns(gw); // (with a bar there may be room for one less; it keeps clear of the inspector's edge)
        if (contentOf(perRow) > gridBottom - gridTop) perRow = columns(gw - kGrip - kScrollBarW * S);
        scrollArea(assetScroll_, contentOf(perRow), gx, gridTop, gw - kGrip, gridBottom - gridTop, cardH + gap);
        if (entries.empty())
            overlay_->text(gx + pad + 2 * S, gridTop + 2 * S,
                          fitText(searching   ? (inProject ? tr("Nothing in the project fits the search.") : tr("Nothing fits the search."))
                                  : inProject ? tr("This folder is empty. Right click: new folder, rune, template ...")
                                  : inFavorites && category.empty()
                                      ? tr("No favorites yet - click the star on a card in one of the other tabs")
                                  : inFavorites ? tr("Nothing used yet - what you place or open is listed here")
                                              : tr("The project has no enemy template yet - make one in the tab Project (+ New)"),
                                  gw - 2 * pad, S),
                          th().textDim, S);
        for (size_t i = 0; i < entries.size(); ++i) {
            const AssetEntry& entry = entries[i];
            const int col = (int)i % perRow, row = (int)i / perRow;
            const float cx = gx + pad + (float)col * (cardW + gap), cy = gridTop + (float)row * (cardH + gap) - assetScroll_;
            if (cy < gridTop - 1 || cy + cardH > gridBottom + 1) continue; // only whole cards
            const std::string key = entry.kind == EntryKind::Folder ? entry.path + "/" : entry.path;
            const std::string name = entryName(entry);
            const Rune* rune = entry.kind == EntryKind::Rune ? project_.findRune(entry.path) : nullptr;
            const AssetTemplate* tmpl = entry.kind == EntryKind::Template ? &project_.templates[entry.index] : nullptr;
            const ProjectAsset* asset = entry.kind == EntryKind::Asset ? &project_.assets[entry.index] : nullptr;
            const AssetDef* def = asset                               ? findAsset(asset->key)
                                  : entry.kind == EntryKind::Engine ? &assetCatalog()[entry.index]
                                                                    : nullptr;
            const bool prefab = asset && asset->key == kPrefabKey, modelFile = asset && asset->key == kModelFileKey;
            const bool sceneCard = entry.kind == EntryKind::Scene;
            const bool armed = (prefab && placing_ == kPrefabKey && placingName_ == entry.path) ||
                               (def && placing_ == def->key && placingName_ == name) ||
                               (tmpl && !placing_.empty() && placing_ == placedKey(*tmpl) && placingTemplate_ == tmpl->name);
            const bool selected = cardChosen_ == key;
            const bool hot = overGrid && in.mouseX() >= cx && in.mouseX() < cx + cardW && in.mouseY() >= cy && in.mouseY() < cy + cardH;
            overCard |= hot;
            // The star in its corner: a favorite, or the card under the mouse – a click there adds or removes it
            const float starX = cx + cardW - iconSize() - 4 * S, starY = cy + 3 * S, starW = iconSize() + 2 * S;
            const bool  favorite = isFavorite(key);
            const bool  overStar = hot && !cardDragging_ && in.mouseX() >= starX - 2 * S && in.mouseY() < starY + starW;
            // The play button on the card of a sound: it does not choose or open the card
            bool overPlay = false;
            if (entry.kind == EntryKind::Sound && hot && !cardDragging_) {
                float px, py, size;
                cardPlayRect(cx, cy, cardW, cardH, px, py, size);
                overPlay = in.mouseX() >= px && in.mouseX() < px + size && in.mouseY() >= py && in.mouseY() < py + size;
            }
            const bool clicked =
                ui_->card(cx, cy, cardW, cardH, selected || armed) && !renaming(renameKeyOf(entry.path)) && !overStar && !overPlay;
            if (overPlay && in.wasMouseClicked()) {
                const std::string file = pathName(entry.path);
                toggleSound(file.substr(0, file.rfind('.')));
            }
            if (overStar && in.wasMouseClicked()) {
                toggleFavorite(key);
                if (inFavorites) return; // (the list shown has changed)
            }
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
            if (entry.kind == EntryKind::Image || entry.kind == EntryKind::Sound) {
                drawMediaCard(entry.path, cx, cy, cardW, cardH, hot);
            } else if (tmpl && tmpl->base == "structure") { // (a structure: the icon of its kind, as the assets without a picture)
                iconCentered(kindIcon(AssetKind::Structure), cx + cardW * 0.5f, cy + (cardH - 20 * S) * 0.5f, th().text, true);
            } else if (tmpl && tmpl->base == "landscape") {
                iconCentered(Icon::Scene, cx + cardW * 0.5f, cy + (cardH - 20 * S) * 0.5f, th().text, true);
            } else if (tmpl && tmpl->type && tmpl->type->placed &&
                       drawImageThumb(markerPicture(tmpl->name), cx + (cardW - pic) * 0.5f, cy + 3 * S, pic, pic)) {
                // (stands on maps: as the map in 2D shows it)
            } else if (tmpl && tmpl->type) { // (a type of the project: the engine has no picture of it)
                iconCentered(Icon::Template, cx + cardW * 0.5f, cy + (cardH - 20 * S) * 0.5f, th().textDim, true);
            } else if (tmpl && (tmpl->base == "gather" || tmpl->base == "detail")) {
                iconCentered(kindIcon(AssetKind::Resource), cx + cardW * 0.5f, cy + (cardH - 20 * S) * 0.5f, th().text, true);
            } else if (const int plantCell = tmpl && tmpl->base == "plant" ? plantPictureCell(tmpl->name) : -1; plantCell >= 0) {
                const int atlasRow = (int)HudRenderer::kImageAtlasSize / kThumbSize;
                const float cell = (float)kThumbSize / (float)HudRenderer::kImageAtlasSize;
                const float u = (float)(plantCell % atlasRow) * cell, v = (float)(plantCell / atlasRow) * cell;
                overlay_->image(cx + (cardW - pic) * 0.5f, cy + 3 * S, pic, pic, u, v, u + cell, v + cell,
                                armed || selected ? 0xFFFFFFFF : 0xE6E6E6FF);
            } else if (tmpl && tmpl->base == "plant") {
                iconCentered(kindIcon(AssetKind::Tree), cx + cardW * 0.5f, cy + (cardH - 20 * S) * 0.5f, th().text, true);
            } else if (tmpl && tmpl->base == "faction") { // (a faction: its color)
                const float side = pic * 0.6f;
                overlay_->rect(cx + (cardW - side) * 0.5f, cy + 3 * S + (pic - side) * 0.5f, side, side,
                               ((uint32_t)tmpl->value("color", 0x8A8A8A) << 8) | 0xFF); // (0xRRGGBB -> RGBA)
            } else if (tmpl && tmpl->base == "material" && !tmpl->text("color_map").empty() &&
                       drawImageThumb(tmpl->text("color_map"), cx + (cardW - pic) * 0.5f, cy + 3 * S, pic, pic)) {
                // (a material with a picture of the project: that picture)
            } else if (tmpl && tmpl->base == "material") { // (else: its tint, and the picture it names)
                const float side = pic * 0.6f;
                overlay_->rect(cx + (cardW - side) * 0.5f, cy + 3 * S + (pic - side) * 0.5f, side, side,
                               ((uint32_t)tmpl->value("tint", 0xFFFFFF) << 8) | 0xFF); // (0xRRGGBB -> RGBA)
                overlay_->textCentered(cx + cardW * 0.5f, cy + 4 * S, fitText(tmpl->text("color_map"), cardW - 8 * S, S * 0.8f),
                                      th().textDim, S * 0.8f);
            } else if (tmpl && (tmpl->base == "race" || tmpl->base == "figure")) { // (what a player looks like: the icon of the start of players)
                iconCentered(kindIcon(AssetKind::Spawn), cx + cardW * 0.5f, cy + (cardH - 20 * S) * 0.5f, th().text, true);
            } else if (tmpl && (tmpl->base == "item" || tmpl->base == "recipe")) {
                // An item: its icon as in the bag; a recipe: that of what it makes
                const AssetTemplate* item = tmpl;
                if (tmpl->base == "recipe") {
                    const int result = project_.templateIndex(tmpl->text("result"));
                    item = result >= 0 && project_.templates[(size_t)result].base == "item" ? &project_.templates[(size_t)result] : nullptr;
                }
                if (item) {
                    const float px = std::max(1.0f, std::floor(pic / (float)kItemIconPixels));
                    const float size = px * (float)kItemIconPixels;
                    drawItemIcon(*overlay_, Project::itemDefOf(*item), std::round(cx + (cardW - size) * 0.5f),
                                 std::round(cy + 3 * S + (pic - size) * 0.5f), px);
                } else {
                    iconCentered(Icon::Template, cx + cardW * 0.5f, cy + (cardH - 20 * S) * 0.5f, th().textDim, true);
                }
            } else if (tmpl) {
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
                                           project_.cameraRune == rune->path || project_.screenRune == rune->path);
                // A scene: the map of the project in the accent color; the open one says so
                const bool map = sceneCard && project_.map == name, open = sceneCard && scene_ && scene_->name == name;
                const Icon picture = entry.path == kImagesFolder                   ? Icon::Image
                                     : entry.path == kSoundsFolder                 ? Icon::Sound
                                     : entry.kind == EntryKind::Folder             ? Icon::Folder
                                     : rune                                        ? runeIcon(*rune)
                                     : sceneCard                                   ? Icon::Scene
                                     : prefab                                      ? Icon::Prefab
                                     : modelFile                                   ? Icon::Model
                                     : def                                         ? kindIcon(def->kind)
                                                                                   : Icon::Project; // (a body without a picture)
                iconCentered(picture, cx + cardW * 0.5f, cy + (cardH - 20 * S) * 0.5f,
                             entry.kind == EntryKind::Folder ? th().textDim : used || map ? th().accent : th().text, true);
                if ((map || open) && cardH >= 96 * S)
                    overlay_->textCentered(cx + cardW * 0.5f, cy + 4 * S,
                                          fitText(map && open ? tr("Map, open") : map ? tr("Map") : tr("Open##state"), cardW - 8 * S,
                                                  S * 0.85f, FontStyle::Bold),
                                          th().accent, S * 0.85f, true, FontStyle::Bold);
            }
            // A result of the search: the folder (category) it lies in, small at the top of the card
            const std::string where = entry.kind == EntryKind::Engine ? (def ? tr(def->category) : std::string()) : pathFolder(entry.path);
            if (searching && !where.empty() && cardH >= 96 * S && !tmpl && !isMedia(where))
                overlay_->textCentered(cx + cardW * 0.5f, cy + 3 * S, fitPath(where, cardW - 8 * S, S * 0.8f), th().textDim,
                                      S * 0.8f, false);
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
            if (favorite || hot) { // (drawn above the picture, on a small ground so it reads on every thumbnail)
                overlay_->rect(starX - 1 * S, starY - 1 * S, starW, starW, (th().panel & 0xFFFFFF00u) | 0xB0);
                icon(Icon::Star, starX, starY, favorite ? kStarColor : overStar ? th().text : th().textDim);
            }
            if (hot && !cardDragging_ && !overStar && !overPlay) entryTip(entry); // its whole name and what it is, once the mouse rests on it
            if (overStar) panelHint_ = favorite ? tr("Click: remove it from the favorites") : tr("Click: add it to the favorites");
            if (armed) overlay_->outline(cx, cy, cardW, cardH, std::max(2.0f, 2 * S), th().accent);
            if (entry.kind == EntryKind::Folder) dropTarget(entry.path, cx, cy, cardW, cardH);
        }
    }
    if (AssetEntry shown; !scriptTip_.empty() && // (a test run looks at the explanation of a card)
                          findEntry(scriptTip_.ends_with('/') ? scriptTip_.substr(0, scriptTip_.size() - 1) : scriptTip_, shown)) {
        entryTip(shown);
        tipPinned_ = true;
    }
    if (overGrid && !overCard && in.wasRightClicked() && inProject) newEntryMenu();
    if (overGrid && !overCard && !scrollDrag_ && in.wasMouseClicked()) cardChosen_.clear(); // a click on empty space: no card chosen

    // Keys for the chosen card (no object is selected then; the engine's assets are not renamed or deleted)
    AssetEntry chosen;
    const std::string chosenPath = cardChosen_.ends_with('/') ? cardChosen_.substr(0, cardChosen_.size() - 1) : cardChosen_;
    // (only in the tab of the project: Del in the favorites or among the engine's cards must not delete a template)
    if (!ui_->typing() && inProject && selected_ == 0 && findEntry(chosenPath, chosen) && chosen.kind != EntryKind::Engine) {
        if (in.wasKeyPressed(kF2)) beginRename(renameKeyOf(chosenPath), pathName(chosenPath));
        else if (in.wasKeyPressed(VK_DELETE) && in.mouseY() >= y0) deleteEntry(chosen);
    }

    // Dragging a card: released over a folder it moves there, released over the scene an asset is placed
    if (!cardDrag_.empty()) {
        AssetEntry dragged;
        if (!findEntry(dragPath, dragged)) {
            cardDrag_.clear();
            cardDragging_ = false;
        } else if (!in.isMouseDown()) {
            Vec3 ground, surface;
            if (cardDragging_ && dropHere) {
                moveEntry(dragged, dropFolder);
            } else if (cardDragging_ && overViewport() && dragged.kind == EntryKind::Template &&
                       project_.templates[dragged.index].base == "material") {
                // A material: the shape it is dropped on is covered with it
                SceneEntity* shape = scene_ ? scene_->find(pickEntity()) : nullptr;
                const AssetDef* shapeDef = shape ? findAsset(shape->asset) : nullptr;
                if (shapeDef && shapeDef->kind == AssetKind::Shape) {
                    shape->material = project_.templates[dragged.index].name;
                    select(shape->id);
                    markChanged(false);
                } else {
                    say(tr("A material covers shapes (box, wedge, stairs, sphere): drop it on one"), 5);
                }
            } else if (cardDragging_ && overViewport() && groundUnderCursor(ground, &surface) &&
                       (dragged.kind == EntryKind::Asset || dragged.kind == EntryKind::Template ||
                        dragged.kind == EntryKind::Engine)) {
                armEntry(dragged);
                placeAsset(placing_, ground, placingTemplate_, surface);
                placing_.clear();
            }
            cardDrag_.clear();
            cardDragging_ = false;
        } else if (!cardDragging_ && std::hypot(in.mouseX() - cardDragX_, in.mouseY() - cardDragY_) > 6 * S) {
            cardDragging_ = true;
            placing_.clear(); // dragged instead of clicked: it is not placed by the next click
        }
        if (cardDragging_) { // its name travels with the mouse
            const std::string label = entryName(dragged);
            const float lw = Overlay::textWidth(label, S, FontStyle::Bold) + 12 * S;
            overlay_->rect(in.mouseX() + 12 * S, in.mouseY() + 8 * S, lw, 20 * S, th().header);
            overlay_->outline(in.mouseX() + 12 * S, in.mouseY() + 8 * S, lw, 20 * S, line, th().accent);
            overlay_->text(in.mouseX() + 18 * S, in.mouseY() + 8 * S + (20 * S - Overlay::lineHeight(S)) * 0.5f, label,
                          th().text, S, false, FontStyle::Bold);
            panelHint_ = inProject ? tr("Drop on a folder: move it there  ·  drop into the scene: place it")
                                   : tr("Drop into the scene: place it");
        }
    }
    if (panelHint_.empty() && overGrid)
        panelHint_ = inProject ? tr(kHintAssetCards)
                               : tr("Click: select, place with the next click into the scene  ·  drag into the scene: place it");
}

// The folders of the tab as a tree: in the project its folders (the arrow folds one with folders in it), in an engine
// tab "All" and the categories. A click shows the folder; in the project a card dropped on a row moves there and a
// right click opens the menu of the folder
bool Editor::drawAssetTree(float x, float y, float w, float h,
                           const std::function<void(const std::string&, float, float, float, float)>& dropTarget) {
    const float S = s(), line = std::max(1.0f, std::round(S)), rowH = std::round(kTreeRowH * S), iconW = iconSize();
    const Input& in = window_->input();
    const bool inProject = assetTab_ == AssetTab::Project;
    overlay_->rect(x + w - line, y, line, h, th().border); // edge to the cards
    struct Row {
        std::string folder, label;
        int         depth = 0;
        bool        children = false;
    };
    std::vector<Row> rows;
    const bool inFavorites = assetTab_ == AssetTab::Favorites;
    std::string& category = inFavorites ? favoritesFolder_ : engineCategory_[assetTab_ == AssetTab::Gameplay];
    const std::string& shown = inProject ? assetFolder_ : category;
    if (inProject) {
        // A folder shown from elsewhere (a double click on its card, the path, a script): the folders around it unfold
        if (assetTreeRevealed_ != assetFolder_) {
            for (std::string f = pathFolder(assetFolder_); !f.empty(); f = pathFolder(f)) assetTreeFolded_.erase(f);
            assetTreeRevealed_ = assetFolder_;
        }
        // (runeFolders is sorted by path: the folders in one folder come in the order of their names)
        auto childrenOf = [&](const std::string& folder) {
            std::vector<std::string> list;
            if (folder.empty())
                for (const std::string_view media : {kImagesFolder, kSoundsFolder})
                    if (hasMedia(media == kSoundsFolder)) list.emplace_back(media);
            if (isMedia(folder)) return list;
            for (const std::string& f : project_.runeFolders)
                if (pathFolder(f) == folder) list.push_back(f);
            for (std::string& f : packageFoldersIn(folder)) list.push_back(std::move(f)); // (after the project's)
            return list;
        };
        std::function<void(const std::string&, int)> add = [&](const std::string& folder, int depth) {
            for (const std::string& child : childrenOf(folder)) {
                const bool inside = !childrenOf(child).empty();
                const std::string label = child == kImagesFolder   ? tr("Images")
                                          : child == kSoundsFolder ? tr("Sounds")
                                                                   : pathName(child);
                rows.push_back({child, label, depth, inside});
                if (inside && !assetTreeFolded_.contains(child)) add(child, depth + 1);
            }
        };
        rows.push_back({std::string(), project_.name, 0, false});
        add(std::string(), 1);
    } else if (inFavorites) {
        rows.push_back({std::string(), tr("Favorites"), 0, false});
        rows.push_back({"recent", tr("Recently used"), 0, false});
    } else {
        rows.push_back({std::string(), tr("All"), 0, false});
        for (const std::string& c : engineCategories(assetTab_)) rows.push_back({c, categoryName(c), 1, false});
    }

    const float top = y + 4 * S, bottom = y + h - 4 * S;
    const float bar = scrollArea(assetTreeScroll_, (float)rows.size() * rowH, x, top, w - kGrip, bottom - top);
    if (bar > 0) w -= kGrip + bar; // the rows end before the bar, the bar before the edge that changes the width
    const bool over = !dividerBusy() && !scrollDrag_ && in.mouseX() >= x && in.mouseX() < x + w - line && in.mouseY() >= top && in.mouseY() < bottom;
    const bool searching = !assetSearch_.empty() || (inProject && assetFilter_ != AssetFilter::All);
    for (size_t i = 0; i < rows.size(); ++i) {
        const Row& r = rows[i];
        const float ry = top + (float)i * rowH - assetTreeScroll_;
        if (ry < top - 1 || ry + rowH > bottom + 1) continue;
        const bool hot = over && in.mouseY() >= ry && in.mouseY() < ry + rowH;
        const bool sel = !searching && r.folder == shown; // (a search shows the results, not the folder)
        if (sel) overlay_->rect(x + 3 * S, ry, w - 6 * S - line, rowH - line, th().selection);
        else if (hot) overlay_->rect(x + 3 * S, ry, w - 6 * S - line, rowH - line, th().hover);
        // The arrow (folds the folders in it), the icon, the name
        const float gutterX = x + 6 * S + (float)std::max(0, r.depth - 1) * kTreeIndent * S;
        const float iconX = r.depth == 0 ? gutterX : gutterX + iconW + 2 * S, textX = iconX + iconW + 5 * S;
        const bool overArrow = hot && r.children && in.mouseX() < iconX;
        if (r.children)
            iconCentered(assetTreeFolded_.contains(r.folder) ? Icon::ChevronRight : Icon::ChevronDown, gutterX + iconW * 0.5f,
                         ry + rowH * 0.5f, overArrow ? th().text : th().textDim);
        iconCentered(r.depth == 0 && inProject ? Icon::Project
                     : inFavorites && r.folder.empty() ? Icon::Star
                     : r.folder == kImagesFolder ? Icon::Image
                     : r.folder == kSoundsFolder ? Icon::Sound
                                                 : Icon::Folder,
                     iconX + iconW * 0.5f, ry + rowH * 0.5f,
                     sel ? th().accent : th().textDim);
        const FontStyle style = r.depth == 0 ? FontStyle::Bold : FontStyle::Regular;
        overlay_->text(textX, ry + (rowH - line - Overlay::lineHeight(S)) * 0.5f, fitText(r.label, x + w - 6 * S - textX, S, style),
                      sel || hot ? th().text : th().textDim, S, true, style);
        if (inProject) dropTarget(r.folder, x + 2 * S, ry, w - 4 * S - line, rowH);
        if (!hot) continue;
        if (in.wasMouseClicked() && overArrow) { // fold or unfold
            if (!assetTreeFolded_.erase(r.folder)) assetTreeFolded_.insert(r.folder);
            ui_->focus(-1);
            continue;
        }
        if (in.wasMouseClicked()) {
            (inProject ? assetFolder_ : category) = r.folder;
            assetSearch_.clear();
            assetFilter_ = AssetFilter::All;
            assetScroll_ = 0;
            cardChosen_.clear();
            ui_->focus(-1);
            return false;
        }
        if (in.wasRightClicked() && inProject) {
            if (r.folder.empty()) { // the top level: new things there
                assetFolder_.clear();
                newEntryMenu();
                return false;
            }
            if (AssetEntry entry; findEntry(r.folder, entry)) {
                select(0);
                cardChosen_ = r.folder + "/";
                entryMenu(entry);
            }
        }
    }
    if (over && panelHint_.empty())
        panelHint_ = inProject ? tr(kHintAssetTree)
                               : tr("Click: show the category");
    return true;
}

// The chosen card in the inspector: a rune or folder (EditorRunes.cpp), a template, an asset of the engine
bool Editor::drawAssetInspector(float x, float& y, float w) {
    const float S = s(), rowH = kRowH * S, gap = 6 * S, labelW = 70 * S;
    AssetEntry entry;
    const std::string path = cardChosen_.ends_with('/') ? cardChosen_.substr(0, cardChosen_.size() - 1) : cardChosen_;
    if (!findEntry(path, entry) || (entry.kind == EntryKind::Folder) != cardChosen_.ends_with('/')) return false;
    if (entry.kind == EntryKind::Image || entry.kind == EntryKind::Sound) {
        drawMediaInspector(path, x, y, w);
        return true;
    }
    if (isMedia(path)) {
        const bool sound = path == kSoundsFolder;
        overlay_->text(x, y, sound ? tr("Sounds") : tr("Images"), th().accent, S, true, FontStyle::Bold);
        y += 22 * S;
        y += wrappedText(*overlay_, x, y, w, tr("Drop files onto the window to add them to the project."), th().textDim, S) + gap;
        if (ui_->button(tr("Show the folder"), x, y, w, rowH)) showFolder(projectDirFor(project_.name) / (sound ? "sounds" : "images"));
        y += rowH + gap;
        return true;
    }
    if (entry.kind == EntryKind::Folder || entry.kind == EntryKind::Rune) {
        drawRuneInspector(x, y, w);
        return true;
    }
    auto heading = [&](std::string_view text) {
        overlay_->text(x, y, text, th().accent, S, true, FontStyle::Bold);
        y += 22 * S;
    };
    if (entry.kind == EntryKind::Engine) { // the same in every project: what it is, and how it gets into the scene
        const AssetDef& def = assetCatalog()[entry.index];
        heading(tr(def.name));
        overlay_->text(x, y, fitText(trf("Category: {}", tr(def.category)), w, S), th().textDim, S);
        y += 20 * S;
        overlay_->text(x, y, fitText(trf("Asset of the engine: {}", def.key), w, S), th().textDim, S);
        y += 26 * S;
        if (const char* help = assetKindHelp(def); help[0]) y += wrappedText(*overlay_, x, y, w, tr(help), th().text, S) + gap;
        y += wrappedText(*overlay_, x, y, w,
                         tr("Click into the scene to place it (Shift: several in a row), or drag the card there. Objects "
                            "placed from it get its name."),
                         th().textDim, S * 0.9f) + gap;
        if (ui_->button(tr("Place in the scene"), x, y, w, rowH, true)) armEntry(entry);
        y += rowH + gap;
        return true;
    }
    const std::string before = pathName(path), folder = pathFolder(path);
    if (entry.kind == EntryKind::Scene) { // a scene of the project: open it, make it the map
        heading(tr("Scene"));
        if (std::string name; nameField(tr("Name"), before, name, x, y, w, rowH, labelW)) {
            renameEntry(entry, name);
            return true; // (the cards have other names now)
        }
        y += rowH + gap;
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
        } else {
            if (ui_->button(tr("Use as the map of the project"), x, y, w, rowH)) {
                project_.map = before;
                projectChanged();
            }
            y += rowH + gap;
        }
        if (ui_->button(tr("Duplicate"), x, y, w, rowH)) {
            duplicateScene(before);
            return true;
        }
        y += rowH + gap;
        if (ui_->button(tr("Delete"), x, y, w, rowH)) deleteScene(before);
        y += rowH + gap;
        return true;
    }
    const ProjectAsset* asset = entry.kind == EntryKind::Asset ? &project_.assets[entry.index] : nullptr;
    const AssetDef* def = asset ? findAsset(asset->key) : nullptr;
    const bool prefab = asset && asset->key == kPrefabKey, modelFile = asset && asset->key == kModelFileKey;
    heading(entry.kind == EntryKind::Template ? tr("Template") : prefab ? tr("Prefab") : def ? tr(def->name) : tr("Asset"));
    if (entry.path.starts_with(kPackageMark)) { // a template of a package: placed, read or made the project's own
        const std::string path = entry.path;
        overlay_->text(x, y, fitText(path, w, S), th().text, S);
        y += 26 * S;
        if (ui_->button(tr("Open (double click)"), x, y, w, rowH, true)) {
            openEntry(entry);
            return true;
        }
        y += rowH + gap;
        if (ui_->button(tr("Make it my own"), x, y, w, rowH))
            if (const std::string own = takePackageTemplate(path); !own.empty()) openTab(Workspace::Templates, own);
        y += rowH + gap;
        return true;
    }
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
                         tr("Click into the scene to place an instance of it (Shift: several in a row), or drag the card "
                            "there. Every instance follows the prefab: select one, change it and choose \"Update the prefab "
                            "from this\" in its inspector."),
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
                     tr("Objects already placed from it stay."),
                     th().textDim, S * 0.9f) + gap;
    return true;
}

// Script steps for the asset browser (--script): browse [FOLDER] (show this folder of the project or this category of
// the engine – as named or as displayed; a tab name shows the tab; category FOLDER means the same), asset-tab
// geometry|gameplay|project|favorites, asset-favorite PATH (toggle), asset-favorites [recent],
// asset-folder PATH (new folder), asset-choose PATH (select a card; a folder with '/' at the end), asset-rename PATH
// NAME, asset-move PATH FOLDER (- = top level), asset-delete PATH, asset-duplicate PATH (a scene), asset-template
// FOLDER (new enemy template, - = top
// level), asset-menu [PATH], asset-rename-field PATH (to look at the menus and the field),
// asset-prefab (the selection becomes a prefab), asset-models (the .glb files of the project folder become assets),
// asset-import FILE.glb, asset-place PATH X Z (place an asset, template or prefab of the browser),
// asset-search [TEXT], asset-filter all|scenes|runes|templates|prefabs|models, asset-tip [PATH] (the explanation
// of a card as under the resting mouse, at the top left), asset-back, asset-forward (the folder shown before / after),
// asset-sort name|name-down|kind
bool Editor::runAssetScript(const std::vector<std::string>& w) {
    if (w[0].starts_with("asset-")) refreshMedia();
    // (an asset of the engine also by its key alone: tree.oak)
    auto engineKey = [&](const std::string& path) {
        AssetEntry found;
        return findEntry(path, found) || !findAsset(path) ? path : std::string(kEnginePrefix) + path;
    };
    auto entryAt = [&](const std::string& path, AssetEntry& entry) {
        if (findEntry(path.ends_with('/') ? path.substr(0, path.size() - 1) : engineKey(path), entry)) return true;
        say(trf("\"{}\" does not exist", path));
        return false;
    };
    AssetEntry entry;
    if (w[0] == "browse" || w[0] == "category") {
        std::string folder;
        for (size_t i = 1; i < w.size(); ++i) folder += (i > 1 ? " " : "") + w[i]; // names with spaces
        openTab(Workspace::Scene);
        // (as named, or as it is called in the language of the user): a folder of the project, a category of the
        // engine, a tab
        refreshMedia();
        if (folder == "images" || folder == "sounds") folder = ":" + folder;
        const auto known = [&](const std::string& f) {
            return (isMedia(f) && assetFolderThere(f)) || std::ranges::find(project_.runeFolders, f) != project_.runeFolders.end();
        };
        const auto categoryIn = [&](AssetTab tab) {
            for (const std::string& c : engineCategories(tab))
                if (folder == c || folder == categoryName(c)) {
                    assetTab_ = tab;
                    engineCategory_[tab == AssetTab::Gameplay] = c;
                    return true;
                }
            return false;
        };
        if (known(folder) || known(tr(folder))) {
            assetTab_ = AssetTab::Project;
            assetFolder_ = known(folder) ? folder : tr(folder);
        } else if (!categoryIn(AssetTab::Geometry) && !categoryIn(AssetTab::Gameplay)) {
            assetTab_ = AssetTab::Project;
            assetFolder_.clear();
            for (int t = 0; t < (int)AssetTab::Count; ++t)
                if (folder == assetTabKey((AssetTab)t) || folder == assetTabName((AssetTab)t) || folder == tr(assetTabName((AssetTab)t))) {
                    assetTab_ = (AssetTab)t;
                    engineCategory_[assetTab_ == AssetTab::Gameplay].clear();
                }
        }
        assetScroll_ = 0;
    } else if (w[0] == "asset-favorite" && w.size() > 1) { // asset-favorite PATH: add it to the favorites, or remove it
        if (entryAt(w[1], entry)) toggleFavorite(entryKey(entry));
    } else if (w[0] == "asset-favorites") { // asset-favorites [recent]: the tab of the favorites, or its list "used last"
        openTab(Workspace::Scene);
        assetTab_ = AssetTab::Favorites;
        favoritesFolder_ = w.size() > 1 && w[1] == "recent" ? "recent" : "";
        assetScroll_ = 0;
    } else if (w[0] == "asset-tab" && w.size() > 1) { // asset-tab geometry|gameplay|project|favorites
        openTab(Workspace::Scene);
        for (int t = 0; t < (int)AssetTab::Count; ++t)
            if (w[1] == assetTabKey((AssetTab)t)) assetTab_ = (AssetTab)t;
        assetScroll_ = 0;
    } else if (w[0] == "asset-folder" && w.size() > 1) {
        createRuneFolder(pathFolder(w[1]), pathName(w[1]));
    } else if (w[0] == "asset-choose" && w.size() > 1) {
        select(0);
        cardChosen_ = w[1].ends_with('/') ? w[1] : engineKey(w[1]);
    } else if (w[0] == "asset-rename" && w.size() > 2) {
        if (entryAt(w[1], entry)) renameEntry(entry, w[2]);
    } else if (w[0] == "asset-move" && w.size() > 2) {
        if (entryAt(w[1], entry)) moveEntry(entry, w[2] == "-" ? std::string() : w[2]);
    } else if (w[0] == "asset-delete" && w.size() > 1) { // (a scene: its files, without asking twice)
        if (entryAt(w[1], entry)) entry.kind == EntryKind::Scene ? (void)deleteScene(pathName(entry.path), true) : deleteEntry(entry);
    } else if (w[0] == "asset-duplicate" && w.size() > 1) { // asset-duplicate PATH: a copy of this scene
        if (entryAt(w[1], entry) && entry.kind == EntryKind::Scene) duplicateScene(pathName(entry.path));
    } else if (w[0] == "asset-template" && w.size() > 1) { // asset-template FOLDER|- [BASE_TYPE]
        newTemplate(w[1] == "-" ? std::string() : w[1], w.size() > 2 && (findBaseType(w[2]) || project_.findType(w[2])) ? w[2] : "enemy");
        renameKey_.clear();
    } else if (w[0] == "asset-search") { // asset-search [TEXT]: the search field of the asset browser
        assetSearch_.clear();
        for (size_t i = 1; i < w.size(); ++i) assetSearch_ += (i > 1 ? " " : "") + w[i];
        assetScroll_ = 0;
    } else if (w[0] == "asset-filter" && w.size() > 1) { // asset-filter all|scenes|runes|templates|prefabs|models
        static const char* const kKeys[(int)AssetFilter::Count] = {"all",     "scenes", "runes",  "templates",
                                                                  "prefabs", "models", "images", "sounds"};
        for (int i = 0; i < (int)AssetFilter::Count; ++i)
            if (w[1] == kKeys[i]) assetFilter_ = (AssetFilter)i;
        assetScroll_ = 0;
    } else if (w[0] == "asset-prefab") { // the selected objects become a prefab (in the folder shown)
        makePrefab();
    } else if (w[0] == "asset-models") { // every .glb of the project's folder "models" becomes an asset
        importModelFolder();
    } else if (w[0] == "asset-import" && w.size() > 1) { // asset-import FILE.glb | FILE.png (as dropping it onto the window)
        const std::filesystem::path file(std::u8string(w[1].begin(), w[1].end()));
        if (!importImageFile(file) && !importSoundFile(file)) importModelFile(file);
    } else if (w[0] == "asset-place" && w.size() > 3) { // asset-place PATH X Z: as clicking the card, then into the scene
        if (entryAt(w[1], entry) && world_) {
            const float px = std::strtof(w[2].c_str(), nullptr), pz = std::strtof(w[3].c_str(), nullptr);
            armEntry(entry);
            placeAsset(placing_, {px, scene_->groundAt(world_->terrain(), px, pz), pz}, placingTemplate_);
            placing_.clear();
        }
    } else if (w[0] == "asset-menu") { // asset-menu [PATH]: the right click menu of a card, or of empty space
        if (w.size() < 2) newEntryMenu();
        else if (entryAt(w[1], entry)) entryMenu(entry);
    } else if (w[0] == "asset-sort" && w.size() > 1) { // asset-sort name|name-down|kind
        for (int i = 0; i < (int)AssetSort::Count; ++i)
            if (w[1] == assetSortKey((AssetSort)i)) assetSort_ = (AssetSort)i;
    } else if (w[0] == "asset-open" && w.size() > 1) { // asset-open PATH: as a double click on its card
        if (entryAt(w[1], entry)) openEntry(entry);
    } else if (w[0] == "asset-close") { // ... and the large view of an image or sound closes again
        closeMediaView();
    } else if (w[0] == "asset-uses" && w.size() > 1) { // asset-uses PATH: the menu "Used by" of a file
        usesMenu(w[1]);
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
