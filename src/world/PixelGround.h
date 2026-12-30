#pragma once

// The ground of pixels of a map in 2D (Scene::ground): terrain that is no tiles but a picture of pixels, 8 or 16 per m, one
// material each (or air) - figures walk on it up and down its slopes, blows and the rules carve holes into it (as in
// Terraria, without blocks). What a pixel is made of is the map (the editor paints it, file lines "ground",
// "material", "groundrow" of the scene); what was carved away is the state of a match, kept in chunks of 64 x 64
// pixels that the server sends to the clients (GroundMsg) and saves (WorldStore). How it looks is the client's
// (game/FlatView FlatGroundLook: the pictures of its materials, an edge where it meets the air).
// Shared by server and client (b3d_common): the same collision in the prediction and on the server.

#include <cstdint>
#include <functional>
#include <iosfwd>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "world/GroundStamp.h"

class PixelGround {
public:
    static constexpr int   kPixelsPerMeter = 8;   // default, also the scale of pictures (FlatView::kPixelsPerMeter)
    static constexpr float kPixel = 1.0f / kPixelsPerMeter; // m
    static constexpr int   kChunk = 64;           // pixels per side of a chunk (its carved bits: 64 x 64 = 512 B)
    static constexpr int   kMaxWidth = 4096, kMaxHeight = 2304; // pixels (512 x 288 m, or 256 x 144 m at 16 per m)
    static constexpr int   kMaxMaterials = 15;
    static constexpr float kNone = -std::numeric_limits<float>::max(); // surfaceBelow: nothing there

    // --- What the map says ---
    float left = 0, bottom = 0;          // m: where its bottom left corner lies in the play plane (whole pixels)
    // Material i + 1: a picture of the project that fills it (folder "images"; repeated over the plane), and one that
    // grows out of its surface where air is above it (grass, moss, snow: its columns stand on the top pixels; empty =
    // none). Only the look - what is solid is the material itself. A hard one cannot be dug (bedrock under a level: a
    // shaft dug at the start does not open into the depth below, file line "materialhard"); hits: blows it takes - 2:
    // the first only cracks it (stone; the look shows the cracks), the second digs it ("materialhits 2")
    static constexpr int kMaxHits = 2;
    struct Material {
        std::string fill, top;
        bool        hard = false;
        int         hits = 1;
    };
    int detail = 1; // Material texels per collision pixel on each axis (1 or 2).
    int fillMaterial = 0; // groundfill: material for building in air, 0 leaves the scene subtractive only
    std::vector<Material> materials;

    // The scene carries the alpha mask so dedicated servers need no image decoder.
    struct Brush {
        std::string image;
        int cols = 0, rows = 0, w = 0, h = 0;
        std::vector<uint8_t> mask;
        int sample(const GroundStamp& stamp, int x, int y) const;
    };
    const Brush& brush() const { return *brush_; }
    const std::vector<GroundStamp>& prints() const { return prints_; }
    bool validPrint(const GroundStamp& print) const;
    void setPrints(std::span<const GroundStamp> prints);
    // (when there are as many as fit, those that were dug away completely make room)
    int print(float x, float y, float width, float height, int frame, bool mirror, std::vector<int>* changed = nullptr);
    // Takes the topmost picture seen at this point (m) out again: the pixels it brought are air as before, except those a
    // later picture covers too, which would have brought them itself. What was dug out of it stays dug, what was filled over
    // it since stays ground. Returns its frame, 0 if there is none
    int removePrint(float x, float y, std::vector<int>* changed = nullptr);
    // The pixels a picture brought and that are still its own, for the save: over the pixels of its silhouette in reading
    // order how many are, then how many are not, and so on (the last are not). Empty: not known (from an older save, or on
    // a client) - then a picture takes everything with it that is not of the map
    std::vector<uint32_t> inkRuns(size_t print) const;
    void setInkRuns(size_t print, std::span<const uint32_t> runs);

    bool  empty() const { return width_ == 0 || height_ == 0; }
    // A number of the map itself (its place, its size and every pixel, nothing of a match): what was dug and filled fits
    // only the map it was kept on
    uint64_t mapNumber() const;
    int   width() const { return width_; }   // pixels
    int   height() const { return height_; }
    int   pixelsPerMeter() const { return density_; }
    float pixelSize() const { return 1.0f / (float)density_; }
    float right() const { return left + (float)width_ * pixelSize(); }
    float top() const { return bottom + (float)height_ * pixelSize(); }
    // A new size (pixels; clamped to the limits), all of it air - and nothing carved
    void resize(int width, int height);
    // The state of a match: the ground is this many pixels high (clamped to the limits) and as the map has it, nothing dug or
    // filled. Its lower edge stays where it is: above the map comes air, a lower one loses what is on top. The pixels of the
    // map stay shared with the scene, whatever the height, so only the bits of the chunks grow; every chunk begins anew with
    // revision 0, also if the height stays the same
    void setHeight(int height);
    int  mapHeight() const { return height_ - lift_; } // pixels of the map itself
    // Material, including added ground. Dug pixels retain their original material for the cave wall.
    int  material(int col, int row) const;
    void setMaterial(int col, int row, int material);
    // The editor's brush: material (0 = air) in a circle (m) - the map itself, not the state of a match
    void paint(float x, float y, float radius, int material);
    // The editor: another place and size (m of the bottom left corner, pixels); the pixels keep their material where
    // the old and the new area overlap, the rest is air; nothing carved
    void reframe(float left, float bottom, int width, int height);
    // The pictures of the materials changed: the look composes all of it anew
    void materialsChanged() { touch(0, 0, width_, height_); }

    // --- What is solid (the map minus what was carved away) ---
    int  colOf(float x) const;             // the column of the pixel x lies in (m; may be outside)
    int  rowOf(float y) const;             // the row of the pixel y lies in (counted from the top)
    bool solid(int col, int row) const;    // false outside
    bool solidAt(float x, float y) const;
    // Whether a solid pixel overlaps the box x0..x1, y0..y1 (m; its edges do not count)
    bool overlaps(float x0, float y0, float x1, float y1) const;
    // The highest top of a solid pixel between x0 and x1 no higher than y and at most depth below it (m); kNone if
    // there is none
    float surfaceBelow(float x0, float x1, float y, float depth) const;
    // A bounded query for the rules. Radius zero checks the point and the column containing it.
    struct Probe {
        bool  solid = false;
        float height = kNone;
        int frame = 0; // brush frame at the highest surface, zero for plain ground
    };
    Probe probe(float x, float y, float radius, float depth) const;
    // Where a circle (m; radius up to 2) lies in solid ground: a round body pressed against a wall, a wheel on a slope
    struct Contact {
        bool  touching = false;
        float direction = 0; // from the middle to the ground it lies in, degrees: 0 = right, 90 = up (-180 .. 180)
        float depth = 0;     // how far the rim is in the ground there (m): the radius minus the nearest solid pixel
    };
    Contact contact(float x, float y, float radius) const;
    // The lowest bottom of a solid pixel between x0 and x1 no lower than y and at most up above it; +max if none
    float ceilingAbove(float x0, float x1, float y, float up) const;

    // --- Digging (a match) ---
    // A blow into the ground: every solid pixel whose middle lies within radius of the line from x0, y0 to x1, y1 (m; a
    // circle when both ends are one point - a passage, a shaft, a hole). A hard material stays; one of 2 hits is
    // cracked by the first blow and dug by the next, anything else is dug at once. The chunks that got a new revision
    // (all the shape touches, if anything changed) are added to changed (once each)
    struct Dug {
        int gone = 0, cracked = 0; // pixels
    };
    Dug  dig(float x0, float y0, float x1, float y1, float radius, std::vector<int>* changed = nullptr);
    // A closed line through these points, in metres: it swings through a point, or has a corner there
    struct OutlinePoint {
        float x = 0, y = 0;
        bool  corner = false;
    };
    static constexpr size_t kOutlinePoints = 1024;
    // Fills or cuts everything inside of it. Between two corners it runs straight, from a corner to a point it swings in a
    // bow. A line that crosses itself has no holes. roughness: how far its edge strays to both sides, in metres
    int outline(std::span<const OutlinePoint> points, bool fill, float roughness, uint32_t seed, std::vector<int>* changed = nullptr);
    // Takes away every piece that hangs together with nothing else and is smaller than this (m²; hard ground stays)
    int clearCrumbs(float area, std::vector<int>* changed = nullptr);
    // Stamp an ellipse into the live mask. Radius and optional surface roughness in metres.
    int stamp(float x, float y, float rx, float ry, bool fill, float roughness, uint32_t seed,
              std::vector<int>* changed = nullptr);
    int  carve(float x, float y, float radius, std::vector<int>* changed = nullptr) { // a round hole: pixels that went
        return dig(x, y, x, y, radius, changed).gone;
    }
    // The map as it was (a new match); every chunk that had a hole or a crack gets a new revision (and is in changed)
    void uncarveAll(std::vector<int>* changed = nullptr);
    // What was dug, cracked and printed as it was when `kept` was copied from this ground; every chunk that differs gets a
    // new revision (and is in changed). Another map or another height (setHeight first): nothing happens. Returns how many
    // chunks differed
    int  bringBack(const PixelGround& kept, std::vector<int>* changed = nullptr);
    // The solid pixels of another ground in place of all that is here, each at its place in the world (m); where that one
    // has none there is air. Kept as what differs from the map (dug or filled, fillMaterial), so it goes to the players
    // and into the save like any other change; pictures and cracks go, the materials stay those of this map. Every chunk
    // that differs gets a new revision (and is in changed). Returns how many pixels changed
    int  take(const PixelGround& other, std::vector<int>* changed = nullptr);
    bool carved() const;                   // whether anything was dug or cracked
    bool cracked(int col, int row) const;  // a pixel a blow has cracked (still solid)
    // What a blow along this line would meet first: the solid pixel within radius of it nearest to x0, y0 (the face it
    // strikes; false: only air)
    bool firstSolid(float x0, float y0, float x1, float y1, float radius, int& col, int& row) const;

    // Chunks: kChunk x kChunk pixels from the top left, chunkCols() per row of them. Their carved pixels as 64 rows of
    // 64 bits (bit c: column c of the chunk); a revision that grows with every change of it
    int  chunkCols() const { return (width_ + kChunk - 1) / kChunk; }
    int  chunkRows() const { return (height_ + kChunk - 1) / kChunk; }
    int  chunkCount() const { return chunkCols() * chunkRows(); }
    std::span<const uint64_t> chunkBits(int chunk) const;
    std::span<const uint64_t> chunkCracks(int chunk) const; // its cracked pixels the same way
    uint32_t revision(int chunk) const;
    // A chunk as the server has it (client: GroundMsg; loading a saved match); cracks may be empty (none)
    void setChunk(int chunk, std::span<const uint64_t> bits, std::span<const uint64_t> cracks, uint32_t revision);

    // Another number after every change of what is solid or of a material (the look composes anew; a number no other
    // state of any ground has had: a copy has its original's), and the pixels that changed since the state of such a
    // number (x0, y0 .. x1, y1 exclusive; empty if x0 >= x1; all of it when that is long ago or not one of its own)
    uint64_t changes() const { return changes_; }
    struct Area {
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    };
    Area changedSince(uint64_t changes) const;

    // --- Editing the map in blocks (world/PixelEdit.h) ---
    // The pixels of the map itself, width() x mapHeight(), row by row from the top, a material each (0 = air)
    std::span<const uint8_t> mapPixels() const { return *cells_; }
    std::span<uint8_t>       mapPixelsToWrite() { return cellsToWrite(); } // then noteEdit
    void noteEdit(int x0, int y0, int x1, int y1) { touch(x0, y0, x1, y1); } // pixels that were written (x1, y1 exclusive)
    // A copy that keeps everything but the pixels (a step of undo), and the pixels back (width() x mapHeight() of them)
    void dropMapPixels() { cells_ = std::make_shared<std::vector<uint8_t>>(); }
    void setMapPixels(std::span<const uint8_t> pixels);
    // After such a copy took the place of `from` (undo): the pixels of `from` and what it noted as changed, so the look
    // composes only what is written next. Same size only; false otherwise
    bool takeMapPixels(const PixelGround& from);
    // What lies inside the closed line of outline(), column by column: the rows first..last (may reach outside)
    void outlineSpans(std::span<const OutlinePoint> points, float roughness, uint32_t seed,
                      const std::function<void(int col, int first, int last)>& span) const;

    // --- File (lines of the scene) ---
    // pixels false: without the rows of the pixels (what the editor compares to see whether anything else changed)
    void write(std::ostream& out, bool pixels = true) const;
    // A line of the scene with this key (ground, material, materialtop, groundrow): true if it was one of them
    bool readLine(std::string_view key, std::istream& rest);

private:
    std::shared_ptr<Brush> brush_ = std::make_shared<Brush>();
    std::vector<GroundStamp> prints_;
    // Per picture a bit for each pixel of its rectangle, row by row: it was air, and nothing has changed it since (inkRuns)
    std::vector<std::vector<uint64_t>> inks_;
    template <class F> void eachInk(size_t print, F&& fn) const; // fn(bit, col, row) for the pixels of its silhouette
    // Takes the pictures within these pixels out that nothing is left of: they would come back on ground filled in there
    void dropGone(int c0, int r0, int c1, int r1);
    void loseInk(int c0, int r0, int c1, int r1);     // what was dug there belongs to no picture any more
    void paintedOver(int col, int first, int last);   // what was filled there (rows) neither
    int brushRow_ = 0;
    void changedArea(int c0, int r0, int c1, int r1, std::vector<int>* changed);
    void touch(int x0, int y0, int x1, int y1); // pixels changed (for the look)
    bool shape(int c, int r, bool fill); // one pixel of a stamped shape
    uint64_t& carvedRow(int col, int row);      // the word of the carved bits that holds this pixel
    uint64_t& crackedRow(int col, int row);
    bool      isCarved(int col, int row) const;

    int                   density_ = kPixelsPerMeter; // collision grid, independent of material detail
    int                   width_ = 0, height_ = 0;
    int                   lift_ = 0; // rows above the map (setHeight; negative: so many of its own are cut off)
    int                   cell(int col, int row) const { // what the map says there, 0 = air (inside of the ground)
        row -= lift_;
        return row < 0 ? 0 : (*cells_)[(size_t)row * (size_t)width_ + (size_t)col];
    }
    // Material per pixel, row by row from the top. Shared by copies until one of them changes a pixel (cellsToWrite):
    // the editor keeps a copy of the scene per step of its undo, the pixels of a large ground are most of it
    std::shared_ptr<std::vector<uint8_t>> cells_ = std::make_shared<std::vector<uint8_t>>();
    std::vector<uint8_t>& cellsToWrite();
    void                  set(int col, int row, int material); // without noting the change (callers note it once)
    std::vector<uint64_t> carved_;   // bit = occupancy differs from the original (dug solid or filled air)
    std::vector<uint64_t> cracked_;  // the same for the pixels a first blow has cracked
    std::vector<uint32_t> revisions_;
    uint64_t              changes_ = 0;
    // The last changes: their count and pixels (for changedSince; older ones: all of it)
    static constexpr size_t kHistory = 32;
    struct Change {
        uint64_t before = 0; // the number of the state it changed
        Area     area;
    };
    std::vector<Change>   history_;
    int                   readRow_ = 0; // readLine: the next row of "groundrow"
};
