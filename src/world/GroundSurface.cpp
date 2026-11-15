#include "world/GroundSurface.h"

#include <algorithm>

#include "world/Grass.h"
#include "world/World.h"

Surface surfaceAt(const World& world, const Vec3& feet) {
    const Terrain& terrain = world.terrain();
    const float ground = terrain.heightAt(feet.x, feet.z);
    if (feet.y > ground + 0.15f) return Surface::Wood; // auf einem Stamm, Stumpf oder Bauteil
    if (terrain.isUnderWater(feet.x, feet.z)) return Surface::Water;
    const float shore = terrain.shoreDistance(feet.x, feet.z);
    if (shore > -0.5f && shore < 1.5f) return Surface::Mud; // nasser Uferstreifen

    // Berge (terrain.frag: ab 30 m über dem Tal): Schnee weit oben, Fels an Steilem, Geröll darunter, Matten
    const float slope = 1.0f - terrain.normalAt(feet.x, feet.z, 1.0f).y;
    if (ground > 30.0f) {
        if (ground > 1150.0f && slope < 0.45f) return Surface::Snow;
        if (slope > 0.38f || ground > 1000.0f) return Surface::Rock;
        if (slope > 0.2f && ground > 500.0f) return Surface::Gravel;
        if (ground > 650.0f) return Surface::Grass; // Bergmatten über der Baumgrenze
    } else if (slope > 0.45f) {
        return Surface::Rock;
    }
    // Talgrund und Wald: dieselbe Grasmaske wie Gras und Boden (world/Grass.h)
    const float occlusion = world.occlusion().sample(feet.x, feet.z);
    const GrassMask mask = grassMask(feet.x, feet.z, occlusion, world.seed());
    const float cover = mask.open * (0.08f + 0.92f * mask.light);
    if (cover > 0.3f) return Surface::Grass;
    return mask.light < 0.6f ? Surface::Leaves : Surface::Dirt;
}
