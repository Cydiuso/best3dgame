#pragma once

#include <cstdint>
#include <span>
#include <string_view>

#include "scene/Scene.h"

// Linked prefabs. A prefab is a set of objects kept as an asset of a project (logic/Project.h ProjectAsset, key
// "prefab": its text is a small scene). An instance in a scene is one object – a group – that names the prefab
// (SceneEntity::prefab = its path in the project) with the objects of the prefab below it. The scene file holds those
// objects too, so a scene alone is complete; SceneEntity::prefabStamp remembers which state of the prefab they are.
//
// When the prefab changes, every instance follows: syncPrefabs replaces what lies below an instance whose stamp is not
// that of the prefab. The editor does it for the open scene (opening it, changing a prefab), the server for the map
// of a match when it loads it – so a scene that was not opened since the prefab changed still plays with the new
// objects, and the clients get them with the map. Changes made inside an instance stay until then (they are local);
// "update the prefab from this instance" in the editor makes them the prefab.
struct PrefabSource {
    std::string_view path; // in the project, as SceneEntity::prefab names it
    std::string_view data; // the text of its objects
};

// Stamp of a state of a prefab (FNV-1a of its text; never 0)
uint32_t prefabStamp(std::string_view data);

// Replaces what lies below the object `root` by the objects of the prefab and notes its stamp there. false: the text
// cannot be read (nothing changed)
bool fillPrefabInstance(Scene& scene, uint32_t root, std::string_view data);

// Every instance whose prefab is among `prefabs` and has another stamp than the instance (force: every instance) is
// filled anew – also instances inside a prefab. An instance of a prefab that is not listed stays as it is. Returns
// how many were filled
int syncPrefabs(Scene& scene, std::span<const PrefabSource> prefabs, bool force = false);
