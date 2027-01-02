// Skins of a ground of pixels and the wall behind it (world/GroundSkins.cpp): rules, packing, messages, saving, kept grounds,
// falling pieces, and the body the screen builds of them (game/ReliefRock)
#include "game/GroundRelief.h"
#include "game/ScreenGraph.h"
#include "math/Random.h"
#include "net/Protocol.h"
#include "renderer/overlay/Overlay.h"
#include "renderer/overlay/ReliefData.h"
#include "logic/LogicGraph.h"
#include "server/WorldStore.h"
#include "world/PixelGround.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <sstream>

namespace {
void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

using Points = std::vector<PixelGround::OutlinePoint>;
Points box(float x0, float y0, float x1, float y1) { return {{x0, y0, true}, {x0, y1, true}, {x1, y1, true}, {x1, y0, true}}; }

// 40 x 16 m, 16 pixels per m, rock up to y = 4 m, air can be filled
PixelGround map() {
    PixelGround g;
    std::istringstream size("0 0 640 256 1 16"), fill("1"), one("a.png");
    g.readLine("ground", size), g.readLine("groundfill", fill), g.readLine("material", one);
    for (int r = 192; r < 256; ++r)
        for (int c = 0; c < 640; ++c) g.setMaterial(c, r, 1);
    return g;
}

// A house: two walls and a floor between them, a wall behind with a window
void build(PixelGround& g, std::vector<int>* changed = nullptr) {
    for (const auto& [at, skin] : {std::pair{box(10, 4, 11.5f, 12), 1}, {box(20, 4, 21.5f, 12), 1}, {box(11.5f, 8, 20, 9), 2}}) {
        g.outline(at, true, 0, 1, changed);
        g.skinOutline(at, skin, 1, changed);
    }
    g.backOutline(box(11, 4, 21, 12), true, 5, 0, 1, changed);
    g.backOutline(box(14, 5, 16, 7), false, 0, 0, 1, changed);
}

bool same(const PixelGround& a, const PixelGround& b) {
    for (int r = 0; r < a.height(); ++r)
        for (int c = 0; c < a.width(); ++c)
            if (a.skinByte(c, r) != b.skinByte(c, r) || a.solid(c, r) != b.solid(c, r)) return false;
    return true;
}

int skinAt(const PixelGround& g, float x, float y) { return g.skin(g.colOf(x), g.rowOf(y)); }
int backAt(const PixelGround& g, float x, float y) { return g.back(g.colOf(x), g.rowOf(y)); }

void rules() {
    PixelGround g = map();
    check(!g.skinned() && g.skin(5, 200) == 0 && g.back(5, 200) == -1 && !g.backAt(5, 5), "rock without a skin");
    check(g.carveBack(5, 5, 2, 0, 1) == 0 && !g.skinned(), "nothing behind to break");
    std::vector<int> changed;
    build(g, &changed);
    const int chunks = g.chunkCount();
    check(g.skinned() && std::ranges::any_of(changed, [&](int c) { return c >= chunks && c < 2 * chunks; }), "its chunks are told");
    check(skinAt(g, 10.5f, 6) == 1 && skinAt(g, 15, 8.5f) == 2 && skinAt(g, 15, 2) == 0, "every part its skin");
    check(backAt(g, 13, 6) == 5 && backAt(g, 15, 6) == -1 && !g.backAt(15, 6) && g.backAt(13, 6), "a wall with a window");
    check(!g.solidAt(13, 6), "that nobody bumps into");
    check(g.skinOutline(box(12, 4.5f, 13, 7.5f), 3, 1) == 0 && skinAt(g, 12.5f, 6) == 0, "air gets no skin");
    check(g.skinOutline(box(10, 10, 11.5f, 12), 4, 2) > 0 && skinAt(g, 11, 11) == 4 && skinAt(g, 11, 9.5f) == 1, "the later area counts");
    check(g.skinOutline(box(10, 10, 11.5f, 12), 0, 1) > 0 && skinAt(g, 11, 11) == 0 && backAt(g, 11.2f, 11) == 5, "back to rock, without touching what is behind");
    check(g.skinOutline(box(10, 10, 11.5f, 12), 8, 1) == 0 && g.skinOutline(box(10, 10, 11.5f, 12), -1, 1) == 0, "no such skin");

    // A shot tears it open and leaves the skin in the air, a clean cut takes it along
    const uint32_t before = g.revision(chunks + g.rowOf(6) / 64 * g.chunkCols() + g.colOf(20.5f) / 64);
    g.carve(20.7f, 6, 1);
    check(!g.solidAt(20.7f, 6) && skinAt(g, 20.7f, 6) == 1, "a wound");
    check(g.revision(chunks + g.rowOf(6) / 64 * g.chunkCols() + g.colOf(20.5f) / 64) == before, "that costs no message of its own");
    g.outline(box(10, 5, 11.5f, 7), false, 0, 1);
    check(!g.solidAt(10.7f, 6) && skinAt(g, 10.7f, 6) == 0 && backAt(g, 11.3f, 6) == 5, "a door");
    // The wall behind stands until it is broken itself
    g.carve(18, 6, 1.5f);
    check(backAt(g, 18, 6) == 5, "digging leaves the wall behind");
    check(g.carveBack(18, 6, 1, 0.3f, 4) > 100 && backAt(g, 18, 6) == -1 && (g.skinByte(g.colOf(18), g.rowOf(6)) >> 3 & 15) == PixelGround::kBroken, "a ragged hole");
    check(g.carveBack(18, 6, 0.5f, 0, 4) == 0, "once");
    check(g.carveBack(1e9f, 6, 1, 0, 1) == 0 && g.carveBack(NAN, 6, 1, 0, 1) == 0, "nowhere");

    g.uncarveAll(&changed);
    check(!g.carved() && backAt(g, 13, 6) == -1 && skinAt(g, 15, 8.5f) == 0, "a new map has none");
}

void packing() {
    Random random(3);
    PixelGround g = map(), to = map();
    build(g);
    size_t largest = 0;
    for (int round = 0; round < 60; ++round) {
        const float x = 40 * random.uniform(), y = 16 * random.uniform();
        // (a chunk full of crumbs must fit into a message too)
        if (round % 3 == 0) g.skinOutline(box(x, y, x + 3 * random.uniform(), y + 3 * random.uniform()), 1 + round % 7, (uint32_t)round);
        else if (round % 3 == 1) g.backOutline(box(x, y, x + 4, y + 4), true, round % 8, 2, (uint32_t)round);
        else for (int k = 0; k < 40; ++k) g.carveBack(x + 4 * random.uniform(), y + 4 * random.uniform(), 0.15f, 0.2f, (uint32_t)k);
        for (int c = 0; c < g.chunkCount(); ++c) {
            const std::vector<uint8_t> bytes = g.packSkins(c);
            largest = std::max(largest, bytes.size());
            check(bytes.size() <= PixelGround::kSkinBytes && to.setSkins(c, bytes, 7), "fits and can be read");
        }
        for (int r = 0; r < g.height(); ++r)
            for (int c = 0; c < g.width(); ++c) check(g.skinByte(c, r) == to.skinByte(c, r), "the same after the way");
    }
    check(largest > 300, "a hard case was among them");
    const std::vector<uint8_t> good = g.packSkins(g.rowOf(8) / 64 * g.chunkCols() + 3);
    check(!good.empty() && !to.setSkins(-1, good, 1) && !to.setSkins(to.chunkCount(), good, 1), "no such chunk");
    for (int i = 0; i < 4000; ++i) { // nonsense is refused or read, never more
        std::vector<uint8_t> bad = good;
        bad.resize((size_t)(random.uniform() * (float)bad.size()));
        for (int k = 0; k < 4 && !bad.empty(); ++k) bad[(size_t)(random.uniform() * 0.999f * (float)bad.size())] = (uint8_t)(random.uniform() * 255);
        to.setSkins(2, bad, 9);
    }
}

// What the server tells, as it does: the revisions of all chunks, then those that differ
int tell(const PixelGround& server, PixelGround& player) {
    const int count = server.chunkCount(), all = server.skinned() ? 2 * count : count;
    GroundMsg m{.count = (uint16_t)count, .height = (uint16_t)server.height(), .skinned = server.skinned()};
    int       sent = 0;
    for (int i = 0; i < all; ++i) {
        if (player.revision(i) == server.revision(i)) continue;
        GroundMsg::Chunk chunk{.index = (uint16_t)i, .revision = server.revision(i)};
        if (i >= count) chunk.skins = server.packSkins(i - count);
        else std::ranges::copy(server.chunkBits(i), chunk.rows.begin()), std::ranges::copy(server.chunkCracks(i), chunk.cracks.begin());
        m.chunks = {chunk};
        const std::vector<uint8_t> packet = encode(ServerMessage(m));
        check(packet.size() <= (size_t)kMaxPacketSize, "fits into a packet");
        check(groundChunkBytes(chunk, count) <= packet.size(), "its size is known");
        for (size_t n = packet.size() - 1; n + 40 > packet.size() && n > 0; --n) check(!decodeServerMessage(std::span(packet).first(n)), "cut short it is none");
        const auto read = decodeServerMessage(packet);
        check(read && std::holds_alternative<GroundMsg>(*read), "decoded");
        const GroundMsg& got = std::get<GroundMsg>(*read);
        check(got.skinned == m.skinned && got.chunks.size() == 1 && got.chunks[0].index == i, "the same message");
        const GroundMsg::Chunk& c = got.chunks[0];
        if (c.index >= got.count) check(player.setSkins(c.index - got.count, c.skins, c.revision), "skins that can be used");
        else player.setChunk(c.index, c.rows, c.cracks, c.revision);
        ++sent;
    }
    return sent;
}

void messages() {
    PixelGround server = map(), player = map();
    build(server);
    check(tell(server, player) > 4 && same(server, player), "who joins gets all of it");
    check(tell(server, player) == 0, "once");
    server.carve(20.7f, 6, 1);
    const int dug = tell(server, player);
    server.carveBack(18, 6, 1, 0.3f, 4);
    const int broken = tell(server, player);
    check(dug <= 2 && broken >= 1 && broken <= 2 && same(server, player), "afterwards only what changed");
    server.uncarveAll();
    tell(server, player);
    check(same(server, player) && player.skin(200, 100) == 0, "and its end");
    // All revisions of a large ground with skins come in pages
    GroundMsg pages{.count = (uint16_t)server.chunkCount(), .skinned = true};
    for (int i = 0; i < 2 * server.chunkCount(); ++i) pages.revisions.push_back((uint32_t)i * 1000);
    const auto read = decodeServerMessage(encode(ServerMessage(pages)));
    check(read && std::get<GroundMsg>(*read).revisions == pages.revisions, "their revisions");
}

void keptAndSaved() {
    PixelGround g = map();
    build(g);
    g.carve(20.7f, 6, 1);
    const PixelGround before = g;
    std::vector<int> changed;
    g.carveBack(13, 6, 1, 0.2f, 1), g.skinOutline(box(10, 4, 11.5f, 12), 6, 1), g.carve(15, 8.5f, 1);
    g.bringBack(before, &changed);
    check(same(g, before) && std::ranges::any_of(changed, [&](int c) { return c >= g.chunkCount(); }), "a kept ground brings it back");
    PixelGround plain = map();
    plain.bringBack(before);
    check(same(plain, before), "also where there was none");
    const PixelGround none = map();
    g.bringBack(none);
    check(same(g, none), "and takes it away");

    namespace fs = std::filesystem;
    const auto path = fs::temp_directory_path() / ("b3d-skins-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
#ifdef _WIN32
    _wputenv_s(L"LOCALAPPDATA", path.c_str());
#else
    setenv("XDG_DATA_HOME", path.string().c_str(), 1);
#endif
    std::string error;
    check(WorldStore::saveKeptGround("skins", 1, before, error), "saved");
    PixelGround back = map();
    check(WorldStore::loadKeptGround("skins", 1, back).empty() && same(back, before), "loaded");
    fs::remove_all(path);
}

size_t count(const std::vector<std::shared_ptr<const ReliefMesh>>& meshes, auto&& of) {
    size_t n = 0;
    for (const auto& mesh : meshes)
        for (const ReliefVertex& v : mesh->vertices) n += of(v);
    return n;
}

GroundRelief::Look lookOf() {
    GroundRelief::Look look;
    using Pattern = ReliefSkin::Pattern;
    look.skins[1].pattern = Pattern::Courses, look.skins[2].pattern = Pattern::Planks, look.skins[3].pattern = Pattern::Tiles, look.skins[5].pattern = Pattern::Plaster;
    return look;
}

void body() {
    const auto none = [](const std::string&) { return ModelData{}; };
    // Nobody uses them: the same body to the last corner, whatever the skins would look like
    PixelGround rock = map();
    rock.outline(box(10, 4, 20, 9), true, 0.3f, 1);
    GroundRelief one, two;
    const auto plain = one.update(rock, {}, none, true);
    const auto ready = two.update(rock, lookOf(), none, true);
    check(plain.size() == ready.size(), "as many pieces");
    for (size_t i = 0; i < plain.size(); ++i)
        check(plain[i]->indices == ready[i]->indices && !plain[i]->unseen && plain[i]->vertices.size() == ready[i]->vertices.size() &&
              !std::memcmp(plain[i]->vertices.data(), ready[i]->vertices.data(), plain[i]->vertices.size() * sizeof(ReliefVertex)), "rock stays as it was");

    PixelGround g = map();
    build(g);
    GroundRelief relief, late;
    const GroundRelief::Look look = lookOf();
    const auto built = relief.update(g, look, none, true);
    const auto kind = [](const ReliefVertex& v) { return (int)v.extra[0]; };
    check(count(built, [&](const ReliefVertex& v) { return kind(v) == ReliefVertex::Skin + 1; }) > 100, "walls of stone");
    check(count(built, [&](const ReliefVertex& v) { return kind(v) == ReliefVertex::Skin + 2; }) > 100, "a floor of timber");
    check(count(built, [&](const ReliefVertex& v) { return kind(v) == ReliefVertex::Skin + ReliefVertex::Behind + 5; }) > 100, "a wall behind");
    check(count(built, [&](const ReliefVertex& v) { return kind(v) == ReliefVertex::Rock; }) > 100, "on rock");
    for (const auto& mesh : built) {
        check(mesh->unseen % 3 == 0 && mesh->unseen <= mesh->casters && mesh->casters <= mesh->indices.size(), "its lists");
        for (size_t i = mesh->unseen; i < mesh->indices.size(); ++i) {
            const ReliefVertex& v = mesh->vertices[mesh->indices[i]];
            const bool behind = kind(v) >= ReliefVertex::Skin && (kind(v) & ReliefVertex::Behind);
            check(std::isfinite(v.position.x) && std::isfinite(v.position.z), "finite places");
            if (behind) check(v.position.z < -look.backDistance + 0.3f, "it stands behind"); // (its corners: within a step of the lattice)
            // (in the window no wall)
            if (behind && v.position.x > 14.4f && v.position.x < 15.6f) check(v.position.y < 5.4f || v.position.y > 6.6f, "a window is open");
            if (kind(v) == ReliefVertex::Skin + 1) check(v.position.z < 1.1f && (v.position.x < 11.8f || v.position.x > 19.7f), "walls stay where they are");
        }
    }
    // Torn open: also for somebody who has never seen it whole
    g.carve(10.2f, 8, 1);
    const auto torn = [&](const ReliefVertex& v) { return kind(v) == ReliefVertex::Skin + 1 && v.color[0] < 90; };
    const auto& seen = relief.update(g, look, none, true);
    const size_t wound = count(seen, torn);
    check(count(built, torn) == 0 && wound > 20, "rubble shows");
    check(count(late.update(g, look, none, true), torn) == wound, "to everybody the same");

    // A piece that falls keeps its look
    g.carve(10.7f, 6, 1.6f), g.carve(11.8f, 8.5f, 0.8f);
    check(g.loosen(0.5f, 0.1f, {}).pieces >= 1, "the upper part of the wall comes loose");
    relief.update(g, look, none, true);
    const auto stones = [&] {
        size_t n = 0;
        for (const ReliefLoose& l : relief.loose())
            for (const ReliefVertex& v : l.mesh->vertices) n += kind(v) == ReliefVertex::Skin + 1;
        return n;
    };
    const size_t fell = stones();
    check(fell > 50, "as masonry");
    // ... also when the rules clear and dress the place it comes from
    g.outline(box(9, 4.5f, 13, 14), false, 0, 1), g.skinOutline(box(9, 4.5f, 13, 14), 3, 1);
    relief.update(g, look, none, true);
    std::printf("%zu of %zu stones, %zu pieces\n", stones(), fell, relief.loose().size());
    check(stones() * 4 > fell * 3, "whatever happens where it was"); // (at its edge a corner may look to what stood beside it)

    // A closed tower is dark inside, and dark again after its upper part has fallen onto the rest
    PixelGround tower = map();
    for (const auto& wall : {box(10, 4, 11.5f, 14), box(18.5f, 4, 20, 14), box(10, 13, 20, 14.5f)}) tower.outline(wall, true, 0, 1), tower.skinOutline(wall, 1, 1);
    tower.backOutline(box(10.5f, 4, 19.5f, 14), true, 1, 0, 1);
    const auto darkness = [&](const std::vector<std::shared_ptr<const ReliefMesh>>& body) { // 0..1, under its roof
        float sum = 0, all = 0;
        for (const auto& mesh : body)
            for (const ReliefVertex& v : mesh->vertices)
                if (kind(v) == ReliefVertex::Skin + ReliefVertex::Behind + 1 && v.normal[2] > 100 && std::abs(v.position.x - 15) < 2 && v.position.y > 10 && v.position.y < 11)
                    sum += (float)v.normal[3] / 127, ++all;
        return sum / std::max(all, 1.0f);
    };
    GroundRelief inside;
    const float closed = darkness(inside.update(tower, look, none, true));
    tower.outline(box(9.5f, 5, 20.5f, 6.5f), false, 0, 1);
    check(tower.loosen(0.5f, 0.1f, {}).pieces == 1, "the tower breaks");
    const float open = darkness(inside.update(tower, look, none, true));
    while (!tower.movePiece(1, 0, -0.25f).blocked) {}
    tower.endPiece(1, true);
    const float fallen = darkness(inside.update(tower, look, none, true));
    std::printf("dark %.2f, broken %.2f, fallen %.2f\n", closed, open, fallen);
    check(closed > 0.8f && open < 0.9f * closed && fallen > 0.97f * closed, "the daylight of a tower that fell");
}

// Plates, gratings and casings: what the shader is told of them, whole and torn open
void metal() {
    const auto none = [](const std::string&) { return ModelData{}; };
    const auto kind = [](const ReliefVertex& v) { return (int)v.extra[0]; };
    GroundRelief::Look look;
    look.skins[1].pattern = ReliefSkin::Panels, look.skins[1].blockWidth = 2, look.skins[1].blockHeight = 1.5f;
    look.skins[2].pattern = ReliefSkin::Grating, look.skins[3].pattern = ReliefSkin::Casing;
    for (auto& skin : look.skins) skin.cover = 0; // (moss would lift the corners)
    PixelGround g = map();
    for (const auto& [at, skin] : {std::pair{box(6, 4, 18, 15), 1}, {box(18, 10, 26, 11), 2}, {box(26, 4, 34, 14), 3}, {box(20, 4, 21, 10), 3}}) g.outline(at, true, 0, 1), g.skinOutline(at, skin, 1);
    g.backOutline(box(18, 4, 26, 14), true, 1, 0, 1);
    GroundRelief relief, late;
    const auto whole = relief.update(g, look, none, true);
    const auto front = [&](const ReliefVertex& v, int skin) { return (kind(v) & ~ReliefVertex::Upright) == ReliefVertex::Skin + skin && v.normal[2] > 90; };
    check(count(whole, [&](const ReliefVertex& v) { return front(v, 1) && v.color[3] == 0; }) > 200, "a wall of plates");
    check(!count(whole, [&](const ReliefVertex& v) { return kind(v) >= ReliefVertex::Skin && (kind(v) & 7) && v.color[3]; }), "nothing is torn yet");
    check(!count(whole, [&](const ReliefVertex& v) { return front(v, 1) && v.position.y > 6 && std::abs(v.position.z - 0.75f) > 0.02f; }), "its front is flat"); // (on the rock the two go over into each other)
    // (how deep under its top, half a metre at most; the catwalk: to its upper and lower face, 1 cm per step)
    check(!count(whole, [&](const ReliefVertex& v) { return front(v, 1) && v.position.y > 5 && v.position.y < 14 && v.color[2] < 250; }), "only its upper edge is painted");
    size_t rails = 0;
    for (const auto& mesh : whole)
        for (const ReliefVertex& v : mesh->vertices)
            if (front(v, 2) && v.position.x > 18.5f && v.position.x < 25.5f) check(std::abs(v.color[1] + v.color[2] - 100) < 12 && !(kind(v) & ReliefVertex::Upright), "the height of the catwalk"), ++rails;
    check(rails > 50, "a catwalk");
    const auto upright = [&](const ReliefVertex& v) { return front(v, 3) && (kind(v) & ReliefVertex::Upright); };
    check(count(whole, [&](const ReliefVertex& v) { return upright(v) && v.position.x < 22; }) > 20, "a pipe that stands");
    check(!count(whole, [&](const ReliefVertex& v) { return upright(v) && v.position.x > 27; }), "a wide mass is no pipe");

    g.carve(12, 9, 2), g.carveBack(23, 7, 1.5f, 0.3f, 1);
    const auto& torn = relief.update(g, look, none, true);
    const auto missing = [&](const ReliefVertex& v) { return front(v, 1) && v.position.z < 0.6f && v.color[3] > 0; };
    const size_t gone = count(torn, missing);
    check(gone > 5, "plates are missing");
    check(count(torn, [&](const ReliefVertex& v) { return front(v, 1) && v.position.z > 0.78f && v.position.z < 1.25f; }) > 5, "others are bent");
    check(count(torn, [&](const ReliefVertex& v) { return kind(v) == ReliefVertex::Skin + ReliefVertex::Behind + 1 && v.color[0] < 90 && v.color[3] > 0; }) > 5, "the wall behind shows its layers");
    for (const auto& mesh : torn)
        for (const ReliefVertex& v : mesh->vertices) check(std::isfinite(v.position.x) && std::isfinite(v.position.y) && std::isfinite(v.position.z), "finite places of plates");
    check(count(late.update(g, look, none, true), missing) == gone, "the same plates for everybody");
}

// What is made by hand or in a factory: studs only where the top is level and free, whole bricks and fields that are missing,
// soft sheets that bend without a step; whatever the pattern, the body is finite and the same for everybody
void crafted() {
    const auto none = [](const std::string&) { return ModelData{}; };
    const auto kind = [](const ReliefVertex& v) { return (int)v.extra[0]; };
    static_assert(std::size(ReliefSkin::kPatterns) == ReliefSkin::Felt + 1, "every pattern has a name");
    check(std::string_view(ReliefSkin::kPatterns[ReliefSkin::Studs]) == "studs" && std::string_view(ReliefSkin::kPatterns[ReliefSkin::Glazing]) == "glazing", "in the same order");

    GroundRelief::Look look;
    for (auto& skin : look.skins) skin.pattern = ReliefSkin::Plaster, skin.cover = 0;
    look.skins[1].pattern = ReliefSkin::Studs, look.skins[1].blockWidth = 2.4f, look.skins[1].blockHeight = 1.2f; // a stud per metre, .22 m high
    PixelGround g = map();
    for (const auto& [at, skin] : {std::pair{box(6, 4, 16, 10), 1}, {box(12, 10, 16, 13), 2}, {box(20, 4, 30, 10), 1}, {box(24, 10.25f, 30, 12), 2}}) g.outline(at, true, 0, 1), g.skinOutline(at, skin, 1);
    GroundRelief relief, late;
    const auto stud = [&](float from, float to) { // the middles of their tops
        return [&, from, to](const ReliefVertex& v) {
            return kind(v) == ReliefVertex::Skin + 1 && v.normal[1] > 120 && v.color[1] == 255 && v.color[2] == 255 && std::abs(v.position.y - 10.22f) < 0.08f && v.position.x > from && v.position.x < to;
        };
    };
    const auto whole = relief.update(g, look, none, true);
    const size_t studs = count(whole, stud(6, 12));
    std::printf("%zu studs\n", studs);
    check(studs >= 8 && studs <= 24, "studs on the free top, a few one behind the other");
    check(!count(whole, stud(12, 16)) && !count(whole, stud(24.5f, 29.5f)), "none under a wall or a low ceiling");
    check(count(whole, stud(20, 24)) > 2, "but beside it");
    g.carve(8, 10, 1.3f);
    const auto& torn = relief.update(g, look, none, true);
    check(!count(torn, stud(7, 9)) && count(torn, stud(10, 12)), "a wound takes its studs along");
    check(count(late.update(g, look, none, true), stud(6, 12)) == count(torn, stud(6, 12)), "and everybody sees the same");

    // The front round a hole: bricks, fields, blocks and floors are missing in one piece, soft sheets bend
    for (int p = ReliefSkin::Cardboard; p <= ReliefSkin::Felt; ++p) {
        GroundRelief::Look one;
        for (auto& skin : one.skins) skin.cover = 0;
        one.skins[1].pattern = (ReliefSkin::Pattern)p, one.skins[1].blockWidth = 1.5f, one.skins[1].blockHeight = 1.2f;
        PixelGround wall = map();
        wall.outline(box(8, 4, 30, 15), true, 0, 1), wall.skinOutline(box(8, 4, 30, 15), 1, 1);
        wall.backOutline(box(30, 4, 38, 14), true, 1, 0, 1);
        GroundRelief here, there;
        const auto front = [&](const ReliefVertex& v) { return kind(v) == ReliefVertex::Skin + 1 && v.normal[2] > 90 && v.position.y > 6 && v.position.y < 14; };
        const auto before = here.update(wall, one, none, true);
        check(count(before, front) > 200 && !count(before, [&](const ReliefVertex& v) { return front(v) && std::abs(v.position.z - 0.75f) > 0.02f; }), "a flat front");
        wall.carve(18, 10, 2), wall.carveBack(34, 9, 1.5f, 0.3f, 1);
        const auto& after = here.update(wall, one, none, true);
        size_t moved = 0;
        for (const auto& mesh : after)
            for (const ReliefVertex& v : mesh->vertices) {
                check(std::isfinite(v.position.x) && std::isfinite(v.position.y) && std::isfinite(v.position.z), "finite places");
                moved += front(v) && std::abs(v.position.z - 0.75f) > 0.03f;
            }
        std::printf("%s: %zu corners moved\n", ReliefSkin::kPatterns[p], moved);
        check(moved > 5, "a wound shows in its body");
        check(count(there.update(wall, one, none, true), front) == count(after, front), "the same body for everybody");
    }
}

// The nodes of the screen: the wall behind is asked for, a skin reaches the picture, its look comes from the node before
void screen() {
    ScreenStyle style;
    std::istringstream text(R"(node 1 screen.frame 0 0
node 2 screen.ground 300 0
value 2 "width" 640
value 2 "height" 256
value 2 "fill_scale" 2
value 2 "material" 1
value 2 "daylight" 1
node 3 screen.ground_skin 600 0
value 3 "skin" 1
value 3 "pattern" "courses"
value 3 "block_width" 2
value 3 "rock" 16711680
node 6 screen.ground_skin 600 300
value 6 "skin" 2
value 6 "pattern" "grating"
value 6 "rim" 11036986
node 7 screen.ground_skin 600 600
value 7 "skin" 3
value 7 "pattern" "glazing"
node 8 screen.ground_skin 600 900
value 8 "skin" 4
value 8 "pattern" "gold"
node 4 screen.ground_relief 900 0
value 4 "back_distance" 3
value 4 "back_shade" 0.5
node 5 screen.light 1200 0
value 5 "x" 13
value 5 "y" 6
value 5 "radius" 8
value 5 "strength" 1
flow 1 "out" 2
flow 2 "out" 3
flow 3 "out" 6
flow 6 "out" 7
flow 7 "out" 8
flow 8 "out" 4
flow 4 "out" 5
)");
    std::string line, error;
    while (std::getline(text, line)) check(style.graph.parseLine(splitLine(line), error), error.c_str());
    ScreenGraph graph;
    graph.load(style);
    PixelGround g = map();
    build(g);
    const std::vector<uint8_t> pixel{15, 30, 60, 255};
    FlatGroundImage image{&pixel, 1, 1, 10};
    image.fillW = image.fillH = 1; // (with an image of its rock: only then lamps light it)
    GroundRelief relief;
    GroundRelief::Look asked;
    ScreenGraph::Frame frame;
    frame.terrain = &g;
    frame.width = 1280, frame.height = 720;
    frame.ground = [&](int, bool, bool, std::span<const GroundScorch>) -> const FlatGroundImage& { return image; };
    frame.groundBody = [&](const GroundRelief::Look& look) -> const std::vector<std::shared_ptr<const ReliefMesh>>& {
        asked = look;
        return relief.update(g, look, [](const std::string&) { return ModelData{}; }, true);
    };
    Overlay overlay;
    graph.draw(frame, overlay);
    check(overlay.flats().size() == 1 && overlay.flats()[0].relief, "a ground in depth");
    const ReliefPicture& picture = *overlay.flats()[0].relief;
    check(picture.skinned && picture.skins[1].pattern == ReliefSkin::Courses && picture.skins[1].blockWidth == 2 && picture.skins[1].rock.x == 1 && picture.skins[1].rock.y == 0, "the look of the skin");
    check(picture.skins[2].pattern == ReliefSkin::Grating && picture.skins[2].rim == 11036986 && picture.skins[1].rim == -1 && asked.skins[2].pattern == ReliefSkin::Grating, "its painted edge");
    check(picture.skins[3].pattern == ReliefSkin::Glazing && picture.skins[4].pattern == ReliefSkin::Rock, "a name nobody knows is rock");
    check(asked.skins[1].pattern == ReliefSkin::Courses && asked.backDistance == 3 && picture.backShade == 0.5f, "also in its shape");
    check(picture.lampReach.size() == 1, "a lamp between walls");
    const auto& reach = picture.lampReach[0]; // counter-clockwise from the left: 0 left, 16 down, 32 right, 48 up
    check(std::abs(reach[0] - 1.5f) < 0.3f && std::abs(reach[16] - 2) < 0.3f && std::abs(reach[48] - 2) < 0.3f && reach[32] > 6, "its light ends at them");
}
} // namespace

int main() {
    rules();
    packing();
    messages();
    keptAndSaved();
    body();
    metal();
    crafted();
    screen();
    std::puts("Ground skins OK");
}
