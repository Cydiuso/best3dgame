// Loose pieces of a ground of pixels (world/GroundPieces.h): what comes loose, moving, becoming ground again, saving, time
#include "math/Random.h"
#include "net/GroundSync.h"
#include "server/WorldStore.h"
#include "world/PixelGround.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <sstream>

namespace {
void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

bool near(float a, float b) { return std::abs(a - b) < 1e-3f; }

// So many pixels (16 per m), air can be filled with material 1, material 2 is hard
PixelGround map(int width, int height) {
    PixelGround g;
    std::istringstream size("0 0 " + std::to_string(width) + " " + std::to_string(height) + " 1 16"), fill("1"), one("a.png"), two("b.png"), none;
    g.readLine("ground", size);
    g.readLine("groundfill", fill);
    g.readLine("material", one);
    g.readLine("material", two);
    g.readLine("materialhard", none);
    return g;
}

void box(PixelGround& g, int x0, int y0, int x1, int y1, int material) {
    for (int r = y0; r < y1; ++r)
        for (int c = x0; c < x1; ++c) g.setMaterial(c, r, material);
}

bool same(const PixelGround& a, const PixelGround& b) {
    for (int r = 0; r < a.height(); ++r)
        for (int c = 0; c < a.width(); ++c)
            if (a.solid(c, r) != b.solid(c, r) || a.material(c, r) != b.material(c, r) || a.cracked(c, r) != b.cracked(c, r)) return false;
    return a.prints() == b.prints();
}

int solid(const PixelGround& g) {
    int n = 0;
    for (int r = 0; r < g.height(); ++r)
        for (int c = 0; c < g.width(); ++c) n += g.solid(c, r);
    return n;
}

void masks() {
    GroundMask m(5, 7, 200, 9);
    m.add(5, 205, 7);
    m.add(60, 140, 8), m.add(150, 151, 8);
    m.add(68, 69, 10), m.add(69, 133, 10);
    m.add(61, 141, 11), m.add(150, 152, 11);
    m.add(61, 141, 12), m.add(150, 152, 12);
    m.add(204, 205, 15);
    check(m.count() == 200 + 81 + 65 + 82 + 82 + 1, "pixels of a mask");
    for (int c = -70; c < 280; c += 7)
        for (int r = 6; r < 18; ++r) {
            const uint64_t w = m.word(c, r);
            for (int i = 0; i < 64; ++i) check((w >> i & 1) == (uint64_t)m.at(c + i, r), "64 pixels from any column on");
        }
    std::vector<uint8_t> bytes;
    m.pack(bytes);
    GroundMask back;
    check(bytes.size() < 60 && GroundMask::unpack(bytes, back) && back.bits == m.bits && back.x == 5 && back.y == 7 && back.width == 200, "packed and back");
    for (size_t n = 0; n < bytes.size(); ++n) check(!GroundMask::unpack({bytes.data(), n}, back), "a part of a mask is none");
    for (size_t i = 0; i < bytes.size(); ++i)
        for (int v = 0; v < 256; ++v) {
            std::vector<uint8_t> wrong = bytes;
            wrong[i] = (uint8_t)v;
            GroundMask::unpack(wrong, back); // (whatever comes: no crash, sanitizers)
        }
    GroundMask small(0, 0, 300, 300);
    small.add(130, 135, 40);
    const GroundMask t = small.trimmed();
    check(t.x == 130 && t.y == 40 && t.width == 5 && t.height == 1 && t.count() == 5, "smallest box");
    check(GroundMask(0, 0, 90, 4).trimmed().empty(), "nothing in it");
}

void comesLoose() {
    PixelGround g = map(400, 256); // 25 x 16 m
    box(g, 0, 240, 400, 256, 1);   // the foot, 1 m
    box(g, 100, 100, 180, 132, 1); // a slab of 5 x 2 m in the air
    box(g, 200, 100, 204, 104, 1); // a crumb
    box(g, 220, 100, 260, 120, 1), box(g, 238, 120, 242, 240, 1); // a table that stands on the foot
    box(g, 300, 100, 340, 120, 1), box(g, 339, 119, 340, 120, 2); // one with a hard pixel
    const PixelGround before = g;
    std::vector<int> changed;
    const auto held = g.loosen(1, 1, std::vector<PixelGround::Anchor>{{7.5f, 9, 1}, {12.6f, 9.6f, 0.1f}});
    check(held.pieces == 0 && held.pixels == 0 && same(g, before) && !g.carved(), "anchors hold");
    const auto loose = g.loosen(1, 1, {}, &changed);
    check(loose.pieces == 1 && loose.pixels == 16 && g.pieces().size() == 1 && g.carved(), "one piece, one crumb");
    check(!g.solid(100, 100) && !g.solid(201, 101) && g.solid(230, 110) && g.solid(310, 110), "the hole, the table, the hard one");
    check(!changed.empty() && changed.size() <= 6, "only the chunks it touches");
    const auto b = g.pieceBox(*g.piece(1));
    check(near(b.left, 6.25f) && near(b.right, 11.25f) && near(b.top, 9.75f) && near(b.bottom, 7.75f) && near(b.area, 10) && near(b.x, 8.75f) && near(b.y, 8.75f), "its box and middle");
    check(g.loosen(1, 1, {}).pieces == 0, "nothing more");

    // Falls onto the foot, whatever the steps: exactly on it, and stays there
    PixelGround far = g;
    const auto down = far.movePiece(1, 0, -50);
    check(down.blocked && near(down.y, -6.75f) && down.x == 0 && near(far.pieceBox(*far.piece(1)).bottom, 1), "one large step does not jump through");
    check(far.movePiece(1, 0, -0.01f).y == 0 && far.movePiece(1, 0, -0.01f).blocked, "rests");
    float v = 0, y = 0;
    bool  landed = false;
    for (int i = 0; i < 400 && !landed; ++i) {
        v += 9.81f / 60;
        const auto step = g.movePiece(1, 0, -v / 60);
        y += step.y;
        landed = step.blocked;
        check(step.x == 0, "straight down");
    }
    check(landed && near(y, -6.75f), "falls as far as the foot");
    check(near(g.movePiece(1, 3.03f, 0).x, 3.03f) && !g.movePiece(1, 0.01f, 0).blocked, "slides along it");
    const auto wall = g.movePiece(1, 5, 0); // (the table's leg at 14.875 m)
    check(wall.blocked && near(g.pieceBox(*g.piece(1)).right, 238 / 16.0f), "up to the leg");
    const auto skew = g.movePiece(1, -1, 0.5f);
    check(!skew.blocked && near(skew.x, -1) && near(skew.y, 0.5f), "away from it");
    check(g.movePiece(1, std::numeric_limits<float>::quiet_NaN(), 0).x == 0 && !g.movePiece(9, 1, 1).blocked, "no number, no piece");

    check(near(g.movePiece(1, 0, -2).y, -0.5f), "down again");

    // Asked about it where it is now
    const auto at = g.pieceBox(*g.piece(1));
    check(g.pieceContact(1, at.x, at.top + 0.4f, 0.5f).touching && std::abs(g.pieceContact(1, at.x, at.top + 0.4f, 0.5f).direction + 90) < 2 &&
              std::abs(g.pieceContact(1, at.x, at.top + 0.4f, 0.5f).depth - 0.1f) < 0.01f && !g.pieceContact(1, at.x, at.top + 0.6f, 0.5f).touching, "a circle on top");
    const auto probe = g.pieceProbe(1, at.x, 100, 200);
    check(probe.found && near(probe.top, at.top) && near(probe.bottom, at.bottom) && !g.pieceProbe(1, at.x, at.bottom - 0.1f, 5).found &&
              !g.pieceProbe(1, at.left - 0.1f, 100, 200).found && !g.pieceProbe(2, at.x, 100, 200).found, "a column of it");

    // Ground again there, with the look of where it came from; then loose once more with the same layer
    const int all = solid(g);
    check(g.endPiece(1, true, &changed) && g.pieces().empty() && solid(g) == all + 80 * 32 && g.layers().size() == 1, "ground again");
    const uint32_t number = g.layers()[0].number;
    g.carve(at.x, at.y, 0.5f);
    PixelGround dug = g;
    check(g.loosen(0.5f, 1, {}).pieces == 0, "it lies on the foot");
    dug.dig(0, 1, 25, 1, 0.3f);
    dug.dig(at.left - 1, at.bottom, at.right + 1, at.bottom, 0.2f);
    const auto again = dug.loosen(0.2f, 1, {});
    check(again.pieces == 2 && dug.layers().empty(), "it and the table");
    const GroundPiece* slab = nullptr;
    for (const GroundPiece& p : dug.pieces())
        if (p.layers.size() == 1 && p.layers[0].dx != 0) slab = &p;
    check(slab && slab->layers[0].number != number && slab->layers[0].dx == g.layers()[0].dx && slab->layers[0].dy == g.layers()[0].dy, "keeps the look it had");
    check(!dug.endPiece(20, true) && dug.endPiece(slab->slot, false) && dug.pieces().size() == 1, "gone");
    dug.uncarveAll();
    check(dug.pieces().empty() && !dug.carved() && solid(dug) == solid(before), "a new match has none");
}

void putBack() {
    PixelGround g = map(400, 256);
    std::istringstream brush("1 1 4 4 a.png");
    g.readLine("groundbrush", brush);
    for (int i = 0; i < 4; ++i) {
        std::istringstream row("f");
        g.readLine("brushrow", row);
    }
    box(g, 0, 240, 400, 256, 1);
    box(g, 100, 100, 150, 132, 3); // (the map's)
    std::istringstream three("c.png"), hits("2");
    g.readLine("material", three);
    g.readLine("materialhits", hits);
    g.stamp(11, 9, 3, 1, true, 0.2f, 7); // and what the rules have filled
    check(g.print(12, 9.9f, 2, 2, 1, false) > 0 && g.print(6.5f, 9.7f, 1, 1, 1, true) > 0, "pictures on it");
    check(g.dig(6.4f, 8, 6.4f, 8, 0.4f).cracked > 0, "cracked");
    const PixelGround before = g;
    std::vector<int> changed;
    check(g.loosen(1, 1, {}, &changed).pieces == 1 && g.prints().empty() && g.piece(1)->prints.size() == 2 && g.piece(1)->cracks, "takes its pictures along");
    const PixelGround loose = g;
    check(!same(g, before), "a hole");
    g.movePiece(1, 0, -2), g.movePiece(1, 0, 2);
    check(g.endPiece(1, true) && same(g, before) && g.layers().empty() && g.inkRuns(0) == before.inkRuns(0) && g.inkRuns(1) == before.inkRuns(1), "put back: as before");
    for (int c = 0; c < g.chunkCount(); ++c)
        check(std::ranges::equal(g.chunkBits(c), before.chunkBits(c)) && std::ranges::equal(g.chunkCracks(c), before.chunkCracks(c)), "bit for bit");
    // Elsewhere its pictures come along and can be taken out
    g = loose;
    g.movePiece(1, 0, -3);
    check(g.endPiece(1, true) && g.prints().size() == 2 && g.layers().size() == 1 && g.removePrint(12, 7.5f) == 1, "pictures at the new place");
    // Moments and bring back
    PixelGround now = loose;
    now.endPiece(1, false);
    const uint32_t state = now.pieceState();
    check(now.bringBack(loose, &changed) == 1 && now.pieces().size() == 1 && now.pieceState() != state && now.bringBack(before) > 0 && now.pieces().empty() && same(now, before), "a kept moment");
    // Rock that lies still where a part of it is: only the part comes loose
    now = loose;
    now.setHeight(300);
    check(now.pieces().empty(), "another height: none");
}

void fewAndMany() {
    PixelGround g = map(1024, 256);
    box(g, 0, 250, 1024, 256, 1);
    for (int i = 0; i < 30; ++i) box(g, 10 + i * 32, 50, 10 + i * 32 + 8 + i / 2, 66, 1);
    const auto loose = g.loosen(0.3f, 0.2f, {});
    check(loose.pieces == PixelGround::kMaxPieces && loose.pixels == 0 && g.solid(12, 55) && !g.solid(10 + 29 * 32, 55), "the smallest stay");
    // Two on top of each other: the upper one waits for the lower one
    PixelGround two = map(256, 256);
    box(two, 0, 250, 256, 256, 1), box(two, 50, 50, 90, 70, 1), box(two, 60, 80, 100, 100, 1);
    check(two.loosen(0.3f, 0.2f, {}).pieces == 2, "two pieces");
    const auto top = two.movePiece(1, 0, -30);
    check(top.blocked && near(top.y, -10 / 16.0f), "one rests on the other");
    two.movePiece(2, 0, -1.03f);
    check(near(two.movePiece(1, 0, -30).y, -16 / 16.0f), "and follows it (one between two pixels takes up both)");
}

void saved() {
    namespace fs = std::filesystem;
    const auto path = fs::temp_directory_path() / ("b3d-pieces-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
#ifdef _WIN32
    _wputenv_s(L"LOCALAPPDATA", path.c_str());
#else
    setenv("XDG_DATA_HOME", path.string().c_str(), 1);
#endif
    PixelGround plain = map(400, 256);
    box(plain, 0, 240, 400, 256, 1);
    PixelGround g = plain;
    g.stamp(6, 9, 3, 1, true, 0.3f, 7), g.stamp(16, 9, 3, 1, true, 0.3f, 8);
    check(g.loosen(1, 1, {}).pieces == 2, "two to save");
    g.movePiece(1, 0.1f, -2.013f);
    g.movePiece(2, 0, -3);
    g.endPiece(2, true);
    std::string error;
    check(WorldStore::saveKeptGround("pieces", 1, g, error), "saved");
    PixelGround back = plain;
    check(WorldStore::loadKeptGround("pieces", 1, back).empty() && same(back, g) && back.pieces().size() == 1 && back.layers().size() == 1, "loaded");
    const GroundPiece &a = *g.piece(1), &b = *back.piece(1);
    check(a.right == b.right && a.down == b.down && a.mask->bits == b.mask->bits && a.pixels == b.pixels && a.layers[0].dx == b.layers[0].dx, "the same piece");
    check(back.layers()[0].mask->bits == g.layers()[0].mask->bits && back.layers()[0].dy == g.layers()[0].dy, "the same look");
    fs::remove_all(path);
}

// Server and player with the messages between them, any of which is lost, late or overtaken by another
struct Line {
    PixelGround         server, player;
    GroundPieceSender   sender;
    GroundPieceReceiver receiver;
    std::vector<int>    changed;
    std::vector<std::pair<double, std::vector<uint8_t>>> way; // to the player, when it arrives
    std::vector<std::pair<double, std::vector<uint8_t>>> back;
    Random   random{5};
    float    loss = 0;
    double   now = 1;
    uint32_t tick = 60;
    size_t   bytes = 0, largest = 0;

    void put(std::vector<std::pair<double, std::vector<uint8_t>>>& to, std::vector<uint8_t> packet) {
        check(packet.size() <= (size_t)kMaxPacketSize, "fits into a packet");
        bytes += packet.size();
        largest = std::max(largest, packet.size());
        if (random.uniform() >= loss) to.emplace_back(now + (loss > 0 ? 0.01 + 0.05 * random.uniform() : 0), std::move(packet));
    }
    void toPlayer(const ServerMessage& m) { put(way, encode(m)); }
    void chunks(std::span<const int> list) {
        for (const int c : list) {
            GroundMsg m{.count = (uint16_t)server.chunkCount(), .height = (uint16_t)server.height()};
            GroundPieceSender::note(server, m);
            GroundMsg::Chunk chunk{.index = (uint16_t)c, .revision = server.revision(c)};
            std::ranges::copy(server.chunkBits(c), chunk.rows.begin());
            std::ranges::copy(server.chunkCracks(c), chunk.cracks.begin());
            m.chunks.push_back(chunk);
            toPlayer(m);
        }
    }
    void revisions() {
        GroundMsg m{.count = (uint16_t)server.chunkCount(), .height = (uint16_t)server.height(), .prints = server.prints()};
        GroundPieceSender::note(server, m);
        for (int c = 0; c < server.chunkCount(); ++c) m.revisions.push_back(server.revision(c));
        toPlayer(m);
    }
    void use(const GroundMsg& m) {
        if (!m.revisions.empty()) player.setPrints(m.prints);
        for (const GroundMsg::Chunk& c : m.chunks) {
            if ((int32_t)(c.revision - player.revision(c.index)) < 0) continue;
            player.setChunk(c.index, c.rows, c.cracks, c.revision);
            receiver.placed(player, c.index, m.pieces);
        }
        GroundRequestMsg want;
        for (size_t i = 0; i < m.revisions.size(); ++i)
            if (player.revision((int)i) != m.revisions[i]) want.chunks.push_back((uint16_t)i);
        if (!want.chunks.empty()) put(back, encode(ClientMessage(want)));
    }
    void step() { // a tick of both
        for (const GroundPiecesMsg& m : sender.update(server, 0, tick)) toPlayer(m);
        chunks(changed);
        changed.clear();
        if (tick % 30 == 7) revisions();
        ++tick, now += 1 / 60.0;
        auto arrived = [&](auto& list) {
            std::vector<std::vector<uint8_t>> out;
            std::erase_if(list, [&](auto& p) { return p.first <= now && (out.push_back(std::move(p.second)), true); });
            return out;
        };
        for (const auto& packet : arrived(way)) {
            const auto message = decodeServerMessage(packet);
            check(message.has_value(), "a message that can be read");
            if (const auto* m = std::get_if<GroundMsg>(&*message)) {
                if (receiver.ready(*m, player, now)) use(*m);
            } else receiver.take(std::get<GroundPiecesMsg>(*message), player, now);
        }
        for (const GroundMsg& m : receiver.released(now)) use(m);
        if (const GroundRequestMsg want = receiver.missing(now); !want.parts.empty()) put(back, encode(ClientMessage(want)));
        for (const auto& packet : arrived(back)) {
            const auto message = decodeClientMessage(packet);
            check(message.has_value(), "a request that can be read");
            const auto& ask = std::get<GroundRequestMsg>(*message);
            if (!ask.parts.empty()) for (const GroundPiecesMsg& m : sender.answer(server, 0, tick, ask.parts)) toPlayer(m);
            chunks(std::vector<int>(ask.chunks.begin(), ask.chunks.end()));
        }
    }
};

int64_t rock(const PixelGround& g) {
    int64_t n = solid(g);
    for (const GroundPiece& p : g.pieces()) n += p.pixels;
    return n;
}

bool samePieces(const PixelGround& a, const PixelGround& b) {
    return std::ranges::equal(a.pieces(), b.pieces(), [](const GroundPiece& p, const GroundPiece& q) {
        return p.slot == q.slot && p.number == q.number && p.right == q.right && p.down == q.down && p.pixels == q.pixels && p.prints.size() == q.prints.size() &&
               std::ranges::equal(p.layers, q.layers, [](const GroundLayer& l, const GroundLayer& m) { return l.number == m.number && l.dx == m.dx && l.dy == m.dy && l.mask->bits == m.mask->bits; });
    }) && std::ranges::equal(a.layers(), b.layers(), [](const GroundLayer& l, const GroundLayer& m) { return l.number == m.number && l.dx == m.dx && l.dy == m.dy; });
}

void overTheLine(float loss) {
    Line line;
    line.loss = loss;
    line.random = Random(7 + (uint64_t)(loss * 100));
    line.server = map(512, 384); // 32 x 24 m
    box(line.server, 0, 368, 512, 384, 1);
    line.player = line.server;
    PixelGround& g = line.server;
    g.stamp(16, 16, 10, 3, true, 0.6f, 3, &line.changed);
    for (int i = 0; i < 900; ++i) line.step();
    check(same(g, line.player), "the island is there");
    const int64_t all = rock(g);
    line.bytes = 0;
    check(g.loosen(0.5f, 1, {}, &line.changed).pieces == 1, "comes loose");
    int64_t left = all;
    bool    landed = false, broken = false;
    float   v = 0;
    int     seen = 0;
    for (int i = 0; i < 900; ++i) {
        if (!broken && i == 40) { // a shot into it: a slice goes, what is left is two pieces
            for (const GroundPiece& p : std::vector(g.pieces())) g.endPiece(p.slot, true, &line.changed);
            line.server.dig(16, 10, 16, 22, 0.3f, &line.changed);
            check(g.loosen(0.5f, 1, {}, &line.changed).pieces == 2, "breaks in two");
            left = rock(g), broken = true;
        }
        v = std::min(v + 9.81f / 60, 8.0f);
        for (const GroundPiece& p : std::vector(g.pieces()))
            if (g.movePiece(p.slot, 0, -v / 60).blocked) landed = true, g.endPiece(p.slot, true, &line.changed);
        line.step();
        const int64_t now = rock(line.player);
        check(now == all || now == left || (broken && loss > 0 && i < 300), "never a hole without its piece, never both");
        seen += !line.player.pieces().empty();
    }
    check(landed && seen > 60 && line.receiver.complete() && same(g, line.player) && samePieces(g, line.player) && rock(line.player) == left, "the same in the end");
    std::printf("Pieces over a line that loses %.0f %%: %zu bytes, the largest packet %zu\n", loss * 100, line.bytes, line.largest);

    // One that joins while pieces are in the air and others have become ground elsewhere
    line.server.stamp(8, 20, 4, 1.5f, true, 0.2f, 9, &line.changed);
    line.server.loosen(0.5f, 1, {}, &line.changed);
    line.step();
    check(!g.pieces().empty() && !g.layers().empty(), "something to join into");
    line.way.clear(), line.back.clear();
    line.receiver.clear();
    line.player = map(512, 384);
    box(line.player, 0, 368, 512, 384, 1);
    for (int i = 0; i < 900; ++i) {
        if (i < 200)
            for (const GroundPiece& p : std::vector(g.pieces())) g.movePiece(p.slot, 0.01f, -0.01f);
        line.step();
    }
    check(line.receiver.complete() && same(g, line.player) && samePieces(g, line.player), "who joins later has the same");
    g.uncarveAll(&line.changed);
    for (int i = 0; i < 900; ++i) line.step();
    check(same(g, line.player) && line.player.pieces().empty() && line.player.layers().empty(), "all gone with a new match");
}

// Slabs of a stone that cracks first: with their cracks the table takes several messages
PixelGround slabs() {
    PixelGround g = map(512, 384);
    std::istringstream three("c.png"), hits("2");
    g.readLine("material", three);
    g.readLine("materialhits", hits);
    box(g, 0, 368, 512, 384, 1);
    for (int i = 0; i < 8; ++i) box(g, 8 + 62 * i, 20, 56 + 62 * i, 80, 3);
    return g;
}
void crack(Line& line) {
    PixelGround& g = line.server;
    for (int i = 0; i < 8; ++i)
        for (int k = 0; k < 9; ++k) {
            const float x = g.left + (float)(14 + 62 * i + 4 * k) * g.pixelSize(), y = g.top() - (float)(26 + 6 * k) * g.pixelSize();
            check(g.dig(x, y, x, y, 0.3f, &line.changed).cracked > 0, "cracked");
        }
}

// The table of a state is the same whenever its parts are sent: they come one by one while the pieces fall
void tableWhileFalling() {
    using Part = GroundRequestMsg::Part;
    {
        PixelGround g = slabs(), player = g;
        Line line;
        line.server = g;
        crack(line);
        g = line.server;
        check(g.loosen(0.5f, 1, {}).pieces == 8, "eight slabs");
        const Part table[] = {{0}};
        std::vector<Part> pixels;
        for (const GroundPiece& p : g.pieces()) pixels.push_back({p.layers[0].number});
        GroundPieceReceiver receiver;
        for (GroundPiecesMsg m : line.sender.answer(g, 0, 10, table)) {
            std::erase_if(m.parts, [](const auto& p) { return p.index > 0; }); // (the others are lost)
            receiver.take(m, player, 1);
        }
        for (const GroundPiece& p : std::vector(g.pieces())) g.movePiece(p.slot, 0, -0.25f);
        for (GroundPiecesMsg m : line.sender.answer(g, 0, 20, table)) {
            std::erase_if(m.parts, [](const auto& p) { return p.index == 0; });
            receiver.take(m, player, 1);
        }
        for (const GroundPiecesMsg& m : line.sender.answer(g, 0, 21, pixels)) receiver.take(m, player, 1);
        check(receiver.complete() && samePieces(g, player), "parts of the table from before and after they fell fit together");
    }
    for (int seed = 0; seed < 12; ++seed) {
        Line line;
        line.random = Random(100 + (uint64_t)seed);
        line.server = line.player = slabs();
        crack(line);
        PixelGround& g = line.server;
        check(g.loosen(0.5f, 1, {}, &line.changed).pieces == 8, "eight slabs");
        line.step();
        const Part table[] = {{0}};
        check(line.sender.answer(g, 0, line.tick, table).size() > 1, "a table of several messages");
        line.way.clear(), line.back.clear(), line.receiver.clear();
        line.player = slabs();
        line.loss = 0.5f;
        int complete = 0;
        for (int i = 0; i < 260; ++i) { // (they fall all the time)
            for (const GroundPiece& p : std::vector(g.pieces())) g.movePiece(p.slot, 0, -0.002f * (float)(i % 9));
            line.step();
            if (!complete && line.receiver.complete() && !line.player.pieces().empty()) complete = i;
        }
        check(complete > 0 && line.player.pieces().size() == 8, "who joins has them while they fall");
        line.loss = 0;
        for (int i = 0; i < 200; ++i) line.step();
        check(samePieces(g, line.player) && same(g, line.player), "and they are the same");
        for (int i = 0; i < 8; ++i) check(line.player.pieces()[(size_t)i].cracks->bits == g.pieces()[(size_t)i].cracks->bits, "with their cracks");
    }
}

void requests() {
    using Part = GroundRequestMsg::Part;
    Line line;
    line.server = line.player = slabs();
    crack(line);
    PixelGround& g = line.server;
    check(g.loosen(0.5f, 1, {}, &line.changed).pieces == 8, "eight slabs");
    const uint32_t a = g.pieces()[0].layers[0].number, b = g.pieces()[1].layers[0].number;
    auto bytes = [&](const std::vector<Part>& asked, size_t most = GroundPieceSender::kMostAnswers) {
        size_t n = 0;
        for (const GroundPiecesMsg& m : line.sender.answer(g, 0, 1, asked, most))
            for (const GroundPiecesMsg::Part& p : m.parts) n += p.bytes.size();
        return n;
    };
    const std::vector<Part> once{{0}, {a}, {b}};
    std::vector<Part> often;
    for (int i = 0; i < 33; ++i) often.insert(often.end(), {{0}, {a}, {b}, {0, 1}, {a, 0}});
    check(bytes(once) > 1000 && bytes(often) == bytes(once), "nothing goes out twice");
    check(bytes({{0, 1}, {0, 0}, {0, 1}}) <= bytes({{0}}) && bytes({{12345}}) == 0, "parts, and what there is not");
    check(line.sender.answer(g, 0, 1, often, 1).size() == 1 && line.sender.answer(g, 0, 1, often, 0).empty(), "not more than allowed");
}

// Parts of masks that are not needed any more, and a table that names what nobody has
void leftOver() {
    Line line;
    line.server = line.player = slabs();
    crack(line);
    PixelGround& g = line.server;
    line.step();
    PixelGround other = g; // (as if it were the same state)
    check(g.loosen(0.5f, 1, {}, &line.changed).pieces == 8, "eight slabs");
    line.step();
    check(line.receiver.complete() && line.player.pieces().size() == 8, "there");
    for (uint32_t n = 5000; n < 8000; ++n) {
        GroundPiecesMsg m{.state = g.pieceState(), .tick = line.tick};
        m.parts.push_back({n, 0, 2, {1, 2, 3}});
        line.receiver.take(m, line.player, line.now);
    }
    for (const GroundPiece& p : std::vector(g.pieces())) g.endPiece(p.slot, false, &line.changed);
    g.stamp(16, 14, 6, 2, true, 0.3f, 4, &line.changed);
    check(g.loosen(0.5f, 1, {}, &line.changed).pieces >= 1, "a new one");
    for (int i = 0; i < 60; ++i) line.step();
    check(line.receiver.complete() && samePieces(g, line.player), "it comes, whatever was left over");

    check(other.loosen(0.5f, 1, {}).pieces == 8, "other pieces");
    std::vector<GroundPiece> pieces = other.pieces();
    for (GroundPiece& p : pieces)
        for (GroundLayer& l : p.layers) l.number += 9000;
    g.uncarveAll(&line.changed);
    crack(line);
    check(g.loosen(0.5f, 1, {}, &line.changed).pieces >= 1, "loose again");
    other.setPieces(pieces, {}, g.pieceState());
    const GroundRequestMsg::Part table[] = {{0}};
    for (const GroundPiecesMsg& m : line.sender.answer(other, 0, line.tick, table)) line.receiver.take(m, line.player, line.now);
    check(!line.receiver.complete(), "a table without its pixels");
    for (int i = 0; i < 240; ++i) line.step();
    check(line.receiver.complete() && samePieces(g, line.player), "asked for anew");
}

void time() {
    PixelGround g = map(4096, 2304); // the largest there is: 256 x 144 m
    box(g, 0, 2280, 4096, 2304, 1);
    for (int i = 0; i < 12; ++i) g.stamp(12.0f + 21 * (float)(i % 12), 40.0f + 13 * (float)(i % 7), 12, 6, true, 1.5f, (uint32_t)i);
    g.stamp(128, 125, 100, 6, true, 2, 99);
    for (int i = 0; i < 60; ++i) g.carve(10.0f + 4 * (float)i, 40.0f + 13 * (float)(i % 7), 1.5f);
    auto ms = [](auto&& work) {
        const auto began = std::chrono::steady_clock::now();
        work();
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
    };
    std::vector<PixelGround::Anchor> all;
    for (int i = 0; i < 12; ++i)
        for (int k = -11; k <= 11; ++k) all.push_back({12.0f + 21 * (float)i + (float)k, 40.0f + 13 * (float)(i % 7), 4});
    all.resize(23 * 5);
    const double first = ms([&] { g.loosen(0, 0.1f, {}, nullptr); g.uncarveAll(); });
    for (int i = 0; i < 12; ++i) g.stamp(12.0f + 21 * (float)(i % 12), 40.0f + 13 * (float)(i % 7), 12, 6, true, 1.5f, (uint32_t)i);
    g.stamp(128, 125, 100, 6, true, 2, 99);
    PixelGround::Loosened loose;
    const double held = ms([&] { check(PixelGround(g).loosen(1.5f, 0.1f, all).pieces >= 1, "most is held"); });
    const double falls = ms([&] { loose = g.loosen(1.5f, 1, {}); });
    check(loose.pieces >= 8, "large pieces");
    int slot = 1;
    for (const GroundPiece& p : g.pieces())
        if (p.pixels > g.piece(slot)->pixels) slot = p.slot;
    const double move = ms([&] { for (int i = 0; i < 60; ++i) g.movePiece(slot, 0, -0.1f); }) / 60;
    const double keep = ms([&] { g.endPiece(slot, true); });
    std::vector<uint8_t> bytes;
    for (const GroundPiece& p : g.pieces())
        for (const GroundLayer& l : p.layers) l.mask->pack(bytes);
    std::printf("Ground of 4096 x 2304 pixels: first look %.2f ms, looking for loose pieces %.2f ms, %d come loose %.2f ms, moving one of 200 m %.3f ms, "
                "ground again %.2f ms, %zu bytes for the others\n", first, held, loose.pieces, falls, move, keep, bytes.size());
}
} // namespace

int main() {
    masks();
    comesLoose();
    putBack();
    fewAndMany();
    saved();
    for (float loss : {0.0f, 0.1f, 0.3f}) overTheLine(loss);
    tableWhileFalling();
    requests();
    leftOver();
    time();
    std::puts("Ground pieces OK");
}
