// The loose pieces of a ground of pixels between server and players (see GroundSync.h)
#include "net/GroundSync.h"

#include <algorithm>

namespace {
static_assert(PixelGround::kMaxPieces == kMaxGroundPieces);
using packed::putNumber, packed::putSigned;

constexpr size_t kPart = (size_t)kGroundPieceBytes - groundPartBytes(0);
constexpr double kFirstAsk = 0.06, kAskAgain = 0.15; // s: what is missing may still be on its way
constexpr double kLongest = 1.0;                      // s a message waits for its pieces
constexpr size_t kMostHeld = 512, kMostBlocks = 1024;
constexpr int    kPatience = 6; // asked so often for pixels, and nothing came: the table is asked for anew

bool later(uint32_t a, uint32_t b) { return a != b && ((a - b) & 0x7FFFFFFFu) < 0x40000000u; } // (31 bits travel)

bool nothing(const PixelGround& pixels) { return pixels.pieces().empty() && pixels.layers().empty() && pixels.ended().empty(); }
uint32_t stateOf(const PixelGround& pixels) { return pixels.pieceState() & 0x7FFFFFFFu; }

// The table of a state: which pieces there are and what they are made of, the layers of the ground, what became of the last ones.
// Where the pieces are is not in it (every message says that): a state has one table, whose parts fit together whenever they are sent
std::vector<uint8_t> tableOf(const PixelGround& pixels) {
    std::vector<uint8_t> out;
    auto layers = [&](const std::vector<GroundLayer>& list) {
        putNumber(out, (uint32_t)list.size());
        for (const GroundLayer& l : list) putNumber(out, l.number), putSigned(out, l.dx), putSigned(out, l.dy);
    };
    putNumber(out, (uint32_t)pixels.pieces().size());
    for (const GroundPiece& p : pixels.pieces()) {
        putNumber(out, (uint32_t)p.slot), putNumber(out, p.number), putNumber(out, p.born);
        layers(p.layers);
        putNumber(out, (uint32_t)p.prints.size());
        for (const GroundPiece::Print& print : p.prints) {
            const GroundStamp& s = print.stamp;
            putSigned(out, s.x), putSigned(out, s.y), putSigned(out, s.width), putNumber(out, s.height), putNumber(out, s.frame);
        }
        std::vector<uint8_t> cracks;
        if (p.cracks) p.cracks->pack(cracks);
        putNumber(out, (uint32_t)cracks.size());
        out.insert(out.end(), cracks.begin(), cracks.end());
    }
    layers(pixels.layers());
    putNumber(out, (uint32_t)pixels.ended().size());
    for (const PixelGround::Ended& e : pixels.ended())
        putNumber(out, e.number), putNumber(out, e.state), out.push_back(e.kept), putSigned(out, e.right), putSigned(out, e.down);
    return out;
}

// The mask with this number; null: it is not there any more
const GroundMask* maskOf(const PixelGround& pixels, uint32_t number) {
    for (const GroundPiece& p : pixels.pieces())
        for (const GroundLayer& l : p.layers)
            if (l.number == number) return l.mask.get();
    for (const GroundLayer& l : pixels.layers())
        if (l.number == number) return l.mask.get();
    return nullptr;
}

std::vector<GroundPiecesMsg::Place> placesOf(const PixelGround& pixels) {
    std::vector<GroundPiecesMsg::Place> places;
    for (const GroundPiece& p : pixels.pieces()) places.push_back({p.number, p.right, p.down});
    return places;
}

// Blocks in messages, each as full as it gets
class Packer {
public:
    Packer(const PixelGround& pixels, uint16_t ground, uint32_t tick, size_t most = SIZE_MAX) : most_(most) {
        head_.ground = ground, head_.state = stateOf(pixels), head_.none = nothing(pixels), head_.tick = tick;
        head_.places = placesOf(pixels);
    }
    void add(uint32_t number, const std::vector<uint8_t>& bytes, uint16_t only = GroundRequestMsg::Part::kAll) {
        const size_t count = std::max<size_t>((bytes.size() + kPart - 1) / kPart, 1);
        if (count >= GroundRequestMsg::Part::kAll) return;
        for (size_t i = 0; i < count; ++i) {
            if (only != GroundRequestMsg::Part::kAll && i != only) continue;
            const size_t from = i * kPart, n = std::min(kPart, bytes.size() - from);
            if (messages.empty() || used_ + groundPartBytes(n) > (size_t)kGroundPieceBytes) {
                if (full()) return;
                messages.push_back(head_), used_ = 0;
            }
            messages.back().parts.push_back({number, (uint16_t)i, (uint16_t)count, {bytes.begin() + (std::ptrdiff_t)from, bytes.begin() + (std::ptrdiff_t)(from + n)}});
            used_ += groundPartBytes(n);
        }
    }
    void alone() { // at least the places
        if (messages.empty()) messages.push_back(head_), used_ = 0;
    }
    bool full() const { return messages.size() >= most_; }
    std::vector<GroundPiecesMsg> messages;

private:
    GroundPiecesMsg head_;
    size_t          most_;
    size_t          used_ = 0;
};
} // namespace

void GroundPieceSender::note(const PixelGround& pixels, GroundMsg& msg) { msg.pieces = stateOf(pixels), msg.noPieces = nothing(pixels); }

std::vector<GroundPiecesMsg> GroundPieceSender::update(const PixelGround& pixels, uint16_t ground, uint32_t tick) {
    Packer out(pixels, ground, tick);
    if (!state_) state_ = stateOf(pixels), ground_ = ground; // (nobody can have anything yet: whoever comes asks)
    if (state_ != stateOf(pixels) || ground_ != ground) {
        state_ = stateOf(pixels), ground_ = ground;
        repeat_ = 6;
        std::vector<uint32_t> numbers;
        if (!nothing(pixels)) {
            out.add(0, tableOf(pixels));
            for (const GroundPiece& p : pixels.pieces())
                for (const GroundLayer& l : p.layers) numbers.push_back(l.number);
            for (const GroundLayer& l : pixels.layers()) numbers.push_back(l.number);
            for (const uint32_t n : numbers) {
                if (std::ranges::find(masks_, n) != masks_.end()) continue;
                std::vector<uint8_t> bytes;
                maskOf(pixels, n)->pack(bytes);
                out.add(n, bytes);
            }
        }
        masks_ = std::move(numbers);
        out.alone();
    } else if (!pixels.pieces().empty() || repeat_ > 0) {
        const auto now = placesOf(pixels);
        const bool moved = !std::ranges::equal(now, places_, [](const auto& a, const auto& b) { return a.number == b.number && a.right == b.right && a.down == b.down; });
        if (moved) repeat_ = 6;
        if ((repeat_ > 0 && tick % 2 == 0) || tick % 30 == 11) {
            out.alone();
            repeat_ = std::max(repeat_ - 1, 0);
            places_ = now;
        }
    }
    return std::move(out.messages);
}

std::vector<GroundPiecesMsg> GroundPieceSender::answer(const PixelGround& pixels, uint16_t ground, uint32_t tick,
                                                       std::span<const GroundRequestMsg::Part> asked, size_t most) const {
    if (most == 0) return {};
    Packer out(pixels, ground, tick, most);
    if (!nothing(pixels)) {
        // Every block is packed once and nothing of it goes out twice, whatever is asked for
        std::vector<std::pair<uint32_t, uint16_t>> parts;
        for (const GroundRequestMsg::Part& p : asked) parts.emplace_back(p.number, p.index);
        std::ranges::sort(parts);
        parts.erase(std::ranges::unique(parts).begin(), parts.end());
        std::vector<uint8_t> bytes;
        for (size_t i = 0, end; i < parts.size() && !out.full(); i = end) {
            const uint32_t number = parts[i].first;
            for (end = i; end < parts.size() && parts[end].first == number;) ++end;
            bytes.clear();
            if (number == 0) bytes = tableOf(pixels);
            else if (const GroundMask* mask = maskOf(pixels, number)) mask->pack(bytes);
            if (bytes.empty()) continue;
            if (parts[end - 1].second == GroundRequestMsg::Part::kAll) out.add(number, bytes); // (it is the largest index)
            else
                for (size_t k = i; k < end; ++k) out.add(number, bytes, parts[k].second);
        }
    }
    out.alone();
    return std::move(out.messages);
}

// ---------------------------------------------------------------------------------------------------------------------
// The player
// ---------------------------------------------------------------------------------------------------------------------
bool GroundPieceReceiver::Block::complete() const {
    return !parts.empty() && std::ranges::none_of(parts, [](const auto& p) { return p.empty(); });
}

std::vector<uint8_t> GroundPieceReceiver::Block::whole() const {
    std::vector<uint8_t> out;
    for (const auto& p : parts) out.insert(out.end(), p.begin(), p.end());
    return out;
}

std::vector<uint32_t> GroundPieceReceiver::Table::numbers() const {
    std::vector<uint32_t> out;
    for (const Piece& p : pieces)
        for (const Layer& l : p.layers) out.push_back(l.number);
    for (const Layer& l : layers) out.push_back(l.number);
    return out;
}

std::optional<GroundPieceReceiver::Table> GroundPieceReceiver::Table::read(std::span<const uint8_t> bytes) {
    packed::Reader in{bytes};
    Table t;
    auto layers = [&](std::vector<Layer>& list) {
        const uint32_t n = in.number();
        if (!in.ok || n > bytes.size()) return in.ok = false;
        for (uint32_t i = 0; i < n && in.ok; ++i) {
            Layer l;
            l.number = in.number(), l.dx = in.signedNumber(), l.dy = in.signedNumber();
            in.ok = in.ok && l.number != 0 && std::abs((int64_t)l.dx) < 1 << 20 && std::abs((int64_t)l.dy) < 1 << 20;
            list.push_back(l);
        }
        return in.ok;
    };
    const uint32_t pieces = in.number();
    if (!in.ok || pieces > (uint32_t)kMaxGroundPieces) return std::nullopt;
    for (uint32_t i = 0; i < pieces; ++i) {
        Piece p;
        p.piece.slot = (int)in.number(), p.piece.number = in.number(), p.piece.born = in.number();
        if (!layers(p.layers)) return std::nullopt;
        const uint32_t prints = in.number();
        if (!in.ok || prints > (uint32_t)kGroundStamps) return std::nullopt;
        for (uint32_t k = 0; k < prints; ++k) {
            GroundStamp s;
            s.x = (int16_t)in.signedNumber(), s.y = (int16_t)in.signedNumber(), s.width = (int16_t)in.signedNumber();
            s.height = (uint16_t)in.number(), s.frame = (uint8_t)in.number();
            p.piece.prints.push_back({s, {}, 0});
        }
        const uint32_t cracks = in.number();
        if (!in.ok || cracks > bytes.size() - in.at) return std::nullopt;
        if (cracks) {
            GroundMask mask;
            if (!GroundMask::unpack(bytes.subspan(in.at, cracks), mask)) return std::nullopt;
            p.piece.cracks = std::make_shared<const GroundMask>(std::move(mask));
            in.at += cracks;
        }
        t.pieces.push_back(std::move(p));
    }
    if (!layers(t.layers)) return std::nullopt;
    const uint32_t ended = in.number();
    if (!in.ok || ended > PixelGround::kEnded) return std::nullopt;
    for (uint32_t i = 0; i < ended; ++i) {
        PixelGround::Ended e;
        e.number = in.number(), e.state = in.number(), e.kept = in.number() != 0, e.right = in.signedNumber(), e.down = in.signedNumber();
        t.ended.push_back(e);
    }
    return in.ok && in.at == bytes.size() ? std::optional(std::move(t)) : std::nullopt;
}

void GroundPieceReceiver::clear() { *this = {}; }

void GroundPieceReceiver::want(uint32_t state, bool none, double now) {
    if (!later(state, wanted_)) return;
    wanted_ = state, none_ = none;
    table_.reset();
    blocks_.erase(0);
    unanswered_ = 0;
    askAt_ = now + kFirstAsk;
}

bool GroundPieceReceiver::ready(const GroundMsg& msg, PixelGround& pixels, double now) {
    want(msg.pieces, msg.noPieces, now);
    if (none_ && applied_ != wanted_) apply(pixels);
    if (!later(msg.pieces, applied_)) return true;
    if (held_.size() < kMostHeld) held_.emplace_back(msg, now); // (more: the revisions tell what is missing)
    return false;
}

std::vector<GroundMsg> GroundPieceReceiver::released(double now) {
    std::vector<GroundMsg> out;
    std::erase_if(held_, [&](std::pair<GroundMsg, double>& h) {
        if (later(h.first.pieces, applied_) && now - h.second < kLongest) return false;
        out.push_back(std::move(h.first));
        return true;
    });
    return out;
}

void GroundPieceReceiver::placed(PixelGround& pixels, int chunk, uint32_t pieces) {
    chunks_.resize((size_t)pixels.chunkCount());
    if (chunk < 0 || chunk >= pixels.chunkCount()) return;
    chunks_[(size_t)chunk] = pieces;
    std::vector<uint8_t> only;
    for (const GroundPiece& p : pixels.pieces()) {
        if (!later(p.born, pieces)) continue;
        if (only.empty()) only.assign((size_t)pixels.chunkCount(), 0), only[(size_t)chunk] = 1;
        pixels.foresee(*p.mask, 0, 0, false, only);
    }
}

void GroundPieceReceiver::take(const GroundPiecesMsg& msg, PixelGround& pixels, double now) {
    want(msg.state, msg.none, now);
    if (tick_ == 0 || (int32_t)(msg.tick - tick_) >= 0) {
        tick_ = msg.tick;
        places_.clear();
        for (const GroundPiecesMsg::Place& p : msg.places) places_[p.number] = p, pixels.placePiece(p.number, p.right, p.down);
    }
    // (what the table does not name belongs to a piece that is over: it would be kept for ever)
    std::vector<uint32_t> named;
    auto name = [&] {
        named = table_->numbers();
        std::erase_if(blocks_, [&](const auto& b) { return std::ranges::find(named, b.first) == named.end(); });
    };
    if (table_) name();
    for (const GroundPiecesMsg::Part& p : msg.parts) {
        if (none_ || (table_ && std::ranges::find(named, p.number) == named.end())) continue;
        if (p.count == 0 || p.index >= p.count || p.bytes.empty() || (p.number == 0 ? msg.state != wanted_ || table_ : masks_.contains(p.number))) continue;
        if (!blocks_.contains(p.number) && blocks_.size() >= kMostBlocks) continue;
        Block& b = blocks_[p.number];
        if (b.parts.size() != p.count) b.parts.assign(p.count, {});
        if (b.parts[p.index].empty()) unanswered_ = 0;
        b.parts[p.index] = p.bytes;
        if (!b.complete()) continue;
        const std::vector<uint8_t> whole = b.whole();
        blocks_.erase(p.number);
        if (p.number == 0) {
            table_ = Table::read(whole);
            if (table_) name();
        } else if (GroundMask mask; GroundMask::unpack(whole, mask)) masks_[p.number] = std::make_shared<const GroundMask>(std::move(mask));
    }
    if (applied_ == wanted_) return;
    if (none_ || (table_ && std::ranges::all_of(table_->numbers(), [&](uint32_t n) { return masks_.contains(n); }))) apply(pixels);
}

std::vector<uint8_t> GroundPieceReceiver::before(uint32_t state, const PixelGround& pixels) const {
    std::vector<uint8_t> out((size_t)pixels.chunkCount(), 1);
    for (size_t i = 0; i < out.size() && i < chunks_.size(); ++i) out[i] = later(state, chunks_[i]);
    return out;
}

void GroundPieceReceiver::apply(PixelGround& pixels) {
    applied_ = wanted_;
    if (none_) {
        pixels.setPieces({}, {}, wanted_);
        masks_.clear(), blocks_.clear();
        return;
    }
    const std::vector<GroundPiece> old = pixels.pieces();
    auto layersOf = [&](const std::vector<Layer>& list) {
        std::vector<GroundLayer> out;
        for (const Layer& l : list) out.push_back({l.number, l.dx, l.dy, masks_[l.number]});
        return out;
    };
    std::vector<GroundPiece> pieces;
    for (Piece& p : table_->pieces) {
        p.piece.layers = layersOf(p.layers);
        if (const auto place = places_.find(p.piece.number); place != places_.end()) p.piece.right = place->second.right, p.piece.down = place->second.down;
        std::erase_if(p.piece.prints, [&](const GroundPiece::Print& print) { return !pixels.validPrint(print.stamp); });
        if (p.piece.complete()) pieces.push_back(std::move(p.piece));
    }
    // What became ground again, then what came loose: in chunks that are from before
    for (const GroundPiece& p : old) {
        const auto e = std::ranges::find(table_->ended, p.number, &PixelGround::Ended::number);
        if (e == table_->ended.end() || !e->kept) continue;
        const auto whole = [](int32_t v) { return (v + GroundPiece::kUnits / 2) >> 8; }; // (as PixelGround::endPiece)
        static_assert(GroundPiece::kUnits == 1 << 8);
        pixels.foresee(*p.mask, whole(e->right), whole(e->down), true, before(e->state, pixels));
    }
    for (const GroundPiece& p : pieces)
        if (std::ranges::find(old, p.number, &GroundPiece::number) == old.end()) pixels.foresee(*p.mask, 0, 0, false, before(p.born, pixels));
    pixels.setPieces(std::move(pieces), layersOf(table_->layers), wanted_);
    const std::vector<uint32_t> used = table_->numbers();
    std::erase_if(masks_, [&](const auto& m) { return std::ranges::find(used, m.first) == used.end(); });
}

GroundRequestMsg GroundPieceReceiver::missing(double now) {
    GroundRequestMsg out;
    if (applied_ == wanted_ || none_ || now < askAt_) return out;
    askAt_ = now + kAskAgain;
    if (++unanswered_ > kPatience) table_.reset(), blocks_.clear(), unanswered_ = 0;
    auto ask = [&](uint32_t number) {
        const auto b = blocks_.find(number);
        if (b == blocks_.end()) out.parts.push_back({number});
        else
            for (size_t i = 0; i < b->second.parts.size(); ++i)
                if (b->second.parts[i].empty()) out.parts.push_back({number, (uint16_t)i});
    };
    if (!table_) ask(0);
    else
        for (const uint32_t n : table_->numbers())
            if (!masks_.contains(n)) ask(n);
    if (out.parts.size() > (size_t)kGroundRequestParts) out.parts.resize((size_t)kGroundRequestParts);
    return out;
}
