#include "world/OcclusionMap.h"

#include <algorithm>
#include <cmath>

#include "math/Noise.h"

OcclusionMap::OcclusionMap(float halfSize, float spacing, std::span<const Occluder> occluders)
    : halfSize_(halfSize),
      spacing_(spacing),
      stride_((int)(2.0f * halfSize / spacing) + 1),
      values_((size_t)stride_ * stride_, 1.0f) {
    // Jede Krone nimmt einen Teil des Lichts weg, überlappende Kronen zusammen mehr (multipliziert): ein frei
    // stehender Baum gibt nur einen kleinen, hellen Schatten-Kern, unter einer Gruppe wird es weiträumig dunkel.
    // Wie stark, schwankt je Baum (lichte und dichte Kronen). Zum Rand hin glockenförmig weich auslaufend.
    const int cells = stride_ - 1;
    for (const Occluder& o : occluders) {
        const float strength = 0.3f + 0.15f * hashToUnit((int32_t)std::floor(o.x * 10.0f), (int32_t)std::floor(o.z * 10.0f), 77);
        int x0 = std::max(0, (int)std::floor((o.x - o.radius + halfSize) / spacing));
        int x1 = std::min(cells, (int)std::ceil((o.x + o.radius + halfSize) / spacing));
        int z0 = std::max(0, (int)std::floor((o.z - o.radius + halfSize) / spacing));
        int z1 = std::min(cells, (int)std::ceil((o.z + o.radius + halfSize) / spacing));
        for (int iz = z0; iz <= z1; ++iz)
            for (int ix = x0; ix <= x1; ++ix) {
                float px = -halfSize + ix * spacing, pz = -halfSize + iz * spacing;
                float d = std::hypot(px - o.x, pz - o.z) / o.radius;
                if (d < 1.0f) {
                    float& v = values_[(size_t)iz * stride_ + ix];
                    const float bell = (1.0f - d * d) * (1.0f - d * d);
                    v = std::max(v * (1.0f - strength * bell), 0.3f);
                }
            }
    }
}

float OcclusionMap::sample(float x, float z) const {
    const float maxIndex = (float)(stride_ - 1) - 0.001f;
    float fx = std::clamp((x + halfSize_) / spacing_, 0.0f, maxIndex);
    float fz = std::clamp((z + halfSize_) / spacing_, 0.0f, maxIndex);
    int ix = (int)fx, iz = (int)fz;
    float tx = fx - (float)ix, tz = fz - (float)iz;
    return std::lerp(std::lerp(at(ix, iz), at(ix + 1, iz), tx), std::lerp(at(ix, iz + 1), at(ix + 1, iz + 1), tx), tz);
}
