#include "world/GroundSurface.h"

#include <algorithm>

#include "world/Grass.h"
#include "world/World.h"

Surface surfaceAt(const World& world, const Vec3& feet) {
    const Terrain& terrain = world.terrain();
    const float ground = terrain.heightAt(feet.x, feet.z);
    if (feet.y > ground + 0.15f) return Surface::Wood; // on a trunk, stump or building piece
    if (terrain.isUnderWater(feet.x, feet.z)) return Surface::Water;
    const float shore = terrain.shoreDistance(feet.x, feet.z);
    if (shore > -0.5f && shore < 1.5f) return Surface::Mud; // wet shore strip

    // Mountains (terrain.frag: from 30 m above the valley): snow far up, rock on steep parts, scree below, alpine
    // meadows
    const float slope = 1.0f - terrain.normalAt(feet.x, feet.z, 1.0f).y;
    if (ground > 30.0f) {
        if (ground > 1150.0f && slope < 0.45f) return Surface::Snow;
        if (slope > 0.38f || ground > 1000.0f) return Surface::Rock;
        if (slope > 0.2f && ground > 500.0f) return Surface::Gravel;
        if (ground > 650.0f) return Surface::Grass; // alpine meadows above the tree line
    } else if (slope > 0.45f) {
        return Surface::Rock;
    }
    // Level ground, open and under plants: the same grass mask as grass and ground (world/Grass.h)
    const float occlusion = world.occlusion().sample(feet.x, feet.z);
    const GrassMask mask = grassMask(feet.x, feet.z, occlusion, world.seed());
    const float cover = mask.open * (0.08f + 0.92f * mask.light);
    if (cover > 0.3f && world.settings().grass) return Surface::Grass;
    return mask.light < 0.6f ? Surface::Leaves : Surface::Dirt;
}
