// Pin "Volume" of the logic – see Editor.h (volumePicker).
//
// Events and values about volumes name a volume of the map by the name of its object. The pin is a drop-down list of
// those volumes (the one selected in the scene first); on top of it "Pick in the scene" as the pipette of other
// editors: the Scene tab opens, the volume under the mouse is named at the mouse, a click on it sets the pin and the
// rune comes back (a rune in a tab window stays there – the main window only showed the scene). Esc cancels.
#include <algorithm>
#include <cmath>
#include <format>

#include "core/Log.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/EditorLayout.h"
#include "platform/Keys.h"

namespace {
const char kPickValue[] = "\x01pick"; // value of the entry "Pick in the scene" (no name of an object can be it)
} // namespace

bool Editor::volumesOfOpenScene() const { return scene_ && (sceneIsMap() || project_.map.empty()); }

// Volumes the logic can name: those of the map of the project (the open scene if it is the map or the project has
// none, otherwise the map read from its file – anew every few seconds). The one selected in the open scene comes first
std::vector<std::string> Editor::volumeNames(std::string& selectedName) {
    selectedName.clear();
    std::vector<std::string> names;
    if (volumesOfOpenScene()) {
        for (const SceneEntity& e : scene_->entities)
            if (const AssetDef* def = findAsset(e.asset); def && def->kind == AssetKind::Volume) names.push_back(e.name);
        if (const SceneEntity* sel = scene_->find(selected_); sel && findAsset(sel->asset) &&
                                                              findAsset(sel->asset)->kind == AssetKind::Volume)
            selectedName = sel->name;
    } else if (!project_.map.empty()) {
        if (mapVolumesOf_ != project_.map || time_ - mapVolumesAt_ > 3.0) {
            mapVolumes_.clear();
            std::string error;
            if (std::optional<Scene> map = loadSceneNamed(project_.map, error, project_.name))
                for (const SceneEntity& e : map->entities)
                    if (const AssetDef* def = findAsset(e.asset); def && def->kind == AssetKind::Volume)
                        mapVolumes_.push_back(e.name);
            mapVolumesOf_ = project_.map;
            mapVolumesAt_ = time_;
        }
        names = mapVolumes_;
    }
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    if (!selectedName.empty()) { // first
        std::erase(names, selectedName);
        names.insert(names.begin(), selectedName);
    }
    return names;
}

std::string Editor::volumeListId(uint32_t node, int pin) const { return std::format("volume {} {} {}", runeOpen_, node, pin); }

// The row of the pin: its name and the drop-down list (a filter of an event also offers "any volume"). Returns true
// when another volume was chosen; y moves below the row
bool Editor::volumePicker(uint32_t node, int pin, std::string_view label, std::string& value, bool anyAllowed, float x,
                          float& y, float w, float rowH, float labelW) {
    const float S = s(), gap = 6 * S;
    std::string selectedName;
    const std::vector<std::string> names = volumeNames(selectedName);
    const bool known = value.empty() || std::find(names.begin(), names.end(), value) != names.end();
    const bool picking = volumePick_.rune == runeOpen_ && volumePick_.node == node && volumePick_.pin == pin;
    const std::string shown = picking       ? tr("Click a volume in the scene ...")
                              : value.empty() ? (anyAllowed ? tr("(any volume)") : tr("(choose)"))
                              : known         ? value
                                              : value + " ?";
    overlay_->text(x, y + (rowH - Overlay::lineHeight(S)) * 0.5f, fitText(label, labelW - 4 * S, S), th().text, S);

    std::vector<DropItem> items;
    // (the map of the project opens for it if another scene is open)
    const bool canPick = (volumesOfOpenScene() || !project_.map.empty()) && !game_;
    items.push_back({.value = kPickValue,
                     .label = tr("Pick in the scene"),
                     .detail = game_              ? tr("not while playing")
                               : !canPick           ? tr("no map")
                               : volumesOfOpenScene() ? std::string()
                                                      : trf("opens {}", project_.map),
                     .icon = Icon::Crosshair,
                     .action = true,
                     .enabled = canPick});
    if (anyAllowed) items.push_back({.value = std::string(), .label = tr("(any volume)")});
    for (const std::string& n : names)
        items.push_back({.value = n, .detail = n == selectedName ? tr("selected in the scene") : std::string()});
    std::string note;
    if (names.empty())
        note = project_.map.empty() && !scene_ ? tr("No map: open the scene of the project.")
                                               : tr("The map has no volume yet: place one (Scene, General).");

    bool changed = false;
    std::string chosen;
    if (dropField(volumeListId(node, pin), shown, value, std::move(items), x + labelW, y, w - labelW, rowH, chosen,
                  !known && !picking, note, "volume " + project_.name)) {
        if (chosen == kPickValue) {
            beginVolumePick(node, pin);
        } else if (chosen != value) {
            value = chosen;
            changed = true;
        }
    }
    y += rowH + gap;
    if (!known && !picking) {
        overlay_->text(x, y, fitText(tr("Not a volume of the map"), w, S * 0.9f), th().error, S * 0.9f);
        y += 18 * S;
    }
    return changed;
}

void Editor::beginVolumePick(uint32_t node, int pin) {
    if (game_) return;
    if (!volumesOfOpenScene() && !project_.map.empty()) openSceneEntry(project_.map); // (asks first if unsaved)
    if (!volumesOfOpenScene()) {
        if (!scene_ || !changed_) say(tr("Open the map of the project to pick a volume in it"));
        return;
    }
    volumePick_ = {.rune = runeOpen_, .node = node, .pin = pin, .inWindow = drawingWindow_ != nullptr};
    dropId_.clear();
    openTab(Workspace::Scene); // (of the main window, also when asked from a tab window)
    scenesOpen_ = false;
    logInfo("Editor: picking a volume in the scene for node {} of \"{}\"", node, volumePick_.rune);
}

void Editor::endVolumePick(const std::string& name, bool take) {
    const VolumePick pick = std::exchange(volumePick_, {});
    if (pick.rune.empty()) return;
    if (take) {
        Rune*      rune = project_.findRune(pick.rune);
        LogicNode* node = rune ? rune->graph.find(pick.node) : nullptr;
        if (node && pick.pin >= 0) {
            if (node->values.size() <= (size_t)pick.pin) node->values.resize((size_t)pick.pin + 1);
            node->values[(size_t)pick.pin].text = name;
            projectChanged();
            say(trf("Volume \"{}\" chosen", name));
            logInfo("Editor: volume \"{}\" for node {} of \"{}\"", name, pick.node, pick.rune);
        }
    }
    // Back to the rune, its node selected (a rune in a tab window never left it)
    if (!pick.inWindow && project_.findRune(pick.rune)) {
        openTab(Workspace::Logic, pick.rune);
        logicSelected_ = pick.node;
        variableSelected_ = -1;
    }
}

// In the scene while picking: the volume under the mouse is named next to it, a click takes it. Instead of selecting
void Editor::updateVolumePick() {
    Input& in = window_->input();
    if (!project_.findRune(volumePick_.rune)) { // (the rune is gone: undo, another project)
        volumePick_ = {};
        return;
    }
    if (in.wasKeyPressed(VK_ESCAPE)) {
        endVolumePick({}, false);
        return;
    }
    volumePick_.hover = 0;
    if (!overViewport()) return;
    const uint32_t hit = pickEntity(true);
    volumePick_.hover = hit;
    const SceneEntity* volume = hit ? scene_->find(hit) : nullptr;
    const float S = s(), mx = in.mouseX(), my = in.mouseY();
    const std::string text = volume ? volume->name : tr("no volume here");
    const float tw = Overlay::textWidth(text, S, FontStyle::Bold) + 16 * S, th_ = Overlay::lineHeight(S) + 8 * S;
    const float bx = std::round(mx + 16 * S), by = std::round(my + 16 * S);
    overlay_->rect(bx, by, tw, th_, th().tooltip);
    overlay_->outline(bx, by, tw, th_, std::max(1.0f, std::round(S)), volume ? th().accent : th().ui.fieldBorder);
    overlay_->text(bx + 8 * S, by + 4 * S, text, volume ? th().text : th().textDim, S, false, FontStyle::Bold);
    if (in.wasMouseClicked()) {
        if (volume) endVolumePick(volume->name, true);
        else say(tr("No volume there - click into one"), 3);
    }
}
