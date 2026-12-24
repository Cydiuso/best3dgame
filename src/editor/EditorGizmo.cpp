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

// Size handles: sides and corners of a box with a size (volume, shape)
constexpr float kSidePixels = 6;      // half edge of the square at the middle of a side (units)
constexpr float kCornerPixels = 4.5f; // half edge of the square at a corner
constexpr uint32_t kColorCorner = 0xF2E6CCFF, kColorSlant = 0xE8BE6AFF;
constexpr float kMinSize = 0.1f; // m
// Top corner (order of SceneEntity::corners) of corner k (bits +x = 1, +y = 2, +z = 4)
int topCornerOf(int k) {
    const bool px = k & 1, pz = k & 4;
    return pz ? (px ? 2 : 3) : (px ? 1 : 0);
}
float component(const Vec3& v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }
void setComponent(Vec3& v, int axis, float value) { (axis == 0 ? v.x : axis == 1 ? v.y : v.z) = value; }

} // namespace

Vec3 Editor::SizeBox::normal(int f) const {
    const float sign = f % 2 == 0 ? 1.0f : -1.0f;
    const int axis = f / 2;
    return (axis == 0 ? ax : axis == 1 ? Vec3{0, 1, 0} : az) * sign;
}
Vec3 Editor::SizeBox::face(int f) const {
    const Vec3 center = foot + Vec3{0, size.y * 0.5f, 0};
    Vec3 p = center + normal(f) * (component(size, f / 2) * 0.5f);
    if (f == 2) p.y = (top[0] + top[1] + top[2] + top[3]) * 0.25f; // a slanted top: its middle
    return p;
}
Vec3 Editor::SizeBox::corner(int k) const {
    const float sx = k & 1 ? 0.5f : -0.5f, sz = k & 4 ? 0.5f : -0.5f;
    Vec3 p = foot + ax * (sx * size.x) + az * (sz * size.z);
    p.y = k & 2 ? top[topCornerOf(k)] : foot.y;
    return p;
}

bool Editor::sizeBox(SizeBox& b) const {
    if (gizmoMode_ != GizmoMode::Scale || !alsoSelected_.empty() || !scene_ || !world_ || tool_ != Tool::Select ||
        partActive())
        return false;
    const SceneEntity* e = scene_->find(selected_);
    return e && sizeBoxOf(*e, b);
}

bool Editor::sizeBoxOf(const SceneEntity& entity, SizeBox& b) const {
    if (!entity.hasSize() || !scene_ || !world_) return false;
    const SceneEntity* e = &entity;
    const AssetDef* def = findAsset(e->asset);
    const WorldPlacement p = scene_->placement(*e, world_->terrain());
    b.foot = p.position;
    b.scale = p.scale;
    b.size = e->size * p.scale;
    b.yaw = p.yaw;
    // Axes of the box in the world: rotated like SceneVolume::contains and sceneShape
    b.ax = {std::cos(p.yaw), 0, std::sin(p.yaw)};
    b.az = {-std::sin(p.yaw), 0, std::cos(p.yaw)};
    const bool shape = def->kind == AssetKind::Shape;
    b.sphere = shape && (ShapeKind)def->sub == ShapeKind::Sphere;
    b.slants = shape && ((ShapeKind)def->sub == ShapeKind::Box || (ShapeKind)def->sub == ShapeKind::Wedge);
    for (int i = 0; i < 4; ++i) b.top[i] = b.foot.y + b.size.y * (b.slants ? std::clamp(e->corners[i], 0.0f, 1.0f) : 1.0f);
    return true;
}

bool Editor::partActive() const {
    return part_ != Handle::None && partIndex_ >= 0 && partOwner_ == selected_ && alsoSelected_.empty() && scene_ &&
           scene_->find(selected_) && tool_ == Tool::Select;
}

Vec3 Editor::partPoint(const SizeBox& b) const { return part_ == Handle::Face ? b.face(partIndex_) : b.corner(partIndex_); }

int Editor::partArrows(const SizeBox& b, Vec3 dirs[3], int axes[3]) const {
    if (part_ == Handle::Face) {
        dirs[0] = b.normal(partIndex_);
        axes[0] = partIndex_ / 2;
        return 1;
    }
    const int k = partIndex_; // outwards from the box at this corner
    dirs[0] = b.ax * (k & 1 ? 1.0f : -1.0f);
    dirs[1] = Vec3{0, k & 2 ? 1.0f : -1.0f, 0};
    dirs[2] = b.az * (k & 4 ? 1.0f : -1.0f);
    for (int i = 0; i < 3; ++i) axes[i] = i;
    return 3;
}

// Dragging an arrow of the gizmo at a chosen side or corner: the movement along the arrow (outwards = larger)
void Editor::updatePartDrag(const Vec3& o, const Vec3& d, bool snap) {
    SceneEntity* e = scene_->find(selected_);
    const SizeBox& b = grabBox_;
    Vec3 dirs[3];
    int axes[3];
    const int count = partArrows(b, dirs, axes);
    if (!e || gizmoDragPart_ < 0 || gizmoDragPart_ >= count) return;
    float v = 0;
    if (!closestOnAxis(partPoint(b), dirs[gizmoDragPart_], o, d, v)) return;
    applyPartMove(gizmoDragPart_, v - grabValue_, window_->input().isKeyHeld(VK_MENU), snap);
}

// Arrow `arrow` of the chosen side or corner moved by `moved` m outwards (from grabBox_ and grabs_)
void Editor::applyPartMove(int arrow, float moved, bool both, bool snap) {
    SceneEntity* e = scene_->find(selected_);
    const SizeBox& b = grabBox_;
    Vec3 dirs[3];
    int axes[3];
    if (!e || arrow < 0 || arrow >= partArrows(b, dirs, axes)) return;
    const int axis = axes[arrow];
    float grow[3] = {0, 0, 0}, sign[3] = {1, 1, 1};
    if (part_ == Handle::Corner && axis == 1 && (partIndex_ & 2) && b.slants && b.size.y > 1e-3f) {
        // Height arrow of a top corner of a box or wedge: only this corner, between the bottom and the top
        const int i = topCornerOf(partIndex_);
        float height = b.top[i] - b.foot.y + moved;
        if (snap) height = snapTo(height, snapMove_ * 0.25f);
        e->corners[i] = std::clamp(height / b.size.y, 0.0f, 1.0f);
        changed_ = true;
        return;
    }
    sign[axis] = part_ == Handle::Face ? (partIndex_ % 2 == 0 ? 1.0f : -1.0f) : ((partIndex_ >> axis) & 1 ? 1.0f : -1.0f);
    grow[axis] = moved * (both ? 2.0f : 1.0f);
    applySizeGrowth(grow, sign, both, snap);
}

bool Editor::cornerSlants(int corner) const {
    SizeBox b;
    return corner >= 0 && (corner & 2) && sizeBox(b) && b.slants;
}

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
    if (SizeBox b; partActive() && sizeBoxOf(*e, b)) g.pivot = partPoint(b); // at the chosen side or corner
    // Axis length in m that is kGizmoPixels long in the picture
    const float H = viewBottom() - viewTop();
    const float distance = std::max(0.5f, length(g.pivot - camera_.position));
    g.length = distance * std::tan(radians(camera_.fovYDegrees) * 0.5f) * 2.0f * (kGizmoPixels * s() / std::max(1.0f, H));
    g.valid = project(g.pivot, g.cx, g.cy);
    return g;
}

Editor::Handle Editor::gizmoHandleAt(const GizmoFrame& g, int* part) const {
    if (!g.valid) return Handle::None;
    const Input& in = window_->input();
    const float mx = in.mouseX(), my = in.mouseY(), grab = kGrabPixels * s();
    if (SizeBox b; partActive() && sizeBoxOf(*scene_->find(selected_), b)) {
        Vec3 dirs[3];
        int axes[3];
        const int count = partArrows(b, dirs, axes);
        Handle best = Handle::None;
        float bestDistance = grab;
        for (int i = 0; i < count; ++i) {
            float x, y;
            if (!project(g.pivot + dirs[i] * g.length, x, y)) continue;
            const float dist = segmentDistance(mx, my, g.cx, g.cy, x, y);
            if (dist < bestDistance) {
                bestDistance = dist;
                best = Handle::Part;
                if (part) *part = i;
            }
        }
        return best;
    }
    // Center first (lies on all axes). With side handles in the middle of the box: the foot point is the bottom side
    SizeBox b;
    const bool sized = sizeBox(b);
    float cx = g.cx, cy = g.cy;
    if (sized && !project(b.foot + Vec3{0, b.size.y * 0.5f, 0}, cx, cy)) cx = cy = -1e6f;
    const float center = 9 * s();
    if (gizmoMode_ != GizmoMode::Rotate && std::abs(mx - cx) <= center && std::abs(my - cy) <= center)
        return gizmoMode_ == GizmoMode::Move ? Handle::Ground : Handle::Scale;
    if (sized) {
        // Sides and corners facing the camera: the nearest square under the mouse
        Handle best = Handle::None;
        float bestDistance = 1e9f;
        auto faceShown = [&](int f) { return dot(b.normal(f), camera_.position - b.face(f)) > 0; };
        auto consider = [&](const Vec3& at, float half, Handle handle, int index) {
            float x, y;
            if (!project(at, x, y)) return;
            const float d = std::max(std::abs(mx - x), std::abs(my - y));
            if (d <= half + 3 * s() && d < bestDistance) {
                bestDistance = d;
                best = handle;
                if (part) *part = index;
            }
        };
        for (int f = 0; f < 6; ++f)
            if (faceShown(f)) consider(b.face(f), kSidePixels * s(), Handle::Face, f);
        for (int k = 0; k < 8 && !b.sphere; ++k) // a corner is shown with one of its three sides
            if (faceShown(k & 1 ? 0 : 1) || faceShown(k & 2 ? 2 : 3) || faceShown(k & 4 ? 4 : 5))
                consider(b.corner(k), kCornerPixels * s(), Handle::Corner, k);
        return best;
    }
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
        Grab grab{id, scene_->placement(*o, world_->terrain()).position, o->position.y, o->yaw, o->scale, o->size};
        std::copy(std::begin(o->corners), std::end(o->corners), grab.corners);
        grabs_.push_back(grab);
    }
    Vec3 o, d;
    if (!cursorRay(o, d)) return;
    bool ok = true;
    switch (handle) {
    case Handle::Part: {
        Vec3 dirs[3];
        int axes[3];
        ok = sizeBoxOf(*e, grabBox_) && gizmoHotPart_ >= 0 && gizmoHotPart_ < partArrows(grabBox_, dirs, axes);
        gizmoDragPart_ = gizmoHotPart_;
        if (ok) ok = closestOnAxis(partPoint(grabBox_), dirs[gizmoDragPart_], o, d, grabValue_);
        break;
    }
    case Handle::Face:
    case Handle::Corner: {
        ok = sizeBox(grabBox_) && gizmoHotPart_ >= 0;
        gizmoDragPart_ = gizmoHotPart_;
        if (!ok) break;
        if (handle == Handle::Face) {
            ok = closestOnAxis(grabBox_.face(gizmoDragPart_), grabBox_.normal(gizmoDragPart_), o, d, grabValue_);
            break;
        }
        // Corner: it follows the mouse in the plane of the screen through it; Ctrl at a top corner: only up and down
        const Vec3 at = grabBox_.corner(gizmoDragPart_);
        if (window_->input().isKeyHeld(VK_CONTROL) && cornerSlants(gizmoDragPart_)) {
            ok = closestOnAxis(at, {0, 1, 0}, o, d, grabValue_);
            break;
        }
        const Vec3 f = forwardFromYawPitch(camera_.yaw, camera_.pitch);
        const float facing = dot(d, f);
        ok = std::abs(facing) > 1e-4f;
        if (ok) grabPoint_ = o + d * (dot(at - o, f) / facing);
        break;
    }
    case Handle::X: ok = closestOnAxis(grabPos_, {1, 0, 0}, o, d, grabValue_); break;
    case Handle::Y: ok = closestOnAxis(grabPos_, {0, 1, 0}, o, d, grabValue_); break;
    case Handle::Z: ok = closestOnAxis(grabPos_, {0, 0, 1}, o, d, grabValue_); break;
    case Handle::Ground: {
        Vec3 ground;
        ok = groundUnderCursor(ground, nullptr, true); // on other objects too, never on itself
        grabOffset_ = grabPos_ - ground;
        break;
    }
    case Handle::Ring: ok = ringAngle(grabPos_, o, d, grabValue_); break;
    case Handle::Scale: {
        const GizmoFrame g = gizmoFrame();
        const Input& in = window_->input();
        grabValue_ = std::max(4.0f, std::hypot(in.mouseX() - g.cx, in.mouseY() - g.cy));
        break;
    }
    default: ok = false; break;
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
            o->size = g.size;
            std::copy(std::begin(g.corners), std::end(g.corners), o->corners);
        }
}

// Dragging a side or corner of a box with a size. Sizes in m in the world (grabBox_); the change goes back into the
// object as its size (divided by the factor of the parents) and a shift of its foot point, so that what is not dragged
// stays where it is
void Editor::updateSizeDrag(const Vec3& o, const Vec3& d, bool snap) {
    SceneEntity* e = scene_->find(selected_);
    const SizeBox& b = grabBox_;
    if (!e || grabs_.empty()) return;
    const Input& in = window_->input();
    const bool both = in.isKeyHeld(VK_MENU); // Alt: from the middle (the opposite side moves the other way)
    float grow[3] = {0, 0, 0};                // m per axis the box gets larger
    float sign[3] = {1, 1, 1};                // which side of the axis moves
    if (gizmoDrag_ == Handle::Face) {
        const int f = gizmoDragPart_, axis = f / 2;
        float v = 0;
        if (!closestOnAxis(b.face(f), b.normal(f), o, d, v)) return;
        grow[axis] = (v - grabValue_) * (both ? 2.0f : 1.0f);
        sign[axis] = f % 2 == 0 ? 1.0f : -1.0f;
    } else if (in.isKeyHeld(VK_CONTROL) && cornerSlants(gizmoDragPart_)) {
        // Slant: only this corner of the top face, between the bottom and the top of the box
        float v = 0;
        if (!closestOnAxis(b.corner(gizmoDragPart_), {0, 1, 0}, o, d, v) || b.size.y < 1e-3f) return;
        const int i = topCornerOf(gizmoDragPart_);
        float height = b.top[i] - b.foot.y + (v - grabValue_);
        if (snap) height = snapTo(height, snapMove_ * 0.25f);
        e->corners[i] = std::clamp(height / b.size.y, 0.0f, 1.0f);
        changed_ = true;
        return;
    } else {
        const Vec3 f = forwardFromYawPitch(camera_.yaw, camera_.pitch);
        const float facing = dot(d, f);
        if (std::abs(facing) < 1e-4f) return;
        const Vec3 move = o + d * (dot(grabPoint_ - o, f) / facing) - grabPoint_;
        const float along[3] = {dot(move, b.ax), move.y, dot(move, b.az)};
        for (int axis = 0; axis < 3; ++axis) {
            sign[axis] = (gizmoDragPart_ & (1 << axis)) ? 1.0f : -1.0f;
            grow[axis] = along[axis] * sign[axis] * (both ? 2.0f : 1.0f);
        }
    }
    applySizeGrowth(grow, sign, both, snap);
}

// grow: m per axis (width, height, depth in the world) the box gets larger, sign: which side of the axis moves (+1 the
// positive one); both: both sides of the axis (the middle stays). From grabBox_ and the pose when grabbing (grabs_)
void Editor::applySizeGrowth(const float grow[3], const float sign[3], bool both, bool snap) {
    SceneEntity* e = scene_->find(selected_);
    const SizeBox& b = grabBox_;
    if (!e || grabs_.empty()) return;
    Vec3 size = b.size, shift{};
    int dragged = 0; // axis of the largest change (a sphere takes it for all three)
    for (int axis = 0; axis < 3; ++axis) {
        const float before = component(b.size, axis);
        if (grow[axis] == 0) continue;
        float after = std::max(before + grow[axis], kMinSize);
        if (snap) after = std::max(snapTo(after, snapMove_ * 0.5f), kMinSize);
        const float change = after - before;
        setComponent(size, axis, after);
        if (std::abs(grow[axis]) > std::abs(grow[dragged])) dragged = axis;
        // The side that is not dragged stays: the middle goes half the change towards the dragged one (both sides: it
        // stays). The box stands on its foot point – the bottom side moves the foot point itself
        if (axis == 1) {
            if (both) shift.y -= change * 0.5f;
            else if (sign[1] < 0) shift.y -= change;
        } else if (!both) {
            shift = shift + (axis == 0 ? b.ax : b.az) * (sign[axis] * change * 0.5f);
        }
    }
    if (b.sphere) { // stays round: all three take the dragged one
        const float diameter = component(size, dragged);
        size = {diameter, diameter, diameter};
    }
    e->size = size * (1.0f / std::max(b.scale, 1e-4f));
    scene_->setWorldXZ(*e, b.foot.x + shift.x, b.foot.z + shift.z, world_->terrain());
    e->position.y = grabs_.front().height + shift.y;
    changed_ = true;
}

// The handle gives a change measured at the object the gizmo sits at (shift, lift, turn, factor); it is applied to
// every grabbed object from its pose at the start of the drag. With several objects the gizmo is their pivot: they
// turn and scale around it like the objects of a group
void Editor::updateGizmoDrag() {
    if (!scene_->find(selected_)) {
        gizmoDrag_ = Handle::None;
        return;
    }
    const Input& in = window_->input();
    const bool snap = in.isKeyHeld(VK_SHIFT) != snapOn_; // (the setting of the strip; Shift: the other way for this drag)
    const Terrain& terrain = world_->terrain();
    Vec3 o, d;
    if (!cursorRay(o, d)) return;
    if (gizmoDrag_ == Handle::Face || gizmoDrag_ == Handle::Corner) {
        updateSizeDrag(o, d, snap);
        return;
    }
    if (gizmoDrag_ == Handle::Part) {
        updatePartDrag(o, d, snap);
        return;
    }
    float v = 0;
    float shiftX = 0, shiftZ = 0, lift = 0, turn = 0, factor = 1; // m, m, m, degrees, times
    switch (gizmoDrag_) {
    case Handle::X:
    case Handle::Z: {
        const Vec3 axis = gizmoDrag_ == Handle::X ? Vec3{1, 0, 0} : Vec3{0, 0, 1};
        if (!closestOnAxis(grabPos_, axis, o, d, v)) return;
        Vec3 to = grabPos_ + axis * (v - grabValue_);
        if (snap) to = {snapTo(to.x, snapMove_), to.y, snapTo(to.z, snapMove_)};
        if (gizmoDrag_ == Handle::X) shiftX = to.x - grabPos_.x;
        else shiftZ = to.z - grabPos_.z;
        break;
    }
    case Handle::Y: // height (above the ground or the parent)
        if (!closestOnAxis(grabPos_, {0, 1, 0}, o, d, v)) return;
        lift = v - grabValue_;
        if (snap) lift = snapTo(grabHeight_ + lift, snapMove_ * 0.5f) - grabHeight_;
        break;
    case Handle::Ground: {
        Vec3 ground;
        if (!groundUnderCursor(ground, nullptr, true)) return;
        Vec3 to = ground + grabOffset_;
        if (snap) to = {snapTo(to.x, snapMove_), to.y, snapTo(to.z, snapMove_)};
        shiftX = to.x - grabPos_.x;
        shiftZ = to.z - grabPos_.z;
        break;
    }
    case Handle::Ring: {
        if (!ringAngle(grabPos_, o, d, v)) return;
        // The angle atan2(z, x) and the rotation of the object grow in the same direction (front = (sin, -cos))
        float yaw = grabYaw_ + std::remainder(v - grabValue_, 2.0f * kPi) * 180.0f / kPi;
        if (snap) yaw = snapTo(yaw, snapTurn_);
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
    default: break;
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
    uint32_t index = valleyTrees_; // scene trees follow those of the world (uploadTrees)
    for (const SceneEntity& e : scene_->entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def || def->kind != AssetKind::Tree || !plants_) continue; // (without plants none is uploaded)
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
            if (ok && prev) drawLine(*overlay_, px, py, x, y, t, c);
            px = x;
            py = y;
            prev = ok;
        }
        // View direction of the object (front) as a spoke
        if (const SceneEntity* e = scene_->find(selected_)) {
            const float yaw = scene_->placement(*e, world_->terrain()).yaw;
            float x, y;
            if (project(g.pivot + Vec3{std::sin(yaw), 0, -std::cos(yaw)} * g.length, x, y))
                drawLine(*overlay_, g.cx, g.cy, x, y, t * 0.7f, c);
        }
        overlay_->rect(g.cx - 3 * S, g.cy - 3 * S, 6 * S, 6 * S, c);
        return;
    }

    const Vec3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    const Handle handles[3] = {Handle::X, Handle::Y, Handle::Z};
    const uint32_t colors[3] = {kColorX, kColorY, kColorZ};
    if (SizeBox part; partActive() && sizeBoxOf(*scene_->find(selected_), part)) {
        // Arrows at the chosen side or corner, along the axes of the object, in the color of their axis
        Vec3 dirs[3];
        int which[3];
        const int count = partArrows(part, dirs, which);
        for (int i = 0; i < count; ++i) {
            float x, y;
            if (!project(g.pivot + dirs[i] * g.length, x, y)) continue;
            const bool lit = gizmoDrag_ == Handle::Part ? gizmoDragPart_ == i
                                                         : gizmoDrag_ == Handle::None && gizmoHot_ == Handle::Part && gizmoHotPart_ == i;
            const uint32_t c = lit ? kColorHot : colors[which[i]];
            drawLine(*overlay_, g.cx, g.cy, x, y, t, c);
            const float dx = x - g.cx, dy = y - g.cy, len = std::hypot(dx, dy);
            if (len < 1) continue;
            const float ux = dx / len, uy = dy / len, head = 11 * S;
            for (float side : {-1.0f, 1.0f}) {
                const float hx = -ux * 0.9f + -uy * 0.45f * side, hy = -uy * 0.9f + ux * 0.45f * side;
                drawLine(*overlay_, x, y, x + hx * head, y + hy * head, t, c);
            }
        }
        overlay_->rect(g.cx - 4 * S, g.cy - 4 * S, 8 * S, 8 * S, kColorHot);
        return;
    }
    SizeBox box;
    const bool sized = sizeBox(box);
    if (sized) {
        // Squares at the sides (color of their axis) and corners facing the camera; the one under the mouse or being
        // dragged lights up. Top corners that Ctrl slants are golden
        const bool dragging = gizmoDrag_ == Handle::Face || gizmoDrag_ == Handle::Corner;
        auto lit = [&](Handle h, int part) {
            return dragging ? gizmoDrag_ == h && gizmoDragPart_ == part
                            : gizmoDrag_ == Handle::None && gizmoHot_ == h && gizmoHotPart_ == part;
        };
        auto faceShown = [&](int f) { return dot(box.normal(f), camera_.position - box.face(f)) > 0; };
        auto square = [&](const Vec3& at, float half, uint32_t fill) {
            float x, y;
            if (!project(at, x, y)) return;
            overlay_->rect(x - half - S, y - half - S, 2 * (half + S), 2 * (half + S), 0x1A1712E6); // dark rim
            overlay_->rect(x - half, y - half, 2 * half, 2 * half, fill);
        };
        for (int k = 0; k < 8 && !box.sphere; ++k)
            if (faceShown(k & 1 ? 0 : 1) || faceShown(k & 2 ? 2 : 3) || faceShown(k & 4 ? 4 : 5))
                square(box.corner(k), kCornerPixels * S,
                       lit(Handle::Corner, k) ? kColorHot : (box.slants && (k & 2)) ? kColorSlant : kColorCorner);
        for (int f = 0; f < 6; ++f)
            if (faceShown(f) || lit(Handle::Face, f))
                square(box.face(f), kSidePixels * S, lit(Handle::Face, f) ? kColorHot : colors[f / 2]);
    }
    for (int i = 0; i < 3 && !sized; ++i) {
        float x, y;
        if (!project(g.pivot + axes[i] * g.length, x, y)) continue;
        const uint32_t c = color(gizmoMode_ == GizmoMode::Scale ? Handle::Scale : handles[i], colors[i]);
        drawLine(*overlay_, g.cx, g.cy, x, y, t, c);
        const float dx = x - g.cx, dy = y - g.cy, len = std::hypot(dx, dy);
        if (len < 1) continue;
        if (gizmoMode_ == GizmoMode::Scale) {
            overlay_->rect(x - 5 * S, y - 5 * S, 10 * S, 10 * S, c); // cube at the end
        } else {
            // Arrowhead: two short strokes slanting back
            const float ux = dx / len, uy = dy / len, head = 11 * S;
            for (float side : {-1.0f, 1.0f}) {
                const float hx = -ux * 0.9f + -uy * 0.45f * side, hy = -uy * 0.9f + ux * 0.45f * side;
                drawLine(*overlay_, x, y, x + hx * head, y + hy * head, t, c);
            }
        }
    }
    // Center: move freely on the ground or scale uniformly
    const Handle centerHandle = gizmoMode_ == GizmoMode::Move ? Handle::Ground : Handle::Scale;
    const uint32_t c = color(centerHandle, 0xF2E6CCFF);
    float cx = g.cx, cy = g.cy;
    if (sized && !project(box.foot + Vec3{0, box.size.y * 0.5f, 0}, cx, cy)) return;
    overlay_->outline(cx - 7 * S, cy - 7 * S, 14 * S, 14 * S, std::max(1.5f, 2 * S), c);
}
