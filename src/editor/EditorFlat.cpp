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
#include "platform/Keys.h"
#include "renderer/image/ImageFile.h" // isImageFileName

namespace {
constexpr float kMaxPixels = 12; // pixels of the screen per pixel of a picture (at least Editor::kMinFlatPixels)
constexpr float kFlatSnap = 0.25f;               // m: other objects than blocks move in these steps (2 pixels)
} // namespace

FlatView Editor::flatView() const {
    FlatView view(*overlay_, screenSprites_, flatCamera_, viewLeft(), viewTop(), viewRight() - viewLeft(),
                  viewBottom() - viewTop());
    if (scene_) view.setAir(shownScene().air); // (its haze and light)
    return view;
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
    if (def->kind == AssetKind::Marker) {
        around(e.size.x * p.scale * 0.5f, e.size.y * p.scale);
        return true;
    }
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
    case AssetKind::Crystal: around(1.0f, 4.0f); return true;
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
        flatCamera_.pixels = std::clamp(std::floor(flatCamera_.pixels) + (in.wheel() > 0 ? 1.0f : -1.0f), kMinFlatPixels, kMaxPixels);
        const float now = FlatView::kPixelsPerMeter * flatCamera_.pixels;
        flatCamera_.x = wx - (mx - cx) / now;
        flatCamera_.y = wy + (my - cy) / now;
    }
    flatMouseX_ = mx;
    flatMouseY_ = my;
}

int Editor::selectInFlatFrame(float x0, float y0, float x1, float y1, bool add) {
    if (!add) select(0);
    int count = 0;
    for (const SceneEntity& e : scene_->entities) {
        float box[4];
        if (hiddenIds_.contains(e.id) || lockedIds_.contains(e.id) || !flatBox(e, box)) continue;
        if (box[2] < x0 || box[0] > x1 || box[3] < y0 || box[1] > y1 || isSelected(e.id)) continue;
        if (!selected_) selected_ = e.id;
        else alsoSelected_.push_back(e.id);
        ++count;
    }
    return count;
}

// (only a volume and a marker: they are drawn as their box; a shape has no picture of its size in 2D)
static bool flatSized(const SceneEntity* e) {
    const AssetDef* def = e ? findAsset(e->asset) : nullptr;
    return def && (def->kind == AssetKind::Volume || def->kind == AssetKind::Marker);
}

// Whether a box is large enough on the screen for handles at its left and right (across) or top and bottom: on a small
// one they would cover what one wants to drag (its size: nearer, or in the inspector)
static bool flatRoomForHandles(const FlatView& view, const float box[4], bool across, float uiScale) {
    const float size = across ? view.screenX(box[2]) - view.screenX(box[0]) : view.screenY(box[1]) - view.screenY(box[3]);
    return size >= 28 * uiScale;
}

int Editor::flatSideUnder() const {
    const SceneEntity* e = alsoSelected_.empty() ? scene_->find(selected_) : nullptr;
    float box[4];
    if (!flatSized(e) || !flatBox(*e, box)) return -1;
    const FlatView view = flatView();
    const Input& in = window_->input();
    const float reach = 7 * s(); // screen pixels around the middle of a side
    const float midX = (view.screenX(box[0]) + view.screenX(box[2])) * 0.5f;
    const float midY = (view.screenY(box[1]) + view.screenY(box[3])) * 0.5f;
    const float spots[4][2] = {{view.screenX(box[0]), midY}, {view.screenX(box[2]), midY},
                               {midX, view.screenY(box[3])}, {midX, view.screenY(box[1])}};
    for (int side = 0; side < 4; ++side)
        if (flatRoomForHandles(view, box, side < 2, s()) && std::abs(in.mouseX() - spots[side][0]) <= reach &&
            std::abs(in.mouseY() - spots[side][1]) <= reach)
            return side;
    return -1;
}

void Editor::flatSideHandles(const FlatView& view) const {
    const SceneEntity* e = alsoSelected_.empty() ? scene_->find(selected_) : nullptr;
    float box[4];
    if (!flatSized(e) || !flatBox(*e, box)) return;
    const float half = std::round(4 * s());
    const int hot = flatSide_ >= 0 ? flatSide_ : overViewport() ? flatSideUnder() : -1;
    const float midX = (view.screenX(box[0]) + view.screenX(box[2])) * 0.5f;
    const float midY = (view.screenY(box[1]) + view.screenY(box[3])) * 0.5f;
    const float spots[4][2] = {{view.screenX(box[0]), midY}, {view.screenX(box[2]), midY},
                               {midX, view.screenY(box[3])}, {midX, view.screenY(box[1])}};
    for (int side = 0; side < 4; ++side)
        if (flatRoomForHandles(view, box, side < 2, s()))
            overlay_->rect(spots[side][0] - half, spots[side][1] - half, 2 * half, 2 * half,
                           side == hot ? 0xFFFFFFFF : 0xF0A0FFFF);
}

void Editor::updateFlatClicks() {
    Input& in = window_->input();
    if (tool_ == Tool::Sculpt) { // the brush of the ground of pixels instead of selecting
        paintFlatGround();
        return;
    }
    const bool over = overViewport();
    gizmoHot_ = Handle::None; // (there is no gizmo: the objects are dragged themselves)
    const Terrain& terrain = world_->terrain();
    if (flatFraming_) { // a frame from an empty spot: on release, what it touches is selected (Shift: added)
        if (in.wasKeyPressed(VK_ESCAPE)) {
            flatFraming_ = false;
            return;
        }
        if (in.isMouseDown()) return;
        flatFraming_ = false;
        const bool add = in.isKeyHeld(VK_SHIFT) || in.isKeyHeld(VK_CONTROL);
        if (std::abs(in.mouseX() - flatFrameX_) < 3 && std::abs(in.mouseY() - flatFrameY_) < 3) { // only a click
            if (!add) select(0);
            return;
        }
        const FlatView view = flatView();
        const float x0 = view.planeX(std::min(flatFrameX_, in.mouseX())), x1 = view.planeX(std::max(flatFrameX_, in.mouseX()));
        const float y0 = view.planeY(std::max(flatFrameY_, in.mouseY())), y1 = view.planeY(std::min(flatFrameY_, in.mouseY()));
        if (const int count = selectInFlatFrame(x0, y0, x1, y1, add); count > 1) say(trf("{} objects selected", count));
        return;
    }
    if (flatSide_ >= 0) { // a side of a volume or shape: its size follows the mouse
        SceneEntity* e = grabs_.empty() ? nullptr : scene_->find(grabs_.front().id);
        Vec3 at;
        if (in.wasKeyPressed(VK_ESCAPE) || !e) {
            restoreGrabs();
            flatSide_ = -1;
            markChanged(false);
            return;
        }
        if (!in.isMouseDown()) {
            flatSide_ = -1;
            if (flatMoved_) markChanged(false);
            return;
        }
        if (!flatPoint(at)) return;
        const Grab& g = grabs_.front();
        const float scale = std::max(g.scale, 0.01f), least = 0.25f; // (0.01: the smallest size, as in the inspector)
        // The edges where the drag began (m): the box stands on its foot point, middle of its width at x
        const float left = g.world.x - g.size.x * scale * 0.5f, right = g.world.x + g.size.x * scale * 0.5f;
        const float bottom = g.height, top = g.height + g.size.y * scale;
        const float d = flatSide_ <= 1 ? std::round((at.x - flatGrabAt_.x) / kFlatSnap) * kFlatSnap
                                       : std::round((at.y - flatGrabAt_.y) / kFlatSnap) * kFlatSnap;
        float l = left, r = right, b = bottom, t = top;
        if (flatSide_ == 0) l = std::min(left + d, right - least);
        if (flatSide_ == 1) r = std::max(right + d, left + least);
        if (flatSide_ == 2) t = std::max(top + d, bottom + least);
        if (flatSide_ == 3) b = std::min(bottom + d, top - least);
        e->size.x = (r - l) / scale;
        e->size.y = (t - b) / scale;
        scene_->setWorldXZ(*e, (l + r) * 0.5f, g.world.z, terrain);
        e->position.y = b;
        flatMoved_ |= d != 0;
        changed_ = true;
        return;
    }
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
    // On a side of the selected volume or shape: its size
    if (const int side = flatSideUnder(); side >= 0 && flatPoint(flatGrabAt_)) {
        const SceneEntity* o = scene_->find(selected_);
        Grab grab{o->id, scene_->placement(*o, terrain).position, o->position.y, o->yaw, o->scale, o->size};
        std::copy(std::begin(o->corners), std::end(o->corners), grab.corners);
        grabs_ = {grab};
        flatSide_ = side;
        flatMoved_ = false;
        return;
    }
    const uint32_t hit = pickEntity();
    if (hit == 0) { // an empty spot: a frame to select by (a click alone selects nothing)
        flatFraming_ = true;
        flatFrameX_ = in.mouseX();
        flatFrameY_ = in.mouseY();
        return;
    }
    if (in.isKeyHeld(VK_SHIFT) || in.isKeyHeld(VK_CONTROL)) {
        toggleSelected(hit);
        return;
    }
    if (!selectionCovers(hit)) select(hit);
    if (!flatPoint(flatGrabAt_)) return;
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

const std::vector<std::string>& Editor::projectImages() {
    // (looked at again once a second: the inspector asks every frame it is drawn)
    if (time_ < projectImagesAt_ && projectImagesOf_ == project_.name) return projectImages_;
    projectImagesAt_ = time_ + 1.0;
    projectImagesOf_ = project_.name;
    projectImages_ = projectImageNames(project_); // (its folder "images", or what a built-in example brings)
    return projectImages_;
}

void Editor::paintFlatGround() {
    const Input& in = window_->input();
    PixelGround& g = scene_->ground;
    if (!in.isMouseDown()) {
        groundPainting_ = false;
        return;
    }
    Vec3 at;
    if (g.empty() || !flatPoint(at)) return;
    if (in.wasMouseClicked()) {
        if (!overViewport()) return;
        groundPainting_ = true;
        groundFrom_ = at;
        ui_->focus(-1);
    }
    if (!groundPainting_) return;
    // Along the way the mouse went since the frame before, in steps of half the radius: a fast stroke leaves no gaps
    const int   material = in.isKeyHeld(VK_SHIFT) ? 0 : std::clamp(groundMaterial_, 0, (int)g.materials.size());
    const float dx = at.x - groundFrom_.x, dy = at.y - groundFrom_.y;
    const int   steps = std::max(1, (int)std::ceil(std::hypot(dx, dy) / std::max(groundRadius_ * 0.5f, g.pixelSize())));
    for (int i = 1; i <= steps; ++i) {
        const float t = (float)i / (float)steps;
        g.paint(groundFrom_.x + dx * t, groundFrom_.y + dy * t, groundRadius_, material);
    }
    groundFrom_ = at;
    changed_ = true; // (undo: one step per stroke - the history waits until the button is up)
}

void Editor::addFlatGround() {
    PixelGround& g = scene_->ground;
    const std::vector<std::string>& images = projectImages();
    g.materials = {{images.empty() ? std::string() : images.front(), {}}};
    const float left = std::floor(flatCamera_.x - 32.0f);
    g.reframe(left, 0.0f, 64 * g.pixelsPerMeter(), 16 * g.pixelsPerMeter());
    for (int r = 12 * g.pixelsPerMeter(); r < g.height(); ++r) // its bottom 4 m solid, to paint on
        for (int c = 0; c < g.width(); ++c) g.setMaterial(c, r, 1);
    groundMaterial_ = 1;
    markChanged(false);
}

void Editor::flatGroundRows(float x, float& y, float w) {
    const float S = s(), rowH = kRowH * S, gap = 6 * S;
    PixelGround& g = scene_->ground;
    overlay_->text(x, y, tr("Ground of pixels"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    if (g.empty()) {
        y += wrappedText(*overlay_, x, y, w,
                         tr("Terrain of materials instead of blocks: figures walk up and down its slopes, blows and the "
                            "rules dig holes into it. The map has none yet."),
                         th().textDim, S * 0.9f) + gap;
        if (ui_->button(tr("Add ground"), x, y, w, rowH)) addFlatGround();
        y += rowH + gap;
        return;
    }
    // The brush: a material or air, and its size
    groundMaterial_ = std::clamp(groundMaterial_, 0, (int)g.materials.size());
    auto materialName = [&](int i) {
        if (i == 0) return tr("Air (erases)");
        const std::string& fill = g.materials[(size_t)i - 1].fill;
        return fill.empty() ? trf("Material {}", i) : trf("{}: {}", i, fill);
    };
    if (const int step = ui_->choice(tr("Brush"), materialName(groundMaterial_), x, y, w, rowH, groundMaterial_,
                                     (int)g.materials.size() + 1);
        step != 0)
        groundMaterial_ = std::clamp(groundMaterial_ + step, 0, (int)g.materials.size());
    y += rowH + gap;
    ui_->slider(tr("Radius"), groundRadius_, 0.25f, 4.0f, std::format("{:.2f} m", groundRadius_), x, y, w, 40 * S, 0.25f);
    y += 40 * S + gap;
    if (sceneIsPlan())
        y += wrappedText(*overlay_, x, y, w, tr("Only its shape goes into the match: the rules put it into the map of the project."), th().textDim, 0.9f * S) + 6 * S;
    y += wrappedText(*overlay_, x, y, w, tr("Paint with the left button, Shift erases. Right button: move the view."),
                     th().textDim, S * 0.9f) + gap;
    // Where it lies and how large it is (m; growing keeps what is painted, shrinking cuts it off)
    float left = g.left, bottom = g.bottom;
    float width = (float)g.width() * g.pixelSize(), height = (float)g.height() * g.pixelSize();
    bool  moved = false;
    moved |= ui_->slider(tr("Left edge"), left, -512.0f, 512.0f, std::format("{:.0f} m", left), x, y, w, 40 * S, 1.0f);
    y += 40 * S + gap;
    moved |= ui_->slider(tr("Bottom edge"), bottom, -64.0f, 64.0f, std::format("{:.0f} m", bottom), x, y, w, 40 * S, 1.0f);
    y += 40 * S + gap;
    const float maxW = (float)PixelGround::kMaxWidth * g.pixelSize(), maxH = (float)PixelGround::kMaxHeight * g.pixelSize();
    moved |= ui_->slider(tr("Width"), width, 4.0f, maxW, std::format("{:.0f} m", width), x, y, w, 40 * S, 1.0f);
    y += 40 * S + gap;
    moved |= ui_->slider(tr("Height"), height, 2.0f, maxH, std::format("{:.0f} m", height), x, y, w, 40 * S, 1.0f);
    y += 40 * S + gap;
    if (moved) {
        g.reframe(left, bottom, (int)std::lround(width * g.pixelsPerMeter()),
                  (int)std::lround(height * g.pixelsPerMeter()));
        changed_ = true;
    }
    // Its materials: the picture that fills each (repeated) and the one that grows where air is above it
    const std::vector<std::string>& images = projectImages();
    for (size_t i = 0; i < g.materials.size(); ++i) {
        PixelGround::Material& m = g.materials[i];
        overlay_->text(x, y, trf("Material {}", i + 1), th().text, S, true, FontStyle::Bold);
        y += 20 * S;
        bool changed = pickName(tr("Picture"), m.fill, images, tr("(a plain colour)").c_str(), x, y, w,
                                std::format("ground fill {}", i), "images " + project_.name);
        changed |= pickName(tr("Grows on top"), m.top, images, tr("(nothing)").c_str(), x, y, w,
                            std::format("ground top {}", i), "images " + project_.name);
        if (ui_->checkbox(tr("Cannot be dug"), m.hard, x, y, w, rowH, m.hard ? tr("hard") : tr("diggable"))) {
            m.hard = !m.hard;
            changed = true;
        }
        y += rowH + gap;
        if (!m.hard) { // (2: the first blow only cracks it - stone)
            if (const int step = ui_->choice(tr("Blows to dig"), std::to_string(m.hits), x, y, w, rowH, m.hits - 1,
                                             PixelGround::kMaxHits);
                step != 0) {
                m.hits = std::clamp(m.hits + step, 1, PixelGround::kMaxHits);
                changed = true;
            }
            y += rowH + gap;
        }
        if (changed) {
            g.materialsChanged();
            markChanged(false);
        }
    }
    if (images.empty())
        y += wrappedText(*overlay_, x, y, w,
                         tr("Pictures are the images in the folder \"images\" of the project (PNG, or a pixel picture "
                            ".pix as text; 8 pixels are 1 m, at most 1024 pixels a side)."),
                         th().textDim, S * 0.9f) + gap;
    if ((int)g.materials.size() < PixelGround::kMaxMaterials && ui_->button(tr("+ Material"), x, y, w, rowH)) {
        g.materials.push_back({images.empty() ? std::string() : images.front(), {}});
        groundMaterial_ = (int)g.materials.size();
        g.materialsChanged();
        markChanged(false);
    }
    y += rowH + gap;
    if (ui_->button(tr("Remove the ground"), x, y, w, rowH)) {
        g.materials.clear();
        g.resize(0, 0);
        markChanged(false);
    }
    y += rowH + gap;
}

bool Editor::flatObjectRows(SceneEntity& e, const AssetDef* def, float x, float& y, float w) {
    if (!def) return false;
    const float S = s(), rowH = kRowH * S, gap = 6 * S;
    bool changed = false;
    // Its picture: what it is drawn as instead of the built-in look (an enemy has the one of its template, a start and
    // a volume are not seen in the game)
    const AssetKind kind = def->kind;
    if (kind != AssetKind::Enemy && kind != AssetKind::Spawn && kind != AssetKind::Volume && kind != AssetKind::Group &&
        kind != AssetKind::RoadPoint && kind != AssetKind::Marker) {
        const std::vector<std::string>& images = projectImages();
        changed |= pickName(tr("Picture in 2D"), e.picture, images, tr("(built-in look)").c_str(), x, y, w,
                            "flat picture", "images " + project_.name);
        if (images.empty())
            y += wrappedText(*overlay_, x, y, w,
                             tr("Pictures are the images in the folder \"images\" of the project (PNG, or a pixel picture "
                                ".pix as text; 8 pixels are 1 m, at most 1024 pixels a side)."),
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
    // The light it gives (a lantern, a glowing crystal, a torch): its reach and colour - for what the map draws where
    // it stands (FlatView::level), not what moves or goes (pickups, enemies, crates of the physics)
    const bool moves = kind == AssetKind::Pickup || kind == AssetKind::Enemy || (kind == AssetKind::Loose && e.solid && !e.fixed);
    if (!moves && kind != AssetKind::Marker && kind != AssetKind::Volume && kind != AssetKind::Spawn && kind != AssetKind::Group &&
        kind != AssetKind::RoadPoint) {
        changed |= lightRows(e, x, y, w);
    }
    return changed;
}

bool Editor::lightRows(SceneEntity& e, float x, float& y, float w) {
    const float S = s(), rowH = kRowH * S, gap = 6 * S;
    bool changed = false;
    float reach = e.glow;
    if (ui_->slider(tr("Light##2d"), reach, 0.0f, kMaxGlow, reach > 0 ? std::format("{:g} m", reach) : tr("off"), x, y, w,
                    40 * S, 0.5f)) {
        e.glow = reach;
        changed = true;
    }
    y += 40 * S + gap;
    if (!flatScene()) {
        changed |= colorField(tr("Light color"), e.glowColor, x, y, w, rowH, 85);
        y += rowH + gap;
    } else if (reach > 0) {
        struct Shade {
            const char* name;
            uint32_t    rgb;
        };
        static const Shade kShades[] = {{trKey("Fire"), 0xFFA850},    {trKey("Lamp"), 0xFFD890},
                                        {trKey("Cold"), 0x90C8FF}, {trKey("Crystal"), 0x70F0E0},
                                        {trKey("Magic"), 0xC090FF}};
        constexpr int kCount = (int)std::size(kShades);
        int at = -1;
        for (int i = 0; i < kCount; ++i)
            if (kShades[i].rgb == (e.glowColor & 0xFFFFFF)) at = i;
        const std::string value = at >= 0 ? tr(kShades[at].name) : std::format("#{:06X}", e.glowColor & 0xFFFFFF);
        if (const int step = ui_->choice(tr("Light color"), value, x, y, w, rowH, std::max(at, 0), kCount)) {
            at = std::clamp(at + step, 0, kCount - 1);
            e.glowColor = kShades[at].rgb;
            changed = true;
        }
        y += rowH + gap;
    }
    return changed;
}

// The first image of a template of a placed type ("" = none)
std::string Editor::markerPicture(const std::string& templateName) const {
    const int at = project_.templateIndex(templateName);
    if (at < 0 || !project_.templates[(size_t)at].def()) return {};
    const AssetTemplate& t = project_.templates[(size_t)at];
    for (const PropertyDef& def : t.def()->properties)
        if (def.kind == PropertyKind::Image)
            if (std::string image = t.text(def.key); !image.empty()) return image;
    return {};
}

void Editor::ensureFlatSprites() {
    // The images of the project (an enemy may name one as its picture in 2D) and the built-in looks: looked at again
    // once a second, built anew if a file changed (or the screen page or a game used the atlas meanwhile)
    if (flatSpritesFresh_ && time_ < flatSpritesCheckAt_) return;
    flatSpritesCheckAt_ = time_ + 1.0;
    ContentPack pack;
    pack.templates = project_.matchTemplatesText(); // (figures and races in 2D have the colors of theirs)
    std::string key = std::format("{};{};", project_.name, std::hash<std::string>{}(pack.templates));
    std::error_code ec;
    const std::vector<std::string> names = projectImageNames(project_); // (its folder, or what a built-in example brings)
    for (const std::string& name : names) { // (size and time say whether a file changed: not read for the question)
        const std::filesystem::path file = projectFilePath(project_.name, "images", name);
        const uintmax_t bytes = std::filesystem::file_size(file, ec);
        key += std::format("{}:{}:{};", name, ec ? 0 : bytes, std::filesystem::last_write_time(file, ec).time_since_epoch().count());
    }
    if (flatSpritesFresh_ && key == flatImagesKey_) return;
    for (const std::string& name : names) pack.files.push_back({name, projectImage(project_, name)});
    screenSprites_.build(pack, true, {}, renderer_.imageLimit());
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
    // Lit as in the game at the hour of the scene (its lanterns and torches give light, solid things cast shadows); the
    // grid, frames and handles are not
    const float hours = sceneClock().sunHours();
    view.begin(hours);
    const Rune* camera = project_.findRune(shown.camera.empty() ? project_.cameraRune : shown.camera);
    const bool screen = !shown.ground.empty() && camera && camera->kind == RuneKind::Camera &&
                        camera->camera.view == CameraView::Screen;
    if (screen) view.screenBackdrop(shown);
    else view.sky(hours, shown.backdrops);
    // The grid of the blocks: a faint line every 2 m, the bottom of the abyss (y = 0) a little clearer
    const bool picture = pictureBusy(); // (the picture of the project shows only what players see)
    if (flatCamera_.pixels >= 2.0f && !picture) {
        const float first = std::floor(view.planeX(x0) / kBlockSize) * kBlockSize;
        for (float x = first; view.screenX(x) < x1; x += kBlockSize)
            if (view.screenX(x) >= x0) view.plain(view.screenX(x), y0, 1, y1 - y0, 0xFFFFFF14);
        const float low = std::floor(view.planeY(y1) / kBlockSize) * kBlockSize;
        for (float y = low; view.screenY(y) > y0; y += kBlockSize)
            if (view.screenY(y) <= y1) view.plain(x0, view.screenY(y), x1 - x0, 1, std::abs(y) < 0.01f ? 0xFFFFFF40 : 0xFFFFFF14);
    }
    view.level(shown, terrain, t);
    if (!shown.ground.empty()) view.ground(shown.ground, groundLook_.update(shown.ground, screenSprites_), screen);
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
        if (picture && def->kind != AssetKind::Pickup && def->kind != AssetKind::Enemy && !view.has(e.picture) &&
            !(def->kind == AssetKind::Loose && (LooseKind)def->sub == LooseKind::Crate)) continue;
        const WorldPlacement p = shown.placement(e, terrain);
        const float facing = std::sin(p.yaw) >= 0 ? 1.0f : -1.0f;
        float box[4];
        switch (def->kind) {
        case AssetKind::Pickup: view.pickup(p.position, def->sub, t, e.picture); break;
        case AssetKind::Enemy: { // (at rest: a motion of its own every picture - its first cell of rest)
            FlatMotion rest;
            view.enemy(p.position, enemyDef(e.templateName), facing, false, rest, t);
            break;
        }
        case AssetKind::Loose:
            if (!e.solid || e.fixed) break; // (one that stands still: the level drew it)
            if ((LooseKind)def->sub == LooseKind::Crate || view.has(e.picture)) view.crate(p.position, 0.0f, e.picture);
            else if (flatBox(e, box)) view.outline(box[0], box[1], box[2], box[3], 0xC0C0C080, 1);
            break;
        case AssetKind::Spawn: // (only the editor shows it: a pale figure looking where the start looks)
        { // (standing: its first cell)
            FlatMotion stand;
            view.figure(p.position, "look:figure", facing, stand, t, 0xFFFFFF90);
            break;
        }
        case AssetKind::Volume:
            if (flatBox(e, box)) view.outline(box[0], box[1], box[2], box[3], 0xA050D0FF, 2);
            break;
        case AssetKind::Marker: // (only the editor shows it: the picture of its template in its box)
            if (!flatBox(e, box)) break;
            if (const std::string image = markerPicture(e.templateName); !view.has(image)) view.outline(box[0], box[1], box[2], box[3], 0x50D0A0FF, 2);
            else if (!hiddenIds_.contains(e.id)) view.boxed(image, box[0], box[1], box[2], box[3], facing < 0);
            break;
        case AssetKind::Block:
        case AssetKind::Crystal:
        case AssetKind::Light: // (a torch: the level drew it)
        case AssetKind::Group:
        case AssetKind::RoadPoint: break;
        default: // (no picture in 2D: a dim frame where it is; one with a picture the level drew)
            if (!view.has(e.picture) && flatBox(e, box)) view.outline(box[0], box[1], box[2], box[3], 0xC0C0C080, 1);
            break;
        }
    }
    if (!screen) view.depthHaze(t); // (as in the game; the frames of the selection stay clear over it)
    view.finish();
    overlay_->markPicture();
    // Under the mouse and selected: frames; while placing a block the cell it goes into
    const uint32_t hot = overViewport() && placing_.empty() && !flatDragging_ ? flatPick(false) : 0;
    for (const SceneEntity& e : shown.entities) {
        const bool chosen = selectionCovers(e.id);
        float box[4];
        if ((chosen || e.id == hot) && flatBox(e, box))
            view.outline(box[0], box[1], box[2], box[3], chosen ? 0xF0A0FFFF : 0xFFFFFF90, chosen ? 2.0f : 1.0f);
    }
    flatSideHandles(view);
    if (flatFraming_) { // the frame being drawn
        const Input& in = window_->input();
        overlay_->outline(std::min(flatFrameX_, in.mouseX()), std::min(flatFrameY_, in.mouseY()),
                          std::abs(in.mouseX() - flatFrameX_), std::abs(in.mouseY() - flatFrameY_), 1, 0xF0A0FFFF);
    }
    Vec3 at;
    if (tool_ == Tool::Sculpt && overViewport() && flatPoint(at)) { // the brush of the ground: a ring of dots
        const Input& in = window_->input();
        const float cx = view.screenX(at.x), cy = view.screenY(at.y);
        const float r = groundRadius_ * FlatView::kPixelsPerMeter * flatCamera_.pixels;
        const uint32_t color = in.isKeyHeld(VK_SHIFT) || groundMaterial_ == 0 ? 0xFF9080D0 : 0xFFFFFFD0;
        const int dots = std::clamp((int)(r * 0.8f), 16, 96);
        for (int i = 0; i < dots; ++i) {
            const float a = (float)i * 2.0f * kPi / (float)dots;
            overlay_->rect(cx + r * std::cos(a) - 1, cy + r * std::sin(a) - 1, 2, 2, color);
        }
    }
    if (!placing_.empty() && overViewport() && flatPoint(at))
        if (const AssetDef* def = findAsset(placing_); def && def->kind == AssetKind::Block) {
            const float cx = std::floor(at.x / kBlockSize) * kBlockSize, cy = std::floor(at.y / kBlockSize) * kBlockSize;
            view.outline(cx, cy, cx + kBlockSize, cy + kBlockSize, 0xFFFFFFC0, 2);
        }
}
