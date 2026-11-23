#include "editor/Editor.h"

#include <algorithm>
#include <cmath>

#include "platform/Keys.h"

// Gizmo at the selected object: move, rotate, scale as in Unreal/Unity.
//
// It is drawn in screen space (overlay) instead of as a 3D mesh: so it always lies above trees and terrain and has the
// same size at every distance. The handles are hit on the screen (distance of the mouse to the projected axis); while
// dragging, the mouse ray is intersected with the axis or the plane of the ring, so the object stays exactly under the
// mouse.

namespace {
constexpr float kGizmoPixels = 90; // axis length on the screen (UI units)
constexpr float kGrabPixels = 8;   // the mouse must be this close to a handle (units)
constexpr uint32_t kColorX = 0xD9543FFF, kColorY = 0x8CC152FF, kColorZ = 0x4A90D9FF;
constexpr uint32_t kColorRing = 0xE8BE6AFF, kColorHot = 0xFFE27AFF;

// Line made of small squares (the overlay only knows axis-aligned rectangles)
void drawLine(Overlay& o, float x0, float y0, float x1, float y1, float thickness, uint32_t color) {
    const float len = std::hypot(x1 - x0, y1 - y0);
    const int steps = std::max(1, (int)(len / (thickness * 0.5f)));
    for (int i = 0; i <= steps; ++i) {
        const float t = (float)i / (float)steps;
        o.rect(x0 + (x1 - x0) * t - thickness * 0.5f, y0 + (y1 - y0) * t - thickness * 0.5f, thickness, thickness, color);
    }
}

// Distance of a point to the segment a-b (pixels)
float segmentDistance(float px, float py, float ax, float ay, float bx, float by) {
    const float dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
    const float t = len2 > 0 ? std::clamp(((px - ax) * dx + (py - ay) * dy) / len2, 0.0f, 1.0f) : 0.0f;
    return std::hypot(px - (ax + dx * t), py - (ay + dy * t));
}

// Parameter s of the point on the axis origin + dir * s that is closest to the ray o + d * t (dir, d normalized)
bool closestOnAxis(const Vec3& origin, const Vec3& dir, const Vec3& o, const Vec3& d, float& s) {
    const Vec3 w0 = origin - o;
    const float b = dot(dir, d), denom = 1.0f - b * b;
    if (denom < 1e-4f) return false; // the axis points almost in the view direction
    s = std::clamp((b * dot(d, w0) - dot(dir, w0)) / denom, -2000.0f, 2000.0f);
    return true;
}

// Angle (radians, atan2(z, x)) of the point in which the ray hits the horizontal plane through pivot
bool ringAngle(const Vec3& pivot, const Vec3& o, const Vec3& d, float& angle) {
    if (std::abs(d.y) < 1e-4f) return false;
    const float t = (pivot.y - o.y) / d.y;
    if (t <= 0) return false;
    const Vec3 p = o + d * t;
    angle = std::atan2(p.z - pivot.z, p.x - pivot.x);
    return true;
}

float snapTo(float v, float step) { return std::round(v / step) * step; }

} // namespace

bool Editor::project(const Vec3& p, float& x, float& y) const {
    const float W = viewRight() - viewLeft(), H = viewBottom() - viewTop();
    if (W <= 0 || H <= 0) return false;
    const Mat4 m = camera_.projection(W / H) * camera_.view();
    const float cx = m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12];
    const float cy = m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13];
    const float cw = m.m[3] * p.x + m.m[7] * p.y + m.m[11] * p.z + m.m[15];
    if (cw < 0.05f) return false;
    // Vulkan: y down like the screen
    x = viewLeft() + (cx / cw * 0.5f + 0.5f) * W;
    y = viewTop() + (cy / cw * 0.5f + 0.5f) * H;
    return true;
}

Editor::GizmoFrame Editor::gizmoFrame() const {
    GizmoFrame g;
    const SceneEntity* e = scene_ && world_ && tool_ == Tool::Select ? scene_->find(selected_) : nullptr;
    if (!e) return g;
    g.pivot = scene_->placement(*e, world_->terrain()).position;
    // Axis length in m that is kGizmoPixels long in the picture
    const float H = viewBottom() - viewTop();
    const float distance = std::max(0.5f, length(g.pivot - camera_.position));
    g.length = distance * std::tan(radians(camera_.fovYDegrees) * 0.5f) * 2.0f * (kGizmoPixels * s() / std::max(1.0f, H));
    g.valid = project(g.pivot, g.cx, g.cy);
    return g;
}

Editor::Handle Editor::gizmoHandleAt(const GizmoFrame& g) const {
    if (!g.valid) return Handle::None;
    const Input& in = window_.input();
    const float mx = in.mouseX(), my = in.mouseY(), grab = kGrabPixels * s();
    // Center first (lies on all axes)
    const float center = 9 * s();
    if (gizmoMode_ != GizmoMode::Rotate && std::abs(mx - g.cx) <= center && std::abs(my - g.cy) <= center)
        return gizmoMode_ == GizmoMode::Move ? Handle::Ground : Handle::Scale;
    if (gizmoMode_ == GizmoMode::Rotate) {
        float best = grab, px = 0, py = 0;
        bool hit = false;
        for (int i = 0; i <= 64; ++i) {
            const float a = 2.0f * kPi * (float)i / 64.0f;
            float x, y;
            if (!project(g.pivot + Vec3{std::cos(a), 0, std::sin(a)} * g.length, x, y)) continue;
            if (i > 0 && segmentDistance(mx, my, px, py, x, y) < best) hit = true;
            px = x;
            py = y;
        }
        return hit ? Handle::Ring : Handle::None;
    }
    const Vec3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    const Handle handles[3] = {Handle::X, Handle::Y, Handle::Z};
    Handle best = Handle::None;
    float bestDistance = grab;
    for (int i = 0; i < 3; ++i) {
        float x, y;
        if (!project(g.pivot + axes[i] * g.length, x, y)) continue;
        const float d = segmentDistance(mx, my, g.cx, g.cy, x, y);
        if (d < bestDistance) {
            bestDistance = d;
            best = gizmoMode_ == GizmoMode::Scale ? Handle::Scale : handles[i];
        }
    }
    return best;
}

void Editor::beginGizmoDrag(Handle handle) {
    SceneEntity* e = scene_->find(selected_);
    if (!e) return;
    const WorldPlacement p = scene_->placement(*e, world_->terrain());
    grabPos_ = p.position;
    grabHeight_ = e->position.y;
    grabYaw_ = e->yaw;
    grabScale_ = e->scale;
    // Everything the drag moves: all selected objects (those below another selected one go along with it anyway)
    grabs_.clear();
    for (uint32_t id : selectionRoots()) {
        const SceneEntity* o = scene_->find(id);
        grabs_.push_back({id, scene_->placement(*o, world_->terrain()).position, o->position.y, o->yaw, o->scale});
    }
    Vec3 o, d;
    if (!cursorRay(o, d)) return;
    bool ok = true;
    switch (handle) {
    case Handle::X: ok = closestOnAxis(grabPos_, {1, 0, 0}, o, d, grabValue_); break;
    case Handle::Y: ok = closestOnAxis(grabPos_, {0, 1, 0}, o, d, grabValue_); break;
    case Handle::Z: ok = closestOnAxis(grabPos_, {0, 0, 1}, o, d, grabValue_); break;
    case Handle::Ground: {
        Vec3 ground;
        ok = groundUnderCursor(ground);
        grabOffset_ = grabPos_ - ground;
        break;
    }
    case Handle::Ring: ok = ringAngle(grabPos_, o, d, grabValue_); break;
    case Handle::Scale: {
        const GizmoFrame g = gizmoFrame();
        const Input& in = window_.input();
        grabValue_ = std::max(4.0f, std::hypot(in.mouseX() - g.cx, in.mouseY() - g.cy));
        break;
    }
    case Handle::None: ok = false; break;
    }
    if (ok) gizmoDrag_ = handle;
}

void Editor::restoreGrabs() {
    for (const Grab& g : grabs_)
        if (SceneEntity* o = scene_->find(g.id)) {
            scene_->setWorldXZ(*o, g.world.x, g.world.z, world_->terrain());
            o->position.y = g.height;
            o->yaw = g.yaw;
            o->scale = g.scale;
        }
}

// The handle gives a change measured at the object the gizmo sits at (shift, lift, turn, factor); it is applied to
// every grabbed object from its pose at the start of the drag. With several objects the gizmo is their pivot: they
// turn and scale around it like the objects of a group
void Editor::updateGizmoDrag() {
    if (!scene_->find(selected_)) {
        gizmoDrag_ = Handle::None;
        return;
    }
    const Input& in = window_.input();
    const bool snap = in.isKeyHeld(VK_SHIFT);
    const Terrain& terrain = world_->terrain();
    Vec3 o, d;
    if (!cursorRay(o, d)) return;
    float v = 0;
    float shiftX = 0, shiftZ = 0, lift = 0, turn = 0, factor = 1; // m, m, m, degrees, times
    switch (gizmoDrag_) {
    case Handle::X:
    case Handle::Z: {
        const Vec3 axis = gizmoDrag_ == Handle::X ? Vec3{1, 0, 0} : Vec3{0, 0, 1};
        if (!closestOnAxis(grabPos_, axis, o, d, v)) return;
        Vec3 to = grabPos_ + axis * (v - grabValue_);
        if (snap) to = {snapTo(to.x, 1.0f), to.y, snapTo(to.z, 1.0f)};
        if (gizmoDrag_ == Handle::X) shiftX = to.x - grabPos_.x;
        else shiftZ = to.z - grabPos_.z;
        break;
    }
    case Handle::Y: // height (above the ground or the parent)
        if (!closestOnAxis(grabPos_, {0, 1, 0}, o, d, v)) return;
        lift = v - grabValue_;
        if (snap) lift = snapTo(grabHeight_ + lift, 0.5f) - grabHeight_;
        break;
    case Handle::Ground: {
        Vec3 ground;
        if (!groundUnderCursor(ground)) return;
        Vec3 to = ground + grabOffset_;
        if (snap) to = {snapTo(to.x, 1.0f), to.y, snapTo(to.z, 1.0f)};
        shiftX = to.x - grabPos_.x;
        shiftZ = to.z - grabPos_.z;
        break;
    }
    case Handle::Ring: {
        if (!ringAngle(grabPos_, o, d, v)) return;
        // The angle atan2(z, x) and the rotation of the object grow in the same direction (front = (sin, -cos))
        float yaw = grabYaw_ + std::remainder(v - grabValue_, 2.0f * kPi) * 180.0f / kPi;
        if (snap) yaw = snapTo(yaw, 15.0f);
        turn = yaw - grabYaw_;
        break;
    }
    case Handle::Scale: {
        const GizmoFrame g = gizmoFrame();
        const float distance = std::hypot(in.mouseX() - g.cx, in.mouseY() - g.cy);
        float scale = std::max(grabScale_ * distance / grabValue_, 0.01f); // open upwards
        if (snap) scale = std::max(0.1f, snapTo(scale, 0.1f));
        factor = scale / std::max(grabScale_, 1e-4f);
        break;
    }
    case Handle::None: break;
    }
    const float c = std::cos(radians(turn)), sn = std::sin(radians(turn)); // as Scene rotates children about a parent
    for (const Grab& g : grabs_) {
        SceneEntity* e = scene_->find(g.id);
        if (!e) continue;
        // Place relative to the pivot: turned and scaled, then shifted
        const float ox = (g.world.x - grabPos_.x) * factor, oz = (g.world.z - grabPos_.z) * factor;
        scene_->setWorldXZ(*e, grabPos_.x + c * ox - sn * oz + shiftX, grabPos_.z + sn * ox + c * oz + shiftZ, terrain);
        e->position.y = g.height + lift;
        e->yaw = std::fmod(std::fmod(g.yaw + turn, 360.0f) + 360.0f, 360.0f);
        e->scale = std::max(g.scale * factor, 0.01f);
    }
    changed_ = true;
}

void Editor::buildDragMotions() {
    // Dragged trees (selected objects or the trees of a selected group) stand at their new spot in this frame
    // without uploading the forest anew (that waits for the GPU and stutters) – only on release
    treeMotions_.clear();
    if ((gizmoDrag_ == Handle::None && !treesPending_) || !scene_ || !world_) return;
    const Terrain& terrain = world_->terrain();
    uint32_t index = (uint32_t)world_->trees().size(); // scene trees follow those of the world (uploadTrees)
    for (const SceneEntity& e : scene_->entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def || def->kind != AssetKind::Tree) continue;
        if (selectionCovers(e.id)) {
            const WorldPlacement p = scene_->placement(e, terrain);
            TreeMotion m;
            m.tree = index;
            m.placed = true;
            m.foot = p.position - Vec3{0, 0.1f, 0}; // like Scene::trees
            m.rotation = p.yaw;
            m.scale = std::max(p.scale, 0.01f);
            treeMotions_.push_back(m);
        }
        ++index;
    }
}

void Editor::drawGizmo() {
    const GizmoFrame g = gizmoFrame();
    if (!g.valid || looking_) return;
    const float S = s(), t = std::max(2.0f, 2.5f * S);
    auto color = [&](Handle h, uint32_t base) { return gizmoDrag_ == h || (gizmoDrag_ == Handle::None && gizmoHot_ == h) ? kColorHot : base; };

    if (gizmoMode_ == GizmoMode::Rotate) {
        const uint32_t c = color(Handle::Ring, kColorRing);
        float px = 0, py = 0;
        bool prev = false;
        for (int i = 0; i <= 64; ++i) {
            const float a = 2.0f * kPi * (float)i / 64.0f;
            float x, y;
            const bool ok = project(g.pivot + Vec3{std::cos(a), 0, std::sin(a)} * g.length, x, y);
            if (ok && prev) drawLine(overlay_, px, py, x, y, t, c);
            px = x;
            py = y;
            prev = ok;
        }
        // View direction of the object (front) as a spoke
        if (const SceneEntity* e = scene_->find(selected_)) {
            const float yaw = scene_->placement(*e, world_->terrain()).yaw;
            float x, y;
            if (project(g.pivot + Vec3{std::sin(yaw), 0, -std::cos(yaw)} * g.length, x, y))
                drawLine(overlay_, g.cx, g.cy, x, y, t * 0.7f, c);
        }
        overlay_.rect(g.cx - 3 * S, g.cy - 3 * S, 6 * S, 6 * S, c);
        return;
    }

    const Vec3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    const Handle handles[3] = {Handle::X, Handle::Y, Handle::Z};
    const uint32_t colors[3] = {kColorX, kColorY, kColorZ};
    for (int i = 0; i < 3; ++i) {
        float x, y;
        if (!project(g.pivot + axes[i] * g.length, x, y)) continue;
        const uint32_t c = color(gizmoMode_ == GizmoMode::Scale ? Handle::Scale : handles[i], colors[i]);
        drawLine(overlay_, g.cx, g.cy, x, y, t, c);
        const float dx = x - g.cx, dy = y - g.cy, len = std::hypot(dx, dy);
        if (len < 1) continue;
        if (gizmoMode_ == GizmoMode::Scale) {
            overlay_.rect(x - 5 * S, y - 5 * S, 10 * S, 10 * S, c); // cube at the end
        } else {
            // Arrowhead: two short strokes slanting back
            const float ux = dx / len, uy = dy / len, head = 11 * S;
            for (float side : {-1.0f, 1.0f}) {
                const float hx = -ux * 0.9f + -uy * 0.45f * side, hy = -uy * 0.9f + ux * 0.45f * side;
                drawLine(overlay_, x, y, x + hx * head, y + hy * head, t, c);
            }
        }
    }
    // Center: move freely on the ground or scale uniformly
    const Handle centerHandle = gizmoMode_ == GizmoMode::Move ? Handle::Ground : Handle::Scale;
    const uint32_t c = color(centerHandle, 0xF2E6CCFF);
    overlay_.outline(g.cx - 7 * S, g.cy - 7 * S, 14 * S, 14 * S, std::max(1.5f, 2 * S), c);
}
