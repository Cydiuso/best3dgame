#pragma once

// Loose pieces of a ground of pixels (world/PixelGround.h): rock that hangs on nothing any more, falls as a whole and can
// become ground again. Which parts are loose, when they fall and how fast is up to the rules of a project; here is what a
// piece is made of. Shared by server and client.
//
// A piece keeps the look of the place it comes from: its boulders and the picture of its material are those of the pixels of
// the map it was made of, wherever it lies later. So it consists of layers - pixels of the map, and how far they have moved
// since. A piece that becomes ground again somewhere else leaves its layers there (PixelGround::layers), and a piece that
// breaks out of such ground takes its part of them along.

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "world/GroundStamp.h"

// Numbers of any size in as few bytes as they need (7 bits each), for what is packed here
namespace packed {
void putNumber(std::vector<uint8_t>& out, uint32_t v);
void putSigned(std::vector<uint8_t>& out, int v);
struct Reader {
    std::span<const uint8_t> bytes;
    size_t at = 0;
    bool   ok = true; // false: read past the end
    uint32_t number();
    int      signedNumber();
};
}

// A set of pixels: a box of them, row by row from the top, a bit for each
struct GroundMask {
    int x = 0, y = 0, width = 0, height = 0; // pixels, the top left corner and the size of its box
    int words = 0;                           // per row, 64 pixels each
    std::vector<uint64_t> bits;

    GroundMask() = default;
    GroundMask(int left, int top, int wide, int high);
    bool     empty() const { return bits.empty(); }
    bool     at(int col, int row) const;
    uint64_t word(int col, int row) const; // the 64 pixels from this column on (outside of the box: none)
    void     add(int first, int end, int row); // columns first .. end - 1, inside of the box
    int64_t  count() const;
    GroundMask trimmed() const; // the same pixels in the smallest box (without any: empty)
    // As bytes for the network and the save: per row its runs, as what differs from the row above. About 3 bytes a row
    void pack(std::vector<uint8_t>& out) const;
    static bool unpack(std::span<const uint8_t> bytes, GroundMask& mask); // false: that is no mask
};

struct GroundLayer {
    uint32_t number = 0; // of its pixels: no other mask has it, so whoever has them needs them only once
    int      dx = 0, dy = 0; // pixels to the right and down from where they were in the map to where they are now
    std::shared_ptr<const GroundMask> mask; // the pixels of the map
    // The 64 pixels from this column on where they are now
    uint64_t word(int col, int row) const { return mask->word(col - dx, row - dy); }
};

struct GroundPiece {
    static constexpr int kUnits = 256; // steps per pixel its place is counted in: the same numbers on every computer
    // Pictures printed into it, at their place when it came loose; ink: the pixels they brought (as PixelGround::inks_)
    struct Print {
        GroundStamp           stamp;
        std::vector<uint64_t> ink;
        int                   order = 0; // among the pictures of the ground, to go back in between them
    };
    int      slot = 0;   // the number the rules know it by, 1 .. PixelGround::kMaxPieces
    uint32_t number = 0; // no other piece has it
    uint32_t born = 0;   // PixelGround::pieceState since it is loose
    int32_t  right = 0, down = 0; // how far it has moved since it came loose, in kUnits per pixel
    std::vector<GroundLayer> layers; // where they were when it came loose
    std::vector<Print>       prints;
    std::shared_ptr<const GroundMask> cracks; // of its pixels, those a first blow has cracked; null: none
    // What follows from the layers: all its pixels when it came loose, how many, and their middle (pixels from the top left)
    std::shared_ptr<const GroundMask> mask;
    int64_t pixels = 0;
    double  middleX = 0, middleY = 0;
    bool    complete(); // works it out; false: there are no pixels
};
