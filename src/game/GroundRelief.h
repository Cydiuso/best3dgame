#pragma once

// Builds the body of a ground of pixels in depth (renderer/overlay/ReliefData.h) from its solid pixels: rounded rock
// that is cut exactly where the mask of the rules is solid, plates and grooves in it, blades and leaves on its edges, and
// models in the places of the printed pictures. Purely visual and the same for all players: everything follows from the
// mask and fixed random numbers.
//
// It is built in tiles of 8 x 8 m on other threads; a crater builds only the tiles around it anew, and the old ones are
// shown until the new ones are done (a few hundredths of a second).

#include <functional>
#include <future>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "renderer/ModelData.h"
#include "renderer/overlay/ReliefData.h"
#include "world/PixelGround.h"

class GroundRelief {
public:
    struct Look { // what the shape depends on (another one: all of it is built anew)
        float depth = 5, bulge = 1.2f; // m behind and in front of the plane
        float plates = 1.6f;           // m, width of a stone plate
        float roughness = 0.6f;        // 0..1, how far the plates stand out
        float overhang = 0.5f;         // m, how far what grows on top hangs down in front
        float blades = 45;             // per square metre of open ground
        float bladeHeight = 0.4f;      // m
        float leaves = 14;             // per square metre of the hanging edge
        uint32_t bladeColor = 0x6FA82E, leafColor = 0x4E8A2C; // sRGB
        std::string models;            // file of the model of a printed picture, "#" stands for its number; empty: none
        float modelHeight = 0;         // m, height of the cell the models were made for (0: as large as they are)
        bool operator==(const Look&) const = default;
    };
    using ModelSource = std::function<ModelData(const std::string& file)>;

    // Up to date with the ground as far as it is built. wait: only return when all of it is (pictures of test runs)
    const std::vector<std::shared_ptr<const ReliefMesh>>& update(const PixelGround& ground, const Look& look,
                                                                 const ModelSource& models, bool wait);
    // Before another ground takes the place of this one
    void clear();

    struct Cover { // a printed picture a model stands in for
        GroundStamp          stamp;
        std::vector<uint8_t> own;         // per pixel of its cell: 1 = shown by the model, 0 = rock (or nothing)
        uint64_t             seen = 0;    // state of the ground there when own was last looked at
        uint32_t             version = 0; // counts the changes of own
    };
    using Covers = std::vector<Cover>;

private:
    struct Tile {
        uint64_t wanted = 0, building = 0, shown = 0; // hash of what it was built from
        std::shared_ptr<const ReliefMesh> mesh;
        std::future<std::shared_ptr<const ReliefMesh>> job;
    };
    std::vector<Tile> tiles_;  // of the rock
    std::vector<Tile> prints_; // one per printed picture
    std::vector<std::shared_ptr<const ReliefMesh>> meshes_; // of all, not the empty ones
    std::unordered_map<std::string, std::shared_ptr<const ModelData>> models_;
    std::vector<GroundStamp> stamps_;
    std::shared_ptr<const Covers> covers_ = std::make_shared<const Covers>(); // read by the builders
    std::shared_ptr<const PixelGround> snapshot_; // the ground they read, while there is something to build
    Look     look_;
    uint64_t changes_ = 0;
    int      width_ = 0, height_ = 0;
    bool     pending_ = false;
};
