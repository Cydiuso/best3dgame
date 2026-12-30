#pragma once

// Models and loose pieces in the scene of a ground in depth (renderer/overlay/ReliefData.h): a model file of the project
// as a screen rune places it ("Draw model in depth"), and what a blast tears out of rock and models ("Draw ground
// fragments" while the ground is shown in depth). Purely visual.

#include <chrono>
#include <future>
#include <memory>
#include <unordered_map>
#include <vector>

#include "game/GroundDebris.h"
#include "math/Math.h"
#include "renderer/ModelData.h"
#include "renderer/overlay/ReliefData.h"
#include "world/PixelGround.h"

class Scene;

// A model of the project as meshes of the scene: what has the colors of its corners, and the parts whose material is
// called "image...", which show a picture (null: it has none)
struct ReliefModel {
    std::shared_ptr<const ReliefMesh> body, picture;
};
ReliefModel reliefModelOf(const ModelData& model);

// Where and how a model stands. Turned about its own origin: first stretched along its x, then pitch (about x), yaw
// (about y), roll (clockwise on the screen), then pressed flat along a direction of the screen
struct ReliefPose {
    Vec3  position;
    float size = 1, stretch = 1;
    float yaw = 0, pitch = 0, roll = 0;     // radians
    float squash = 0, squashDirection = 0;  // share lost along the direction (radians clockwise, 0 = along the width)
    bool  mirror = false;                   // left and right swapped
};
void placeRelief(ReliefInstance& instance, const ReliefPose& pose);

// The ground of pixels of a scene as a simple model of it (node "Draw the ground of a scene small"): the builder of the
// large ground makes it of a mask on a smaller scale, its colors are painted into the corners - a few thousand
// triangles, in metres of the scene around the middle of the ground at the height `level`. Built once in the background
class SceneBodies {
public:
    struct Look {
        float level = 0, depth = 16, stones = 9, roughness = 0.6f;
        uint32_t rock = 0xA88A63, rockLow = 0x6E5648, groove = 0x4A3630, cover = 0x6FA03A, coverDry = 0xA5A04A; // sRGB
        bool operator==(const Look&) const = default;
    };
    // Null as long as it is not done. wait: it is done when this returns
    std::shared_ptr<const ReliefMesh> bodyOf(const std::shared_ptr<const Scene>& scene, const Look& look, bool wait);

private:
    struct Body {
        std::shared_ptr<const Scene> scene;
        Look look;
        std::shared_ptr<const ReliefMesh> mesh;
        std::future<std::shared_ptr<const ReliefMesh>> job;
    };
    std::vector<Body> bodies_;
};

// Models strewn over the rock of a ground in depth: small plants, stones, icicles. Each piece of the body gets one more
// mesh with everything that stands on it, built once with that piece, so hundreds of plants cost one draw call - and go
// away with the rock a crater takes. Where one stands follows from the shape alone: the same for all players
class ReliefStrewer {
public:
    enum Place { Top = 1, Hanging = 2, Shade = 3, Waterline = 4, Front = 5 };
    struct Kind {
        std::shared_ptr<const ReliefMesh> mesh;
        Place place = Top;
        float density = 0;               // per m2 of rock that is such a place
        float smallest = 1, largest = 1; // sizes (1 = the metres of the model)
        int   seed = 0;
        float clusters = 0;              // 0 evenly .. 1 only in clusters some metres across
    };
    void add(Kind kind) { if (kind.mesh && kinds_.size() < 32) kinds_.push_back(std::move(kind)); }
    // Puts what was added since the last time into the scene. New pieces of rock (a crater, a new ground) are strewn in
    // the background - it takes milliseconds each - and the picture keeps the pieces it had until those are all grown
    // over, so nothing is ever bare. Pieces whose kinds changed keep their old plants until the new ones are there, and
    // are strewn anew at most twice a second. wait: all of it now (pictures of test runs)
    void strewOver(ReliefPicture& scene, bool wait = true);
    // New pieces of rock are still without their plants. Until they have them the picture keeps the pieces it had
    bool busy() const { return jobs_ > 0; }

private:
    std::shared_ptr<const ReliefMesh> strewn(const ReliefMesh& rock, float waterline) const;

    struct Built {
        uint64_t kinds = 0, building = 0; // what mesh, and the job, were strewn with
        int      unused = 0;
        std::shared_ptr<const ReliefMesh> mesh;
        std::future<std::shared_ptr<const ReliefMesh>> job;
    };
    std::chrono::steady_clock::time_point renewed_{}; // when pieces were last strewn anew for other kinds
    int jobs_ = 0;                                    // pieces without plants that are being strewn
    std::vector<ReliefLoose> shown_; // of the last picture in which all had them (layer 0: ReliefPicture::meshes)
    std::vector<ReliefLoose> next_;  // pieces being grown over, to be shown together
    std::vector<Kind> kinds_;                  // of this picture
    std::unordered_map<uint64_t, Built> built_; // by the number of the piece of rock
};

// The pieces of one blast in three dimensions: angular chunks cut from the rock that keep its material, and the triangles
// of printed models in clusters. The clock is that of the graph (GroundDebris::Impact)
class ReliefDebris {
public:
    // (after the loose parts of the body have become instances of the scene)
    void throwInto(ReliefPicture& scene, const PixelGround& ground, const GroundDebris::Impact& impact);
    void clear() { *this = {}; }

private:
    struct Piece {
        Vec3     rest, at, velocity, axis; // rest: where it was part of the body
        float    angle = 0, spin = 0, radius = 0.3f;
        uint32_t first = 0, count = 0;     // its indices in the mesh
        bool     rock = true;
    };
    void sample(const ReliefPicture& scene, const PixelGround& ground, const GroundDebris::Impact& impact);
    void step(const PixelGround& ground, float gravity, float depth);

    PixelGround before_;
    std::vector<ReliefInstance> bodies_; // of the ground as it was before
    std::shared_ptr<const ReliefMesh> mesh_;                // of all pieces, where they were
    std::vector<Piece> pieces_;
    float    event_ = 0;
    int      tick_ = 0;
    uint64_t sampled_ = 0;
};
