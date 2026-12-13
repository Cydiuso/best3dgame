// The editor: a map in 2D (Scene::flat) in a view of its pictures - camera, picking, placing, dragging, drawing
#include "editor/Editor.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <iterator>

#include "core/Text.h"
#include "editor/ui/EditorLayout.h"
#include "net/Content.h"
#include "renderer/image/ImageFile.h" // isImageFileName

namespace {
constexpr float kMinPixels = 1, kMaxPixels = 12; // pixels of the screen per pixel of a picture
constexpr float kFlatSnap = 0.25f;               // m: other objects than blocks move in these steps (2 pixels)
} // namespace

FlatView Editor::flatView() const {
    return FlatView(*overlay_, screenSprites_, flatCamera_, viewLeft(), viewTop(), viewRight() - viewLeft(),
                    viewBottom() - viewTop());
}

bool Editor::flatPoint(Vec3& out) const {
    if (!scene_ || viewRight() <= viewLeft() || viewBottom() <= viewTop()) return false;
    const Input& in = window_->input();
    const FlatView view = flatView();
    out = {view.planeX(in.mouseX()), view.planeY(in.mouseY()), 0};
    return true;
}

bool Editor::flatBox(const SceneEntity& e, float box[4]) const {
    const AssetDef* def = findAsset(e.asset);
    if (!def || def->kind == AssetKind::Group || def->kind == AssetKind::RoadPoint) return false;
    const Terrain& terrain = world_->terrain();
    const WorldPlacement p = scene_->placement(e, terrain);
    auto around = [&](float halfWidth, float height) {
        box[0] = p.position.x - halfWidth, box[1] = p.position.y;
        box[2] = p.position.x + halfWidth, box[3] = p.position.y + height;
    };
    // An object with a picture of its own: the size of that picture (its bottom middle at the foot point)
    if (const ScreenSprites::Sprite* s = e.picture.empty() ? nullptr : screenSprites_.find(e.picture);
        s && def->kind != AssetKind::Block && def->kind != AssetKind::Volume && def->kind != AssetKind::Loose) {
        const float frame = (float)(s->width / std::max(1, s->frames)) / FlatView::kPixelsPerMeter;
        around(std::max(frame * 0.5f, 0.25f), std::max((float)s->height / FlatView::kPixelsPerMeter, 0.25f));
        return true;
    }
    switch (def->kind) {
    case AssetKind::Block: {
        const BoxCollider b = sceneBlock(p);
        box[0] = b.minX, box[1] = b.bottom, box[2] = b.maxX, box[3] = b.top;
        return true;
    }
    case AssetKind::Volume:
        for (const SceneVolume& v : scene_->volumes(terrain))
            if (v.entity == e.id) {
                box[0] = v.center.x - v.half.x, box[1] = v.center.y - v.half.y;
                box[2] = v.center.x + v.half.x, box[3] = v.center.y + v.half.y;
                return true;
            }
        return false;
    case AssetKind::Nexus: around(1.0f, 4.0f); return true;
    case AssetKind::Enemy:
    case AssetKind::Pickup: around(1.0f, 2.0f); return true;
    case AssetKind::Loose: around(0.4f, 0.8f); return true;
    case AssetKind::Spawn: around(0.6f, 2.0f); return true;
    default: around(0.5f, 1.0f); return true; // (no picture in 2D: a small frame stands for it)
    }
}

uint32_t Editor::flatPick(bool volumesOnly) const {
    Vec3 at;
    if (!flatPoint(at)) return 0;
    // The smallest box under the mouse wins: a crate before the block it stands on, an enemy before the volume around it
    uint32_t best = 0;
    float bestArea = 1e9f;
    for (const SceneEntity& e : shownScene().entities) {
        float box[4];
        if (!flatBox(e, box)) continue;
        if (volumesOnly && findAsset(e.asset)->kind != AssetKind::Volume) continue;
        if (at.x < box[0] || at.x > box[2] || at.y < box[1] || at.y > box[3]) continue;
        const float area = (box[2] - box[0]) * (box[3] - box[1]);
        if (area < bestArea) best = e.id, bestArea = area;
    }
    return best;
}

void Editor::updateFlatCamera() {
    Input& in = window_->input();
    const float mx = in.mouseX(), my = in.mouseY();
    const float scale = FlatView::kPixelsPerMeter * flatCamera_.pixels;
    // Right button held: the view follows the mouse (grab and pull the level)
    if (in.isRightMouseDown() && !flatPanning_ && overViewport()) {
        flatPanning_ = true;
        ui_->focus(-1);
    } else if (!in.isRightMouseDown()) {
        flatPanning_ = false;
    }
    if (flatPanning_) {
        flatCamera_.x -= (mx - flatMouseX_) / scale;
        flatCamera_.y += (my - flatMouseY_) / scale;
    }
    // Wheel: larger or smaller pixels, the point under the mouse stays where it is
    if (in.wheel() != 0 && overViewport()) {
        const float cx = (viewLeft() + viewRight()) * 0.5f, cy = (viewTop() + viewBottom()) * 0.5f;
        const float wx = flatCamera_.x + (mx - cx) / scale, wy = flatCamera_.y - (my - cy) / scale;
        flatCamera_.pixels = std::clamp(flatCamera_.pixels + (in.wheel() > 0 ? 1.0f : -1.0f), kMinPixels, kMaxPixels);
        const float now = FlatView::kPixelsPerMeter * flatCamera_.pixels;
        flatCamera_.x = wx - (mx - cx) / now;
        flatCamera_.y = wy + (my - cy) / now;
    }
    flatMouseX_ = mx;
    flatMouseY_ = my;
}

void Editor::updateFlatClicks() {
    Input& in = window_->input();
    const bool over = overViewport();
    gizmoHot_ = Handle::None; // (there is no gizmo: the objects are dragged themselves)
    const Terrain& terrain = world_->terrain();
    if (flatDragging_) {
        if (in.wasKeyPressed(VK_ESCAPE)) { // cancel: back to where they were
            restoreGrabs();
            flatDragging_ = false;
            markChanged(false);
            return;
        }
        if (!in.isMouseDown()) {
            flatDragging_ = false;
            if (flatMoved_) markChanged(false);
            return;
        }
        Vec3 at;
        if (!flatPoint(at)) return;
        // Blocks by whole cells (they stay in the grid), everything else in small steps
        bool blocks = false;
        for (const Grab& g : grabs_)
            if (const SceneEntity* e = scene_->find(g.id))
                blocks |= findAsset(e->asset) && findAsset(e->asset)->kind == AssetKind::Block;
        const float step = blocks ? kBlockSize : kFlatSnap;
        const float dx = std::round((at.x - flatGrabAt_.x) / step) * step, dy = std::round((at.y - flatGrabAt_.y) / step) * step;
        flatMoved_ |= dx != 0 || dy != 0;
        for (const Grab& g : grabs_)
            if (SceneEntity* e = scene_->find(g.id)) {
                scene_->setWorldXZ(*e, g.world.x + dx, g.world.z, terrain);
                e->position.y = g.height + dy;
            }
        changed_ = true;
        return;
    }
    if (!over || !in.wasMouseClicked()) return;
    ui_->focus(-1);
    Vec3 ground;
    if (!placing_.empty()) { // placing: where the mouse is (a block in the cell there)
        if (flatPoint(ground)) placeAsset(placing_, ground, placingTemplate_);
        if (!in.isKeyHeld(VK_SHIFT)) placing_.clear();
        return;
    }
    const uint32_t hit = pickEntity();
    if (in.isKeyHeld(VK_SHIFT) || in.isKeyHeld(VK_CONTROL)) {
        toggleSelected(hit);
        return;
    }
    if (!selectionCovers(hit)) select(hit);
    if (hit == 0 || !flatPoint(flatGrabAt_)) return;
    // Held: the selection follows the mouse (all selected objects, those below another one go along with it)
    grabs_.clear();
    for (uint32_t id : selectionRoots()) {
        const SceneEntity* o = scene_->find(id);
        Grab grab{id, scene_->placement(*o, terrain).position, o->position.y, o->yaw, o->scale, o->size};
        std::copy(std::begin(o->corners), std::end(o->corners), grab.corners);
        grabs_.push_back(grab);
    }
    flatDragging_ = true;
    flatMoved_ = false;
}

std::vector<std::string> Editor::projectImages() const {
    std::vector<std::string> names;
    const std::filesystem::path dir = projectDirFor(project_.name) / "images";
    std::error_code ec;
    if (std::filesystem::is_directory(dir, ec))
        for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
            const std::u8string u8 = entry.path().filename().u8string();
            std::string name(u8.begin(), u8.end());
            if (entry.is_regular_file(ec) && isImageFileName(name)) names.push_back(std::move(name));
        }
    std::ranges::sort(names);
    return names;
}

bool Editor::flatObjectRows(SceneEntity& e, const AssetDef* def, float x, float& y, float w) {
    if (!def) return false;
    const float S = s(), rowH = kRowH * S, gap = 6 * S;
    bool changed = false;
    // Its picture: what it is drawn as instead of the built-in look (an enemy has the one of its template, a start and
    // a volume are not seen in the game)
    const AssetKind kind = def->kind;
    if (kind != AssetKind::Enemy && kind != AssetKind::Spawn && kind != AssetKind::Volume && kind != AssetKind::Group &&
        kind != AssetKind::RoadPoint) {
        const std::vector<std::string> images = projectImages();
        changed |= pickName(tr("Picture in 2D"), e.picture, images, tr("(built-in look)").c_str(), x, y, w,
                            "flat picture", "images " + project_.name);
        if (images.empty())
            y += wrappedText(*overlay_, x, y, w,
                             tr("Pictures are the images in the folder \"images\" of the project (PNG, or a pixel picture "
                                ".pix as text)."),
                             th().textDim, S * 0.9f) + gap;
    }
    // Which way it looks: to the right (yaw 90 degrees, as a start of a jump and run) or mirrored to the left
    if (kind != AssetKind::Block && kind != AssetKind::Volume && kind != AssetKind::Group && kind != AssetKind::RoadPoint) {
        const bool left = std::sin(e.yaw * kPi / 180.0f) < 0;
        if (ui_->checkbox(tr("Faces left"), left, x, y, w, rowH, left ? tr("mirrored") : tr("to the right"))) {
            e.yaw = left ? 90.0f : 270.0f;
            changed = true;
        }
        y += rowH + gap;
    }
    return changed;
}

void Editor::ensureFlatSprites() {
    // The images of the project (an enemy may name one as its picture in 2D) and the built-in looks: looked at again
    // once a second, built anew if a file changed (or the screen page or a game used the atlas meanwhile)
    if (flatSpritesFresh_ && time_ < flatSpritesCheckAt_) return;
    flatSpritesCheckAt_ = time_ + 1.0;
    ContentPack pack;
    std::string key;
    const std::filesystem::path dir = projectDirFor(project_.name) / "images";
    std::error_code ec;
    if (std::filesystem::is_directory(dir, ec))
        for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
            const std::u8string u8 = entry.path().filename().u8string();
            const std::string name(u8.begin(), u8.end());
            if (!entry.is_regular_file(ec) || !isImageFileName(name)) continue;
            std::ifstream in(entry.path(), std::ios::binary);
            std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            key += std::format("{}:{}:{};", name, bytes.size(), entry.last_write_time(ec).time_since_epoch().count());
            pack.files.push_back({name, std::move(bytes)});
        }
    if (flatSpritesFresh_ && key == flatImagesKey_) return;
    screenSprites_.build(pack, true);
    renderer_.uploadScreenSprites(screenSprites_.pixels(), screenSprites_.height());
    flatImagesKey_ = key;
    flatSpritesFresh_ = true;
    screenImagesKey_.clear(); // (the screen page builds its own when it opens)
}

void Editor::drawFlatScene() {
    if (!scene_ || !world_) return;
    ensureFlatSprites();
    const FlatView view = flatView();
    const Scene& shown = shownScene();
    const Terrain& terrain = world_->terrain();
    const float x0 = viewLeft(), y0 = viewTop(), x1 = viewRight(), y1 = viewBottom();
    const float t = (float)time_;
    view.sky(scene_->hours, shown.backdrop);
    // The grid of the blocks: a faint line every 2 m, the bottom of the abyss (y = 0) a little clearer
    if (flatCamera_.pixels >= 2.0f) {
        const float first = std::floor(view.planeX(x0) / kBlockSize) * kBlockSize;
        for (float x = first; view.screenX(x) < x1; x += kBlockSize)
            if (view.screenX(x) >= x0) overlay_->rect(view.screenX(x), y0, 1, y1 - y0, 0xFFFFFF14);
        const float low = std::floor(view.planeY(y1) / kBlockSize) * kBlockSize;
        for (float y = low; view.screenY(y) > y0; y += kBlockSize)
            if (view.screenY(y) <= y1) overlay_->rect(x0, view.screenY(y), x1 - x0, 1, std::abs(y) < 0.01f ? 0xFFFFFF40 : 0xFFFFFF14);
    }
    view.level(shown, terrain);
    const std::vector<MonsterDef> enemies = sceneEnemyDefs();
    auto enemyDef = [&](const std::string& templateName) -> const MonsterDef& {
        int index = 0; // (the defs are the templates of the base type "enemy" in their order)
        for (const AssetTemplate& tp : project_.templates)
            if (tp.base == "enemy") {
                if (tp.name == templateName && (size_t)index < enemies.size()) return enemies[(size_t)index];
                ++index;
            }
        return enemies.front();
    };
    for (const SceneEntity& e : shown.entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def) continue;
        const WorldPlacement p = shown.placement(e, terrain);
        const float facing = std::sin(p.yaw) >= 0 ? 1.0f : -1.0f;
        float box[4];
        switch (def->kind) {
        case AssetKind::Pickup: view.pickup(p.position, def->sub, t, e.picture); break;
        case AssetKind::Enemy: view.enemy(p.position, enemyDef(e.templateName), facing, false, t); break;
        case AssetKind::Loose:
            if ((LooseKind)def->sub == LooseKind::Crate || view.has(e.picture)) view.crate(p.position, 0.0f, e.picture);
            else if (flatBox(e, box)) view.outline(box[0], box[1], box[2], box[3], 0xC0C0C080, 1);
            break;
        case AssetKind::Spawn: // (only the editor shows it: a pale figure looking where the start looks)
            view.figure(p.position, 0, facing, FlatView::Pose::Stand, 0xFFFFFF90);
            break;
        case AssetKind::Volume:
            if (flatBox(e, box)) view.outline(box[0], box[1], box[2], box[3], 0xA050D0FF, 2);
            break;
        case AssetKind::Block:
        case AssetKind::Nexus:
        case AssetKind::Group:
        case AssetKind::RoadPoint: break;
        default: // (no picture in 2D: a dim frame where it is; one with a picture the level drew)
            if (!view.has(e.picture) && flatBox(e, box)) view.outline(box[0], box[1], box[2], box[3], 0xC0C0C080, 1);
            break;
        }
    }
    // Under the mouse and selected: frames; while placing a block the cell it goes into
    const uint32_t hot = overViewport() && placing_.empty() && !flatDragging_ ? flatPick(false) : 0;
    for (const SceneEntity& e : shown.entities) {
        const bool chosen = selectionCovers(e.id);
        float box[4];
        if ((chosen || e.id == hot) && flatBox(e, box))
            view.outline(box[0], box[1], box[2], box[3], chosen ? 0xF0A0FFFF : 0xFFFFFF90, chosen ? 2.0f : 1.0f);
    }
    Vec3 at;
    if (!placing_.empty() && overViewport() && flatPoint(at))
        if (const AssetDef* def = findAsset(placing_); def && def->kind == AssetKind::Block) {
            const float cx = std::floor(at.x / kBlockSize) * kBlockSize, cy = std::floor(at.y / kBlockSize) * kBlockSize;
            view.outline(cx, cy, cx + kBlockSize, cy + kBlockSize, 0xFFFFFFC0, 2);
        }
}
