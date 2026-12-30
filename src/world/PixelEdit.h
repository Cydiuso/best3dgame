#pragma once

// Editing the map of a ground of pixels (world/PixelGround.h): the tools a level editor draws with - strokes, shapes,
// filling, smoothing, roughening, moving pieces, taking crumbs away - and what undo keeps of a change. Every tool makes
// a Patch first (the pixels it would set), so it can be shown before it happens, and apply() writes it. Only the map
// itself, never the state of a match. No editor in here: any program that makes maps can use it (b3d_common).

#include <cstdint>
#include <span>
#include <vector>

#include "world/PixelGround.h"

namespace pixeledit {

inline constexpr uint8_t kKeep = 255; // a pixel of a patch that stays as it is

// New values for the pixels of a rectangle (col, row of the ground): a material, 0 = air, kKeep = as it is
struct Patch {
    int x0 = 0, y0 = 0, w = 0, h = 0;
    std::vector<uint8_t> value;
    bool    empty() const { return w <= 0 || h <= 0; }
    uint8_t at(int col, int row) const { // kKeep outside
        col -= x0, row -= y0;
        return col < 0 || row < 0 || col >= w || row >= h ? kKeep : value[(size_t)row * (size_t)w + (size_t)col];
    }
};
// What a patch would change on this ground
struct Count {
    int added = 0, removed = 0, repainted = 0;
    int all() const { return added + removed + repainted; }
};
Count count(const PixelGround& ground, const Patch& patch);
// Writes it; returns how many pixels changed. The ground notes one change for all of it
int apply(PixelGround& ground, const Patch& patch);
// The smallest patch of the same effect: without the pixels that change nothing
Patch trimmed(const PixelGround& ground, Patch patch);
// Lays the second patch over the first (where both say something, the second wins)
void merge(Patch& into, const Patch& over);

// A brush stroke along the line from x0, y0 to x1, y1 (m; a disc when both are one point): every pixel whose middle is
// within radius gets the material (0 = erase). The same for a straight line of this thickness
Patch stroke(const PixelGround& ground, float x0, float y0, float x1, float y1, float radius, int material);
// Everything inside a closed line through these points (PixelGround::outline says how it runs) gets the material
Patch shape(const PixelGround& ground, std::span<const PixelGround::OutlinePoint> points, int material, float roughness,
            uint32_t seed);

// One pass of smoothing within radius of the line: steps and spikes go, small notches close. What hangs together stays
// so (no pixel is taken whose removal would part its neighbours), and at light strength a part two pixels thick keeps
// its thickness. strength 0..2
Patch smooth(const PixelGround& ground, float x0, float y0, float x1, float y1, float radius, int strength);
// Breaks the edge of the ground like rock: what lies within radius of the line is taken from a place up to size metres
// away, by a noise of the place. Taken from `from` - the ground as it was when the stroke began - so passing a place
// again changes nothing more
Patch roughen(const PixelGround& from, float x0, float y0, float x1, float y1, float radius, float size, uint32_t seed);

// A set of pixels (a selection): one byte per pixel of a rectangle, 1 = in it
struct Mask {
    int x0 = 0, y0 = 0, w = 0, h = 0;
    std::vector<uint8_t> in;
    bool empty() const { return w <= 0 || h <= 0; }
    bool at(int col, int row) const {
        col -= x0, row -= y0;
        return col >= 0 && row >= 0 && col < w && row < h && in[(size_t)row * (size_t)w + (size_t)col] != 0;
    }
    int  count() const;
};
Mask solidIn(const PixelGround& ground, int c0, int r0, int c1, int r1); // the solid pixels of a rectangle (inclusive)
Mask piece(const PixelGround& ground, int col, int row);                 // the piece this pixel belongs to (empty: air)
Mask united(const Mask& a, const Mask& b);

// Filling: the pixels that hang together with col, row (sharing a side) and are solid or air as that one is
enum class Fill { Done, Outside, Open, TooLarge }; // Open: air that reaches the edge of the ground is no hollow
inline constexpr int kFillLimit = 4'000'000;       // pixels of a hollow (more: most likely not meant)
// material goes into all of them (0 erases a piece; a material fills a hollow or repaints a piece). reached: when nothing
// is filled, the air that was looked at - from none of its pixels anything is, as long as the ground stays as it is
Fill flood(const PixelGround& ground, int col, int row, int material, Patch& out, int limit = kFillLimit, Mask* reached = nullptr);

// Pixels lifted out of a ground: 0 = not part of it
struct Piece {
    int w = 0, h = 0;
    std::vector<uint8_t> value;
    bool empty() const { return w <= 0 || h <= 0; }
};
Piece lift(const PixelGround& ground, const Mask& mask);
Piece mirrored(const Piece& piece);              // left and right swapped
Mask  maskOf(const Piece& piece, int x0, int y0); // where it lies when its top left corner is at x0, y0
// Sets the piece with its top left corner at x0, y0; take: the pixels of this mask become air first (moving, not
// copying). Its pixels replace what is there
Patch place(const PixelGround& ground, const Piece& piece, int x0, int y0, const Mask* take = nullptr);

// The pieces smaller than this many pixels that hang together with nothing else (hard materials too): a patch that
// takes them away; pieces gets how many there are
Patch crumbs(const PixelGround& ground, int smallerThan, int* pieces = nullptr);

// --- Undo ---
// The pixels of a ground as they were kept at the last step, and what a change did to them - small: only the box that
// changed, in runs
struct Kept {
    int w = 0, h = 0;
    std::vector<uint8_t> pixels;
    void keep(const PixelGround& ground);
};
struct Undo {
    int w0 = 0, h0 = 0, w1 = 0, h1 = 0; // size before and after
    int x = 0, y = 0, w = 0, h = 0;     // the box that changed (all of it when the size did)
    std::vector<uint32_t> before, after; // runs: count << 8 | material
    bool   empty() const { return before.empty() && after.empty(); }
    size_t bytes() const { return (before.size() + after.size()) * sizeof(uint32_t); }
};
// What differs between kept and the ground; kept is brought up to date
Undo note(Kept& kept, const PixelGround& ground);
// kept goes back (forward false) or on to the other side of the step
void replay(Kept& kept, const Undo& undo, bool forward);

} // namespace pixeledit
