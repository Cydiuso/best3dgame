#pragma once

#include <random>
#include <vector>

#include "math/Math.h"
#include "renderer/LightData.h"
#include "renderer/MeshData.h"
#include "renderer/ParticleData.h"

class World;

// What hits look like (client only, visuals only): blood drops fly out of the hit figure in the hit direction and stay
// as stains on the ground, damage numbers rise above the hit one. Everything is triggered by the health in the snapshot
// (Game::onCombatSnapshot), which every client knows for every player – so all players see the same hits.
//
// Performance: drops and stains are small boxes that go into the dynamic mesh anew every frame (24 vertices each, at
// most kMaxDrops + kMaxSplats, i.e. under 13 000 vertices – comparable to a figure).
class CombatEffects {
public:
    // What the splinters are made of: blood (figures), wood with moss (forest creatures, trees), stone (rocks, ore)
    enum class Material { Blood, Wood, Stone };

    struct Number {
        Vec3  pos;     // start point above the head (m)
        int   amount;  // damage
        float age = 0; // s
        bool  killing; // the fatal hit (larger, golden)
        bool  mine;    // by the own player (the others show no numbers, only blood)
    };

    void reset(const World& world) { world_ = &world; clear(); }
    void clear();

    // Hit on the figure with foot point feet. direction = horizontal hit direction (from attacker to target).
    // mine: the own player hit (then with a damage number)
    void hit(const Vec3& feet, const Vec3& direction, int damage, bool killed, bool mine,
             Material material = Material::Blood);
    // Impact at a spot (axe into wood, pickaxe into stone, own hit on a figure): a short bright flash, sparks (stone:
    // many) and count splinters of the material in the hit direction
    void impact(const Vec3& at, const Vec3& direction, Material material, int count);
    // A shot: the flash at the mouth of the barrel (at, m) and a few sparks along direction, a short light
    void muzzle(const Vec3& at, const Vec3& direction);
    // Only the damage number (the blood already came predicted when the own axe hit)
    void number(const Vec3& feet, int damage, bool killed);

    void update(float dt);

    void appendBlood(MeshData& mesh) const;
    void appendParticles(std::vector<ParticleInstance>& out) const; // flashes and sparks (additively glowing)
    void appendLights(std::vector<PointLight>& out) const;          // the light of muzzle flashes
    const std::vector<Number>& numbers() const { return numbers_; }

    static constexpr float kNumberSeconds = 1.1f; // a number rises this long

private:
    struct Drop {
        Vec3  pos, vel;
        Vec3  size;  // half axes (m)
        float yaw;   // rotation about the vertical axis (stains)
        float life;  // s until disappearing
        bool  splat; // lies as a stain on the ground
        Vec3  color; // encoded as in the figure mesh (color + 2 * material)
    };
    struct Spark {
        Vec3  pos, vel;
        float life, maxLife; // s
        float size;          // m (half edge)
        Vec3  color;         // linear
    };

    struct Glow {
        Vec3  pos;
        float life; // s
    };

    const World*        world_ = nullptr;
    std::vector<Glow>   glows_;
    std::vector<Drop>   drops_;
    std::vector<Spark>  sparks_;
    std::vector<Number> numbers_;
    std::mt19937        rng_{4242};
};
