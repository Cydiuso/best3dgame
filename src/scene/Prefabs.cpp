#include "scene/Prefabs.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

uint32_t prefabStamp(std::string_view data) {
    uint32_t hash = 2166136261u;
    for (const char c : data) {
        if (c == '\r') continue; // (the same on every system, whatever its line ends)
        hash = (hash ^ (uint8_t)c) * 16777619u;
    }
    return hash ? hash : 1;
}

bool fillPrefabInstance(Scene& scene, uint32_t root, std::string_view data) {
    if (!scene.find(root)) return false;
    std::string           error;
    std::optional<Scene>  clip = Scene::parse(data, {}, error);
    if (!clip) return false;
    std::vector<uint32_t> below; // (found first: isAncestor walks the list that is being changed)
    for (const SceneEntity& e : scene.entities)
        if (scene.isAncestor(root, e.id)) below.push_back(e.id);
    std::erase_if(scene.entities, [&](const SceneEntity& e) { return std::ranges::find(below, e.id) != below.end(); });
    // The objects of the prefab get new numbers; its top ones lie right below the instance
    std::vector<std::pair<uint32_t, uint32_t>> numbers; // in the prefab -> in the scene
    uint32_t next = scene.nextId();
    for (const SceneEntity& e : clip->entities) numbers.push_back({e.id, next++});
    auto numberOf = [&](uint32_t id) {
        for (const auto& [from, to] : numbers)
            if (from == id) return to;
        return root;
    };
    for (SceneEntity e : clip->entities) {
        e.parent = e.parent == 0 ? root : numberOf(e.parent);
        e.id = numberOf(e.id);
        scene.entities.push_back(std::move(e));
    }
    scene.find(root)->prefabStamp = prefabStamp(data);
    return true;
}

int syncPrefabs(Scene& scene, std::span<const PrefabSource> prefabs, bool force) {
    int filled = 0;
    // Instances inside a prefab come with its objects: a few passes, until nothing is left to fill (a prefab that
    // contains itself would never end – an instance below one of the same prefab is left alone)
    for (int pass = 0; pass < 4; ++pass) {
        std::vector<uint32_t> roots;
        for (const SceneEntity& e : scene.entities) {
            if (e.prefab.empty()) continue;
            bool inside = false;
            int guard = 0;
            for (const SceneEntity* up = scene.find(e.parent); up && !inside && guard < 1000; up = scene.find(up->parent), ++guard)
                inside = up->prefab == e.prefab;
            if (!inside) roots.push_back(e.id);
        }
        bool any = false;
        for (const uint32_t id : roots) {
            const SceneEntity* e = scene.find(id);
            if (!e) continue; // (it lay in an instance that was just filled anew)
            const auto source = std::ranges::find_if(prefabs, [&](const PrefabSource& p) { return p.path == e->prefab; });
            if (source == prefabs.end()) continue;
            if (!(force && pass == 0) && e->prefabStamp == prefabStamp(source->data)) continue;
            if (fillPrefabInstance(scene, id, source->data)) {
                ++filled;
                any = true;
            }
        }
        if (!any) break;
    }
    return filled;
}
