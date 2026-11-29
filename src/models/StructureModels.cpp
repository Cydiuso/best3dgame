// Built-in looks of structures that are building pieces (models/StructureModels.h).
#include "models/StructureModels.h"

#include <algorithm>
#include <cmath>

#include "math/Noise.h"
#include "models/ModelKit.h"
#include "world/Terrain.h"

namespace {

using namespace modelkit;

constexpr int kCloth = 0, kMetal = 2, kStone = 7, kGlow = 8;

Vec3 paint(uint32_t srgb, int material, float shade = 1.0f) {
    Vec3 c = linearColorFromHex(srgb) * std::clamp(shade, 0.0f, 1.0f);
    c.x += 2.0f * (float)material;
    return c;
}

// Post or log from bottom to top (octagonal), optionally pointed at the top
void addPost(MeshData& mesh, const Vec3& bottom, const Vec3& top, float radius, const Vec3& color, bool sharp) {
    const Xform t = frameAlong(bottom, top - bottom, Vec3{1, 0, 0});
    const float len = length(top - bottom);
    std::vector<Ring> rings = {{0.0f, radius, radius}, {len * (sharp ? 0.85f : 0.98f), radius * 0.95f, radius * 0.95f}};
    if (sharp) rings.push_back({len, 0.0f, 0.0f});
    else rings.push_back({len, radius * 0.7f, radius * 0.7f});
    addLoft(mesh, t, rings, color, 7);
}

bool edgeLook(StructureLook look) {
    return look == StructureLook::WoodWall || look == StructureLook::StoneWall || look == StructureLook::Door;
}
} // namespace

bool structureLookIsPiece(StructureLook look) {
    return look >= StructureLook::Floor && look <= StructureLook::Workbench;
}

void appendStructurePiece(MeshData& mesh, StructureLook look, const PieceSpot& spot, float wear, bool ghost, bool ok) {
    const float low = spot.low, high = spot.high;
    // The corner the model is built from: of its cell, or the start of its edge
    const bool   edge = edgeLook(look);
    const bool   alongX = spot.dir % 2 == 0;
    const float  x0 = spot.center.x - (edge && !alongX ? 0.0f : kGridSize * 0.5f);
    const float  z0 = spot.center.z - (edge && alongX ? 0.0f : kGridSize * 0.5f);
    // Base colors per state: damaged darker (as if charred or weathered)
    const float shade = 0.55f + 0.45f * std::clamp(wear, 0.0f, 1.0f);
    // Preview: everything in the same glow color
    auto col = [&](uint32_t srgb, int material, float s = 1.0f) {
        if (!ghost) return paint(srgb, material, s * shade);
        Vec3 c = linearColorFromHex(ok ? 0x5FE07A : 0xF05A4A) * 0.55f;
        c.x += 2.0f * (float)kGlow;
        return c;
    };
    const uint32_t seed = (uint32_t)((int)std::lround(x0 * 0.5f) * 7919 + (int)std::lround(z0 * 0.5f) * 104729 +
                                     (int)look * 13 + spot.dir);
    switch (look) {
    case StructureLook::Floor: {
        // Five planks across, surface just above the highest point; the frame reaches down
        const float top = high + 0.12f;
        for (int k = 0; k < 5; ++k) {
            const float a = x0 + 0.02f + (float)k * 0.4f, b = a + 0.37f;
            addBox(mesh, Xform{}, {a, low - 0.2f, z0 + 0.02f}, {b, top, z0 + kGridSize - 0.02f},
                   col(k % 2 ? 0x8A6440 : 0x7E5A38, kCloth, 0.9f + 0.1f * hashToUnit(k, (int)seed, 3)));
        }
        break;
    }
    case StructureLook::WoodWall:
    case StructureLook::Door: {
        auto at = [&](float t, float y, float off) { // t along the wall 0..2, off across
            return alongX ? Vec3{x0 + t, y, z0 + off} : Vec3{x0 + off, y, z0 + t};
        };
        const float top = high + 2.6f;
        if (look == StructureLook::WoodWall) {
            for (int k = 0; k < 7; ++k) { // vertical logs
                const float t = 0.15f + (float)k * 0.284f;
                const float h = top + 0.1f * hashToUnit(k, (int)seed, 5);
                addPost(mesh, at(t, low - 0.4f, 0), at(t, h, 0), 0.14f, col(k % 2 ? 0x6E4E30 : 0x7A5636, kCloth), true);
            }
            for (float y : {low + 0.6f, top - 0.6f}) // crossbeams
                addPost(mesh, at(0.0f, y, 0.16f), at(2.0f, y, 0.16f), 0.07f, col(0x5A3E26, kCloth), false);
        } else { // door: posts, lintel, plank door with iron bands
            for (float t : {0.08f, 1.92f})
                addPost(mesh, at(t, low - 0.4f, 0), at(t, top, 0), 0.12f, col(0x5A3E26, kCloth), false);
            addPost(mesh, at(0.0f, top - 0.1f, 0), at(2.0f, top - 0.1f, 0), 0.12f, col(0x5A3E26, kCloth), false);
            const Vec3 lo = at(0.22f, low, -0.06f), hi = at(1.78f, top - 0.25f, 0.06f);
            addBox(mesh, Xform{}, {std::min(lo.x, hi.x), lo.y, std::min(lo.z, hi.z)},
                   {std::max(lo.x, hi.x), hi.y, std::max(lo.z, hi.z)}, col(0x7E5A38, kCloth, 0.9f));
            for (float y : {low + 0.5f, top - 0.8f}) {
                const Vec3 a = at(0.22f, y, -0.08f), b = at(1.78f, y + 0.1f, 0.08f);
                addBox(mesh, Xform{}, {std::min(a.x, b.x), a.y, std::min(a.z, b.z)}, {std::max(a.x, b.x), b.y, std::max(a.z, b.z)},
                       col(0x3A3F46, kMetal));
            }
        }
        break;
    }
    case StructureLook::StoneWall: {
        // Three to four layers of blocks, offset; slightly different shades of gray
        const float top = high + 2.6f;
        const int rows = 5;
        const float rowH = (top - (low - 0.3f)) / (float)rows;
        for (int r = 0; r < rows; ++r) {
            const float y0 = low - 0.3f + (float)r * rowH;
            const float offset = r % 2 ? 0.25f : 0.0f;
            for (float t = -offset; t < 2.0f; t += 0.5f) {
                const float a = std::max(0.0f, t) + 0.02f, b = std::min(2.0f, t + 0.5f) - 0.02f;
                if (b <= a) continue;
                const float g = 0.85f + 0.2f * hashToUnit((int)(t * 10), r, (int)seed);
                const Vec3 lo = alongX ? Vec3{x0 + a, y0, z0 - 0.17f} : Vec3{x0 - 0.17f, y0, z0 + a};
                const Vec3 hi = alongX ? Vec3{x0 + b, y0 + rowH - 0.03f, z0 + 0.17f} : Vec3{x0 + 0.17f, y0 + rowH - 0.03f, z0 + b};
                addBox(mesh, Xform{}, lo, hi, col(0x8C877E, kStone, g));
            }
        }
        break;
    }
    case StructureLook::Palisade: {
        // Two rows of pointed stakes, tilted outwards (the same in all directions)
        for (int k = 0; k < 5; ++k)
            for (int row = 0; row < 2; ++row) {
                const float t = 0.25f + (float)k * 0.375f, off = 0.6f + 0.8f * (float)row;
                const float lean = row == 0 ? -0.35f : 0.35f;
                const Vec3 b = alongX ? Vec3{x0 + t, low - 0.3f, z0 + off} : Vec3{x0 + off, low - 0.3f, z0 + t};
                const Vec3 tip = b + (alongX ? Vec3{0, high - low + 1.9f, lean} : Vec3{lean, high - low + 1.9f, 0});
                addPost(mesh, b, tip, 0.08f, col(k % 2 ? 0x7A5636 : 0x6E4E30, kCloth), true);
            }
        break;
    }
    case StructureLook::Workbench: {
        const float cx = x0 + kGridSize * 0.5f, cz = z0 + kGridSize * 0.5f;
        const Xform t{rotY((float)spot.dir * kPi * 0.5f), {cx, high, cz}};
        addBox(mesh, t, {-0.8f, 0.82f, -0.4f}, {0.8f, 0.92f, 0.4f}, col(0x8A6440, kCloth)); // top
        for (float sx : {-0.7f, 0.7f})
            for (float sz : {-0.3f, 0.3f})
                addBox(mesh, t, {sx - 0.05f, low - high - 0.2f, sz - 0.05f}, {sx + 0.05f, 0.82f, sz + 0.05f},
                       col(0x5A3E26, kCloth));
        addBox(mesh, t, {-0.7f, 0.3f, -0.3f}, {0.7f, 0.36f, 0.3f}, col(0x6E4E30, kCloth)); // shelf
        addBox(mesh, t, {-0.5f, 0.92f, -0.2f}, {-0.1f, 1.02f, 0.1f}, col(0x8C877E, kStone)); // grindstone
        addBox(mesh, t, {0.2f, 0.92f, 0.05f}, {0.6f, 0.95f, 0.12f}, col(0x9AA3AD, kMetal));  // saw
        break;
    }
    default: break; // (the crystal and the bed: models/MonsterModel.h)
    }
}
