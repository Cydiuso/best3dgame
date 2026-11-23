#include "renderer/lighting/LightClusters.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace {
// Slices exponential between kNear and kFar: slice s begins at kNear * (kFar / kNear)^(s / kSlices)
const float kSlicesPerLog = (float)LightClusters::kSlices / std::log(LightClusters::kFar / LightClusters::kNear);

float sliceStart(int s) { return LightClusters::kNear * std::exp((float)s / kSlicesPerLog); }

// Tile number for a screen coordinate -1..1 (clamped)
int tileOf(float ndc, int tiles) { return std::clamp((int)std::floor((ndc * 0.5f + 0.5f) * (float)tiles), 0, tiles - 1); }
} // namespace

int LightClusters::sliceOf(float depth) const {
    if (depth <= kNear) return 0;
    return std::min((int)(std::log(depth / kNear) * kSlicesPerLog), kSlices - 1);
}

// Bounding boxes of the clusters in view space (only change with the field of view)
void LightClusters::updateBoxes(float tanX, float tanY) {
    if (tanX == boxesTanX_ && tanY == boxesTanY_) return;
    boxesTanX_ = tanX;
    boxesTanY_ = tanY;
    for (int s = 0; s < kSlices; ++s) {
        const float z0 = s == 0 ? 0.0f : sliceStart(s), z1 = sliceStart(s + 1);
        for (int ty = 0; ty < kTilesY; ++ty)
            for (int tx = 0; tx < kTilesX; ++tx) {
                // Tile edges as screen coordinates -1..1; point in view space = ndc * depth * tan
                const float x0 = (float)tx / kTilesX * 2.0f - 1.0f, x1 = (float)(tx + 1) / kTilesX * 2.0f - 1.0f;
                const float y0 = (float)ty / kTilesY * 2.0f - 1.0f, y1 = (float)(ty + 1) / kTilesY * 2.0f - 1.0f;
                Box& b = boxes_[(size_t)((s * kTilesY + ty) * kTilesX + tx)];
                b.lo = {std::min(x0 * z0, x0 * z1) * tanX, std::min(y0 * z0, y0 * z1) * tanY, z0};
                b.hi = {std::max(x1 * z0, x1 * z1) * tanX, std::max(y1 * z0, y1 * z1) * tanY, z1};
            }
    }
}

size_t LightClusters::build(const Camera& camera, float aspect, std::span<const PointLight> lights, void* out) {
    GpuPointLights& gpu = *static_cast<GpuPointLights*>(out);
    const Mat4 view = camera.view();
    const float tanY = std::tan(radians(camera.fovYDegrees) * 0.5f), tanX = tanY * aspect;
    updateBoxes(tanX, tanY);

    // Too many lights: keep the ones nearest to the camera (lights in the list are otherwise in arbitrary order)
    std::vector<const PointLight*> chosen;
    chosen.reserve(lights.size());
    for (const PointLight& l : lights) chosen.push_back(&l);
    if ((int)chosen.size() > kMaxLights) {
        std::ranges::nth_element(chosen, chosen.begin() + kMaxLights, {}, [&](const PointLight* l) {
            return length(l->position - camera.position) - l->radius;
        });
        chosen.resize(kMaxLights);
    }

    counts_.fill(0);
    droppedLinks_ = 0;
    lightCount_ = 0;
    for (const PointLight* l : chosen) {
        const uint8_t index = (uint8_t)lightCount_;
        float* g = gpu.lights[lightCount_++];
        g[0] = l->position.x, g[1] = l->position.y, g[2] = l->position.z, g[3] = l->radius;
        g[4] = l->color.x, g[5] = l->color.y, g[6] = l->color.z, g[7] = (float)l->shadow;

        // Position in view space (the camera looks along -z; depth = distance in front of the camera)
        const Vec3 c = transformPoint(view, l->position);
        const float depth = -c.z, r = l->radius;
        if (depth + r < 0.0f || depth - r > kFar) continue; // completely behind the camera or too far away
        const float zMin = std::max(depth - r, kNear * 0.5f), zMax = depth + r;

        // Rectangle on the screen that surely contains the sphere: the outermost point per side is the one with the
        // smallest distance (zMin) if it lies on this side, otherwise the farthest
        auto ndcRange = [&](float center, float tanHalf, int tiles, int& t0, int& t1) {
            const float hi = center + r, lo = center - r;
            const float ndcHi = hi / ((hi > 0 ? zMin : zMax) * tanHalf);
            const float ndcLo = lo / ((lo < 0 ? zMin : zMax) * tanHalf);
            t0 = tileOf(ndcLo, tiles);
            t1 = tileOf(ndcHi, tiles);
            return ndcHi >= -1.0f && ndcLo <= 1.0f; // otherwise completely beside the picture
        };
        int tx0, tx1, ty0, ty1;
        if (!ndcRange(c.x, tanX, kTilesX, tx0, tx1) || !ndcRange(c.y, tanY, kTilesY, ty0, ty1)) continue;
        const int s0 = sliceOf(std::max(depth - r, 0.0f)), s1 = sliceOf(depth + r);

        const Vec3 center{c.x, c.y, depth};
        for (int s = s0; s <= s1; ++s)
            for (int ty = ty0; ty <= ty1; ++ty)
                for (int tx = tx0; tx <= tx1; ++tx) {
                    const size_t ci = (size_t)((s * kTilesY + ty) * kTilesX + tx);
                    // Sphere against box: distance of the center to the nearest point of the box
                    const Box& b = boxes_[ci];
                    const float dx = std::max({b.lo.x - center.x, 0.0f, center.x - b.hi.x});
                    const float dy = std::max({b.lo.y - center.y, 0.0f, center.y - b.hi.y});
                    const float dz = std::max({b.lo.z - center.z, 0.0f, center.z - b.hi.z});
                    if (dx * dx + dy * dy + dz * dz > r * r) continue;
                    if (counts_[ci] >= kMaxPerCluster) {
                        ++droppedLinks_;
                        continue;
                    }
                    lists_[ci][counts_[ci]++] = index;
                }
    }

    // Lists one after the other in indices; per cluster start and count
    uint32_t next = 0;
    for (size_t ci = 0; ci < (size_t)kClusters; ++ci) {
        uint32_t n = counts_[ci];
        if (next + n > (uint32_t)kMaxIndices) {
            droppedLinks_ += (int)(next + n - (uint32_t)kMaxIndices);
            n = (uint32_t)kMaxIndices - next;
        }
        gpu.clusters[ci] = next | n << 24;
        for (uint32_t k = 0; k < n; ++k) gpu.indices[next + k] = lists_[ci][k];
        next += n;
    }

    gpu.view = view;
    gpu.frustum[0] = tanX;
    gpu.frustum[1] = tanY;
    gpu.frustum[2] = kSlicesPerLog;
    gpu.frustum[3] = kNear;
    gpu.counts[0] = (uint32_t)lightCount_;
    gpu.counts[1] = gpu.counts[2] = gpu.counts[3] = 0;
    // Only the used beginning of the index list has to go to the GPU
    return offsetof(GpuPointLights, indices) + next * sizeof(uint32_t);
}
