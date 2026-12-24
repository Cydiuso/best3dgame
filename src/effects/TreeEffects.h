#pragma once

#include <cstdint>
#include <functional>
#include <random>
#include <utility>
#include <vector>

#include "math/Math.h"
#include "renderer/MeshData.h"
#include "renderer/TreeData.h"

class Felling;
class World;

// What felling looks like (client only): a hit makes the tree wobble briefly and chips fly, a felled tree tips over
// around the cut face (fall curve from Felling.h, i.e. exactly where its collision is), lies for kLogSeconds and then
// disappears – the stump remains. If a tree grows back, it visibly grows out of the ground.
// What is felled is decided by Felling; sync() aligns the display with it.
class TreeEffects {
public:
    // For sound: tree starts to fall (creaks) or hits the ground
    struct SoundEvent {
        enum class Kind : uint8_t { Creak, Crash } kind;
        Vec3  position; // trunk foot or spot where the crown hits (m)
        float height;   // tree height (m)
    };

    // After loading a world; heights = height of every tree in m (same order as World::trees)
    void reset(const World& world, std::vector<float> heights);
    // New session: all trees stand, no animations
    void clear();

    // Axe blow hits (fromYaw = view direction of the player)
    void hit(int tree, float fromYaw);
    // Tree falls in direction fallYaw and hits the ground at landing (Felling::fallOf). elapsed = seconds since felling;
    // negative: only that much later (so it only falls when the own axe hits)
    void fell(int tree, float fallYaw, float landing, float elapsed);
    // Axe blow on the lying trunk at spot at (chips towards the player, view direction fromYaw)
    void hitLog(int tree, const Vec3& at, float fromYaw);
    // Lying trunk was chopped up: it disappears immediately, its pieces fly out and stay briefly
    void clearLog(int tree, const Felling& felling);
    // Align the display with the state: felled ones without animation (e.g. after joining) immediately as a stump,
    // regrown ones grow
    void sync(const Felling& felling);

    void update(float dt);

    // Trees that currently look different (for FrameData::treeMotions)
    const std::vector<TreeMotion>& motions() const { return motions_; }
    // After update: where the trunk lies free (physics or server), draw it there – branches and leaves stay tipped
    void attachTrunks(const Felling& felling);
    // Wood chips as small blocks
    void appendChips(MeshData& mesh) const;
    // Lying pieces of trunks (Felling: which are still there) within 60 m around around; hidden: already picked up
    // (prediction)
    void appendBillets(MeshData& mesh, const Felling& felling, double now, const Vec3& around,
                       const std::function<bool(int, int)>& hidden) const;
    // Trees currently falling (for tests)
    int fallingCount() const;
    // Sound events created since the last call (clears the list)
    std::vector<SoundEvent> takeSoundEvents() { return std::exchange(soundEvents_, {}); }

private:
    enum class Phase : uint8_t { Standing, Shaking, Waiting, Falling, Lying, Felled, Growing };
    struct Anim {
        Phase phase = Phase::Standing;
        float tilt = 0, speed = 0; // tilt and angular velocity
        float yaw = 0;             // direction
        float target = 0;          // tilt at which it touches the ground
        float timer = 0;
        int   bounces = 0;
        bool  crownGone = false;   // broke apart at impact (only the trunk left)
        bool  audible = false; // fall was witnessed from the start (not only on joining) -> hear the impact
    };
    struct Chip {
        Vec3  pos, vel, axis;
        float angle, spin, life;
        Vec3  color;
        bool  resting;
        Vec3  half{0.0175f, 0.006f, 0.011f}; // half edge lengths (m): chip 3.5 x 1.2 x 2.2 cm, billet larger
        Vec3  endColor{-1, 0, 0};            // end faces (x), < 0: like color (pieces: light inside, bark outside)
        float until = -1;                    // > 0: stop drawing after this many s (flying billet lands)
        float age = 0;
    };
    void spawnChips(int tree, const Vec3& at, const Vec3& toward, int count);
    void breakCrown(int tree); // leaves and bark burst up where the crown hits

    void  rebuildMotions();
    void  emitSound(SoundEvent::Kind kind, int tree);

    const World*       world_ = nullptr;
    std::vector<float> heights_;
    std::vector<Anim>  anims_;
    std::vector<int>   active_; // trees with phase != Standing
    std::vector<TreeMotion> motions_;
    std::vector<Chip>  chips_;
    std::vector<SoundEvent> soundEvents_;
    std::mt19937       rng_{12345};
};
