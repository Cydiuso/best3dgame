#pragma once

#include <cstdint>
#include <map>
#include <random>
#include <vector>

#include "math/Math.h"
#include "renderer/ParticleData.h"
#include "rules/PlayerMovement.h"

// What vehicles (movement Drive) leave behind – client only, visuals only: smoke from the rear tires while the car
// slides sideways (a drift), dust behind it off the road, sparks out of the back while a boost lasts. Everything
// follows from the states of the vehicles, which every client knows for every player (place, motion, powers) – so all
// players see the same.
//
// Performance: soft sprites of the particle renderer (one instanced draw for all), at most kMaxPuffs; a vehicle that
// neither slides nor leaves the road emits nothing.
class VehicleEffects {
public:
    void clear();
    // One frame of a vehicle: slide = 0..1 how much it slides sideways, onRoad = it drives on a road of the map
    void track(uint32_t id, const PlayerState& state, float slide, bool onRoad, float dt);
    void update(float dt);
    void appendParticles(std::vector<ParticleInstance>& out) const;

private:
    static constexpr size_t kMaxPuffs = 400;
    struct Puff {
        Vec3  pos, vel;
        float life, maxLife; // s
        float size;          // m (half edge), grows while it lives
        Vec3  color;         // linear
        float alpha;
        bool  spark;         // glows (a boost) instead of drifting as smoke
        float seed;
    };
    struct Trail {
        float smoke = 0, dust = 0, sparks = 0; // puffs owed (rates add up over the frames)
    };
    void emit(const Puff& puff);

    std::vector<Puff>         puffs_;
    std::map<uint32_t, Trail> trails_;
    std::mt19937              rng_{9191};
};
