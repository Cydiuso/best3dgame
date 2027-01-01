#pragma once

// The rock of a ground in depth and what grows on it: one tile of it at a time, on any thread (game/GroundRelief hands
// the tiles out and keeps them).
//
// The body is a union of big angular boulders - convex blocks of a few flat faces, long along one or two diagonals, on a
// jittered lattice that covers the plane and runs on behind it - over a core that closes the gaps between them, cut by
// the solid pixels of the mask. Its surface is found in a lattice of cells (dual contouring): every edge of the lattice
// that passes the surface knows which flat face it met, so faces stay flat, their edges sharp, and a corner of a face
// knows how far it is to the next edge or gap. The shader needs no more than that to paint them.

#include <cstdint>
#include <memory>
#include <vector>

#include "game/GroundRelief.h"

namespace relief {

constexpr int kTile = 2 * PixelGround::kChunk; // pixels per side of a tile

// --- Random numbers ---

uint32_t mix(uint32_t h);
uint32_t hashOf(int x, int y, int z);
inline float unit(uint32_t h) { return (float)(h & 0xFFFFu) / 65535.0f; }

float noiseAt(const Vec3& p); // smooth, with a lattice spacing of 1: 0..1

// A window of the ground as the builders read it, made on their thread from a copy of the ground
struct Mask {
    int   c0 = 0, r0 = 0, width = 0, height = 0; // pixels
    float pixel = 0.0625f, left = 0, top = 0;    // m, of the whole ground
    std::vector<uint8_t> rock;                   // per pixel: 1 = rock (not what the model of a picture stands for)
    std::vector<uint8_t> solid;                  // per pixel: 1 = solid at all
    std::vector<uint8_t> broken;                 // per pixel: 1 = was solid when the island was first seen; empty: none
    std::vector<uint8_t> skins;                  // per pixel: PixelGround::skinByte; empty: it is all rock
    std::vector<uint8_t> landed;                 // per pixel: 1 = a piece came to rest there, which has a body of its own; empty: none
    std::vector<uint8_t> roofed;                 // per pixel: 1 = a room of the ground was there when its skins leave the wall behind out; empty: none

    Mask() = default;
    // All of the ground on a scale of 1 : shrink, without anything below `floor` (m): its pixels are as large as before, so
    // the builders make a small body of large stones of it
    Mask(const PixelGround& g, int shrink, float floor);
    // A part of the ground as it is; what lies elsewhere than in the map (PixelGround::layers) is solid, but no rock of it
    Mask(const PixelGround& g, const GroundRelief::Covers& covers, const GroundRelief::Whole* whole, int col, int row, int w, int h);
    bool isRock(int c, int r) const { return at(rock, c, r); }
    bool isSolid(int c, int r) const { return at(solid, c, r); }

    bool isLanded(int c, int r) const { return at(landed, c, r); }
    bool isRoofed(int c, int r) const { return at(roofed, c, r); }
    uint8_t skinAt(int c, int r) const { return at(skins, c, r) ? skins[(size_t)(r - r0) * (size_t)width + (size_t)(c - c0)] : (uint8_t)0; }
    void    readSkins(const PixelGround& g, uint8_t bits); // bits: of skinByte those that count here
    void    markTorn(); // air with a skin, and where pieces lie

private:
    bool at(const std::vector<uint8_t>& of, int c, int r) const {
        c -= c0, r -= r0;
        return !of.empty() && c >= 0 && r >= 0 && c < width && r < height && of[(size_t)r * (size_t)width + (size_t)c];
    }
};

ReliefVertex vertexOf(const Vec3& p, const Vec3& n, float sway, uint32_t rgb, ReliefVertex::Kind kind, float light, float along, float random);
uint8_t      unorm(float v); // 0..1 as 0..255
void         finish(ReliefMesh& mesh); // its box and its number

// How far around a tile its builder looks (pixels)
int reachOf(float pixel);
std::shared_ptr<const ReliefMesh> buildTile(const Mask& m, const GroundRelief::Look& look, int tileCol, int tileRow);

} // namespace relief
