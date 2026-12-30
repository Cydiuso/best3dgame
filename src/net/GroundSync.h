#pragma once

// How the loose pieces of a ground of pixels (world/GroundPieces.h) get to the players: GroundPiecesMsg on both ends.
//
// The hole in the ground (GroundMsg) and the piece that came out of it must never be seen without each other, though both
// travel in several packets that can get lost or overtake each other. So every message says to which state of the pieces it
// belongs. What belongs to a state the player does not have yet waits until the pieces are there; and with the pieces the
// player knows which pixels are no longer (or again) ground, so it does not have to wait for the ground.

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "net/Protocol.h"
#include "world/PixelGround.h"

// The server: what to send to everyone, and what to one that asks
class GroundPieceSender {
public:
    // At the end of a tick, before the chunks of the ground that changed. ground: GroundMsg::state
    std::vector<GroundPiecesMsg> update(const PixelGround& pixels, uint16_t ground, uint32_t tick);
    std::vector<GroundPiecesMsg> answer(const PixelGround& pixels, uint16_t ground, uint32_t tick, std::span<const GroundRequestMsg::Part> asked,
                                        size_t most = kMostAnswers) const;
    static constexpr size_t kMostAnswers = 32; // messages a player gets in one tick for what it asks (it asks again for the rest)
    // What a GroundMsg says about the pieces
    static void note(const PixelGround& pixels, GroundMsg& msg);

private:
    std::optional<uint32_t> state_; // everyone was told of
    uint16_t                ground_ = 0;
    std::vector<uint32_t>   masks_; // the numbers that went out
    std::vector<GroundPiecesMsg::Place> places_;
    int                     repeat_ = 0; // messages with the places that still follow, in case one is lost
};

// A player: takes the messages in any order and puts the pieces into the ground
class GroundPieceReceiver {
public:
    void clear(); // the ground begins anew (GroundMsg::state)
    // Whether this message about the ground may be used now; if not it is kept, and comes out of take() when it may
    bool ready(const GroundMsg& msg, PixelGround& pixels, double now);
    // After a chunk of such a message was put into the ground: without the pieces that came loose after it was sent
    void placed(PixelGround& pixels, int chunk, uint32_t pieces);
    void take(const GroundPiecesMsg& msg, PixelGround& pixels, double now);
    std::vector<GroundMsg> released(double now); // of those that were kept
    // What is missing and has to be asked for (nothing: both lists empty)
    GroundRequestMsg missing(double now);
    bool complete() const { return applied_ == wanted_; } // the pieces are those of the newest message
    uint32_t tick() const { return tick_; } // of the server: when the pieces were where they are now

private:
    struct Block {
        std::vector<std::vector<uint8_t>> parts;
        bool complete() const;
        std::vector<uint8_t> whole() const;
    };
    struct Layer {
        uint32_t number = 0;
        int      dx = 0, dy = 0;
    };
    struct Piece {
        GroundPiece        piece; // without its layers
        std::vector<Layer> layers;
    };
    struct Table {
        std::vector<Piece> pieces;
        std::vector<Layer> layers;
        std::vector<PixelGround::Ended> ended;
        std::vector<uint32_t> numbers() const; // of all masks
        static std::optional<Table> read(std::span<const uint8_t> bytes);
    };
    void want(uint32_t state, bool none, double now);
    void apply(PixelGround& pixels);
    std::vector<uint8_t> before(uint32_t state, const PixelGround& pixels) const; // the chunks that are older than this state

    uint32_t applied_ = 0, wanted_ = 0;
    bool     none_ = true; // of wanted_
    double   askAt_ = 0;
    int      unanswered_ = 0; // asked for since something new came
    std::optional<Table>       table_;  // of wanted_
    std::map<uint32_t, Block>  blocks_; // on their way, by their number (0: the table of wanted_)
    std::map<uint32_t, std::shared_ptr<const GroundMask>> masks_;
    std::map<uint32_t, GroundPiecesMsg::Place> places_;
    uint32_t                   tick_ = 0;
    std::vector<uint32_t>      chunks_; // per chunk: the state of the pieces it was sent with
    std::vector<std::pair<GroundMsg, double>> held_; // since when
};
