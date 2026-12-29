#include "logic/Project.h"
#include "models/GltfFile.h"
#include "models/ImportedModels.h"
#include "renderer/ModelMotion.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <cstdlib>

namespace {
void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

bool near(Vec3 a, Vec3 b) { return length(a - b) < 0.0001f; }

// One triangle shared by a housing and two overlapping materials on a child rotor.
// The parent's rotation turns the child's +Z axis into +X.
constexpr std::string_view fixture = R"({
    "asset":{"version":"2.0"},
    "buffers":[{"byteLength":48,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA/wAA/wD/AP8AAP//"}],
    "bufferViews":[{"buffer":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":12}],
    "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},
                 {"bufferView":1,"componentType":5121,"normalized":true,"count":3,"type":"VEC4"}],
    "materials":[{"alphaMode":"BLEND"},{"extras":{"b3dSurface":"skin"}}],
    "meshes":[{"primitives":[{"attributes":{"POSITION":0},"material":1}]},
              {"primitives":[{"attributes":{"POSITION":0},"material":0},
                             {"attributes":{"POSITION":0,"COLOR_0":1},"material":1}]}],
    "nodes":[{"mesh":0,"children":[1],"translation":[1,2,0],"rotation":[0,0.70710678,0,0.70710678]},
             {"mesh":1,"translation":[0,0,3],"extras":{"b3dSpin":{"axis":[0,0,2],"rpm":-30}}}]
})";
}

int main() {
    Project project;
    project.exampleDir = std::filesystem::temp_directory_path() / "best3dgame-model-motion";
    std::filesystem::create_directories(project.exampleDir / "models");
    std::ofstream(project.exampleDir / "models" / "fixture.glb", std::ios::binary) << fixture;
    const std::string files[]{"fixture.glb"};
    auto imported = loadProjectModels({}, files, &project);
    std::filesystem::remove_all(project.exampleDir);
    check(imported.size() == 1 && imported[0].spins.size() == 1, "Missing spin");
    auto& source = imported[0];
    check(near(source.spins[0].pivot, {4,2,0}) && near(source.spins[0].axis, {1,0,0}), "Child transform lost");
    const auto& green = source.vertices[source.nodes[1].vertex + 1].color;
    check(near(green, {2,1,0}), "Linear tint affected the lighting class");

    ModelMotion motion;
    std::vector<ModelData> models(1); // (one that is not loaded: its place stays)
    models.push_back(std::move(source));
    models.emplace_back();
    auto upload = motion.prepare(models, 0);
    const size_t base = 1;
    check(upload.draws.size() == base + 3 && (size_t)motion.slot((ModelId)(base+1)) == base+2, "Unstable slot");
    const auto& body = *upload.draws[base].mesh;
    const auto& wheel = *upload.draws[base+1].mesh;
    check(body.indices.size() == 3 && wheel.indices.size() == 6 && wheel.parts.size() == 2 &&
          wheel.shadowIndexCount() == 3, "Incorrect grouping or shadow range");
    check(near(wheel.vertices[0].position, {}) && near(wheel.vertices[2].position, {0,1,0}), "Incorrect pivot");
    check(models[base].indices.size() == 9, "Picking mesh modified");

    ModelInstance parent{.model = (ModelId)base, .position = {2,3,4}, .yaw = .8f, .scale = 2,
                         .turn = quatFromAxisAngle({0,0,1}, .4f)};
    auto world = [&](Vec3 p) { return parent.position + rotate(modelRotation(parent), p * parent.scale); };
    for (float time : {.5f, 62.5f, 3600.5f}) {
        auto parts = motion.place({&parent, 1}, time);
        check(parts.size() == 2 && near(parts[0].position, parent.position), "Stationary body moved");
        check(near(parts[1].position, world({4,2,0})), "Instance transform lost");
        check(near(parts[1].position + rotate(modelRotation(parts[1]), {0,2,0}), world({4,2,-1})),
              "Incorrect rotation after a quarter turn");
    }

    // Editor uploads new grid sizes without re-sending the source models.
    ModelData grid;
    grid.gridOf = (int)base + 1;
    auto suffix = motion.prepare({&grid, 1}, base+2);
    check(suffix.first == base+3 && suffix.draws[0].gridSource == (int)base+2, "Wrong grid source after split");
    check(motion.place({&parent, 1}, 0).size() == 2, "Prefix discarded");
    auto replacement = motion.prepare({}, base);
    check(replacement.first == base && motion.slot((ModelId)base) == (ModelId)UINT32_MAX, "Stale slots");
    std::string broken(fixture), error;
    broken.replace(broken.find("[0,0,2]"), 7, "[0,0,0]");
    check(!loadGltf({}, error, broken) && error.find("b3dSpin") != std::string::npos, "Accepted zero axis");
    std::puts("Model motion checks passed");
}
