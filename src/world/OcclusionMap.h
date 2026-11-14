#pragma once

#include <span>
#include <vector>

// Etwas, das den Boden darunter abdunkelt (z. B. Baumkrone)
struct Occluder {
    float x, z, radius;
};

// Gitter mit Umgebungsverdeckung über dem Gelände (1 = frei, kleiner = dunkler).
// Wird vom Gelände-Mesh und vom Gras gemeinsam benutzt.
class OcclusionMap {
public:
    OcclusionMap(float halfSize, float spacing, std::span<const Occluder> occluders);

    int   stride() const { return stride_; }
    float at(int ix, int iz) const { return values_[(size_t)iz * stride_ + ix]; }
    float sample(float x, float z) const; // bilinear interpoliert

private:
    float              halfSize_;
    float              spacing_;
    int                stride_;
    std::vector<float> values_;
};
