#include "world/OcclusionMap.h"

#include <algorithm>
#include <cmath>

OcclusionMap::OcclusionMap(float halfSize, float spacing, std::span<const Occluder> occluders)
    : halfSize_(halfSize),
      spacing_(spacing),
      stride_((int)(2.0f * halfSize / spacing) + 1),
      values_((size_t)stride_ * stride_, 1.0f) {
    const int cells = stride_ - 1;
    for (const Occluder& o : occluders) {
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
                    v = std::min(v, std::lerp(0.45f, 1.0f, d * d));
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
