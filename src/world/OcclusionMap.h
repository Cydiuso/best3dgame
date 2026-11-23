#pragma once

#include <span>
#include <vector>

// Something that darkens the ground below it (e.g. tree crown)
struct Occluder {
    float x, z, radius;
};

// Grid with ambient occlusion over the terrain (1 = free, smaller = darker).
// Used jointly by the terrain mesh and the grass.
class OcclusionMap {
public:
    OcclusionMap(float halfSize, float spacing, std::span<const Occluder> occluders);

    int   stride() const { return stride_; }
    float at(int ix, int iz) const { return values_[(size_t)iz * stride_ + ix]; }
    float sample(float x, float z) const; // bilinearly interpolated

private:
    float              halfSize_;
    float              spacing_;
    int                stride_;
    std::vector<float> values_;
};
