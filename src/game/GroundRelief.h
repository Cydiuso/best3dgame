#pragma once

// Builds the body of a ground of pixels in depth (renderer/overlay/ReliefData.h) from its solid pixels: big angular
// boulders that are cut exactly where the mask of the rules is solid, a carpet of blades and strands on them (both:
// game/ReliefRock), and models in the places of the printed pictures. Purely visual and the same for all players:
// everything follows from the mask and fixed random numbers (only that rock was torn open lately is known just to those
// who saw it happen, like the pieces that fly).
//
// Pieces that came loose from the ground (world/GroundPieces.h), and those that have become ground again, are bodies of their
// own beside it (loose()). The ground without a piece and the piece itself always appear in the same picture.
//
// It is built in tiles of 8 x 8 m on other threads; a crater builds only the tiles around it anew, and the old ones are
// shown until the new ones are done (a few hundredths of a second). Another look or a mostly new ground builds all of it
// in the background and takes the place of the old body as a whole, never half of each.

#include <array>
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "renderer/ModelData.h"
#include "renderer/overlay/ReliefData.h"
#include "world/PixelGround.h"

class PieceMotion;

class GroundRelief {
public:
    GroundRelief();
    ~GroundRelief();
    struct Look { // what the shape depends on (another one: all of it is built anew)
        float depth = 5, bulge = 1.2f; // m behind and in front of the plane
        float plates = 1.6f;           // m, width of the larger stones (half as large to a little larger, twice as long)
        float roughness = 0.6f;        // 0..1, how far the stones stand out and how deep the gaps between them are
        float lean = 32;               // degrees, how steep the long axis of the stones is
        float overhang = 0.5f;         // m, how far what grows on top hangs down in front
        float blades = 45;             // per square metre of open ground
        float bladeHeight = 0.4f;      // m
        float leaves = 14;             // strands per square metre of the hanging edge
        uint32_t bladeColor = 0x6FA82E, leafColor = 0x4E8A2C; // sRGB
        std::string models;            // file of the model of a printed picture, "#" stands for its number; empty: none
        float modelHeight = 0;         // m, height of the cell the models were made for (0: as large as they are)
        // What the rules have built of the ground (PixelGround::skin): its shape and what grows on it. All rock: nothing of it
        struct Skin {
            ReliefSkin::Pattern pattern = ReliefSkin::Rock;
            float blockWidth = 1.5f, blockHeight = 0.7f, roughness = 0.6f, cover = 0.5f, blades = 0, leaves = 0;
            bool operator==(const Skin&) const = default;
        };
        std::array<Skin, kReliefSkins> skins{};
        float backDistance = 2.6f;     // m: the wall behind stands so far behind the plane
        int   built = 0;               // pictures from this number on are built during a match: whatever comes to lie on
                                       // one, it stays its model (0: none)
        bool operator==(const Look&) const = default;
    };
    using ModelSource = std::function<ModelData(const std::string& file)>;

    // Up to date with the ground as far as it is built. wait: only return when all of it is (pictures of test runs, a
    // game without a loading screen). background: the first build of a ground may still be under way when this returns
    // (then nothing is returned until it is whole). motion: where the loose pieces are shown (the pictures printed on one
    // that has become ground wait until it has arrived there)
    const std::vector<std::shared_ptr<const ReliefMesh>>& update(const PixelGround& ground, const Look& look,
                                                                 const ModelSource& models, bool wait, bool background = false,
                                                                 const PieceMotion* motion = nullptr);
    // What belongs to the meshes update() returned but moves: loose pieces, and what has become ground elsewhere
    const std::vector<ReliefLoose>& loose() const { return looseShown_; }
    bool ready() const { return shownWhole_; } // the body of this ground has been returned whole at least once
    // Pieces of the body that takes the place of the shown one in some pictures: a few more with every update, so that
    // not all of them (100 MB) go to the GPU in the one picture that shows them first
    const std::vector<std::shared_ptr<const ReliefMesh>>& coming() const { return coming_; }
    // Most of the ground is other than before (another map) and its body is not done: what update() returns is that of
    // the old one, which must not be drawn with what has moved to the new one
    bool replacing() const { return replacing_; }
    // How far the first body of this ground, or the one that takes its place, is built and handed on: 0..1
    float progress() const;
    // Before another ground takes the place of this one
    void clear();
    unsigned threads = 0; // to build with, as if the processor had so many (0: as many as it has; tests)

    struct Cover { // a printed picture a model stands in for
        GroundStamp          stamp;
        std::vector<uint8_t> own;         // per pixel of its cell: 1 = shown by the model, 0 = rock (or nothing)
        uint64_t             seen = 0;    // state of the ground there when own was last looked at
        uint32_t             version = 0; // counts the changes of own
        int                  foot = 0;    // so many rows of its foot are rock
    };
    using Covers = std::vector<Cover>;

    // What was solid when the island was first seen: what is gone since was torn away, and the rock there is fresh
    struct Whole {
        int chunkCols = 0;
        std::vector<uint64_t> rows; // of the chunks, PixelGround::kChunk each
        bool at(int c, int r) const {
            return rows[(size_t)(r / PixelGround::kChunk * chunkCols + c / PixelGround::kChunk) * PixelGround::kChunk + (size_t)(r % PixelGround::kChunk)] >> (c % PixelGround::kChunk) & 1;
        }
    };

private:
    // Notes what is solid in the chunks that changed; the state of the ground counts as whole while an island is made
    // True when much was added (a build of the whole). base: what is solid and lies where it was in the map
    bool remember(const PixelGround& ground, const std::vector<uint64_t>& held, const std::vector<uint64_t>& base);

    struct Tile {
        uint64_t wanted = 0, building = 0, shown = 0; // hash of what it was built from
        bool awaited = false; // part of the build of the whole that is not done yet
        bool outdated = false; // its job was begun before that build: it does not count
        std::shared_ptr<const ReliefMesh> mesh;
        std::future<std::shared_ptr<const ReliefMesh>> job;
    };
    template <class F> void everyTile(F&& fn); // of the three lists
    bool shows() const { return !meshes_.empty() || !looseShown_.empty(); }
    void leave(Tile& tile);                   // its job, if any, ends by itself
    // Which bodies of loose pieces there are to build; true if pieces came loose or became ground
    bool planLoose(const PixelGround& ground, const Covers& before);

    struct Loose; // (GroundRelief.cpp)
    std::unique_ptr<Loose>    loose_;
    std::vector<ReliefLoose>  looseShown_;
    std::vector<std::future<std::shared_ptr<const ReliefMesh>>> left_; // jobs nobody waits for any more
    bool arriving_ = false;    // the next picture has printed pictures of pieces that must have arrived first
    std::vector<Tile> tiles_;  // of the rock
    std::vector<Tile> prints_; // one per printed picture
    std::vector<std::shared_ptr<const ReliefMesh>> meshes_; // of all, not the empty ones
    std::vector<std::shared_ptr<const ReliefMesh>> coming_;
    bool     handing_ = false; // a new whole is done and goes to the GPU piece by piece
    std::unordered_map<std::string, std::shared_ptr<const ModelData>> models_;
    std::vector<GroundStamp> stamps_;
    std::shared_ptr<const Covers> covers_ = std::make_shared<const Covers>(); // read by the builders
    std::shared_ptr<const PixelGround> snapshot_; // the ground they read, while there is something to build
    std::shared_ptr<const Whole> whole_;          // read by the builders
    std::vector<uint64_t> held_;                  // hash of what the chunks held when whole_ was last looked at
    std::vector<std::pair<std::shared_ptr<const PixelGround::SkinChunk>, uint64_t>> skins_; // per chunk, with its hash (empty: none)
    std::vector<uint64_t> solid_;                 // what is solid now, as Whole::rows
    int      making_ = 0;                         // calls left in which what goes was never there
    size_t   turnover_ = 0;                       // pixels that came or went while making_
    bool     replacing_ = false;
    size_t   parts_ = 0;                          // tiles and pictures the last build of the whole began with
    Look     look_;
    std::chrono::steady_clock::time_point lookTaken_{}; // when look_ was last replaced
    uint64_t lookCount_ = 0; // counts the looks: part of what a tile is built from
    bool     whole_wanted_ = false; // a build of (nearly) all of it: shown only when all is done
    bool     shownWhole_ = false;
    bool     changed_ = false; // tiles are done that meshes_ does not have yet
    std::chrono::steady_clock::time_point firstAsked_{}; // of this ground (for the log)
    std::chrono::steady_clock::time_point wholeAsked_{}; // of the last build of the whole (for the log)
    uint64_t changes_ = 0;
    int      width_ = 0, height_ = 0;
    bool     pending_ = false;
};
