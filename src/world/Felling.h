#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "rules/Equipment.h" // ItemId
#include "rules/PlayerMovement.h" // LogCollider
#include "rules/Race.h"
#include "world/Trees.h"
#include "math/Math.h"

class World;

// Felling plants: rules and state of the trees – shared by server and game. What a plant takes and gives says its
// template (world/Plants.h), what a blow does says the item in the hand (blowPoints).
//
// Every tree stands or is felled (then a stump remains, and after PlantDef::regrow seconds it grows back). Every blow
// takes work points from the tree; it falls as soon as treeToughness() is reached. Whoever deals the last blow gets
// yieldOf() of the item the plant gives.
// Online only the server executes the blows (chop) and distributes the state (FellingMsg); the clients keep a copy
// (applyRemote). In the local game the game itself is the authority.
// Stumps keep the collision of the trunk (World::resolveCollision).
//
// Physics of a felled tree: it tips as a rigid rod about the cut face until trunk or crown hit the terrain (the landing
// angle depends on the slope). This fall curve is a function of the time since felling (fallTilt) – server, prediction
// and display compute the same, crown and trunk fall together. At the first impact (impactSeconds) they separate:
// branches and leaves spring out along the curve and stay without collision; the trunk alone becomes a rigid body
// (world/LogPhysics.h, Jolt) – bounces, rolls down the slope, bumps into trees, stumps, rocks and building pieces. Only
// the authority (server or local game) computes this physics and enters the pose (setLogPose); clients get it via
// LogsMsg and glide there (approachLogPoses). The lying trunk is an obstacle for movement (logs() -> MoveObstacles) and
// stays for kLogSeconds.

constexpr float  kChopReach = 2.0f;       // m from the body center to the trunk surface (the tool reaches this far in the picture)
constexpr float  kChopAim = 0.6f;         // radians: the trunk may lie this far beside the view direction
constexpr float  kChopInterval = 0.7f;    // s per axe blow (duration of the animation)
constexpr float  kChopImpact = 0.34f;     // s after the start of the blow the axe hits
constexpr double kNeverRegrows = 1e9;     // s, for a plant that does not grow back (PlantDef::regrow 0)
constexpr double kHitMemorySeconds = 60;  // s without a blow, then the tree is "whole" again
constexpr float  kStumpHeight = 0.45f;    // m at tree size 1, height of the cut face above the foot point
constexpr double kLogSeconds = 60;        // s, a felled trunk lies this long (obstacle), then it disappears
constexpr int    kLogChops = 3;           // blows until a lying trunk is chopped up (disappears immediately, its pieces fall)
// Billets (the pieces of a trunk): when chopping, billetCount() of them fall next to the trunk and stay for
// kBilletSeconds. You pick them up one by one (E), each gives PlantDef::pieceYield. Where a billet lies
// follows from tree, fall direction and number (billetSpot): per trunk only which ones are still there goes over the
// network (8 bits)
constexpr int    kMaxChopBillets = kMaxPlantPieces; // billets 0..7: from chopping the trunk
constexpr int    kCrownBilletFirst = 8;      // billets 8..9: from the crown, which breaks apart at impact
constexpr int    kMaxBillets = 10;
constexpr double kBilletSeconds = 5 * 60;  // s, then billets left lying disappear
constexpr float  kBilletFlight = 0.9f;     // s the billets fly out of the trunk before they lie
constexpr float  kBilletReach = 2.4f;      // m from the feet to the billet (like gathering by hand)
// Trees hit trees: a falling trunk (fall curve) or a rolling one (physics) gives a standing tree work points according
// to the force of the impact (kinetic energy in J). If that is enough, it falls along in the direction of the push
// (domino); otherwise the falling trunk gets stuck on it
constexpr float  kTrunkColliderHeight = 8.0f; // m: a standing trunk has collision up to this height (no trunk hits above it)
constexpr float  kJoulesPerWorkPoint = 350.0f; // J of impact energy per work point
constexpr float  kMinHitSpeed = 1.5f;        // m/s: trunks rolling slower do no damage
constexpr float  kKnockHeadStart = 0.6f;     // s: a knocked-over tree starts this far into its fall curve (momentum)
constexpr int    kMaxFallHits = 4;           // a falling trunk hits at most this many trees
constexpr float  kHangStep = 1.7f / 255.0f;  // radians: resolution of the hang angle in the network (Fall::hang)

// Angle (radians, 0 = standing) at which a tree hits the terrain in direction fallYaw
float landingTilt(const World& world, const Tree& tree, float fallYaw);
// Tilt seconds after felling; landed = already lies (after impact and bouncing back); speed = angular velocity
// (radians/s); impact = has touched the ground once already
float fallTilt(const Tree& tree, float landing, float seconds, bool* landed = nullptr, float* speed = nullptr,
               bool* impact = nullptr);

// Pose of a felled trunk: center of the cut face (its lower end, m) and rotation relative to the standing tree
// (identity = standing; the long axis is then the vertical axis)
struct LogPose {
    Vec3 base{};
    Quat turn{};
};
// Fixed dimensions of the trunk (physics and collision): length from the cut face and radii at the bottom and top (m)
struct LogShape {
    float length, bottomRadius, topRadius;
};
LogShape logShape(const Tree& tree);
// Center of the cut face of the standing tree
Vec3 logPivot(const Tree& tree);
// Rigid part of the trunk above the cut face as a chain of points (crooked as in the model), relative to logPivot and
// in the pose of the standing tree – rotated and moved with LogPose this gives the lying trunk
void logLocalPath(const World& world, const Tree& tree, std::vector<TrunkPoint>& out);
// Rotation for tipping by tilt (radians) in direction yaw (like a view angle)
Quat tiltTurn(float tilt, float yaw);

// Work points one blow does with this item in the hand by a player of this race (ItemDef::work times
// RaceDef::workPower, at least 1); 0 = it cannot fell anything
int blowPoints(ItemId tool, Race race);
int treeToughness(const PlantDef& plant, const Tree& tree); // work points until it falls (PlantDef::work by its size)
// Blows of that many points a tree still needs if it has already taken damage points
int hitsLeft(const PlantDef& plant, const Tree& tree, int damage, int points);
int yieldOf(const PlantDef& plant, Race race); // for felling it: PlantDef::yield and what the race gets on top
int billetCount(const PlantDef& plant, const Tree& tree);      // pieces of the chopped trunk, by size (at most 8)
int crownBilletCount(const PlantDef& plant, const Tree& tree); // 0..2 from the crown, by size
Vec3 billetHalf(const Tree& tree);             // half edge lengths of a billet (m; x = length)
// Where a billet appears (the physics takes over from there): position of its center, velocity (m/s), rotation
struct BilletStart {
    Vec3 pos, velocity;
    Quat turn;
};
// Resting spot of billet index of a trunk that lay with its lower end at (originX, originZ) in direction yaw when
// chopped (ground, rotation about the vertical axis)
struct BilletSpot {
    Vec3  pos;
    float yaw;
};
BilletSpot billetSpot(const World& world, int tree, float yaw, float originX, float originZ, int index);

// Distance from the body center to the trunk surface (horizontally)
float chopDistance(const Tree& tree, const Vec3& feet);

class Felling {
public:
    void   reset(size_t treeCount);
    size_t size() const { return trees_.size(); }

    // Per tree 1 = felled (for MoveObstacles::felled: only the stump of a felled one remains as an obstacle)
    std::span<const uint8_t> felledFlags() const { return felledFlags_; }
    bool  standing(int tree) const { return valid(tree) && !trees_[(size_t)tree].felled; }
    int   damage(int tree) const { return valid(tree) ? trees_[(size_t)tree].damage : 0; } // work points
    // Counter that increases with every change
    uint32_t revision() const { return revision_; }

    // Standing tree in front of the player within reach (the one the view points at most exactly); -1 if none
    int findTarget(const World& world, const Vec3& feet, float yaw) const;
    // Lying trunk in front of the player within reach (index of the tree); -1 if none
    int findLog(const World& world, const Vec3& feet, float yaw, double now) const;
    // Distance from the body center to the surface of the lying trunk (horizontally); very large if none lies there
    float logDistance(const World& world, int tree, const Vec3& feet, double now) const;
    // Does the trunk of this tree lie on the ground right now (hit the ground, not yet disappeared or chopped)?
    bool hasLog(int tree, double now) const;
    // Rigid part of the lying trunk (without crown) as one straight capsule from bottom to top; false if none lies
    // there
    bool logCapsule(const World& world, int tree, double now, LogCollider& out) const;
    // The same trunk as a chain of capsules along the crooked center line (appended to out); false if none lies there
    bool logSegments(const World& world, int tree, double now, std::vector<LogCollider>& out) const;

    // --- Authority (server or local game) ---
    // A blow of that many points (blowPoints) on a standing tree. Returns true if it falls from it; fallYaw = fall
    // direction (like the view direction of the player, i.e. away from the player).
    bool chop(const World& world, int tree, double now, float fallYaw, int points);
    // An impact (falling or rolling trunk) on a standing tree: damage in work points; if it falls from it, it tips in
    // direction pushYaw (with momentum, kKnockHeadStart). Returns true if it falls from it
    bool hitTree(const World& world, int tree, int damage, float pushYaw, double now);
    // Execute planned hits of falling trunks whose time has come (per tick); true if something changed
    bool applyFallHits(const World& world, double now);
    // Has the falling tree faller already hit this tree (or will it hit it)? The physics then does not count it again
    bool fallHits(int faller, int tree) const;
    // Trees felled by impacts since the last call (local game: start the fall animation)
    void takeKnocked(std::vector<uint16_t>& out) { out.swap(knocked_); knocked_.clear(); }
    // A blow on the lying trunk; returns true if it is chopped up by it (then it disappears immediately and
    // billetCount() billets lie next to it)
    bool chopLog(const World& world, int tree, double now);

    // --- Billets ---
    struct BilletPile {
        uint16_t tree;
        uint8_t  direction;    // direction of the trunk when chopped, like Fall::direction (the spots follow from it)
        uint16_t mask;         // bit i: billet i still lies there (0..7 from chopping, 8..9 from the crown)
        int16_t  dx = 0, dz = 0; // lower end of the trunk relative to the foot point of the tree (kBilletOriginStep m)
    };
    static constexpr float kBilletOriginStep = 0.05f; // m
    uint16_t billets(int tree) const { return valid(tree) ? trees_[(size_t)tree].billets : 0; }
    // Where billet index appears (from tree, fall or pose of the trunk when chopped – the same everywhere)
    BilletStart billetStart(const World& world, int tree, int index) const;
    // Pose of a billet (physics or server); false as long as none is known
    bool billetPose(int tree, int index, LogPose& out) const;
    void setBilletPose(int tree, int index, const LogPose& pose);            // authority
    void setBilletPoseTarget(int tree, int index, const LogPose& pose);      // client (LogsMsg)
    // Authority at impact: the crown breaks apart into crownBilletCount billets
    void spawnCrownBillets(const World& world, int tree, double now);
    // Spot of billet index of this tree (where its trunk lay when chopped)
    BilletSpot billetSpotOf(const World& world, int tree, int index) const;
    float      billetYawOf(int tree) const { return valid(tree) ? trees_[(size_t)tree].billetYaw : 0.0f; }
    Vec3       billetOrigin(const World& world, int tree) const; // lower end of the trunk when chopped (ground)
    // Since when the billets of this tree have been there (s; for drawing only after the flight)
    double  billetsSince(int tree) const { return valid(tree) ? trees_[(size_t)tree].billetsSince : 0.0; }
    void    piles(std::vector<BilletPile>& out) const; // all trunks with billets
    // Next billet in front of the player within reach: tree (or -1) and number
    int     findBillet(const World& world, const Vec3& feet, float yaw, int& index) const;
    // Authority: pick up a billet; false if it is not (no longer) there
    bool    takeBillet(int tree, int index);
    // Regrowth, forget old blows; returns true if something changed
    bool update(double now);
    // Felled trees with remaining time until regrowth (for saving)
    struct FelledTree {
        int    tree;
        double regrowIn; // s
    };
    std::vector<FelledTree> felledTrees(double now) const;
    void                    restoreFelled(int tree, double regrowIn, double now);

    // --- Synchronization over the network ---
    struct Damage {
        uint16_t tree;
        uint8_t  damage; // work points
    };
    struct Fall {
        uint16_t tree;
        uint8_t  direction; // 0..255 = 0..2π
        uint8_t  age;       // quarter seconds since felling (at most kLogSeconds)
        uint8_t  hang = 0;  // > 0: hangs on a tree, landing angle = hang * kHangStep (otherwise from the terrain)
    };
    // Felled trees (ascending), damaged trees, trees felled in the last seconds (with direction)
    void exportState(double now, std::vector<uint16_t>& felled, std::vector<Damage>& damaged, std::vector<Fall>& falls,
                     std::vector<BilletPile>& billets) const;
    // Takes over the server state for the trees first..end-1 (client); falls = fall direction and age of the lying
    // trunks
    void applyRemote(const World& world, double now, size_t first, size_t end, std::span<const uint16_t> felled,
                     std::span<const Damage> damaged, std::span<const Fall> falls, std::span<const BilletPile> billets);

    // --- Physics of felled trees ---
    // Fall direction (rounded as in the network) and time since felling; false if the fall is unknown (e.g. felled long
    // ago)
    bool fallOf(int tree, double now, float& yaw, float& landing, double& seconds) const;
    // Lying trunks as obstacles for movement (from impact until kLogSeconds)
    void logs(const World& world, double now, std::vector<LogCollider>& out) const;
    // Time from felling to the first impact (from then on the trunk is free); 0 if no fall is known
    float impactSeconds(int tree) const { return valid(tree) ? trees_[(size_t)tree].impactSeconds : 0.0f; }
    // Pose of the trunk along the fall curve (crown and trunk until impact)
    LogPose curvePose(const World& world, int tree, double now) const;
    // Pose of the free trunk (after impact, from the physics or the server); false as long as none is known
    bool logPose(int tree, LogPose& out) const;
    // Authority (physics): set the pose. Client: target from LogsMsg, approachLogPoses glides there (packets arrive
    // 20/s)
    void setLogPose(int tree, const LogPose& pose);
    void setLogPoseTarget(const World& world, int tree, const LogPose& pose, double now);
    void approachLogPoses(float dt);
    // Trunks that lie (for LogsMsg and the physics): trees with a fall, after impact, before kLogSeconds
    void lyingLogs(double now, std::vector<uint16_t>& out) const;
    // Fall direction of a just-felled tree (from exportState/FellingMsg)
    static float fallYawFromByte(uint8_t direction) { return (float)direction * (2.0f * kPi / 256.0f); }
    static uint8_t fallYawToByte(float yaw);

private:
    struct Life {
        bool   felled = false;
        int    damage = 0;  // work points since the last felling
        double since = 0;   // time of the last blow or of felling
        double regrow = kNeverRegrows; // s from felling until it stands again (authority)
        float  fallYaw = 0;
        float  landing = 0; // landing angle (radians)
        float  fallSeconds = 0; // duration of the fall until lying
        bool   hasFall = false; // fall direction and time known (otherwise no lying trunk)
        float  impactSeconds = 0; // duration until the first impact (from then on the trunk is free)
        int    logChops = 0;    // blows on the lying trunk (authority)
        uint16_t billets = 0;   // bit i: billet i still lies there
        double billetsSince = 0; // time of chopping
        float  billetYaw = 0;   // direction of the trunk when chopped
        float  billetDX = 0, billetDZ = 0; // its lower end relative to the foot point of the tree (m)
        bool   hasPose = false; // pose of the free trunk known
        LogPose pose;           // displayed and for the collision
        LogPose target;         // client: last from the server
        uint16_t billetPosed = 0; // bit i: pose of billet i known
        LogPose billetPose[kMaxBillets];
        LogPose billetTarget[kMaxBillets];
        // Authority: trees this falling trunk hits (time since felling, work points, push direction)
        struct FallHit {
            uint16_t tree;
            float    at;
            int      damage;
            float    yaw;
        };
        FallHit hits[kMaxFallHits];
        uint8_t hitCount = 0, hitsApplied = 0;
        uint8_t hang = 0; // like Fall::hang
    };
    LogPose poseOrCurve(const World& world, int tree) const; // pose of the trunk, otherwise at the landing angle
    void startFall(const World& world, int tree, float fallYaw, double since, uint8_t hang = 0);
    void fallTimes(const World& world, int tree); // impact and lying from the fall curve
    void planFallHits(const World& world, int tree);
    void fell(const World& world, int tree, float fallYaw, double since); // authority: falls now
    bool valid(int tree) const { return tree >= 0 && tree < (int)trees_.size(); }

    std::vector<Life> trees_;
    std::vector<uint8_t> felledFlags_;
    void syncFlags() {
        felledFlags_.resize(trees_.size());
        for (size_t i = 0; i < trees_.size(); ++i) felledFlags_[i] = trees_[i].felled ? 1 : 0;
    }
    uint32_t          revision_ = 0;
    std::vector<uint16_t> falling_; // authority: trees with hits not yet executed
    std::vector<uint16_t> knocked_;
};
