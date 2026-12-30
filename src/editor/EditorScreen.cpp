// The page "Screen" of the editor: the screen rune of the project drawn as the player sees it - and an editor for
// where its things stand (Editor::drawScreenPage, its script steps).
//
// The picture is shown in the shape and size the user chooses (a wide screen, a phone upright, a small or large
// interface): a screen rune says positions in units of the interface from one of nine anchors, so one arrangement
// must fit them all - here that can be seen at once. A click picks the node that drew the thing under the mouse,
// dragging or the arrow keys move it (its fixed x and y from its anchor), the panel at the right changes x, y and
// the anchor as numbers and below them every other fixed value of the node (its text, size, color ...). Picked is
// always a node of a rune of the project: for a thing a building block of a package drew, the node "Run a rune" that
// runs it. "Add" puts a new thing in the middle - a node behind the last one of the event (of the page of the menu
// that is shown), or inside the picked card or list -, Del removes the picked one and closes the flow around it. What a graph computes or decides is
// edited in the tab of the rune ("Show in the rune").
//
// A game in 2D has no scene: the workspace Scene shows this page in its place. A project with a world opens it from
// the inspector of its screen rune ("Arrange on the screen").
#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <fstream>

#include "core/Log.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/ui/EditorLayout.h"
#include "game/FlatView.h"
#include "net/Content.h"
#include "platform/Keys.h"
#include "renderer/image/ImageFile.h"

namespace {
// The pin of a node by its key, whatever its case ("x" of "Draw text", "X" of a building block): -1 = none
int pinOf(const std::vector<PinDef>& pins, std::string_view key) {
    for (size_t i = 0; i < pins.size(); ++i)
        if (pins[i].type == PinType::Number && std::ranges::equal(std::string_view(pins[i].key), key, [](char a, char b) {
                return std::tolower((unsigned char)a) == std::tolower((unsigned char)b);
            }))
            return (int)i;
    return -1;
}

// Where the flow output of a node leads: the node there, 0 = nowhere
uint32_t execTarget(const LogicGraph& graph, uint32_t from, uint8_t pin) {
    for (const LogicLink& l : graph.links)
        if (l.exec && l.from == from && l.fromPin == pin) return l.to;
    return 0;
}

// Hangs a node at the end of the flow that begins at this output, so that it runs last (drawn on top): behind the
// last node of a plain chain, into a free place of a sequence, behind "Done" of a loop or an area - and before a branch by a
// sequence of its own (first what ran so far, then the new node). Returns the node it hangs at now
uint32_t runLast(LogicGraph& graph, uint32_t from, uint8_t pin, uint32_t node) {
    for (int step = 0; step < 256; ++step) { // (a flow that runs in a circle ends here)
        const uint32_t target = execTarget(graph, from, pin);
        const LogicNode* next = target ? graph.find(target) : nullptr;
        const NodeDef* def = next ? findNodeDef(next->type) : nullptr;
        if (!def) break;
        if (def->kind == NodeKind::Sequence) {
            for (uint8_t out = 0; out < 3; ++out)
                if (!execTarget(graph, target, out)) return graph.connect({target, node, out, 0, true}), target;
            from = target, pin = 2;
        } else if (def->kind == NodeKind::Repeat || def->kind == NodeKind::ForEachPlayer || def->kind == NodeKind::Layout) {
            from = target, pin = 1;
        } else if (def->kind == NodeKind::Branch) {
            const LogicNode* source = graph.find(from);
            const uint32_t sequence = graph.add("flow.sequence", source ? source->x : next->x, (source ? source->y : next->y) + 140);
            graph.connect({from, sequence, pin, 0, true}); // (takes the place of the link to the branch)
            graph.connect({sequence, target, 0, 0, true});
            graph.connect({sequence, node, 1, 0, true});
            return sequence;
        } else {
            from = target, pin = 0;
        }
    }
    graph.connect({from, node, pin, 0, true});
    return from;
}

// Removes a node and, with it, the nodes that only computed values for it
void removeWithFeeders(LogicGraph& graph, uint32_t id) {
    std::vector<uint32_t> feeders;
    for (const LogicLink& l : graph.links)
        if (!l.exec && l.to == id) feeders.push_back(l.from);
    graph.remove(id);
    for (const uint32_t feeder : feeders) {
        const LogicNode* node = graph.find(feeder);
        const NodeDef* def = node ? findNodeDef(node->type) : nullptr;
        if (!def || nodeHasExecIn(def->kind) || !nodeExecOutputs(def->kind).empty()) continue; // (only what just computes)
        if (std::ranges::none_of(graph.links, [&](const LogicLink& l) { return l.from == feeder; })) removeWithFeeders(graph, feeder);
    }
}

// What "Add" offers: the things a screen rune draws, with what makes a new one visible in the middle of the picture
struct NewThing {
    const char* word; // script step "screen-add WORD"
    const char* label;
    const char* type;
    const char* text; // its text, "" = it has none
    std::vector<std::pair<std::string_view, double>> values = {}; // what is different from the standard of the node
};
const NewThing kNewThings[] = {{"text", trKey("Text"), "screen.text", "Text"},
                                   {"box", trKey("Box##screen"), "screen.box", ""},
                                   {"button", trKey("Button"), "screen.button", "Button"},
                                   {"bar", trKey("Bar"), "screen.bar", ""},
                                   {"circle", trKey("Circle"), "screen.circle", ""},
                                   {"image", trKey("Image"), "screen.image", ""},
                                   {"card", trKey("Card"), "screen.area", "",
                                    {{"width", 320}, {"height", 200}, {"padding", 16}, {"opacity", 0.9}, {"radius", 10}}},
                                   {"list", trKey("List"), "screen.grid", "",
                                    {{"width", 300}, {"height", 200}, {"count", 8}, {"cell_height", 40}, {"scroll", 1}}}};

// What the settings of the program look like in the preview of a menu (the editor has none of them)
struct PreviewSettings final : ScreenSettings {
    bool settingShown(std::string_view key, Shown& shown) override {
        shown = {.label = std::string(key), .value = "...", .isSwitch = key == "vsync" || key == "ai_chat", .on = true};
        return true;
    }
    void changeSetting(std::string_view, int) override {}
};
} // namespace

// Moves the picked node: dx to the right, dy down, in units of the interface. Its x and y count from its anchor, so
// to the right is less for an anchor at the right edge. false = it has no place of its own or it is computed
bool Editor::screenMove(double dx, double dy) {
    bool moved = screenMoveNode(screenPickRune_, screenPickNode_, dx, dy);
    for (const auto& [path, id] : screenAlso_) moved = screenMoveNode(path, id, dx, dy) || moved;
    return moved;
}

bool Editor::screenMoveNode(const std::string& runePath, uint32_t id, double dx, double dy) {
    Rune* rune = project_.findRune(runePath);
    LogicNode* node = rune ? rune->graph.find(id) : nullptr;
    if (!node) return false;
    const std::vector<PinDef> pins = rune->graph.inputs(*node);
    const int x = pinOf(pins, "x"), y = pinOf(pins, "y"), a = pinOf(pins, "anchor");
    if (x < 0 || y < 0 || rune->graph.inputLink(node->id, (uint8_t)x) || rune->graph.inputLink(node->id, (uint8_t)y)) return false;
    node->values.resize(pins.size());
    const int anchor = a >= 0 ? std::clamp((int)std::lround(node->values[(size_t)a].number), 1, 9) : 7;
    const int column = (anchor - 1) % 3, row = (anchor - 1) / 3; // column 0 = left; row 0 = bottom
    node->values[(size_t)x].number = std::round(node->values[(size_t)x].number + (column == 2 ? -dx : dx));
    node->values[(size_t)y].number = std::round(node->values[(size_t)y].number + (row == 0 ? -dy : dy));
    ++screenEdits_;
    return true;
}

// The rune of the project a new thing of the screen (or of its menu) goes into: the screen rune or a rune of the
// project it uses that has the event already - e.g. the rune "Menu" for the menu -, otherwise the screen rune itself
Rune* Editor::screenRuneFor(std::string_view eventType) {
    Rune* screen = project_.findRune(project_.screenRune);
    if (!screen || screen->kind != RuneKind::Screen) return nullptr;
    std::vector<std::string> open{screen->path}, done;
    while (!open.empty() && (int)done.size() <= kMaxRuneUses) {
        const std::string path = std::move(open.front());
        open.erase(open.begin());
        if (path.starts_with(kPackageMark) || std::ranges::find(done, path) != done.end()) continue;
        done.push_back(path);
        Rune* rune = project_.findRune(path);
        if (!rune || rune->kind != RuneKind::Screen) continue;
        if (!rune->isScript() && std::ranges::any_of(rune->graph.nodes, [&](const LogicNode& n) { return n.type == eventType; })) return rune;
        open.insert(open.end(), rune->uses.begin(), rune->uses.end());
    }
    return screen->isScript() ? nullptr : screen; // (a script has no nodes)
}

// A new thing in the middle of the picture: a node of this kind that runs last in "Draw the screen" - or, while the
// menu is shown, on its page (behind the branch on "Page of the menu" that compares with this page; a menu without
// such a branch: in "Draw the menu"). With a card or a list picked it goes inside that one. It is picked. Returns its
// number, 0 = there is no screen rune
uint32_t Editor::screenAdd(std::string_view type, std::string_view text,
                           std::span<const std::pair<std::string_view, double>> values) {
    const bool menu = screenMenuPage_ >= 0;
    const int  menuPage = screenMenuPage_ % 10; // (of the menu or of the title screen)
    const char* eventType = screenMenuPage_ >= 10 ? "screen.title" : menu ? "screen.menu" : "screen.frame";
    Rune* rune = project_.findRune(screenPickRune_);
    const LogicNode* picked = rune ? rune->graph.find(screenPickNode_) : nullptr;
    const NodeDef*   pickedDef = picked ? findNodeDef(picked->type) : nullptr;
    const uint32_t   inside = pickedDef && pickedDef->kind == NodeKind::Layout ? picked->id : 0;
    if (!inside) rune = screenRuneFor(eventType);
    if (!rune || !findNodeDef(type)) return 0;
    LogicGraph& graph = rune->graph;
    float lowest = 0;
    for (const LogicNode& n : graph.nodes) lowest = std::max(lowest, n.y);
    uint32_t from = inside;
    for (const LogicNode& n : graph.nodes)
        if (!inside && n.type == eventType) from = from ? from : n.id;
    if (!from) from = graph.add(eventType, 40, graph.nodes.empty() ? 40 : lowest + 260);
    // (a rune may hold the menu and the title screen, both with pages: only what runs from this event counts)
    std::vector<uint32_t> reached{from};
    for (size_t i = 0; i < reached.size(); ++i)
        for (const LogicLink& link : graph.links)
            if (link.exec && link.from == reached[i] && std::ranges::find(reached, link.to) == reached.end())
                reached.push_back(link.to);
    if (menu && !inside) // the branch of the page shown: "Page of the menu" == this page
        for (const LogicNode& n : graph.nodes) {
            if (n.type != "flow.branch" || std::ranges::find(reached, n.id) == reached.end()) continue;
            const LogicLink* condition = graph.inputLink(n.id, 0);
            const LogicNode* equal = condition ? graph.find(condition->from) : nullptr;
            if (!equal || equal->type != "compare.equal" || equal->values.size() < 2) continue;
            const LogicLink* a = graph.inputLink(equal->id, 0);
            const LogicNode* page = a ? graph.find(a->from) : nullptr;
            if (page && page->type == "screen.menu_page" && !graph.inputLink(equal->id, 1) &&
                (int)std::lround(equal->values[1].number) == menuPage) {
                from = n.id;
                break;
            }
        }
    const uint32_t id = graph.add(type, 0, 0);
    LogicNode* node = graph.find(id);
    const std::vector<PinDef> pins = graph.inputs(*node);
    for (size_t i = 0; i < pins.size(); ++i) { // in the middle, so that it is seen in every window
        const std::string_view key = pins[i].key;
        if (key == "anchor") node->values[i].number = 5;
        else if (key == "x" || key == "y") node->values[i].number = 0;
        else if (key == "text") node->values[i].text = text;
        else if (key == "name" && type == "screen.button") node->values[i].text = std::format("Button {}", id);
        for (const auto& [name, number] : values)
            if (key == name) node->values[i].number = number;
    }
    const uint32_t behind = runLast(graph, from, 0, id);
    // On the canvas: to the right of the node it hangs at, below whatever stands there already
    node = graph.find(id);
    const LogicNode* before = graph.find(behind);
    node->x = (before ? before->x : 40) + 270;
    node->y = before ? before->y : lowest + 200;
    for (bool free = false; !free;) {
        free = true;
        for (const LogicNode& n : graph.nodes)
            if (n.id != id && std::abs(n.x - node->x) < 200 && std::abs(n.y - node->y) < 160) node->y = n.y + 180, free = false;
    }
    screenPickRune_ = rune->path;
    screenPickNode_ = id;
    screenPickMenu_ = menu;
    logInfo("Editor: added to the screen: node {} of the rune \"{}\" ({}) behind node {}", id, rune->path, type, behind);
    projectChanged();
    return id;
}

// Removes the picked thing: its node goes, what ran behind it runs behind what ran before it; the nodes that only
// computed its values and the flows at the exits of a building block (what its button did) go with it.
// false = nothing picked, or a node that decides where the flow goes (a branch, a loop: change that in the rune)
bool Editor::screenDelete() {
    // The others picked with Shift first, each as the picked one, then the one the panel shows
    const std::string keepRune = screenPickRune_;
    const uint32_t keepNode = screenPickNode_;
    std::vector<std::pair<std::string, uint32_t>> others = std::move(screenAlso_);
    screenAlso_.clear();
    bool any = false;
    for (const auto& [path, id] : others) {
        screenPickRune_ = path, screenPickNode_ = id;
        any = screenDeleteOne() || any;
    }
    screenPickRune_ = keepRune, screenPickNode_ = keepNode;
    return screenDeleteOne() || any;
}

bool Editor::screenDeleteOne() {
    Rune* rune = project_.findRune(screenPickRune_);
    const LogicNode* node = rune ? rune->graph.find(screenPickNode_) : nullptr;
    const NodeDef* def = node ? findNodeDef(node->type) : nullptr;
    const bool area = def && def->kind == NodeKind::Layout;
    if (!def || (!area && def->kind != NodeKind::Action && def->kind != NodeKind::RunRune)) return false;
    LogicGraph& graph = rune->graph;
    const uint32_t id = node->id, next = execTarget(graph, id, area ? 1 : 0);
    // What runs at its exits goes with it (what is drawn inside an area, what a button did) - but nothing another flow
    // leads to as well, nor what runs behind that
    const auto ofExits = [&](const LogicLink& l) { return l.exec && l.from == id && (area ? l.fromPin == 0 : l.fromPin > 0); };
    std::vector<uint32_t> gone;
    const auto among = [](const std::vector<uint32_t>& all, uint32_t n) { return std::ranges::find(all, n) != all.end(); };
    for (bool more = true; more;) {
        more = false;
        for (const LogicLink& l : graph.links)
            if (l.exec && l.to != id && (ofExits(l) || among(gone, l.from)) && !among(gone, l.to)) gone.push_back(l.to), more = true;
    }
    for (bool more = true; more;) {
        const std::vector<uint32_t> all = gone;
        more = std::erase_if(gone, [&](uint32_t n) {
            return std::ranges::any_of(graph.links, [&](const LogicLink& l) {
                return l.exec && l.to == n && !ofExits(l) && !among(all, l.from);
            });
        }) > 0;
    }
    std::erase_if(graph.links, [&](LogicLink& l) {
        if (!l.exec || l.to != id) return false;
        l.to = next;
        return next == 0;
    });
    for (const uint32_t other : gone) removeWithFeeders(graph, other);
    removeWithFeeders(graph, id);
    logInfo("Editor: removed from the screen: node {} of the rune \"{}\"", id, rune->path);
    screenPickNode_ = 0;
    projectChanged();
    return true;
}

// Shows another picture: the screen, a page of the menu or of the title. Nothing of the last one stays picked - "Add"
// would put a new thing into a card nobody sees
void Editor::showScreenPage(int page) {
    if (page == screenMenuPage_) return;
    screenMenuPage_ = page;
    screenPickNode_ = 0;
    screenAlso_.clear();
}

void Editor::drawScreenPage(float px0, float py0, float px1, float py1) {
    const float S = s(), rowH = kRowH * S, gap = 6 * S;
    const Input& in = window_->input();
    overlay_->rect(px0, py0, px1 - px0, py1 - py0, th().window);
    const float x0 = std::round(px0 + 24 * S), w = px1 - px0 - 48 * S, y0 = py0 + 18 * S;
    const Rune* hud = project_.findRune(project_.screenRune);
    if (hud && hud->kind != RuneKind::Screen) hud = nullptr;

    // Title and the ways from here: the graph of the rune, back to the scene
    overlay_->text(x0, y0, tr("Screen"), th().text, 1.5f * S, true, FontStyle::Bold);
    float right = x0 + w;
    if (hud) {
        const std::string label = tr("Edit the screen rune");
        const float bw = Overlay::textWidth(label, S, FontStyle::Bold) + 28 * S;
        if (ui_->button(label, right - bw, y0, bw, kRowH * 1.15f * S, true)) openRune(hud->path);
        right -= bw + 10 * S;
    }
    if (!scene_ && screenProject()) { // a project without a world: the way to a scene - a map gives it one
        const std::string label = tr("Scenes");
        const float bw = Overlay::textWidth(label, S, FontStyle::Bold) + 28 * S;
        if (ui_->button(label, right - bw, y0, bw, kRowH * 1.15f * S)) closeScene();
        right -= bw + 10 * S;
    }
    if (screenPageOpen_ && !screenProject()) {
        const std::string label = tr("Back to the scene");
        const float bw = Overlay::textWidth(label, S, FontStyle::Bold) + 28 * S;
        if (ui_->button(label, right - bw, y0, bw, kRowH * 1.15f * S)) screenPageOpen_ = false;
    }
    const std::string first =
        !hud              ? tr("Choose a screen rune on the page Project: it draws the screen.")
        : screenProject() ? trf("{} has no world: the screen rune {} draws its whole picture.", project_.name, hud->path)
                          : trf("The screen rune {} draws this on top of the picture of the world.", hud->path);
    overlay_->text(x0, y0 + 34 * S, fitText(first, w, S), th().textDim, S);

    // What is shown: the shape of the window, the size of the interface, the screen alone or the menu on a page
    static constexpr struct {
        const char* name;
        float       aspect;
    } kShapes[] = {{"16:9", 16.0f / 9.0f}, {"21:9", 21.0f / 9.0f}, {"4:3", 4.0f / 3.0f}, {trKey("9:16 (phone)"), 9.0f / 16.0f}};
    static constexpr int kSizes[] = {50, 100, 130}; // percent: the setting "Interface size" of the game
    constexpr int kShapeCount = (int)std::size(kShapes), kSizeCount = (int)std::size(kSizes);
    screenShape_ = std::clamp(screenShape_, 0, kShapeCount - 1);
    screenSize_ = std::clamp(screenSize_, 0, kSizeCount - 1);
    const float barY = y0 + 40 * S + Overlay::lineHeight(S), third = (w - 2 * gap) / 3;
    screenShape_ = std::clamp(screenShape_ + ui_->choice(tr("Window"), tr(kShapes[screenShape_].name), x0, barY, third, rowH,
                                                         screenShape_, kShapeCount),
                              0, kShapeCount - 1);
    screenSize_ = std::clamp(screenSize_ + ui_->choice(tr("Interface size"), std::format("{} %", kSizes[screenSize_]),
                                                       x0 + third + gap, barY, third, rowH, screenSize_, kSizeCount),
                             0, kSizeCount - 1);
    showScreenPage(std::clamp(
        screenMenuPage_ + ui_->choice(tr("Shows"),
                                      screenMenuPage_ == -2  ? tr("the figure choice")
                                      : screenMenuPage_ < 0  ? tr("the screen")
                                      : screenMenuPage_ < 10 ? trf("the menu, page {}", screenMenuPage_)
                                                             : trf("the title screen, page {}", screenMenuPage_ - 10),
                                      x0 + 2 * (third + gap), barY, third, rowH),
        -2, 19));

    // Add: a new thing in the middle of the picture (of the page of the menu that is shown)
    const float addY = barY + rowH + gap;
    if (hud && !hud->isScript()) {
        const std::string label = tr("Add");
        const float labelW = Overlay::textWidth(label, S, FontStyle::Bold) + 14 * S;
        overlay_->text(x0, addY + 4 * S, label, th().textDim, S, true, FontStyle::Bold);
        constexpr int kCount = (int)std::size(kNewThings);
        const float bw = std::min(150 * S, (w - labelW - (float)(kCount - 1) * gap) / (float)kCount);
        for (int i = 0; i < kCount; ++i)
            if (ui_->button(tr(kNewThings[i].label), x0 + labelW + (float)i * (bw + gap), addY, bw, rowH))
                screenAdd(kNewThings[i].type, kNewThings[i].text, kNewThings[i].values);
    }

    // The picture of the game window: as large as fits beside the panel of the picked thing
    const float sideW = 270 * S, top = addY + rowH + 14 * S, bottom = py1 - 20 * S, roomW = w - sideW - 16 * S;
    const float aspect = kShapes[screenShape_].aspect;
    const float pw = std::round(std::max(1.0f, std::min(roomW, (bottom - top) * aspect))), ph = std::round(pw / aspect);
    const float px = std::round(x0 + (roomW - pw) * 0.5f), py = std::round(top);
    overlay_->rect(px, py, pw, ph, 0x0B0907FF); // what the game clears its picture to (Renderer recordScreenOnly)
    overlay_->outline(px - 1, py - 1, pw + 2, ph + 2, std::max(1.0f, std::round(S)), th().border);
    const float sideX = x0 + w - sideW;
    if (!hud) return;

    // The rune, compiled anew when the project changed: its whole graph, with the runes it uses and runs
    const std::string key = std::format("{}\n{}\n{}\n{}", project_.name, hud->path, projectRevision_, screenEdits_);
    if (key != screenKey_) {
        screenKey_ = key;
        const ScreenStyle style = project_.screenStyle(*hud, &screenSources_);
        // Its images, as a server sends them (Server::buildContent): into the renderer when a file changed
        ContentPack pack;
        pack.templates = project_.matchTemplatesText(); // (figures and races in 2D have the colors of theirs)
        std::string imagesKey = std::format("{};", std::hash<std::string>{}(pack.templates));
        for (const std::string& name : screenImageNames(style)) {
            if (!isImageFileName(name)) continue;
            const std::filesystem::path file = projectFilePath(project_, "images", name);
            std::vector<uint8_t> bytes = projectImage(project_, name); // (or one a built-in example brings)
            if (bytes.empty()) continue;
            std::error_code ec;
            imagesKey += std::format("{}:{}:{};", name, bytes.size(), std::filesystem::last_write_time(file, ec).time_since_epoch().count());
            pack.files.push_back({name, std::move(bytes)});
        }
        if (imagesKey != screenImagesKey_ || screenSprites_.pixels().empty()) {
            screenImagesKey_ = imagesKey;
            screenSprites_.build(pack, true, {}, renderer_.imageLimit()); // (with the built-in looks of a map in 2D: EditorFlat.cpp)
            flatSpritesFresh_ = false;        // (that one has the images of the project folder)
            renderer_.uploadScreenSprites(screenSprites_.pixels(), screenSprites_.height());
        }
        screenPreview_.load(style, &screenSprites_);
        screenPreview_.setRecording(true); // (which node drew what: for picking)
        ScreenMsg start; // the start values of what the rules show, as a match sends them (Server::sendScreenValues)
        for (const std::string& path : project_.projectRunes)
            if (const Rune* rune = project_.findRune(path))
                for (const LogicVariable& v : rune->graph.variables) {
                    if (v.show != LogicVariable::Show::Screen) continue;
                    if (v.size > 1) start.lists.push_back({v.name, std::vector<float>((size_t)v.size, (float)v.value)});
                    else start.values.push_back({v.name, (float)v.value});
                }
        screenPreview_.setValues(start);
        // The figures of the project for the preview of the figure choice: each with its picture in 2D (the editor
        // shows no models; the built-in looks are among the sprites: build(pack, true))
        screenFigureCatalog_ = Project::figureCatalogOf(project_.templates);
        screenFigurePictures_.clear();
        screenFigures_.clear();
        if (screenFigureCatalog_) {
            const FigureCatalog& catalog = *screenFigureCatalog_;
            const std::vector<uint8_t>& offered = catalog.walking.empty() ? catalog.driving : catalog.walking;
            for (uint8_t pick : offered) {
                const FigureDef& def = catalog.figures[pick];
                screenFigurePictures_.push_back(!def.picture.empty()      ? def.picture
                                                : isVehicleFigure(def.look) ? std::string() // (no look in 2D)
                                                                            : flatFigureLook(def.look, def.shape));
            }
            for (size_t i = 0; i < offered.size(); ++i) {
                const FigureDef& def = catalog.figures[offered[i]];
                screenFigures_.push_back({.name = def.name, .description = def.description,
                                          .picture = screenFigurePictures_[i]});
            }
        }
    }
    if (!screenPreview_.active()) {
        const std::string empty = tr("The screen rune draws nothing yet");
        overlay_->text(std::round(px + (pw - Overlay::textWidth(empty, S)) * 0.5f), std::round(py + ph * 0.5f), empty,
                       th().textDim, S);
        return;
    }
    // As in the game (Game::uiScale): the height of the window over 720 times the size of the interface, never larger
    // than the layout of 960 x 540 units fits
    const float scale = std::min({ph / 720.0f * (float)kSizes[screenSize_] / 100.0f, pw / 960.0f, ph / 540.0f});
    PreviewSettings settings;
    // (the screen is drawn at the scale of the HUD, the menu at that of the menus: kHudScale)
    ScreenGraph::Frame frame{.width = pw, .height = ph, .scale = scale * kHudScale, .seconds = 1.0f / 60.0f, .time = time_};
    frame.world = "Welt", frame.port = "8172", frame.address = "-", frame.internet = "-", frame.network = "-";
    frame.settings = &settings;
    if (screenMenuPage_ == -2) { // the figure choice is open, the first figure shown
        frame.figures = screenFigures_;
        frame.choosing = !screenFigures_.empty();
        frame.choosingVehicles = screenFigureCatalog_ && screenFigureCatalog_->walking.empty();
        frame.figureShown = screenFigures_.empty() ? 0 : 1;
    }
    const float textScale = Overlay::textScale(); // (the game draws its text in its own size)
    Overlay::setTextScale(1.0f);
    screenOverlay_.clear();
    const bool title = screenMenuPage_ >= 10; // the title screen stands alone: no screen below it
    if (!title) screenPreview_.draw(frame, screenOverlay_);
    const size_t screenThings = title ? 0 : screenPreview_.things().size(); // (the things behind these are the menu's)
    if (screenMenuPage_ >= 0) { // the menu on top, as with Esc - its widgets only as a picture
        frame.scale = scale;
        screenPreview_.showMenuPage(screenMenuPage_ % 10);
        screenUi_.setInert(true);
        screenUi_.begin(screenOverlay_, in, *window_, scale, time_);
        if (title) screenPreview_.drawTitle(frame, screenOverlay_, screenUi_);
        else screenPreview_.drawMenu(frame, screenOverlay_, screenUi_);
        screenUi_.end();
    }
    Overlay::setTextScale(textScale);
    overlay_->append(screenOverlay_, px, py);
    overlay_->markPicture(); // (what follows are marks of the editor)
    const float place[] = {px, py, pw, ph};
    for (int i = 0; i < 4; ++i) screenPictureRect_[i] = (int)place[i];
    if (title && !screenPreview_.hasTitle())
        overlay_->text(px + 12 * S, py + 12 * S, tr("This screen rune draws no title screen (event \"Draw the title screen\")"),
                       th().textDim, S);
    else if (screenMenuPage_ == -2 && screenFigures_.empty())
        overlay_->text(px + 12 * S, py + 12 * S, tr("The project has no figures to choose (templates of the base type \"figure\")"),
                       th().textDim, S);
    else if (!title && screenMenuPage_ >= 0 && !screenPreview_.hasMenu())
        overlay_->text(px + 12 * S, py + 12 * S, tr("This screen rune draws no menu (event \"Draw the menu\")"), th().textDim, S);

    // --- Picking: the node of a rune of the project behind each thing drawn (the innermost one that is the project's)
    struct Picked {
        std::string rune;
        uint32_t    node = 0;
    };
    auto sourceOf = [&](const ScreenGraph::Thing& thing) {
        for (auto id = thing.nodes.rbegin(); id != thing.nodes.rend(); ++id) {
            const Project::GraphSource* from = nullptr;
            for (const Project::GraphSource& source : screenSources_)
                if (*id > source.offset && (!from || source.offset >= from->offset)) from = &source;
            if (from && !from->path.starts_with(kPackageMark)) return Picked{from->path, *id - from->offset};
        }
        return Picked{};
    };
    const std::vector<ScreenGraph::Thing>& things = screenPreview_.things();
    const bool inside = in.mouseX() >= px && in.mouseX() < px + pw && in.mouseY() >= py && in.mouseY() < py + ph;
    float atX = in.mouseX() - px, atY = in.mouseY() - py;
    bool pickNow = inside && in.wasMouseClicked() && !screenDragging_;
    const bool byScript = screenScriptPick_.has_value();
    if (byScript) { // (a test script: as a click there, without a drag)
        atX = screenScriptPick_->first * pw, atY = screenScriptPick_->second * ph;
        pickNow = true;
        screenScriptPick_.reset();
    }
    // The topmost thing under the pointer - a ground that covers nearly the whole picture only if nothing else is there
    Picked under;
    bool   underMenu = false;
    for (int pass = 0; pass < 2 && under.node == 0 && (inside || pickNow); ++pass)
        for (auto thing = things.rbegin(); thing != things.rend() && under.node == 0; ++thing) {
            if (atX < thing->x || atX >= thing->x + thing->w || atY < thing->y || atY >= thing->y + thing->h) continue;
            if (pass == 0 && thing->w * thing->h > 0.85f * pw * ph) continue;
            under = sourceOf(*thing);
            underMenu = (size_t)(things.rend() - thing - 1) >= screenThings;
        }
    // What is picked: the node the panel shows and those added with Shift
    auto isPicked = [&](const Picked& p) {
        if (p.node == 0) return false;
        if (p.node == screenPickNode_ && p.rune == screenPickRune_) return true;
        return std::ranges::any_of(screenAlso_, [&](const auto& also) { return also.first == p.rune && also.second == p.node; });
    };
    // The area the place of a node counts from, as in this picture (a node that drew nothing: the whole picture)
    auto areaOf = [&](const std::string& path, uint32_t id) {
        for (const ScreenGraph::Thing& thing : things)
            if (const Picked from = sourceOf(thing); from.node == id && from.rune == path) return thing.area;
        return LayoutArea{.width = pw, .height = ph, .scale = screenPickMenu_ ? scale : scale * kHudScale};
    };
    // A drag begins: x and y of every picked node that has them as fixed values, the frame of what they drew and the
    // lines to snap to (edges and middles of every other thing and of the picture)
    auto beginGrab = [&](float mouseX, float mouseY) {
        screenGrab_.clear();
        auto grab = [&](const std::string& path, uint32_t id) {
            Rune* rune = project_.findRune(path);
            const LogicNode* node = rune ? rune->graph.find(id) : nullptr;
            if (!node) return;
            const std::vector<PinDef> pins = rune->graph.inputs(*node);
            const int nx = pinOf(pins, "x"), ny = pinOf(pins, "y");
            if (nx < 0 || ny < 0 || (size_t)std::max(nx, ny) >= node->values.size()) return;
            if (rune->graph.inputLink(id, (uint8_t)nx) || rune->graph.inputLink(id, (uint8_t)ny)) return;
            screenGrab_.push_back({path, id, node->values[(size_t)nx].number, node->values[(size_t)ny].number,
                                   areaOf(path, id).scale});
        };
        grab(screenPickRune_, screenPickNode_);
        for (const auto& [path, id] : screenAlso_) grab(path, id);
        float* box = screenGrabBox_;
        box[0] = box[1] = 1e9f, box[2] = box[3] = -1e9f;
        screenSnapX_ = {0, pw / 2, pw}, screenSnapY_ = {0, ph / 2, ph};
        for (const ScreenGraph::Thing& thing : things) {
            if (thing.w * thing.h > 0.85f * pw * ph) continue; // (a ground of the whole picture)
            if (isPicked(sourceOf(thing))) {
                box[0] = std::min(box[0], thing.x), box[1] = std::min(box[1], thing.y);
                box[2] = std::max(box[2], thing.x + thing.w), box[3] = std::max(box[3], thing.y + thing.h);
            } else {
                screenSnapX_.insert(screenSnapX_.end(), {thing.x, thing.x + thing.w / 2, thing.x + thing.w});
                screenSnapY_.insert(screenSnapY_.end(), {thing.y, thing.y + thing.h / 2, thing.y + thing.h});
            }
        }
        screenDragMouseX_ = mouseX, screenDragMouseY_ = mouseY;
        screenDragging_ = !screenGrab_.empty();
        screenDragMoved_ = false;
    };
    // The grabbed nodes moved by the way of the mouse (pixels): an edge or the middle of their frame snaps to the
    // nearest line within 6 pixels (unless snap is off: Ctrl), then the way counts in whole units
    auto dragBy = [&](float mx, float my, bool snap) {
        screenGuideX_ = screenGuideY_ = -1;
        const float* box = screenGrabBox_;
        auto snapAxis = [&](float lo, float hi, const std::vector<float>& lines, float& way, float& guide) {
            float best = 6 * S;
            bool found = false;
            for (const float edge : {lo, (lo + hi) / 2, hi})
                for (const float line : lines)
                    if (std::abs(line - (edge + way)) < std::abs(best) || (!found && std::abs(line - (edge + way)) <= best))
                        best = line - (edge + way), guide = line, found = true;
            if (found) way += best;
        };
        if (snap && box[2] > box[0]) {
            snapAxis(box[0], box[2], screenSnapX_, mx, screenGuideX_);
            snapAxis(box[1], box[3], screenSnapY_, my, screenGuideY_);
        }
        for (const ScreenGrab& grabbed : screenGrab_) {
            const double dx = std::round(mx / grabbed.unit), dy = std::round(my / grabbed.unit);
            Rune* rune = project_.findRune(grabbed.rune);
            LogicNode* node = rune ? rune->graph.find(grabbed.node) : nullptr;
            if (!node) continue;
            const std::vector<PinDef> pins = rune->graph.inputs(*node);
            const int nx = pinOf(pins, "x"), ny = pinOf(pins, "y"), na = pinOf(pins, "anchor");
            const int anchor = na >= 0 ? std::clamp((int)std::lround(node->values[(size_t)na].number), 1, 9) : 7;
            const double toX = grabbed.x + ((anchor - 1) % 3 == 2 ? -dx : dx), toY = grabbed.y + ((anchor - 1) / 3 == 0 ? -dy : dy);
            if (toX != node->values[(size_t)nx].number || toY != node->values[(size_t)ny].number) {
                node->values[(size_t)nx].number = toX;
                node->values[(size_t)ny].number = toY;
                screenDragMoved_ = true;
                ++screenEdits_;
            }
        }
    };
    const bool adding = pickNow && (screenScriptAdd_ || (!byScript && in.isKeyHeld(VK_SHIFT)));
    screenScriptAdd_ = false;
    if (adding && under.node != 0 && screenPickNode_ != 0) {
        // Shift: one more picked thing, or one less; the panel keeps showing the first
        auto also = std::ranges::find_if(screenAlso_, [&](const auto& a) { return a.first == under.rune && a.second == under.node; });
        if (also != screenAlso_.end()) screenAlso_.erase(also);
        else if (!(under.node == screenPickNode_ && under.rune == screenPickRune_)) screenAlso_.emplace_back(under.rune, under.node);
        logInfo("Editor: picked on the screen: {} things (with Shift: node {} of the rune \"{}\")", 1 + screenAlso_.size(),
                under.node, under.rune);
    } else if (pickNow) {
        // A click on one of several picked things keeps them all (to drag them together), any other click picks anew
        const bool keep = !byScript && !screenAlso_.empty() && isPicked(under);
        if (!keep) {
            screenPickRune_ = under.rune;
            screenPickNode_ = under.node;
            screenPickMenu_ = underMenu;
            screenAlso_.clear();
        }
        const Rune* rune = project_.findRune(screenPickRune_);
        const LogicNode* node = rune ? rune->graph.find(screenPickNode_) : nullptr;
        if (node && !keep) logInfo("Editor: picked on the screen: node {} of the rune \"{}\" ({})", node->id, screenPickRune_, node->type);
        if (node && !byScript) beginGrab(in.mouseX(), in.mouseY());
    }
    Rune* pickedRune = project_.findRune(screenPickRune_);
    LogicNode* picked = pickedRune ? pickedRune->graph.find(screenPickNode_) : nullptr;
    if (!picked) screenPickNode_ = 0, screenDragging_ = false, screenAlso_.clear();
    if (screenScriptDrag_) { // (a test script: a whole drag by this share of the picture, with snapping)
        if (picked) {
            beginGrab(0, 0);
            dragBy(screenScriptDrag_->first * pw, screenScriptDrag_->second * ph, true);
            logInfo("Editor: dragged on the screen, guides at x {} and y {}", screenGuideX_, screenGuideY_);
            if (screenDragMoved_) projectChanged();
            screenDragging_ = false;
        }
        screenScriptDrag_.reset();
    }
    if (screenDragging_ && picked) {
        if (in.isMouseDown()) { // to where the mouse is: the place at the start plus the way of the mouse
            dragBy(in.mouseX() - screenDragMouseX_, in.mouseY() - screenDragMouseY_, !in.isKeyHeld(VK_CONTROL));
        } else {
            screenDragging_ = false;
            screenGuideX_ = screenGuideY_ = -1;
            if (screenDragMoved_) projectChanged(); // one step of the history for the whole drag
        }
    }
    // The arrow keys move the picked thing by one unit (Shift: ten), Del removes it
    if (picked && !screenDragging_ && inside && !ui_->typing()) {
        const double step = in.isKeyHeld(VK_SHIFT) ? 10 : 1;
        const double dx = (in.wasKeyPressed(VK_RIGHT) ? step : 0) - (in.wasKeyPressed(VK_LEFT) ? step : 0);
        const double dy = (in.wasKeyPressed(VK_DOWN) ? step : 0) - (in.wasKeyPressed(VK_UP) ? step : 0);
        if ((dx != 0 || dy != 0) && screenMove(dx, dy)) projectChanged();
        if (in.wasKeyPressed(VK_DELETE) && screenDelete()) return; // (the graph has changed: the next picture shows it)
    }
    // Frames: the picked thing (all that its node drew), and what a click would pick
    float l = 1e9f, t = 1e9f, r = -1e9f, b = -1e9f;
    for (const ScreenGraph::Thing& thing : things) {
        const Picked from = sourceOf(thing);
        const bool isMain = picked && from.node == screenPickNode_ && from.rune == screenPickRune_;
        const bool isOther = !isMain && picked && isPicked(from);
        const bool isUnder = !screenDragging_ && under.node != 0 && from.node == under.node && from.rune == under.rune;
        if (isMain && thing.w * thing.h <= 0.85f * pw * ph)
            l = std::min(l, thing.x), t = std::min(t, thing.y), r = std::max(r, thing.x + thing.w), b = std::max(b, thing.y + thing.h);
        else if (isOther)
            overlay_->outline(px + thing.x - S, py + thing.y - S, thing.w + 2 * S, thing.h + 2 * S, std::max(1.0f, std::round(S)), th().accent);
        else if (isUnder && !isMain)
            overlay_->outline(px + thing.x, py + thing.y, thing.w, thing.h, std::max(1.0f, std::round(S)), th().textDim);
    }
    if (r > l) overlay_->outline(px + l - 2 * S, py + t - 2 * S, r - l + 4 * S, b - t + 4 * S, std::max(2.0f, 2 * S), th().accent);
    // The guides of a snap while dragging: a thin line through the picture where an edge or a middle sits
    const float line = std::max(1.0f, std::round(S));
    if (screenDragging_ && screenGuideX_ >= 0) overlay_->rect(px + screenGuideX_ - line / 2, py, line, ph, th().accent);
    if (screenDragging_ && screenGuideY_ >= 0) overlay_->rect(px, py + screenGuideY_ - line / 2, pw, line, th().accent);

    // --- The panel of the picked thing: its node, x, y and anchor as numbers
    float y = top;
    panelGround(sideX, top, sideW, bottom - top);
    overlay_->outline(sideX, top, sideW, bottom - top, std::max(1.0f, std::round(S)), th().border);
    const float ix = sideX + 12 * S, iw = sideW - 24 * S;
    y += 12 * S;
    if (!picked) {
        wrappedText(*overlay_, ix, y, iw,
                    tr("Click a thing in the picture: the node that drew it is picked, Shift + click picks more. Drag "
                       "them or use the arrow keys to move them - while dragging, edges and middles snap to those of the "
                       "other things (Ctrl: not) -, Del removes them; text, size and color are changed here. \"Add\" "
                       "puts a new thing in the middle, or inside the card or list that is picked. Places count in units of the interface from an anchor - try the "
                       "other windows and sizes above: it must fit them all."),
                    th().textDim, S * 0.9f);
        return;
    }
    const NodeDef* def = findNodeDef(picked->type);
    overlay_->text(ix, y, fitText(def ? tr(def->name) + (picked->param.empty() ? "" : ": " + picked->param) : picked->type, iw, S),
                   th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    overlay_->text(ix, y, fitText(trf("Rune {}  ·  node {}", screenPickRune_, picked->id), iw, S * 0.9f), th().textDim, S * 0.9f);
    y += 24 * S;
    if (!screenAlso_.empty()) { // (the values below are those of the first; moving and Del take them all)
        overlay_->text(ix, y, fitText(trn("and {} more picked", "and {} more picked##things",
                                          (long long)screenAlso_.size()), iw, S * 0.9f), th().accent, S * 0.9f);
        y += 22 * S;
    }
    const std::vector<PinDef> pins = pickedRune->graph.inputs(*picked);
    picked->values.resize(pins.size());
    const int nx = pinOf(pins, "x"), ny = pinOf(pins, "y"), na = pinOf(pins, "anchor");
    const bool strip = picked->type == "screen.strip"; // (lies along a side of the area: it has no x and y)
    const bool computed = nx < 0 || ny < 0 || pickedRune->graph.inputLink(picked->id, (uint8_t)nx) ||
                          pickedRune->graph.inputLink(picked->id, (uint8_t)ny);
    if (computed && !strip) {
        y += wrappedText(*overlay_, ix, y, iw, tr("Its place is computed in the graph (a connected pin) - change it there."),
                         th().textDim, S * 0.9f) + gap;
    } else if (!strip) {
        for (const int pinIndex : {nx, ny}) {
            float number = (float)picked->values[(size_t)pinIndex].number;
            if (numberField(pinIndex == nx ? "x" : "y", number, ix, y, iw, rowH)) {
                picked->values[(size_t)pinIndex].number = number;
                projectChanged();
            }
            y += rowH + gap;
        }
        if (na >= 0 && !pickedRune->graph.inputLink(picked->id, (uint8_t)na)) {
            // The anchor as on the number pad; a thing with one box keeps its place in the picture when it changes
            static constexpr const char* kAnchors[] = {trKey("bottom left"), trKey("bottom center"), trKey("bottom right"),
                                                       trKey("left##anchor"), trKey("center##anchor"), trKey("right##anchor"),
                                                       trKey("top left"),    trKey("top center"),    trKey("top right")};
            const int anchor = std::clamp((int)std::lround(picked->values[(size_t)na].number), 1, 9);
            if (const int step = ui_->choice(tr("Anchor"), tr(kAnchors[anchor - 1]), ix, y, iw, rowH, anchor - 1, 9); step != 0) {
                const int to = std::clamp(anchor + step, 1, 9);
                picked->values[(size_t)na].number = to;
                if (r > l && picked->type.starts_with("screen.")) {
                    const LayoutArea area = areaOf(screenPickRune_, screenPickNode_);
                    const float bw = r - l, bh = b - t, x0 = l - area.left, y0 = t - area.top;
                    const int column = (to - 1) % 3, row = (to - 1) / 3;
                    picked->values[(size_t)nx].number = std::round((column == 0 ? x0 : column == 1 ? x0 - (area.width - bw) * 0.5f : area.width - bw - x0) / area.scale);
                    picked->values[(size_t)ny].number = std::round((row == 2 ? y0 : row == 1 ? y0 - (area.height - bh) * 0.5f : area.height - bh - y0) / area.scale);
                }
                projectChanged();
            }
            y += rowH + gap;
        }
    }
    // Its other fixed values: text, width, height, size, color ... (what is connected is computed in the graph)
    const int shown[] = {nx, ny, na};
    drawNodeValues(pickedRune->graph, *picked, ix, y, iw, computed ? std::span<const int>() : std::span<const int>(shown));
    picked = pickedRune->graph.find(screenPickNode_);
    if (!picked) return;
    y += gap;
    if (ui_->button(tr("Show in the rune"), ix, y, iw, rowH)) openRuneAt(screenPickRune_, screenPickNode_);
    y += rowH + gap;
    if (ui_->button(tr("Delete (Del)"), ix, y, iw, rowH) && !screenDelete())
        say(tr("This node decides where the flow goes - delete it in the rune."));
    y += rowH + 2 * gap;
    if (y < bottom - 60 * S)
        wrappedText(*overlay_, ix, y, iw,
                    tr("x and y count from the anchor into the picture: with an anchor at the right or at the bottom they "
                       "grow to the left or upwards. Inside a building block of a package the node that runs it is picked."),
                    th().textDim, S * 0.9f);
}

// Script steps for the page "Screen": screen-page [off], screen-window N, screen-size N, screen-menu PAGE|off,
// screen-pick X Y (shares of the picture, 0..1), screen-pick-add X Y (as with Shift: one more picked thing),
// screen-drag DX DY (a drag of the picked things by shares of the picture, with snapping), screen-move DX DY (units of the interface), screen-add
// text|box|button|bar|circle|image (a new thing, picked), screen-value PIN VALUE (a fixed value of the picked node,
// the pin by its key), screen-delete; and game-key
// esc|enter|up|down|left|right: a key for the game played inside the editor
bool Editor::runScreenScript(const std::vector<std::string>& w) {
    auto number = [&](size_t i) {
        double value = 0;
        if (i < w.size()) parseNumberText(w[i], value);
        return value;
    };
    if (w[0] == "screen-page") {
        screenPageOpen_ = w.size() < 2 || w[1] != "off";
        if (screenPageOpen_) openTab(Workspace::Scene);
    } else if (w[0] == "screen-window") {
        screenShape_ = (int)number(1);
    } else if (w[0] == "screen-size") {
        screenSize_ = (int)number(1);
    } else if (w[0] == "screen-choice") {
        showScreenPage(w.size() > 1 && w[1] == "off" ? -1 : -2);
    } else if (w[0] == "screen-menu") {
        showScreenPage(w.size() > 1 && w[1] != "off" ? std::clamp((int)number(1), 0, 9) : -1);
    } else if (w[0] == "screen-title") {
        showScreenPage(w.size() > 1 && w[1] != "off" ? 10 + std::clamp((int)number(1), 0, 9) : -1);
    } else if (w[0] == "screen-pick" || w[0] == "screen-pick-add") {
        screenScriptPick_ = {(float)number(1), (float)number(2)};
        screenScriptAdd_ = w[0] == "screen-pick-add";
    } else if (w[0] == "screen-drag") {
        screenScriptDrag_ = {(float)number(1), (float)number(2)};
    } else if (w[0] == "screen-move") {
        if (screenMove(number(1), number(2))) projectChanged();
        else logInfo("Editor: nothing picked on the screen that can be moved");
    } else if (w[0] == "screen-add" && w.size() > 1) {
        for (const NewThing& thing : kNewThings)
            if (w[1] == thing.word) screenAdd(thing.type, thing.text, thing.values);
    } else if (w[0] == "screen-delete") {
        if (!screenDelete()) logInfo("Editor: nothing picked on the screen that can be deleted");
    } else if (w[0] == "screen-value" && w.size() > 2) {
        Rune* rune = project_.findRune(screenPickRune_);
        LogicNode* node = rune ? rune->graph.find(screenPickNode_) : nullptr;
        std::string error;
        if (node && rune->graph.parseLine({"value", std::to_string(node->id), w[1], w[2]}, error)) projectChanged();
        else logInfo("Editor: screen-value: {}", node ? error : "nothing picked");
    } else if (w[0] == "game-server" && w.size() > 1) { // a line for the server of the game played inside the editor
        std::string line = w[1];
        for (size_t i = 2; i < w.size(); ++i) line += " " + w[i];
        if (game_) game_->serverLine(line);
        else logInfo("Editor: game-server: no game is played inside the editor");
    } else if (w[0] == "game-server" && w.size() > 1) { // a line for the server of the game played inside the editor
        std::string line = w[1];
        for (size_t i = 2; i < w.size(); ++i) line += " " + w[i];
        if (game_) game_->serverLine(line);
        else logInfo("Editor: game-server: no game is played inside the editor");
    } else if (w[0] == "game-key" && w.size() > 1) { // a key for the game played inside the editor (its menu: esc)
        static constexpr std::pair<const char*, int> kKeys[] = {{"esc", VK_ESCAPE}, {"enter", VK_RETURN}, {"up", VK_UP},
                                                                {"down", VK_DOWN},  {"left", VK_LEFT},    {"right", VK_RIGHT}};
        for (const auto& [name, key] : kKeys)
            if (w[1] == name) {
                window_->input().onKey(key, true);
                window_->input().onKey(key, false);
            }
        if (const InputCode button = w[1] == "pad-start" ? input::kPadStart : inputCodeFromKey(w[1]); input::isPad(button))
            window_->input().onPadButton(button, true), window_->input().onPadButton(button, false);
    } else {
        return false;
    }
    return true;
}
