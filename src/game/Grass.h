#pragma once

#include <cstdint>

#include "renderer/GrassData.h"

class OcclusionMap;
class Terrain;

// Verteilt Grasbüschel im Quadrat -halfSize..halfSize, in Chunks sortiert.
// Lichtere und dichtere Stellen, kein Gras im Wasser oder auf dem Uferschlamm.
GrassData generateGrass(const Terrain& terrain, const OcclusionMap& occlusion, float halfSize, uint32_t seed);
