#pragma once

// The loose pieces of a ground of pixels (world/GroundPieces.h) as the players see them: where each one is shown between two
// messages of the server, and what of the ground in depth has to be built for them (game/GroundRelief builds it).
//
// Boulders, plants and colors of the rock follow from the place in the map. So the body of a piece is built where its pixels
// were in the map, layer by layer, and only moved when it is drawn: it looks the same before it breaks off, while it falls
// and when it is ground again.

#include <cstdint>
#include <map>
#include <memory>
#include <vector>

#include "game/GroundRelief.h"
#include "world/PixelGround.h"

// Where the layers of loose pieces are shown. The rules move them at a pace of their own (at every tick or ten times a
// second); shown is the line between two places, as far behind the last one as these are apart, so it never stands still
// on the way. Also a layer that has just become ground arrives on that line
class PieceMotion {
public:
    void clear() { *this = {}; }
    // Once per picture. tick: of the server, when the pieces were where they are in this ground
    void follow(const PixelGround& ground, uint32_t tick, float seconds);
    struct Place {
        float right = 0, down = 0; // pixels from where it was in the map
    };
    // Where a layer is shown: where it was first known until somebody draws it (its body takes a few pictures to build),
    // from then on it catches up
    Place at(uint32_t layer) const;
    Place draw(uint32_t layer);
    bool  arrived(uint32_t layer) const; // it is shown where it is (also one that is not known)
    // How far (m) from where the ground says it is a piece is shown
    Vec3  offset(const PixelGround& ground, const GroundPiece& piece) const;

private:
    struct Sample {
        double tick = 0;
        Place  place;
    };
    struct Layer {
        std::vector<Sample> samples; // in their order, the last ones
        Place first, now, behind;    // now: on the line; behind: how far from it it is shown
        bool  drawn = false;
    };
    std::map<uint32_t, Layer> layers_;
    double   shownTick_ = -1;
    double   late_ = 0;  // how far it was behind where it should be, not made up yet
    double   apart_ = 6; // ticks between two places of a piece on its way
    uint32_t tick_ = 0, state_ = 0;
};

// A part of the body of a layer that has to be built: a tile of its rock, or the model of a printed picture
struct LooseTile {
    // What is rock, what is solid at all, and what was torn away beside it lately; pixels of the map
    struct Masks {
        GroundMask rock, solid, torn;
    };
    uint32_t layer = 0;              // it moves with
    int      right = 0, down = 0;    // pixels it lies beside that layer (a picture: it is built where the piece came loose)
    int      col = 0, row = 0;       // tile, as those of the ground
    int      print = -1;             // which picture of the piece
    uint32_t piece = 0;              // GroundPiece::number; 0: it is ground again
    GroundStamp stamp;
    std::shared_ptr<const Masks> masks;
    uint64_t wanted = 0;             // of what it is built from
    bool same(const LooseTile& o) const { return layer == o.layer && col == o.col && row == o.row && print == o.print && piece == o.piece; }
};

class ReliefPieces {
public:
    void clear() { *this = {}; }
    // Everything there is to build. covers: the pictures of the ground; before: those when plan was called last; whole: what was solid when it was first seen;
    // foot: pixels of a picture that are rock; pictures: whether they have models
    std::vector<LooseTile> plan(const PixelGround& ground, const GroundRelief::Covers& covers, const GroundRelief::Covers& before,
                                const GroundRelief::Whole* whole, bool pictures, int foot);
    // A picture that came down with a piece: which of its pixels its model stands for, as before (null: it is a new one)
    const std::vector<uint8_t>* ownOf(const PixelGround& ground, const GroundStamp& stamp) const;

private:
    struct Cover {
        uint32_t             piece = 0;
        GroundStamp          stamp;
        std::vector<uint8_t> own;
    };
    struct Torn {
        GroundMask around; // the rock that was torn away around the layer when it came loose
        GroundMask left;   // since it is ground again: its pixels that came loose once more (they have not been torn away)
    };
    std::map<uint32_t, Torn>       torn_;    // per layer
    std::vector<GroundLayer>       settled_; // those of the ground when plan was called last
    std::vector<uint32_t>          seen_;    // the pieces then
    std::vector<Cover>             covers_;
};
