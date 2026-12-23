#include "scene/LiveObjects.h"

#include <algorithm>
#include <cmath>
#include <map>

#include "world/Terrain.h"

void LiveObjects::clear() {
    objects_.clear();
    boxes.clear();
    shapes.clear();
}

void LiveObjects::load(Scene& scene, const Terrain& terrain) {
    clear();
    std::map<uint32_t, size_t> indexOf; // number of an object -> index in the scene
    for (size_t i = 0; i < scene.entities.size(); ++i) {
        indexOf[scene.entities[i].id] = i;
        scene.entities[i].moves = scene.entities[i].hidden = false;
    }
    std::map<uint32_t, int> liveOf; // number of a live object -> index here
    for (size_t i = 0; i < scene.entities.size() && objects_.size() < (size_t)kMaxLiveObjects; ++i) {
        const SceneEntity& e = scene.entities[i];
        if (!e.live && e.rune.empty()) continue;
        liveOf[e.id] = (int)objects_.size();
        objects_.push_back({.entity = e.id, .at = i, .name = e.name, .rune = e.rune, .hint = e.hint, .usable = e.usable,
                            .basePosition = e.position, .baseYaw = e.yaw, .ownModel = e.model});
    }
    if (objects_.empty()) return;
    // Every object of the scene belongs to the nearest live object above it (or itself)
    for (size_t i = 0; i < scene.entities.size(); ++i) {
        SceneEntity& e = scene.entities[i];
        uint32_t at = e.id;
        for (int guard = 0; at != 0 && guard < 64; ++guard) {
            if (const auto live = liveOf.find(at); live != liveOf.end()) {
                if (at == e.id) { // a live object: the one above it is its parent
                    uint32_t up = e.parent;
                    for (int g = 0; up != 0 && g < 64 && objects_[(size_t)live->second].parent < 0; ++g) {
                        if (const auto above = liveOf.find(up); above != liveOf.end())
                            objects_[(size_t)live->second].parent = above->second;
                        const auto next = indexOf.find(up);
                        up = next == indexOf.end() ? 0 : scene.entities[next->second].parent;
                    }
                }
                objects_[(size_t)live->second].members.push_back(i);
                e.moves = true;
                break;
            }
            const auto next = indexOf.find(at);
            at = next == indexOf.end() ? 0 : scene.entities[next->second].parent;
        }
    }
    rebuild(scene, terrain);
}

int LiveObjects::find(std::string_view name) const {
    for (size_t i = 0; i < objects_.size(); ++i)
        if (objects_[i].name == name) return (int)i;
    return -1;
}

bool LiveObjects::hiddenNow(int index) const {
    for (int guard = 0; index >= 0 && guard < 64; ++guard) {
        if (objects_[(size_t)index].hidden) return true;
        index = objects_[(size_t)index].parent;
    }
    return false;
}

bool LiveObjects::set(Scene& scene, int index, const Vec3& offset, float turn, bool hidden, int model) {
    if (index < 0 || (size_t)index >= objects_.size()) return false;
    LiveObject& o = objects_[(size_t)index];
    if (o.offset.x == offset.x && o.offset.y == offset.y && o.offset.z == offset.z && o.turn == turn && o.hidden == hidden &&
        o.model == model)
        return false;
    o.offset = offset;
    o.turn = turn;
    o.hidden = hidden;
    SceneEntity& e = scene.entities[o.at];
    e.position = o.basePosition + offset;
    e.yaw = o.baseYaw + turn;
    if (o.model != model) e.model = model > 0 && (size_t)model <= models.size() ? models[(size_t)model - 1] : o.ownModel;
    o.model = model;
    return true;
}

void LiveObjects::rebuild(const Scene& scene, const Terrain& terrain) {
    boxes.clear();
    shapes.clear();
    // (the scene is ours while a match runs: the hidden marks are written through the const view of the caller's copy)
    Scene& own = const_cast<Scene&>(scene);
    for (size_t i = 0; i < objects_.size(); ++i) {
        LiveObject& o = objects_[i];
        const bool hidden = hiddenNow((int)i);
        Vec3 velocity = o.velocity;
        for (int up = o.parent, guard = 0; up >= 0 && guard < 64; up = objects_[(size_t)up].parent, ++guard)
            velocity = velocity + objects_[(size_t)up].velocity;
        o.firstBox = boxes.size();
        o.firstShape = shapes.size();
        Vec3 low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f};
        auto grow = [&](const Vec3& p, float reach, float height) {
            low = {std::min(low.x, p.x - reach), std::min(low.y, p.y), std::min(low.z, p.z - reach)};
            high = {std::max(high.x, p.x + reach), std::max(high.y, p.y + height), std::max(high.z, p.z + reach)};
        };
        for (size_t member : o.members) {
            SceneEntity& e = own.entities[member];
            e.hidden = hidden;
            const AssetDef* def = findAsset(e.asset);
            if (!def || def->kind == AssetKind::Group) continue;
            const WorldPlacement p = scene.placement(e, terrain);
            if (def->kind == AssetKind::Block) {
                BoxCollider box = sceneBlock(p);
                box.velocity = velocity;
                grow({(box.minX + box.maxX) * 0.5f, box.bottom, (box.minZ + box.maxZ) * 0.5f}, kBlockSize * 0.5f, box.top - box.bottom);
                if (e.solid && !hidden) boxes.push_back(box);
            } else if (def->kind == AssetKind::Shape || e.gridModel()) {
                const size_t first = shapes.size();
                const Vec3 size = e.bodySize() * p.scale;
                grow(p.position, std::max(size.x, size.z) * 0.5f, size.y);
                if (!e.solid || hidden) continue;
                sceneShape(e, (ShapeKind)def->sub, p, shapes);
                for (size_t s = first; s < shapes.size(); ++s) shapes[s].velocity = velocity;
            } else if (def->kind == AssetKind::Volume) {
                const Vec3 size = e.size * p.scale;
                grow(p.position, std::max(size.x, size.z) * 0.5f, size.y);
            } else {
                grow(p.position, 0.6f, 1.5f);
            }
        }
        o.boxCount = boxes.size() - o.firstBox;
        o.shapeCount = shapes.size() - o.firstShape;
        if (low.x > high.x) { // only groups: its own spot
            const WorldPlacement p = scene.placement(scene.entities[o.at], terrain);
            low = high = p.position;
        }
        o.center = (low + high) * 0.5f;
        o.radius = length(high - low) * 0.5f;
    }
}
