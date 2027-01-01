#pragma once

// The ground of pixels of a map in 2D (Scene::ground): terrain that is no tiles but a picture of pixels, 8 or 16 per m, one
// material each (or air) - figures walk on it up and down its slopes, blows and the rules carve holes into it (as in
// Terraria, without blocks). What a pixel is made of is the map (the editor paints it, file lines "ground",
// "material", "groundrow" of the scene); what was carved away is the state of a match, kept in chunks of 64 x 64
// pixels that the server sends to the clients (GroundMsg) and saves (WorldStore). How it looks is the client's
// (game/FlatView FlatGroundLook: the pictures of its materials, an edge where it meets the air).
// Shared by server and client (b3d_common): the same collision in the prediction and on the server.

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <limits>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "world/GroundPieces.h"

class PixelGround {
public:
    static constexpr int   kPixelsPerMeter = 8;   // default, also the scale of pictures (FlatView::kPixelsPerMeter)
    static constexpr float kPixel = 1.0f / kPixelsPerMeter; // m
    static constexpr int   kChunk = 64;           // pixels per side of a chunk (its carved bits: 64 x 64 = 512 B)
    static constexpr int   kMaxWidth = 4096, kMaxHeight = 2304; // pixels (512 x 288 m, or 256 x 144 m at 16 per m)
    static constexpr int   kBrushSide = 4096;     // pixels a sheet of pictures for the ground is wide and high at most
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
    // A picture may reach over the edge of the ground: what lies outside is cut off. (When there are as many as fit, those that
    // were dug away completely make room)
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
    // --- Loose pieces (a match; world/GroundPieces.cpp) ---
    static constexpr int    kMaxPieces = 24;  // at once
    static constexpr int    kMaxLayers = 64;  // of former pieces in the ground: more, and the smallest look like the rest of it
    static constexpr size_t kAnchors = 256;
    struct Anchor { // a place that holds the ground (m)
        float x = 0, y = 0, radius = 0;
    };
    struct Loosened {
        int pieces = 0, pixels = 0; // new loose pieces; pixels of those that were too small for one
    };
    // Everything solid that hangs together neither with solid ground in the lowest `depth` metres nor with a solid pixel in
    // an anchor nor with a hard one comes out of the ground: as a loose piece, or if it is smaller than area (m2) as nothing.
    // Where there are more than kMaxPieces the smallest stay ground
    Loosened loosen(float depth, float area, std::span<const Anchor> anchors, std::vector<int>* changed = nullptr);
    const std::vector<GroundPiece>& pieces() const { return pieces_; } // by their slots
    const GroundPiece* piece(int slot) const;
    // The layers of pieces that are ground again, the later ones over the earlier: only how the ground looks there
    const std::vector<GroundLayer>& layers() const { return layers_; }
    // Another number whenever a piece came or went or the layers changed (not when one moves)
    uint32_t pieceState() const { return pieceState_; }
    struct PieceBox {
        float x = 0, y = 0; // its middle (centre of mass), m
        float left = 0, right = 0, bottom = 0, top = 0;
        float area = 0;     // m2
    };
    // The pieces that ended last, for the players: they know then what became of theirs before the ground there arrives
    struct Ended {
        uint32_t number = 0, state = 0; // the piece; pieceState() since then
        bool     kept = false;          // it is ground again
        int32_t  right = 0, down = 0;   // how far it had moved
    };
    static constexpr size_t kEnded = 8;
    const std::vector<Ended>& ended() const { return ended_; }
    PieceBox pieceBox(const GroundPiece& piece) const;
    // So far (m) as nothing solid is in the way: the ground, and other pieces. Returns how far it came
    struct Moved {
        float x = 0, y = 0;
        bool  blocked = false;
    };
    Moved   movePiece(int slot, float dx, float dy);
    Contact pieceContact(int slot, float x, float y, float radius) const; // as contact(), of the piece alone
    struct PieceProbe {
        bool  found = false;
        float top = 0, bottom = 0; // of the rock without a gap in this column
    };
    PieceProbe pieceProbe(int slot, float x, float y, float depth) const; // the highest top of it no higher than y
    // It is ground again where it is now (keep), or gone. The ground holds what it can: where the map has a material that
    // one, elsewhere fillMaterial. False: there is no such piece
    bool endPiece(int slot, bool keep, std::vector<int>* changed = nullptr);
    // The pieces and layers as the server or a save has them. Pieces without pixels are left out
    void setPieces(std::vector<GroundPiece> pieces, std::vector<GroundLayer> layers, uint32_t state);
    // On a player's computer: where a piece is now, and what the ground must look like without or with it in these chunks (a
    // byte each) before the server's arrive - no other revision, so they still will
    void placePiece(uint32_t number, int32_t right, int32_t down);
    void foresee(const GroundMask& mask, int dx, int dy, bool solid, std::span<const uint8_t> chunks);
    static uint32_t newPieceNumber(); // for a piece or a layer
    // The pixels a picture brought as runs (inkRuns) and back, for the pictures of a piece
    std::vector<uint32_t> inkRuns(const GroundStamp& stamp, const std::vector<uint64_t>& ink) const;
    std::vector<uint64_t> inkFrom(const GroundStamp& stamp, std::span<const uint32_t> runs) const;
    // The 64 pixels from this column on: whether they are solid (for work on many of them)
    class Rows {
    public:
        explicit Rows(const PixelGround& ground);
        uint64_t aligned(int word, int row) const; // columns word * 64 .. (word and row must be inside)
        uint64_t word(int col, int row) const;
        uint64_t map(int word, int row) const;     // the pixels of the map itself, nothing dug or filled
    private:
        const uint64_t *map_, *carved_;
        int words_, height_, lift_, stride_;
        bool fills_;
    };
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
    // chunks differed, and one more if loose pieces or layers did
    int  bringBack(const PixelGround& kept, std::vector<int>* changed = nullptr);
    // --- Skins and the wall behind (a match; world/GroundSkins.cpp) ---
    // How the ground looks where the rules have built something of it: a skin 1 .. 7 per pixel (0: the rock of the map), and a
    // wall BEHIND the ground that carries nothing and stands in nobody's way, with a skin of its own. Both belong to the place,
    // whatever is dug there or falls from it: a loose piece keeps the skin of the pixels of the map it is made of (GroundLayer),
    // and air with a skin is where something built was torn away. Only outline() cuts cleanly and takes the skin along
    static constexpr int kSkins = 7;
    // What is solid inside the closed line gets this skin, air none; the later one counts. seed: one of two arrangements of its stones.
    // Returns how many pixels changed
    int  skinOutline(std::span<const OutlinePoint> points, int skin, uint32_t seed, std::vector<int>* changed = nullptr);
    // Builds the wall behind inside the line, or cuts a hole into it (fill false: a window, an arch)
    int  backOutline(std::span<const OutlinePoint> points, bool fill, int skin, float roughness, uint32_t seed, std::vector<int>* changed = nullptr);
    // A ragged hole in the wall behind (m; roughness: how far its edge strays)
    int  carveBack(float x, float y, float radius, float roughness, uint32_t seed, std::vector<int>* changed = nullptr);
    int  skin(int col, int row) const { return skinByte(col, row) & 7; }          // 0 outside
    int  back(int col, int row) const { return backOf(skinByte(col, row)); } // the skin of the wall behind; -1: none
    bool backAt(float x, float y) const { return back(colOf(x), rowOf(y)) >= 0; }
    // Both of them as one number: bits 0-2 the skin, 3-6 the skin of the wall behind + 1 (kBroken: a hole that was broken into it), 7
    // the arrangement
    static constexpr int kBroken = 15;
    static int backOf(uint8_t byte) { return (byte >> 3 & 15) == kBroken ? -1 : (byte >> 3 & 15) - 1; }
    uint8_t skinByte(int col, int row) const {
        if (col < 0 || row < 0 || col >= width_ || row >= height_ || skins_.empty()) return 0;
        const auto& chunk = skins_[(size_t)(row / kChunk * chunkCols() + col / kChunk)];
        return chunk ? (*chunk)[(size_t)(row % kChunk) * kChunk + (size_t)(col % kChunk)] : 0;
    }
    bool skinned() const { return !skins_.empty(); } // whether the rules have ever given it any (since it began anew)
    // For the network and the save they are chunks like those of what was dug: number chunkCount() + chunk, with a revision of
    // their own (`changed` gets these numbers too). Packed (at most kSkinBytes; empty: nothing there)
    static constexpr size_t kSkinBytes = 1000;
    std::vector<uint8_t> packSkins(int chunk) const;
    bool setSkins(int chunk, std::span<const uint8_t> packed, uint32_t revision); // false: that is no chunk of skins
    // The chunk itself, shared by copies of the ground until one of them changes it (null: nothing there)
    using SkinChunk = std::array<uint8_t, (size_t)kChunk * kChunk>;
    std::shared_ptr<const SkinChunk> skinChunk(int chunk) const { return chunk >= 0 && chunk < (int)skins_.size() ? skins_[(size_t)chunk] : nullptr; }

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
    uint32_t revision(int chunk) const; // also of a chunk of skins: chunkCount() + chunk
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
    template <class F> void eachInk(const GroundStamp& stamp, F&& fn) const; // fn(bit, col, row) for the pixels of its silhouette
    // Takes the pictures within these pixels out that nothing is left of: they would come back on ground filled in there
    void dropGone(int c0, int r0, int c1, int r1);
    template <class F> static Contact contactOf(float x, float y, float radius, float size, float left, float top, int c0,
                                                int c1, int r0, int r1, F&& solid);
    // The solid pixels of every row as runs, with the piece of ground they hang together with
    struct Run { int row, first, end, root; };
    struct Runs {
        std::vector<Run>     all;
        std::vector<size_t>  rows; // where the runs of a row begin, and the end of the last
        std::vector<int64_t> size; // pixels, per root
    };
    Runs connected() const;
    // The solid pixels of the mask become air or the other way round; its chunks get a new revision
    void flip(const GroundMask& mask, std::vector<int>* changed);
    bool pieceHits(const GroundPiece& piece, int right, int down, const Rows& rows) const; // moved by whole pixels
    bool pieceFits(const GroundPiece& piece, int right, int down) const; // in kUnits
    void dropLayers();      // those nothing is left of, and the smallest if there are too many
    void clearPieces();
    std::vector<GroundPiece> pieces_;
    std::vector<GroundLayer> layers_;
    std::vector<Ended>       ended_;
    uint32_t                 pieceState_ = 0;
    void loseInk(int c0, int r0, int c1, int r1);     // what was dug there belongs to no picture any more
    void paintedOver(int col, int first, int last);   // what was filled there (rows) neither
    int brushRow_ = 0;
    // Skins: fn(byte) gives the new one for the pixels of the spans; notes what changed
    struct Span { int col, first, last; };
    template <class F> int dress(std::span<const Span> spans, std::vector<int>* changed, F&& fn);
    void clearSkins(std::vector<int>* changed);
    bool lentSkin(int col, int row) const; // a loose piece or a layer comes from there and reads it
    void skinsOfAir(std::span<const Span> spans, std::vector<int>* changed); // ... is none there any more
    bool bringSkins(const PixelGround& kept, std::vector<int>* changed);
    std::vector<std::shared_ptr<const SkinChunk>> skins_; // per chunk; empty: the rules gave none
    std::vector<uint32_t> skinRevisions_;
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
    struct MapBits { // which of them are no air, a bit each; made when it is asked for the first time
        std::once_flag        once;
        std::atomic<bool>     made{false};
        std::vector<uint64_t> bits;
    };
    std::shared_ptr<MapBits> mapBits_ = std::make_shared<MapBits>(); // shared like the pixels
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
