#include "game/FlatView.h"
#include "game/GroundRelief.h"
#include "net/Content.h"
#include "game/ScreenGraph.h"
#include "renderer/overlay/Overlay.h"
#include "renderer/passes/SeaWaves.h"
#include "scene/Scene.h"
#include "math/Random.h"
#include "world/GroundPhysics.h"
#include "world/Terrain.h"
#include "world/PixelGround.h"
#include "server/WorldStore.h"

#include <algorithm>
#include <chrono>
#include <thread>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>

#include <cstdio>
#include <cstdlib>
#include <limits>
#include <sstream>

namespace {
void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

LogicGraph graph(std::string text) {
    LogicGraph g;
    std::istringstream input(text);
    std::string line, error;
    while (std::getline(input, line)) {
        const auto words = splitLine(line);
        if (!words.empty() && !g.parseLine(words, error)) check(false, error.c_str());
    }
    return g;
}

void surface() {
    PixelGround ground;
    check(ground.probe(0, 0, 1, 10).height == PixelGround::kNone, "empty map");
    ground.resize(32, 32);
    ground.left = -2;
    ground.bottom = -2;
    for (int c = 0; c < 32; ++c)
        for (int r = 16; r < 32; ++r) ground.setMaterial(c, r, 1);
    ground.setMaterial(15, 15, 1);
    check(ground.probe(0, 1, 0, 1).height == 0, "point on column boundary");
    check(ground.probe(0, 1, 0.2f, 1).height == 0.125f, "whole width");
    check(ground.probe(0, 1, 0.2f, 0.5f).height == PixelGround::kNone, "limited depth");
    check(ground.probe(0, 0, 0.2f, 0).solid, "surface overlap");
    check(!ground.probe(-1e30f, 0, 1, 10).solid, "far outside");
    check(!ground.probe(0, std::numeric_limits<float>::quiet_NaN(), 1, 10).solid, "invalid coordinate");
    check(ground.carve(0, 0, 0.8f) > 0, "carve");
    const auto hole = ground.probe(0, 0, 0.1f, 2);
    check(!hole.solid && hole.height < -0.5f && hole.height > -1, "carved surface");
    // A copy brings back what was dug since, with new revisions only where something differs
    const PixelGround before = ground;
    std::vector<int> touched, returned;
    ground.carve(1, 0, 0.6f, &touched);
    check(!touched.empty() && ground.bringBack(before, &returned) > 0 && returned.size() <= touched.size(), "bring back a crater");
    for (int c = 0; c < ground.chunkCount(); ++c)
        check(std::ranges::equal(ground.chunkBits(c), before.chunkBits(c)), "the same holes as in the copy");
    check(ground.revision(returned[0]) > before.revision(returned[0]) + 1 && ground.bringBack(before) == 0, "revisions go on");
    ground.uncarveAll();
    check(ground.probe(0, 0, 0.1f, 2).solid, "restored ground");
    // The ground of another map in place of this one, wherever this one was dug or filled before
    PixelGround plan;
    plan.resize(24, 16);
    plan.left = -1, plan.bottom = -1;
    for (int c = 4; c < 20; ++c)
        for (int r = 6; r < 12; ++r) plan.setMaterial(c, r, 2);
    ground.fillMaterial = 1;
    ground.stamp(0.5f, 0.9f, 0.6f, 0.4f, true, 0, 1);
    ground.carve(1, -1, 0.5f);
    const PixelGround dug = ground;
    std::vector<int>  chunks;
    check(ground.take(plan, &chunks) > 0 && chunks.size() == 1, "taking another ground");
    bool same = true;
    for (int c = 0; c < ground.width(); ++c)
        for (int r = 0; r < ground.height(); ++r) {
            const float x = ground.left + ((float)c + 0.5f) * ground.pixelSize(), y = ground.top() - ((float)r + 0.5f) * ground.pixelSize();
            same &= ground.solid(c, r) == plan.solidAt(x, y);
        }
    check(same && ground.take(plan) == 0, "every pixel at its place, once");
    check(ground.bringBack(dug) > 0 && ground.carved(), "and back again");
    ground.uncarveAll();
    ground.fillMaterial = 0;
}

void fineGrid() {
    PixelGround ground;
    std::istringstream definition("-1 -1 144 144 2 16");
    ground.readLine("ground", definition);
    check(ground.right() == 8 && ground.top() == 8 && ground.pixelSize() == .0625f, "fine grid extent");
    ground.setMaterial(17, 15, 1);
    check(ground.probe(.08f, 8, 0, 1).height == 7.0625f, "half-step ledge");
    check(!ground.probe(.04f, 8, 0, 1).solid && !ground.solidAt(.04f, 7.03f), "neighbour stays empty");
    ground.reframe(-2, -2, 160, 160);
    check(ground.solidAt(.08f, 7.03f) && ground.carve(.094f, 7.03f, .04f) == 1, "fine reframe and crater");
    std::stringstream saved;
    ground.write(saved);
    check(saved.str().starts_with("ground -2 -2 160 160 2 16"), "write fine grid");
    ScreenSprites sprites;
    FlatGroundLook look;
    const auto full = look.update(ground, sprites);
    ground.setMaterial(33, 100, 1);
    const auto small = look.update(ground, sprites);
    check(small.previousVersion == full.version && small.firstRow == 176 && small.endRow == 226,
          "upload the changed rows plus surface fringe at full material resolution");
    std::istringstream legacy("-1 -1 80 80 2");
    ground.readLine("ground", legacy);
    check(ground.pixelsPerMeter() == 8 && ground.detail == 2, "legacy material detail keeps coarse collisions");

    namespace fs = std::filesystem;
    const auto path = fs::temp_directory_path() / ("b3d-grid-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    check(fs::create_directory(path), "temporary world directory");
    WorldStore store;
    std::string error;
    check(store.open(path, 42, {}, error), "open test world");
    // A legacy save with damage on both sides of a chunk boundary.
    std::ofstream file(path / "ground.txt");
    file << "size 80 80\nchunk 0 7 8000000000000000";
    for (int i = 1; i < 64; ++i) file << " 0";
    file << "\nchunk 3 2 0";
    for (int i = 1; i < 64; ++i) file << " 0";
    file << "\ncracks 3 1";
    for (int i = 1; i < 64; ++i) file << " 0";
    file.close();
    std::istringstream upgraded("0 0 160 160 1 16");
    ground.readLine("ground", upgraded);
    check(store.loadGround(ground) > 0, "load coarse world on refined map");
    check(ground.chunkBits(1)[0] == (uint64_t{3} << 62) && ground.chunkBits(1)[1] == (uint64_t{3} << 62) &&
          ground.cracked(128, 128) && ground.cracked(129, 129) && !ground.cracked(130, 129), "expanded masks");
    PixelGround wide;
    std::istringstream expanded("0 0 256 160 1 16");
    wide.readLine("ground", expanded);
    wide.fillMaterial = 1;
    wide.setMaterial(126, 0, 1);
    check(store.loadGround(wide) > 0 && wide.chunkBits(1)[0] == (uint64_t{1} << 62) &&
          wide.chunkBits(1)[1] == 0 && wide.cracked(128, 128), "widen and refine without filling legacy air");
    check(store.saveGround(ground, error), "save fine grid");
    ground.uncarveAll();
    check(store.loadGround(ground) > 0 && ground.cracked(129, 129), "reload fine grid");
    std::istringstream wider("0 0 256 160 1 16");
    ground.readLine("ground", wider);
    check(store.loadGround(ground) > 0 && ground.cracked(129, 129) && !ground.cracked(1, 129) &&
          ground.chunkBits(1)[0] == (uint64_t{3} << 62), "extra columns preserve the row stride of saved chunks");
    std::istringstream taller("0 0 3072 1024 2 16");
    ground.readLine("ground", taller);
    check(store.loadGround(ground) > 0 && ground.cracked(129, 993) &&
          ground.chunkBits(13 * 48 + 1)[32] == (uint64_t{3} << 62), "preserve a lower-left origin across partial chunks");
    ScreenSprites atlas;
    FlatGroundLook wideLook;
    const auto& image = wideLook.update(ground, atlas);
    check(image.width == 6144 && image.height == 2048, "wide map retains full material detail");
    store.close();
    fs::remove_all(path);
}

// A world that is kept by hand, and the one played on from it
void copies() {
    namespace fs = std::filesystem;
    const auto path = fs::temp_directory_path() / ("b3d-copies-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::string error;
    WorldStore store;
    check(store.open(path / "Game", 42, {}, error, "Cannons"), "open a world");
    check(store.saveMatch({.variables = {{"Turn", 7}}}, error), "save its match");
    std::ofstream(path / "Game" / "players" / "one.txt") << "name=One\nlastSeen=2027-01-01 10:00:00\n";
    check(WorldStore::freeName(path, "Game") == "Game 2" && WorldStore::freeName(path, "Other") == "Other", "a free name");
    check(WorldStore::copyWorld(path / "Game", path / "Game 2", true, error), "copy a world that is being played");
    check(!fs::exists(path / "Game 2" / "server.lock") && WorldStore::isCopy(path / "Game 2") && !WorldStore::isCopy(path / "Game"), "only the copy is one");
    check(!WorldStore::copyWorld(path / "Game", path / "Game 2", true, error), "nothing is written over");
    check(WorldStore::copyWorld(path / "Game 2", path / "Game 3", false, error) && !WorldStore::isCopy(path / "Game 3"), "played on it is an ordinary one");
    const auto worlds = WorldStore::list(path);
    check(worlds.size() == 3 && worlds[1].copy && !worlds[2].copy && worlds[2].seed == 42 && worlds[2].project == "Cannons" && worlds[2].players == 1, "listed");
    const auto values = WorldStore::savedVariables(path / "Game 3");
    check(values.size() == 1 && values[0].first == "Turn" && values[0].second == 7, "with its match");
    store.close();
    fs::remove_all(path);
}

void detailedPrint() {
    PixelGround ground;
    ground.resize(16, 16);
    ground.detail = 2;
    ground.fillMaterial = 1;
    ground.materials.push_back({});
    std::istringstream brush("1 1 4 2 sample.pix"), rows("f f");
    check(ground.readLine("groundbrush", brush) && ground.readLine("brushrow", rows) &&
          ground.readLine("brushrow", rows), "detailed brush");
    ContentPack pack;
    const std::string sprite = "pixels 4 2\ncolor X #ff0000\ncolor Y #00ff00\nrow XYXY\nrow XYXY\n";
    pack.files.push_back({"sample.pix", {sprite.begin(), sprite.end()}});
    ScreenSprites atlas;
    atlas.build(pack);
    FlatGroundLook look;
    for (bool mirror : {false, true}) {
        ground.uncarveAll();
        check(ground.print(1, 1, .25f, .125f, 1, mirror) == 2, "two occupied cells");
        const auto& pixels = *look.update(ground, atlas).rgba;
        const int start = (14 * 32 + 14) * 4;
        check(pixels[start + mirror] > 200 && pixels[start + 4 + !mirror] > 200 &&
              !pixels[start + !mirror] && !pixels[start + 4 + mirror], "two brush colours per occupied cell");
    }
}

void pictures() {
    PixelGround ground;
    auto read = [&](std::string key, std::string value) {
        std::istringstream data(value);
        check(ground.readLine(key, data), "ground picture line");
    };
    read("ground", "0 0 128 128 2 16");
    read("groundfill", "1");
    read("material", "plain");
    read("groundbrush", "2 1 2 2 sample.pix");
    read("brushrow", "a");
    read("brushrow", "f");
    std::stringstream scene;
    ground.write(scene);
    for (std::string line, key; std::getline(scene, line);) {
        std::istringstream row(line);
        row >> key;
        ground.readLine(key, row);
    }
    check(!ground.print(-2, 2, 4, 4, 1, false) && !ground.print(4, 2, 4, 4, 3, false) &&
          !ground.print(4, 2, NAN, 4, 1, false), "invalid placements have no effect");
    {
        // Over the edge: what lies outside is cut off, the rest is ground like any other and can be taken out again
        PixelGround over = ground;
        const float right = over.right(), top = over.top();
        std::vector<int> touched;
        const int left = over.print(0, 2, 4, 4, 1, false, &touched), corner = over.print(right, top - 2, 4, 4, 1, true, &touched);
        check(left > 0 && corner > 0 && left < 4096 && corner < 4096 && over.prints().size() == 2 && over.prints()[0].x == -32 &&
              std::ranges::all_of(touched, [&](int c) { return c >= 0 && c < over.chunkCount(); }), "pictures over the edge");
        PixelGround copy = ground;
        copy.setPrints(over.prints());
        check(copy.prints() == over.prints(), "they are taken over");
        GroundMsg sent;
        sent.revisions = {1}, sent.prints = over.prints();
        const auto back = decodeServerMessage(encode(ServerMessage{sent}));
        check(back && std::get<GroundMsg>(*back).prints == over.prints(), "and sent");
        for (float y = 2.1f; y < 6 && over.prints().size() == 2; y += .1f)
            for (float x = .1f; x < 2 && over.prints().size() == 2; x += .1f) over.removePrint(x, y);
        check(over.prints().size() == 1, "one is taken out again");
    }
    std::vector<int> changed;
    check(ground.print(4, 2, 4, 4, 2, true, &changed) == 3072 && changed.size() == 4 &&
          !ground.solidAt(3, 5) && ground.solidAt(5, 5) && ground.solidAt(3, 3), "mirrored mask across chunks");
    check(ground.probe(5, 8, .2f, 4).frame == 2 && ground.probe(3, 8, 0, 3).frame == 0,
          "surface probe finds ink on a mirrored frame and passes through air");
    ContentPack pack;
    const std::string sprite = "pixels 4 2\ncolor X #ff0000\ncolor Y #00ff00\nrow X.Y.\nrow XXYY\n";
    pack.files.push_back({"sample.pix", {sprite.begin(), sprite.end()}});
    ScreenSprites atlas;
    atlas.build(pack);
    FlatGroundLook look;
    look.update(ground, atlas);
    check(look.colorAt(ground, atlas, 80, 48) == 0x00ff00ff, "brush frame replaces the terrain fill");
    check(ground.carve(5, 5, .25f) > 0 && !ground.solidAt(5, 5), "blast damages picture");
    look.update(ground, atlas);
    check(look.colorAt(ground, atlas, 80, 48) != 0x00ff00ff && look.colorAt(ground, atlas, 80, 80) == 0x00ff00ff, "only surviving ink remains");
    namespace fs = std::filesystem;
    const auto path = fs::temp_directory_path() / ("b3d-print-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    check(fs::create_directory(path), "temporary print save");
    WorldStore store;
    std::string error;
    const auto prints = ground.prints();
    check(store.open(path, 42, {}, error) && store.saveGround(ground, error), "save damaged picture");
    ground.uncarveAll();
    check(ground.prints().empty() && !ground.solidAt(3, 3), "reset clears the picture");
    check(store.loadGround(ground) && ground.prints() == prints && !ground.solidAt(5, 5) && ground.solidAt(5, 3),
          "reloaded picture has same hole");
    store.close();
    fs::remove_all(path);
    // One more picture from the server: only its place is painted again, not the whole ground
    auto more = prints;
    more.push_back(prints[0]);
    more[1].x = more[1].y = 1;
    const uint64_t before = ground.changes();
    ground.setPrints(more);
    const auto area = ground.changedSince(before);
    check(ground.prints().size() == 2 && area.x0 == 1 && area.y0 == 1 && area.x1 == 1 + std::abs((int)more[1].width) &&
              area.y1 == 1 + more[1].height, "one more picture changes its own place only");
    GroundMsg msg;
    msg.revisions.resize(kGroundRevisionsPerMsg, 17);
    msg.prints.resize(kGroundStamps, prints[0]);
    const auto packet = encode(ServerMessage{msg});
    const auto decoded = decodeServerMessage(packet);
    check(packet.size() <= kMaxPacketSize && decoded && std::get<GroundMsg>(*decoded).prints == msg.prints,
          "full revision page carries all mirrored pictures");
}

void stamps() {
    PixelGround ground;
    std::istringstream definition("0 0 128 128 2 16");
    ground.readLine("ground", definition);
    ground.materials.push_back({});
    check(!ground.stamp(4, 4, 2, 1, true, 0, 0), "building in air requires a fill material");
    ground.fillMaterial = 1;
    ground.setMaterial(62, 65, 1);
    std::vector<int> changed;
    check(ground.stamp(4, 4, 2, 1, true, .3f, 27, &changed) && changed.size() == 4, "add across four chunks");
    check(!ground.stamp(4, 4, 2, 1, true, .3f, 27) && ground.material(64, 64) == 1, "idempotent fill");
    PixelGround copy;
    std::stringstream scene;
    ground.write(scene);
    for (std::string line, key; std::getline(scene, line);) {
        std::istringstream input(line);
        input >> key;
        copy.readLine(key, input);
    }
    check(copy.fillMaterial == 1 && !copy.solid(64, 64), "writing the scene preserves the empty base");
    for (int c : changed) copy.setChunk(c, ground.chunkBits(c), ground.chunkCracks(c), ground.revision(c));
    check(copy.solid(64, 64) && copy.solid(62, 65), "chunk replay includes original and new ground");
    ScreenSprites sprites;
    FlatGroundLook look;
    const auto full = *look.update(copy, sprites).rgba;
    check(copy.carve(4, 4, .55f) > 0 && !copy.solid(64, 64) && !copy.solid(62, 65), "explosion in both kinds");
    check(*look.update(copy, sprites).rgba != full, "visible cut");
    copy.stamp(4, 4, 2, 1, true, .3f, 27);
    check(*look.update(copy, sprites).rgba == full, "repair restores shape and material");
    copy.materials[0].hard = true;
    check(!copy.stamp(4, 4, 3, 3, false, 0, 0), "hard material survives a cut");
    copy.uncarveAll();
    check(!copy.solid(64, 64) && copy.solid(62, 65), "restore both changes");
    check(!copy.stamp(1e30f, 2, 2, 2, true, 0, 1), "ignore distant stamps");
}

// A picture taken out of the ground again: the same ground as if it had never been there, whatever came before and after
void picturesTakenOut() {
    PixelGround map;
    auto read = [&](std::string key, std::string value) {
        std::istringstream data(value);
        check(map.readLine(key, data), "ground line");
    };
    read("ground", "0 0 192 128 1 16"); // 12 x 8 m, the lower quarter is ground
    read("groundfill", "1");
    read("material", "plain");
    read("groundbrush", "2 1 4 4 sample.pix");
    for (const char* row : {"6f", "f9", "f9", "6f"}) read("brushrow", row);
    for (int r = 96; r < 128; ++r)
        for (int c = 0; c < 192; ++c) map.setMaterial(c, r, 1);
    auto same = [](const PixelGround& a, const PixelGround& b) {
        for (int r = 0; r < a.height(); ++r)
            for (int c = 0; c < a.width(); ++c)
                if (a.solid(c, r) != b.solid(c, r)) return false;
        return true;
    };
    PixelGround ground = map;
    std::vector<int> changed;
    check(ground.print(4, 1, 4, 4, 1, false) > 0 && ground.removePrint(4, 6, &changed) == 0 && changed.empty() &&
              ground.removePrint(NAN, 3) == 0 && ground.removePrint(-5, 3) == 0 && ground.removePrint(4.5f, 1.5f) == 1,
          "only where a picture is seen, also over the ground of the map");
    check(same(ground, map) && ground.prints().empty() && !ground.carved(), "nothing is left of it");

    // Any story with and without the picture
    Random dice(7);
    namespace fs = std::filesystem;
    const auto path = fs::temp_directory_path() / ("b3d-ink-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directory(path);
    WorldStore store;
    std::string error;
    check(store.open(path, 42, {}, error), "test world");
    int compared = 0;
    for (int story = 0; story < 60; ++story) {
        PixelGround with = map, without = map;
        auto both = [&](auto&& act) { act(with), act(without); };
        auto step = [&] {
            const float x = dice.range(2.0f, 10.0f), y = dice.range(0.5f, 5.0f), size = dice.range(0.3f, 2.5f);
            const int   kind = (int)dice.range(0.0f, 3.99f), frame = 1 + (dice.range(0.0f, 1.0f) < 0.5f);
            // (a picture that adds nothing is not printed at all: in one of the two there may be something to add)
            if (kind == 0) both([&](PixelGround& g) { g.print(x, y, 2, 2, frame, story % 2 != 0); });
            if (kind == 1) both([&](PixelGround& g) { g.carve(x, y, size); });
            if (kind == 2) both([&](PixelGround& g) { g.stamp(x, y, size, size * 0.6f, true, 0.2f, 3); });
            if (kind == 3) both([&](PixelGround& g) { g.stamp(x, y, size, size * 0.6f, false, 0.2f, 3); });
        };
        for (int i = story % 5; i > 0; --i) step();
        const size_t at = with.prints().size();
        if (with.print(6, 1, 4, 4, 1, false) == 0) continue;
        const GroundStamp own = with.prints()[at];
        for (int i = story % 7; i > 0; --i) step();
        if (story % 3 == 0) { // over a save
            check(store.saveGround(with, error), "save");
            const PixelGround before = with;
            with = map;
            store.loadGround(with);
            check(same(before, with) && before.prints() == with.prints(), "the same ground");
            for (size_t i = 0; i < with.prints().size(); ++i) check(before.inkRuns(i) == with.inkRuns(i), "whose pixels are whose");
        }
        // (one that lay wholly over this one added nothing and was not printed)
        if (with.prints().size() != without.prints().size() + 1) continue;
        ++compared;
        // Found at any point where it is the topmost one that is seen
        bool gone = false;
        for (int r = own.y; r < own.y + own.height && !gone; ++r)
            for (int c = own.x; c < own.x + own.width && !gone; ++c) {
                PixelGround probe = with;
                if (probe.removePrint(((float)c + 0.5f) / 16, 8 - ((float)r + 0.5f) / 16) == 0) continue;
                auto left = with.prints();
                left.erase(left.begin() + (std::ptrdiff_t)at);
                if (probe.prints() != left) continue;
                with = std::move(probe);
                gone = true;
            }
        if (gone) check(same(with, without), "as if the picture had never been there");
    }
    check(compared > 40, "enough of them");
    // One that was dug away completely does not come back on ground filled in there, one with something left does stay
    PixelGround wiped = map;
    wiped.print(6, 1, 4, 4, 1, false);
    PixelGround bitten = wiped;
    wiped.stamp(6, 3, 4, 4, false, 0, 1);
    check(wiped.prints().size() == 1, "nobody needs its place yet");
    wiped.stamp(6, 3, 1, 1, true, 0, 1);
    check(wiped.prints().empty(), "gone for good once there is new ground");
    bitten.carve(6, 4.5f, 0.6f);
    bitten.stamp(6, 4.5f, 0.6f, 0.6f, true, 0, 1);
    check(bitten.prints().size() == 1, "the rest of it stays");
    // A picture nobody knows the pixels of (an older save): what is not of the map goes with it
    PixelGround old = map;
    old.print(6, 1, 4, 4, 1, false);
    const std::vector<GroundStamp> prints = old.prints();
    old.setPrints({});
    old.setPrints(prints);
    check(old.inkRuns(0).empty() && old.removePrint(6, 3) == 1 && same(old, map), "of an older save");
    store.close();
    fs::remove_all(path);
}

// Grounds kept beyond the match (WorldStore::saveKeptGround): only as they were, on the map they were kept on
void keptGround() {
    namespace fs = std::filesystem;
    const auto path = fs::temp_directory_path() / ("b3d-kept-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
#ifdef _WIN32
    _wputenv_s(L"LOCALAPPDATA", path.c_str());
#else
    setenv("XDG_DATA_HOME", path.string().c_str(), 1);
#endif
    PixelGround map;
    std::istringstream line("0 0 192 128 1 16"), fill("1");
    map.readLine("ground", line);
    map.readLine("groundfill", fill);
    for (int c = 0; c < 192; ++c) map.setMaterial(c, 100, 1);
    PixelGround built = map;
    built.stamp(6, 4, 3, 2, true, 0.3f, 5);
    built.carve(6, 4, 0.7f);
    std::string error;
    check(WorldStore::saveKeptGround("My: game", 3, built, error), "keep a ground");
    PixelGround back = map;
    check(WorldStore::loadKeptGround("My: game", 3, back).empty() && back.bringBack(built) == 0, "the same again");
    back = map;
    check(!WorldStore::loadKeptGround("My: game", 4, back).empty() && !WorldStore::loadKeptGround("Other", 3, back).empty() && !back.carved(),
          "another place or project has none");
    PixelGround other = map;
    other.setMaterial(5, 5, 1);
    check(other.mapNumber() != map.mapNumber() && !WorldStore::loadKeptGround("My: game", 3, other).empty() && !other.carved(), "another map");
    fs::path file;
    for (const auto& entry : fs::recursive_directory_iterator(path / "kept"))
        if (entry.is_regular_file()) file = entry.path();
    std::ifstream in(file, std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(in), {}};
    in.close();
    check(text.size() > 200 && text.size() < 8000, "small file");
    auto refused = [&](const std::string& content) {
        std::ofstream(file, std::ios::binary | std::ios::trunc) << content;
        PixelGround ground = map;
        return !WorldStore::loadKeptGround("My: game", 3, ground).empty() && !ground.carved();
    };
    for (size_t cut = 0; cut + 1 < text.size(); cut += 97) check(refused(text.substr(0, cut)), "cut off");
    for (size_t at = 0; at + 1 < text.size(); at += 53) {
        std::string wrong = text;
        wrong[at] = wrong[at] == '1' ? '2' : '1';
        check(refused(wrong), "a wrong letter");
    }
    check(refused("") && refused("\nend ") && refused(std::string(5000, '\0')) && refused("hello\nend 1\n"), "a file of something else");
    WorldStore::removeKeptGround("My: game", 3);
    check(!fs::exists(file), "forgotten");
    fs::remove_all(path);
}

// The rules give a match a higher ground than the map has: the same place in metres, air above, everything of it kept and sent
void otherHeights() {
    PixelGround ground;
    std::istringstream definition("0 0 128 128 1 16");
    ground.readLine("ground", definition);
    ground.fillMaterial = 1;
    ground.materials.push_back({});
    for (int c = 0; c < 128; ++c) ground.setMaterial(c, 127, 1);
    const uint64_t map = ground.mapNumber();
    const PixelGround before = ground;
    ground.stamp(4, 5, 1, 1, true, 0, 0);
    const auto old = ground.changes();
    ground.setHeight(320);
    check(ground.height() == 320 && ground.top() == 20 && ground.mapHeight() == 128 && ground.mapNumber() == map && !ground.carved() &&
          ground.solidAt(3, .03f) && !ground.solidAt(3, 5) && !ground.solidAt(4, 5) && ground.revision(0) == 0, "a higher ground is the map with air above");
    const auto area = ground.changedSince(old);
    check(area.y0 == 0 && area.y1 == 320 && area.x1 == 128, "all of it is new for the look");
    std::vector<int> changed;
    check(ground.stamp(4, 18, 1, 1, true, 0, 0, &changed) > 700 && ground.solidAt(4, 18) && ground.probe(4, 20, .1f, 20).height == 19 &&
          ground.dig(4, .03f, 4, .03f, .3f, &changed).gone > 0 && !ground.solidAt(4, .03f), "it is filled and dug at any height");
    // Another copy that gets only what goes over the network
    PixelGround copy = before;
    copy.setHeight(320);
    for (int i = 0; i < ground.chunkCount(); ++i) copy.setChunk(i, ground.chunkBits(i), ground.chunkCracks(i), ground.revision(i));
    check(copy.solidAt(4, 18) && !copy.solidAt(4, .03f) && copy.solidAt(1, .03f), "the chunks say the same to a client");
    // The scene stays the scene
    std::stringstream high, low;
    ground.write(high), before.write(low);
    check(high.str() == low.str(), "a match does not make the map higher");

    namespace fs = std::filesystem;
    const auto path = fs::temp_directory_path() / ("b3d-high-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    check(fs::create_directory(path), "temporary world directory");
    WorldStore store;
    std::string error;
    check(store.open(path, 42, {}, error) && store.saveGround(ground, error), "save a high ground");
    PixelGround loaded = before;
    check(store.loadGround(loaded) > 0 && loaded.height() == 320 && loaded.solidAt(4, 18) && !loaded.solidAt(4, .03f), "it comes back as high");
    store.close();
    fs::remove_all(path);

    // Lower again, also lower than the map
    ground.setHeight(128);
    check(ground.bringBack(loaded) == 0 && !ground.carved(), "a ground of another height does not fit");
    ground.setHeight(loaded.height());
    check(ground.bringBack(loaded) > 0 && ground.solidAt(4, 18), "it does once the height is the same");
    ground.setHeight(16);
    check(ground.top() == 1 && ground.solidAt(3, .03f) && ground.mapNumber() == map && ground.stamp(3, .5f, .3f, .3f, true, 0, 0) > 0, "cut off above");
    ground.setHeight(1 << 20);
    check(ground.height() == PixelGround::kMaxHeight, "no higher than the limit");
    ground.setHeight(128);
    check(ground.take(before) == 0 && ground.solidAt(3, .03f) && ground.chunkCount() == before.chunkCount(), "as at first");

    // What the server tells of it every 2 s: small numbers take one byte each
    GroundMsg msg;
    msg.count = 2304, msg.height = 2304, msg.state = 65535, msg.first = 160;
    for (const uint32_t large : {200u, 60000u, 70000u}) {
        msg.revisions.assign(kGroundRevisionsPerMsg, 3);
        msg.revisions[7] = large;
        const auto packet = encode(ServerMessage{msg});
        const auto back = decodeServerMessage(packet);
        check(back && std::get<GroundMsg>(*back).revisions == msg.revisions && std::get<GroundMsg>(*back).height == 2304 &&
              std::get<GroundMsg>(*back).state == 65535 && std::get<GroundMsg>(*back).first == 160, "a page of revisions");
        check(large > 255 || packet.size() < kGroundRevisionsPerMsg + 24, "small numbers are short");
    }
}

void outlines() {
    PixelGround ground;
    std::istringstream definition("0 0 256 256 2 16"); // 16 x 16 m
    ground.readLine("ground", definition);
    ground.materials.push_back({});
    using P = PixelGround::OutlinePoint;
    const std::vector<P> square{{2, 2, true}, {10, 2, true}, {10, 10, true}, {2, 10, true}};
    check(!ground.outline(square, true, 0, 1), "an outline in the air requires a fill material");
    ground.fillMaterial = 1;
    std::vector<int> changed;
    check(ground.outline(square, true, 0, 1, &changed) == 128 * 128 && !changed.empty(), "corners make a square of 8 x 8 m");
    check(!ground.outline(square, true, 0, 1), "idempotent outline");
    auto solid = [&](float x, float y) { return ground.solid(ground.colOf(x), ground.rowOf(y)); };
    check(solid(2.1f, 2.1f) && solid(9.9f, 9.9f) && !solid(1.9f, 5) && !solid(5, 10.1f), "it ends at its edges");
    const std::vector<P> backwards{{4, 4, true}, {4, 6, true}, {6, 6, true}, {6, 4, true}};
    check(ground.outline(backwards, false, 0, 1) == 32 * 32 && !solid(5, 5) && solid(5, 7), "cut out, the points the other way round");
    ground.uncarveAll();
    // A bow from corner to corner through one point, a round shape through points alone
    ground.outline(std::vector<P>{{2, 2, true}, {8, 6, false}, {14, 2, true}}, true, 0, 1);
    check(solid(8, 5.9f) && !solid(8, 6.2f) && solid(5, 4.4f) && !solid(3, 6), "a bow swings through its point");
    ground.uncarveAll();
    const int round = ground.outline(std::vector<P>{{12, 8}, {10.83f, 10.83f}, {8, 12}, {5.17f, 10.83f}, {4, 8}, {5.17f, 5.17f}, {8, 4}, {10.83f, 5.17f}}, true, 0, 1);
    check(std::abs(round / 256.f - 3.14159f * 16) < 1.5f, "eight points make about a circle");
    ground.uncarveAll();
    // A line across itself has no hole; a rough edge strays no farther than asked
    ground.outline(std::vector<P>{{2, 2, true}, {12, 2, true}, {12, 12, true}, {4, 12, true}, {4, 4, true}, {9, 4, true}, {9, 14, true}, {2, 14, true}}, true, 0, 1);
    check(solid(6, 8) && solid(6, 3) && solid(3, 8), "no hole where a line crosses itself");
    ground.uncarveAll();
    ground.outline(square, true, .5f, 7);
    check(solid(2.8f, 5) && !solid(1.2f, 5) && solid(5, 9.2f) && !solid(5, 10.8f), "roughness has its limit");
    ground.uncarveAll();
    ground.outline(square, true, 0, 1);
    ground.stamp(13, 13, .5f, .5f, true, 0, 0);                                                         // a crumb of its own
    ground.outline(std::vector<P>{{3, 10, true}, {3, 11, true}, {3.5f, 11, true}, {3.5f, 10, true}}, true, 0, 1); // it stands on the square
    changed.clear();
    check(ground.clearCrumbs(2, &changed) > 100 && !changed.empty() && !solid(13, 13) && solid(3.2f, 10.8f) && solid(5, 5), "crumbs go, what hangs together stays");
    check(!ground.clearCrumbs(2) && ground.clearCrumbs(100) > 0 && !solid(5, 5), "the area says what a crumb is");
    check(!ground.outline(std::vector<P>{{1, 1}, {2, 2}}, true, 0, 1) && !ground.outline(std::vector<P>{{1, 1}, {1e30f, 2}, {2, 2}}, true, 0, 1) &&
          !ground.outline(std::vector<P>{{1, 1}, {1, 1}, {1, 1}, {1, 1}}, true, 0, 1), "no outline, nothing happens");
}

void rigidBody() {
    GroundPhysics physics;
    const GroundPhysics::Settings settings{.4, 1, .1, 24, .3, .7};
    for (int density : {8, 16}) {
        PixelGround g;
        std::istringstream definition("-8 -2 " + std::to_string(16 * density) + " " +
                                      std::to_string(12 * density) + " 1 " + std::to_string(density));
        g.readLine("ground", definition);
        // A one-pixel platform, wall and ceiling. A fast body travels several pixels per substep.
        for (int c = 0; c < g.width(); ++c) {
            g.setMaterial(c, 10 * density, 1);
            g.setMaterial(c, 5 * density - 1, 1);
        }
        for (int r = 5 * density; r < 10 * density; ++r) g.setMaterial(11 * density, r, 1);
        const auto lift = physics.step(g, {-2, 0, 5, 12}, settings);
        check(lift.body.x > -1.51 && lift.body.y > 1 && lift.body.vy < 10 && !lift.resting, "Jolt launch");
        const auto wall = physics.step(g, {0, 1, 46, 0}, settings);
        check(wall.body.x < 2.61 && wall.body.vx < 0, "wall rebounds without tunnelling");
        const auto head = physics.step(g, {0, 2, 0, 42}, settings);
        check(head.body.y < 4.01 && head.body.vy < 0, "ceiling rebounds");
        auto fall = physics.step(g, {0, 2, 2, -42}, settings);
        check(fall.body.y > 0 && fall.body.vy > 0, "rebound from one-pixel platform");
        for (int i = 0; !fall.resting && i < 40; ++i) fall = physics.step(g, fall.body, settings);
        check(fall.resting && fall.body.y == 0 && fall.body.vx == 0 && fall.body.vy == 0, "come to rest at feet");
        g.carve(0, 0, 1);
        const auto drop = physics.step(g, {0, 0, 0, 0}, settings);
        check(!drop.resting && drop.body.y < -.1 && drop.body.vy < -2, "fall through newly carved ground");
        g.uncarveAll();
        check(physics.step(g, {0, 0, 0, 0}, settings).resting, "restored ground supports the body again");
        const auto again = physics.step(g, {-2, 0, 5, 12}, settings);
        check(again.body.x == lift.body.x && again.body.y == lift.body.y, "isolated step after other bodies");
    }
}

// A round body: rolls down a slope and over an edge, stays where the slope is gentle, comes off a ramp, meets a wall
void rollingBall() {
    PixelGround g;
    std::istringstream definition("0 0 1280 480 1 16"); // 80 x 30 m
    g.readLine("ground", definition);
    auto fill = [&](auto height) { // the ground is so high (m) at x
        for (int c = 0; c < g.width(); ++c) {
            const float y = height((c + .5f) / 16);
            for (int r = 0; r < g.height(); ++r) g.setMaterial(c, r, (g.height() - r - .5f) / 16 < y);
        }
    };
    using Ball = GroundPhysics::Ball;
    auto run = [&](Ball ball, int steps, GroundPhysics::BallSettings s = {.9, .1, 24, .3, .08}) {
        GroundPhysics::BallResult out{ball};
        double turned = 0, strike = 0;
        int n = 0;
        for (; n < steps && !out.resting; ++n) {
            out = GroundPhysics::roll(g, out.ball, s);
            turned += out.turned, strike = std::max(strike, out.strike);
        }
        out.turned = turned, out.strike = strike;
        return std::pair{out, n};
    };
    fill([](float) { return 5.f; });
    auto [flat, ticks] = run({10, 5.9, 8, 0}, 200);
    // (8 m/s against 0.08 x 24 m/s2: it rolls 64 / 3.84 = 16.7 m)
    check(flat.resting && std::abs(flat.ball.x - 26.7) < .5 && std::abs(flat.ball.y - 5.9) < .02, "rolls out on flat ground");
    check(std::abs(flat.turned - (flat.ball.x - 10) / .9 * 57.3) < 15, "turns as far as it rolls");
    auto [dropped, fell] = run({10, 12, 0, 0}, 200);
    check(dropped.resting && std::abs(dropped.ball.x - 10) < .01 && dropped.strike > 14 && fell < 60, "falls, hops and lies still");
    fill([](float x) { return std::max(2.f, 20 - x * .5f); });
    auto [down, downTicks] = run({4, 19.2, 0, 0}, 300);
    check(down.ball.x > 45, "rolls down a slope and out below it");
    auto [held, heldTicks] = run({4, 19.2, 0, 0}, 300, {.9, .1, 24, .3, .5});
    check(held.resting && held.ball.x < 6 && heldTicks < 60, "deep ground holds it on the same slope");
    fill([](float x) { return x < 40 ? 10 - std::pow((x - 20) / 20, 2.f) * 6 : 4; });
    auto [hill, hillTicks] = run({26, 10.3, 0, 0}, 300);
    check(hill.ball.x > 40, "from the side of a round hill it rolls down");
    fill([](float x) { return x < 20 ? 4 : x < 26 ? 4 + (x - 20) * .6f : 4; });
    Ball ramp{8, 4.9, 22, 0};
    double highest = 0;
    for (int i = 0; i < 25; ++i) ramp = GroundPhysics::roll(g, ramp, {.9, .1, 24, .3, .08}).ball, highest = std::max(highest, ramp.y);
    check(highest > 9, "jumps off a ramp");
    fill([](float x) { return x > 40 && x < 40.3f ? 20 : 4; });
    auto [wall, wallTicks] = run({30, 6, 47, 0}, 200);
    check(wall.ball.x < 39.2 && wall.strike > 40, "bounces off a thin wall, also at full speed");
    fill([](float x) { return 4 + std::abs(x - 30) * 2; });
    auto [notch, notchTicks] = run({27, 14, 0, 0}, 300);
    check(notch.resting && std::abs(notch.ball.x - 30) < .3, "comes to rest in a notch");
}

void groundImage() {
    PixelGround ground;
    ground.resize(16, 16);
    ground.materials.push_back({});
    for (int c = 0; c < 16; ++c)
        for (int r = 4; r < 16; ++r) ground.setMaterial(c, r, 1);
    ground.setMaterial(3, 10, 0);
    ScreenSprites sprites;
    FlatGroundLook look;
    auto alpha = [&](int c, int r) { return (*look.update(ground, sprites).rgba)[(r * 16 + c) * 4 + 3]; };
    check(alpha(3, 0) == 0 && alpha(3, 10) == 96 && alpha(8, 8) == 255, "air, natural cave and solid ground");
    check(ground.carve(1, 1, 0.3f) > 0, "carve in image");
    check(alpha(8, 8) == 48 && alpha(3, 10) == 96, "dug area distinct from natural cave");
    ground.uncarveAll();
    check(alpha(8, 8) == 255, "restored image");
    ground.materials.push_back({});
    const auto original = look.colorAt(ground, sprites, 8, 8);
    look.update(ground, sprites, 2);
    check(look.colorAt(ground, sprites, 8, 8) != original && ground.material(8, 8) == 1, "visual override keeps physics");
    look.update(ground, sprites, 5);
    check(look.colorAt(ground, sprites, 8, 8) == original, "unknown override falls back");
    ground.detail = 2;
    const auto& image = look.update(ground, sprites);
    check(image.width == 32 && image.height == 32 && image.rgba->size() == 32 * 32 * 4, "double material resolution");
    const auto before = *image.rgba;
    ground.carve(1, 1, 0.3f);
    look.update(ground, sprites);
    check((*image.rgba)[(17 * 32 + 17) * 4 + 3] == 48, "carve covers full collision pixel");
    ground.uncarveAll();
    check(*look.update(ground, sprites).rgba == before, "restored detailed material");
    std::stringstream saved;
    ground.write(saved);
    PixelGround copy;
    for (std::string line, key; std::getline(saved, line);) {
        std::istringstream input(line);
        input >> key;
        copy.readLine(key, input);
    }
    check(copy.detail == 2 && copy.solid(8, 8) && !copy.solid(3, 10), "detail round trip");
    std::istringstream legacy("0 0 16 16");
    copy.readLine("ground", legacy);
    check(copy.detail == 1, "original scene format");
}

// A loose piece in the painted ground: its colours lie over the image wherever it is, and nothing of them stays behind
void loosePieceInImage() {
    for (const int detail : {1, 2}) {
        PixelGround ground;
        ground.detail = detail;
        ground.resize(128, 128);
        ground.fillMaterial = 1;
        ground.materials.push_back({});
        for (int c = 0; c < 128; ++c)
            for (int r = 112; r < 128; ++r) ground.setMaterial(c, r, 1);
        for (int c = 20; c < 90; ++c)
            for (int r = 20; r < 50; ++r) ground.setMaterial(c, r, 1);
        ScreenSprites sprites;
        FlatGroundLook look;
        const std::vector<uint8_t> before = *look.update(ground, sprites).rgba;
        check(ground.loosen(0.5f, 0.5f, {}).pieces == 1, "loose");
        const auto& now = *look.update(ground, sprites).rgba;
        const size_t line = 128 * 4 * (detail == 2 ? 2 : 1), rows = 50 * (detail == 2 ? 2 : 1); // (below it was the wall of a cave)
        check(std::equal(now.begin(), now.begin() + (std::ptrdiff_t)(line * rows), before.begin()), "nothing is seen of it until it moves");
        const int scale = detail == 2 ? 2 : 1;
        const auto at = [&](int c, int r) { const uint8_t* p = look.last().rgba->data() + ((size_t)(r * scale) * 128 * scale + c * scale) * 4; return std::array<int, 4>{p[0], p[1], p[2], p[3]}; };
        const auto edge = at(30, 20);
        ground.movePiece(1, 0, -10 * ground.pixelSize());
        const FlatGroundImage& moved = look.update(ground, sprites);
        check(at(30, 30) == edge && at(30, 25)[3] == 48 && at(30, 55)[3] == 255 && at(30, 62)[3] < 160, "it has moved, and left a hole");
        check(moved.previousVersion != 0 && moved.firstRow <= 20 * scale && moved.endRow >= 60 * scale, "only those rows are new");
        const uint64_t version = moved.version;
        check(look.update(ground, sprites).version == version, "it rests, and so does the image");
        ground.carve(ground.left + 100 * ground.pixelSize(), ground.top() - 114 * ground.pixelSize(), 3 * ground.pixelSize());
        look.update(ground, sprites);
        check(at(100, 114)[3] == 48 && at(30, 30) == edge, "a crater meanwhile");
        while (!ground.movePiece(1, 0, -0.25f).blocked) {}
        ground.endPiece(1, true);
        FlatGroundLook anew;
        look.update(ground, sprites), anew.update(ground, sprites);
        for (size_t i = 0; i < before.size(); i += 4) {
            const uint8_t *is = look.last().rgba->data() + i, *should = anew.last().rgba->data() + i;
            check((is[3] == 255) == (should[3] == 255) && (is[3] < 255 || std::equal(is, is + 4, should)), "ground again: as if painted now");
        }
    }
}

// A third of a large painted ground falls: what a picture costs the thread that draws
void largePieceInImage() {
    PixelGround ground;
    ground.detail = 2;
    ground.resize(2304, 1024);
    ground.fillMaterial = 1;
    ground.materials.push_back({});
    for (int c = 0; c < 2304; ++c)
        for (int r = 960; r < 1024; ++r) ground.setMaterial(c, r, 1);
    for (int c = 100; c < 2200; ++c)
        for (int r = 100; r < 475; ++r) ground.setMaterial(c, r, 1);
    ScreenSprites sprites;
    FlatGroundLook look;
    const auto ms = [&] {
        const auto began = std::chrono::steady_clock::now();
        look.update(ground, sprites);
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
    };
    const double first = ms();
    ground.loosen(0.5f, 0.5f, {});
    const double loose = ms();
    double most = 0, all = 0;
    for (int i = 0; i < 60; ++i) {
        ground.movePiece(1, 0, -3 * ground.pixelSize());
        const double one = ms();
        most = std::max(most, one), all += one;
    }
    ground.endPiece(1, true);
    const double lies = ms();
    std::printf("Painted ground of 2304 x 1024 pixels: made %.1f ms, a third of it comes loose %.1f ms, falls %.2f ms a picture (longest %.2f), ground again %.1f ms\n",
                first, loose, all / 60, most, lies);
}

void fullAndPartialUpdates() {
    PixelGround ground;
    ground.detail = 2;
    ground.resize(642, 420);
    ground.paint(40, 26, 22, 1);
    ScreenSprites sprites;
    FlatGroundLook incremental, full;
    incremental.update(ground, sprites);
    ground.carve(40, 26, 3);
    const auto& change = incremental.update(ground, sprites);
    const auto& whole = full.update(ground, sprites);
    check(change.endRow - change.firstRow < whole.height && *change.rgba == *whole.rgba,
          "local change across a column boundary matches a full parallel composition");
}

void mappedGround() {
    PixelGround ground;
    ground.resize(64, 96);
    ground.left = -3;
    ground.materials.push_back({"tile.pix", "top.pix"});
    for (int c = 0; c < 64; ++c)
        for (int r = 32; r < 96; ++r) ground.setMaterial(c, r, 1);
    ContentPack pack;
    const std::string tile = "pixels 2 1\ncolor X #884422\nrow XX\n";
    std::string top = "pixels 1 48\ncolor X #00ff00\n";
    for (int i = 0; i < 48; ++i) top += i < 11 ? "row .\n" : "row X\n";
    pack.files.push_back({"tile.pix", {tile.begin(), tile.end()}});
    pack.files.push_back({"top.pix", {top.begin(), top.end()}});
    ScreenSprites atlas;
    atlas.build(pack);
    FlatGroundLook look, fresh;
    const auto mapped = look.update(ground, atlas, 1, true);
    check(mapped.fillW == 2 && mapped.fillH == 1 && mapped.originCol == -24 && mapped.originRow == -96,
          "mapped tile retains its plane origin");
    check(look.colorAt(ground, atlas, 20, 32) == 0x00ff00ff && look.colorAt(ground, atlas, 20, 67) == 0x00ff00ff && look.colorAt(ground, atlas, 20, 68) != 0x00ff00ff,
          "surface extends thirty-six cells into the fill");
    check(look.update(ground, atlas, 1, true).version == mapped.version, "reuse the ground between light changes");
    ground.carve(1, 5, 0.75f);
    const auto& change = look.update(ground, atlas, 1, true);
    check(change.previousVersion == mapped.version && *change.rgba == *fresh.update(ground, atlas, 1, true).rgba,
          "local crater with overlapping surface matches complete redraw");
    check(look.update(ground, atlas, 1).fillW == 0 && look.colorAt(ground, atlas, 20, 32) != 0x00ff00ff, "restore legacy fill");
    check(look.update(ground, atlas, 2, true).fillW == 0, "missing material uses original image");

    ground.fillMaterial = 1;
    std::istringstream brush("1 1 2 1 tile.pix"), row("c");
    ground.readLine("groundbrush", brush);
    ground.readLine("brushrow", row);
    check(ground.print(0, 8, 2, 4, 1, false) > 0, "picture planted on the ledge");
    look.update(ground, atlas, 1, true);
    const auto bare = look.colorAt(ground, atlas, 24, 31);
    look.update(ground, atlas, 1, true, true);
    check(bare == 0x884422ff && look.colorAt(ground, atlas, 24, 31) == 0x00cf00ff && look.colorAt(ground, atlas, 24, 30) == bare,
          "surface crosses only the foot of the supported picture when enabled");
    ground.setMaterial(24, 32, 0);
    const auto& cut = look.update(ground, atlas, 1, true, true);
    check(look.colorAt(ground, atlas, 24, 31) != 0x00cf00ff && *cut.rgba == *fresh.update(ground, atlas, 1, true, true).rgba,
          "a cut below the picture removes the cover, also in partial updates");
}

// Burnt places: soot in the colours of the ground, for the screen node and in partial updates
void scorchedGround() {
    PixelGround ground;
    ground.detail = 2;
    ground.resize(256, 96);
    ground.materials.push_back({"tile.pix", "top.pix"});
    for (int c = 0; c < 256; ++c)
        for (int r = 32; r < 96; ++r) ground.setMaterial(c, r, 1); // 8 m high
    ContentPack pack;
    const std::string tile = "pixels 2 1\ncolor X #c0a080\nrow XX\n";
    std::string top = "pixels 1 48\ncolor X #00ff00\n";
    for (int i = 0; i < 48; ++i) top += "row X\n";
    pack.files.push_back({"tile.pix", {tile.begin(), tile.end()}});
    pack.files.push_back({"top.pix", {top.begin(), top.end()}});
    ScreenSprites atlas;
    atlas.build(pack);
    FlatGroundLook look, fresh;
    const auto clean = look.update(ground, atlas, 1, true);
    const std::vector<uint8_t> before = *clean.rgba;
    const std::vector<GroundScorch> two{{6, 8, 2, 1}, {24, 8, 2, 1}};
    const auto burnt = look.update(ground, atlas, 1, true, false, two);
    const std::vector<uint8_t> after = *burnt.rgba;
    auto green = [&](float x, float y) { return look.colorAt(ground, atlas, ground.colOf(x), ground.rowOf(y)) >> 16 & 255; };
    check(green(6, 7.8f) < 90 && green(24, 7.8f) < 90 && green(15, 7.8f) == 255, "soot where it burned, nowhere else");
    int gone = 0;
    for (float x = 5; x < 7; x += 0.125f) gone += look.colorAt(ground, atlas, ground.colOf(x), ground.rowOf(8.3f)) == 0xFF; // (air)
    check(gone > 8, "the grass over it has burned");
    check(after == *fresh.update(ground, atlas, 1, true, false, two).rgba, "partial like complete");
    check(burnt.previousVersion == clean.version && burnt.firstRow > 0 && burnt.endRow < burnt.height, "only those rows are new");
    check(look.update(ground, atlas, 1, true, false, two).version == burnt.version, "the same places cost nothing");
    const auto grass = look.colorAt(ground, atlas, 8, 34), soot = look.colorAt(ground, atlas, ground.colOf(6), ground.rowOf(7.8f));
    look.release();
    check(burnt.rgba->empty() && look.colorAt(ground, atlas, 8, 34) == grass &&
              look.colorAt(ground, atlas, ground.colOf(6), ground.rowOf(7.8f)) == soot,
          "a ground that let go of its image still says its colours");
    check(*look.update(ground, atlas, 1, true, false, two).rgba == after, "and is painted again as before when it is needed");
    ground.carve(6, 8, 1);
    look.update(ground, atlas, 1, true, false, two);
    check(*look.update(ground, atlas, 1, true, false, two).rgba == *FlatGroundLook().update(ground, atlas, 1, true, false, two).rgba,
          "a crater in a burnt place");
    ground.uncarveAll();
    check(*look.update(ground, atlas, 1, true).rgba == before, "all as it was without them");
}

void runes() {
    const auto rules = graph(R"(node 1 event.player_joined 0 0
node 2 player.action_held 0 200
value 2 "name" "Move"
node 3 match.ground_probe 0 400
node 4 flow.branch 300 0
node 5 flow.branch 600 0
node 6 match.step_ground_body 900 0
node 7 flow.branch 1200 0
flow 1 "out" 4
data 1 "player" 2 "player"
data 2 "held" 4 "condition"
flow 4 "true" 5
data 3 "solid" 5 "condition"
flow 5 "true" 6
flow 6 "out" 7
data 6 "resting" 7 "condition"
)");
    std::string text;
    rules.appendText(text);
    std::vector<LogicError> errors;
    compileLogic(graph(text), {}, errors);
    check(errors.empty(), "server pins after round trip");

    ScreenStyle style;
    style.graph = graph(R"(node 1 screen.frame 0 0
node 2 screen.box 300 0
node 3 screen.ground 600 0
value 3 "width" 300
value 3 "height" 200
node 4 screen.box 900 0
node 5 screen.ground 1200 0
flow 1 "out" 2
flow 2 "out" 3
flow 3 "out" 4
flow 4 "out" 5
)");
    ScreenGraph screen;
    screen.load(style);
    ScreenGraph::Frame frame;
    Overlay empty;
    screen.draw(frame, empty);
    check(empty.flats().empty() && empty.quads().size() == 2, "screen with no ground");
    Overlay overlay;
    const std::vector<uint8_t> pixels{15, 30, 60, 255};
    FlatGroundImage image{&pixels, 1, 1, 10};
    int material = -1;
    bool coverBases = false;
    frame.ground = [&](int selected, bool, bool cover, std::span<const GroundScorch>) -> const FlatGroundImage& {
        material = selected;
        coverBases = cover;
        return image;
    };
    frame.scale = 2;
    screen.draw(frame, overlay);
    check(overlay.flats().size() == 1 && overlay.quads().size() == 2, "one layer per screen");
    const FlatLayer& layer = overlay.flats().front();
    check(material == 0, "use original ground materials");
    check(layer.at == 1 && layer.ground.rgba == &pixels, "ground between screen elements");
    check(layer.viewX == 340 && layer.viewY == 160 && layer.viewW == 600 && layer.viewH == 400, "scaled centre");
    check(layer.quads.size() == 1 && layer.quads[0].flags == (float)FlatLayer::HideWall, "cut out cave walls");
    check(layer.quads[0].fx[3] == 0, "dug areas transparent by default");

    style.graph = graph(R"(node 1 screen.frame 0 0
node 2 screen.ground 300 0
value 2 "dug_tint" "ff0080"
value 2 "material" 3
flow 1 "out" 2
)");
    screen.load(style);
    Overlay tinted;
    screen.draw(frame, tinted);
    check(material == 3, "use chosen ground material");
    check(tinted.flats().size() == 1 && tinted.flats()[0].quads.size() == 1, "tinted layer");
    const auto& tint = tinted.flats()[0].quads[0].fx;
    check(tint[0] == 1 && tint[1] == 0 && tint[2] == 128 / 255.0f && tint[3] == 1, "dug area RGB tint");

    style.graph = graph(R"(node 1 screen.frame 0 0
node 2 screen.ground 300 0
value 2 "material" 1
value 2 "width" 80
value 2 "height" 80
value 2 "fill_scale" 2
value 2 "relief" 1.5
value 2 "light_x" 2
value 2 "light_y" 6
value 2 "light_radius" 3
value 2 "light_strength" 2
value 2 "light_color" "ff0080"
flow 1 "out" 2
)");
    screen.load(style);
    PixelGround ground;
    ground.resize(64, 64);
    frame.terrain = &ground;
    image.fillW = image.fillH = 8;
    Overlay lit;
    screen.draw(frame, lit);
    const auto& surface = lit.flats().front();
    check(surface.ground.fillScale == 2 && surface.ground.relief == 1.5f && image.fillScale == 0,
          "per-frame relief leaves cached ground unchanged");
    check(surface.lights.size() == 1 && surface.lights[0].x == 600 && surface.lights[0].y == 320 &&
          surface.lights[0].radius == 60 && surface.lights[0].strength == 2 && surface.lights[0].color[1] == 0 &&
          surface.lights[0].color[2] == 128 / 255.0f, "ground light follows scaled map in world metres");
    check(surface.sky.daylight == -1, "legacy fill keeps its default lighting");
    style.graph = graph(R"(node 1 screen.frame 0 0
node 2 screen.clouds 300 0
value 2 "drift" 20
value 2 "cover" 0.65
value 2 "haze_tint" "ffcc99"
node 3 screen.water 600 0
value 3 "horizon" 80
value 3 "waterline" 120
value 3 "camera_x" 42
value 3 "wave_drift" -3.25
value 3 "wind" -0.5
node 4 screen.ground 900 0
value 4 "material" 1
value 4 "fill_scale" 2
value 4 "sun_angle" 90
value 4 "daylight" 0.35
value 4 "blend_tiles" 1
value 4 "cover_bases" 1
node 5 screen.water 1200 0
value 5 "front" 1
node 6 screen.clouds 1500 0
node 7 screen.water 1800 0
flow 1 "out" 2
flow 2 "out" 3
flow 3 "out" 4
flow 4 "out" 5
flow 5 "out" 6
flow 6 "out" 7
)");
    screen.load(style);
    Overlay scene;
    screen.draw(frame, scene);
    const auto& layers = scene.flats();
    check(layers.size() == 4, "one cloud layer and two water passes can surround a ground");
    check(layers[0].quads[0].kind == FlatLayer::Clouds && layers[0].quads[0].fx[0] == 40 &&
          layers[0].sky.cover == 0.65f && layers[0].light.hazeTint[2] == 0.6f, "cloud drift follows screen scale");
    check(layers[1].quads[0].kind == FlatLayer::Water && layers[1].quads[0].fx[0] == 42 &&
          layers[1].quads[0].fx[1] == 32 && layers[1].sky.cover == 80, "project metres between horizon and shore");
    check(layers[1].waveDrift == -3.25f && layers[1].wind == -0.5f && !layers[3].waveDrift && !layers[3].wind,
          "wave drift is in metres and defaults to calm");
    check(layers[2].ground.rgba == &pixels && layers[2].sky.daylight == 0.35f &&
          std::abs(layers[2].sky.x) < 0.001 && layers[2].sky.y == 1, "overhead key light");
    check(coverBases && layers[2].ground.blendTiles && !image.blendTiles &&
          ((int)layers[2].quads[0].flags & FlatLayer::BlendTiles), "tile blending belongs to this draw only");
    check(layers[3].quads[0].kind == FlatLayer::Water && layers[3].quads[0].fx[3] == 1, "near water pass");
    check(!layers[1].shoreLayersBack && layers[3].shoreLayersBack == 1, "only front water samples the island");
    Overlay editor;
    editor.beginFlat(0, 0, 800, 600);
    editor.append(scene, 30, 42);
    const auto embedded = editor.flats();
    const auto& shore = embedded[embedded.size() - 1 - embedded.back().shoreLayersBack];
    check(shore.ground.rgba == &pixels && shore.quads.front().x == layers[2].quads.front().x + 30 &&
          shore.quads.front().y == layers[2].quads.front().y + 42, "shore follows the translated editor view");
    frame.ground = {};
    scene.clear();
    screen.draw(frame, scene);
    check(scene.flats().size() == 3 && !scene.flats().back().shoreLayersBack, "open water has no foam mask");
}

// The body in depth: it follows the mask of the rules, a crater builds only what is around it anew
void bodyInDepth() {
    PixelGround ground;
    ground.detail = 2; // 8 pixels are a metre
    ground.resize(640, 128);
    for (int c = 80; c < 560; ++c)
        for (int r = 48; r < 112; ++r) ground.setMaterial(c, r, 1); // x 10 to 70 m, y 2 to 10 m
    const auto none = [](const std::string&) { return ModelData{}; };
    GroundRelief relief, second;
    const GroundRelief::Look look;
    const auto before = relief.update(ground, look, none, true);
    check(!before.empty(), "a body");
    float left = 1e9f, right = -1e9f, top = -1e9f, front = -1e9f, back = 1e9f;
    for (const auto& mesh : before) {
        check(!mesh->indices.empty() && mesh->indices.size() % 3 == 0 && mesh->casters <= mesh->indices.size(), "whole triangles");
        for (const uint32_t i : mesh->indices) check(i < mesh->vertices.size(), "corners that exist");
        for (const ReliefVertex& v : mesh->vertices) {
            check(std::isfinite(v.position.x) && std::isfinite(v.position.y) && std::isfinite(v.position.z), "finite places");
            check(v.position.x >= mesh->lo.x && v.position.y <= mesh->hi.y && v.position.z >= mesh->lo.z, "inside its box");
            if (v.extra[0] != ReliefVertex::Rock || std::abs(v.position.z) > 0.2f) continue;
            left = std::min(left, v.position.x), right = std::max(right, v.position.x), top = std::max(top, v.position.y);
        }
        front = std::max(front, mesh->hi.z), back = std::min(back, mesh->lo.z);
    }
    check(std::abs(left - 10) < 0.3f && std::abs(right - 70) < 0.3f && std::abs(top - 10) < 0.3f, "in the plane its edge is that of the pixels");
    check(front > 0.5f && back < -2, "it bulges to the front and reaches back");
    const auto& again = second.update(ground, look, none, true);
    check(again.size() == before.size(), "the same on every client");
    for (size_t i = 0; i < before.size(); ++i)
        check(again[i]->indices == before[i]->indices && again[i]->vertices.size() == before[i]->vertices.size() &&
              !std::memcmp(again[i]->vertices.data(), before[i]->vertices.data(), before[i]->vertices.size() * sizeof(ReliefVertex)),
              "to the last corner");
    check(relief.update(ground, look, none, true) == before, "nothing changed: nothing built");
    // How far it is built (node "Ground is loading"): from nothing to all, without a step back; another map begins anew
    auto built = [&](const PixelGround& now, auto&& busy) {
        float share = 0;
        int   steps = 0;
        for (int i = 0; i < 20000 && (i == 0 || busy()); ++i) {
            second.update(now, look, none, false, true);
            check(second.progress() >= share - 1e-5f && second.progress() <= 1, "it only goes on");
            steps += second.progress() > share;
            share = second.progress();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        check(share == 1 && steps > 1, "in steps to the end");
    };
    second.clear();
    check(second.progress() == 0, "nothing yet");
    built(ground, [&] { return !second.ready(); });
    PixelGround moved = ground;
    moved.fillMaterial = 1;
    moved.carve(40, 6, 50);
    moved.stamp(12, 10, 10, 5, true, 0, 1);
    second.update(moved, look, none, false, true);
    check(second.replacing() && second.progress() < 1, "another map");
    built(moved, [&] { return second.replacing(); });
    ground.carve(60, 10, 1.5f);
    const auto& after = relief.update(ground, look, none, true);
    size_t kept = 0;
    for (const auto& mesh : before) kept += std::count(after.begin(), after.end(), mesh);
    check(kept > 0 && kept < before.size(), "a crater leaves the far pieces alone");
    for (const auto& mesh : after)
        for (const ReliefVertex& v : mesh->vertices)
            if (v.extra[0] == ReliefVertex::Rock && std::abs(v.position.z) < 0.2f)
                check(std::hypot(v.position.x - 60, v.position.y - 10) > 1.2f, "and is open");
    // Below 0.5 of red the rock is freshly broken: at the crater, and nowhere before it
    auto broken = [](const std::vector<std::shared_ptr<const ReliefMesh>>& meshes, bool near) {
        size_t n = 0;
        for (const auto& mesh : meshes)
            for (const ReliefVertex& v : mesh->vertices)
                n += v.extra[0] == ReliefVertex::Rock && v.color[0] < 90 && (std::hypot(v.position.x - 60, v.position.y - 10) < 4) == near;
        return n;
    };
    GroundRelief whole;
    PixelGround dug = ground; // (it was never seen whole)
    check(broken(before, true) + broken(before, false) == 0 && broken(after, false) == 0, "rock nobody has torn open is old");
    check(broken(whole.update(dug, look, none, true), true) == 0, "so is a crater from before the first look");
    // What a large part of the ground was added to still settles for a moment; then a crater shows torn rock
    for (int i = 0; i < 60; ++i) relief.update(ground, look, none, false);
    ground.carve(60, 10, 2.5f);
    check(broken(relief.update(ground, look, none, true), true) > 20, "a crater shows fresh rock");

    // Boulders, their gaps and the seams between the pieces: from the front no ray passes where the ground is solid
    PixelGround island;
    island.detail = 2;
    island.resize(384, 256);
    for (int c = 0; c < 384; ++c)
        for (int r = 0; r < 256; ++r) {
            const float x = (float)c / 8, y = 32 - (float)r / 8; // m
            const float surface = 19 + 6 * std::sin(x * 0.3f) + 2 * std::sin(x * 1.1f);
            const bool  cave = std::hypot(x - 14, (y - 10) * 1.3f) < 4 || std::hypot(x - 34, y - 13) < 3;
            if (y > 3 && y < surface && !cave) island.setMaterial(c, r, 1);
        }
    GroundRelief boulders;
    GroundRelief::Look coarse = look;
    coarse.plates = 3.4f, coarse.blades = 0, coarse.leaves = 0;
    constexpr int kWide = 384, kHigh = 256;
    std::vector<uint8_t> seen((size_t)kWide * kHigh);
    for (const auto& mesh : boulders.update(island, coarse, none, true))
        for (size_t t = 0; t < mesh->indices.size(); t += 3) {
            Vec3 p[3]; // in pixels of the ground
            for (int q = 0; q < 3; ++q) {
                const Vec3 at = mesh->vertices[mesh->indices[t + (size_t)q]].position;
                p[q] = {at.x * 8, (32 - at.y) * 8, 0};
            }
            const int x0 = std::max((int)std::min({p[0].x, p[1].x, p[2].x}) - 1, 0), x1 = std::min((int)std::max({p[0].x, p[1].x, p[2].x}) + 1, kWide - 1);
            const int y0 = std::max((int)std::min({p[0].y, p[1].y, p[2].y}) - 1, 0), y1 = std::min((int)std::max({p[0].y, p[1].y, p[2].y}) + 1, kHigh - 1);
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    bool plus = true, minus = true;
                    for (int q = 0; q < 3; ++q) {
                        const Vec3& a = p[q];
                        const Vec3& b = p[(q + 1) % 3];
                        const float side = (b.x - a.x) * ((float)y + 0.5f - a.y) - (b.y - a.y) * ((float)x + 0.5f - a.x);
                        plus &= side >= -1e-3f, minus &= side <= 1e-3f;
                    }
                    if (plus || minus) seen[(size_t)(y * kWide + x)] = 1;
                }
        }
    size_t holes = 0;
    for (int y = 0; y < kHigh; ++y)
        for (int x = 0; x < kWide; ++x) {
            bool inside = !seen[(size_t)(y * kWide + x)];
            for (int j = -2; j <= 2 && inside; ++j)
                for (int i = -2; i <= 2 && inside; ++i) inside = island.solid(x + i, y + j);
            holes += inside;
        }
    check(holes == 0, "nothing shows through the boulders");

    // A printed picture becomes its model; one without a model stays rock
    PixelGround printed;
    for (const auto& [key, value] : std::vector<std::pair<std::string, std::string>>{{"ground", "0 0 128 128 2 16"},
             {"groundfill", "1"}, {"material", "plain"}, {"groundbrush", "2 1 2 2 sample.pix"}, {"brushrow", "a"}, {"brushrow", "f"}}) {
        std::istringstream data(value);
        check(printed.readLine(key, data), "ground with a brush");
    }
    check(printed.print(4, 2, 4, 4, 1, false) > 0, "a picture in the ground");
    GroundRelief::Look named = look;
    named.models = "Thing#.glb";
    std::vector<std::string> asked;
    auto count = [&](bool found, uint8_t kind) {
        GroundRelief body;
        size_t n = 0;
        asked.clear();
        const auto& meshes = body.update(printed, named, [&](const std::string& file) {
            asked.push_back(file);
            ModelData model;
            if (!found) return model;
            model.vertices.resize(3);
            model.vertices[0].position = {-0.4f, 0.2f, 0}, model.vertices[1].position = {0.4f, 0.2f, 0}, model.vertices[2].position = {0, 1, 0};
            model.indices = {0, 1, 2};
            model.parts.emplace_back();
            model.parts.back().indexCount = 3;
            return model;
        }, true);
        for (const auto& mesh : meshes)
            for (const ReliefVertex& v : mesh->vertices) n += v.extra[0] == kind;
        return n;
    };
    check(count(true, ReliefVertex::Model) == 3 && asked == std::vector<std::string>{"Thing1.glb"}, "the model of its frame, read once");
    const size_t under = count(true, ReliefVertex::Rock), instead = count(false, ReliefVertex::Rock);
    check(instead > 100 && under < instead / 2, "no model: rock instead of nothing"); // (with one only its foot is rock)

    // One more picture during a match: the models of the others stay in every picture until it is done
    {
        PixelGround built = printed;
        GroundRelief body;
        auto triangle = [&](const std::string&) {
            ModelData model;
            model.vertices.resize(3);
            model.vertices[0].position = {-0.4f, 0.2f, 0}, model.vertices[1].position = {0.4f, 0.2f, 0}, model.vertices[2].position = {0, 1, 0};
            model.indices = {0, 1, 2};
            model.parts.emplace_back();
            model.parts.back().indexCount = 3;
            return model;
        };
        auto models = [&](bool wait) {
            size_t n = 0;
            for (const auto& mesh : body.update(built, named, triangle, wait))
                for (const ReliefVertex& v : mesh->vertices) n += v.extra[0] == ReliefVertex::Model;
            return n;
        };
        check(models(true) == 3, "one model stands");
        check(built.print(1.2f, 0.5f, 2, 2, 2, false) > 0, "another is built");
        size_t least = 99;
        for (int i = 0; i < 200; ++i) {
            least = std::min(least, models(false));
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        check(least == 3 && models(true) == 6, "the first one never vanishes meanwhile");
    }

    // Rock that was there before the picture stays rock, also after a crater has taken the top off it
    PixelGround hill;
    for (const auto& [key, value] : std::vector<std::pair<std::string, std::string>>{{"ground", "0 0 128 128 2 16"},
             {"groundfill", "1"}, {"material", "plain"}, {"groundbrush", "2 1 2 2 sample.pix"}, {"brushrow", "a"}, {"brushrow", "f"}}) {
        std::istringstream data(value);
        check(hill.readLine(key, data), "ground with a brush");
    }
    for (int c = 0; c < 48; ++c)
        for (int r = 24; r < 128; ++r) hill.setMaterial(c, r, 1); // x 0 to 3 m, up to y 6.5 m: over the left of the picture
    check(hill.print(4, 2, 4, 4, 1, false) > 0, "a picture against a hill");
    GroundRelief slope;
    auto rockIn = [&](float x0, float y0, float x1, float y1) {
        size_t n = 0;
        for (const auto& mesh : slope.update(hill, named, [&](const std::string&) {
                 ModelData model;
                 model.vertices.resize(3);
                 model.indices = {0, 1, 2};
                 model.parts.emplace_back();
                 model.parts.back().indexCount = 3;
                 return model;
             }, true))
            for (const ReliefVertex& v : mesh->vertices)
                n += v.extra[0] == ReliefVertex::Rock && v.position.z > 0 && v.position.x > x0 && v.position.x < x1 && v.position.y > y0 && v.position.y < y1;
        return n;
    };
    check(rockIn(2.2f, 3.2f, 2.8f, 4.8f) > 10 && rockIn(3.5f, 3.2f, 5.5f, 5.5f) == 0, "the hill beside the picture is whole");
    hill.carve(2.5f, 6.5f, 0.7f);
    check(rockIn(2.2f, 3.2f, 2.8f, 4.8f) > 10, "and stays so under a crater");

    // Rock that comes to lie on a picture shows in its place. What is built during a match stays what it is
    for (const int from : {0, 1}) {
        PixelGround post;
        for (const auto& [key, value] : std::vector<std::pair<std::string, std::string>>{{"ground", "0 0 128 128 2 16"},
                 {"groundfill", "1"}, {"material", "plain"}, {"groundbrush", "2 1 2 2 sample.pix"}, {"brushrow", "f"}, {"brushrow", "f"}}) {
            std::istringstream data(value);
            check(post.readLine(key, data), "ground with a brush");
        }
        check(post.print(4, 0.5f, 3, 3, 1, false) > 0, "something is built"); // (y 0.5 to 3.5 m: its top inside a chunk)
        GroundRelief::Look kept = named;
        kept.built = from;
        GroundRelief body;
        auto rock = [&] {
            size_t n = 0;
            for (const auto& mesh : body.update(post, kept, [](const std::string&) {
                     ModelData model;
                     model.vertices.resize(3);
                     model.indices = {0, 1, 2};
                     model.parts.emplace_back();
                     model.parts.back().indexCount = 3;
                     return model;
                 }, true))
                for (const ReliefVertex& v : mesh->vertices)
                    n += v.extra[0] == ReliefVertex::Rock && v.position.z > 0 && v.position.x > 3 && v.position.x < 5 && v.position.y > 2.2f && v.position.y < 3.4f;
            return n;
        };
        check(rock() == 0, "it is no rock");
        for (int c = 24; c < 104; ++c)
            for (int r = 56; r < 72; ++r) post.setMaterial(c, r, 1); // y 3.5 to 4.5 m, right on top of it
        check(from ? rock() == 0 : rock() > 10, "with rock on it only what is built stays");
    }

    // The node: only on the ground drawn before it, colors as numbers
    const std::vector<uint8_t> pixel{15, 30, 60, 255};
    FlatGroundImage image{&pixel, 1, 1, 8};
    ScreenGraph::Frame frame;
    frame.terrain = &ground;
    frame.ground = [&](int, bool, bool, std::span<const GroundScorch>) -> const FlatGroundImage& { return image; };
    GroundRelief::Look wanted;
    frame.groundBody = [&](const GroundRelief::Look& l) -> const std::vector<std::shared_ptr<const ReliefMesh>>& {
        wanted = l;
        return relief.update(ground, look, none, true);
    };
    ScreenStyle style;
    style.graph = graph(R"(node 1 screen.frame 0 0
node 2 screen.ground 300 0
value 2 "width" 80
value 2 "height" 16
node 3 screen.ground_relief 600 0
value 3 "rock" 16711680
value 3 "eye_x" 40
value 3 "distance" 48
value 3 "depth" 99
value 3 "blades" 12.341
value 3 "saturation" 0.5
flow 1 "out" 2
flow 2 "out" 3
)");
    ScreenGraph screen;
    screen.load(style);
    Overlay overlay;
    screen.draw(frame, overlay);
    check(overlay.flats().size() == 1 && overlay.flats()[0].relief, "the ground has a body");
    const ReliefPicture& shown = *overlay.flats()[0].relief;
    check(shown.rock.x == 1 && shown.rock.y == 0 && shown.eyeX == 40 && shown.distance == 48 && shown.groundWidth == 80 &&
          shown.brightness == 1 && shown.saturation == 0.5f, "its look");
    check(wanted.depth == 12 && std::abs(wanted.blades - 12.34f) < 0.001f, "within limits, in steps");
    frame.groundBody = {};
    overlay.clear();
    screen.draw(frame, overlay);
    check(overlay.flats().size() == 1 && !overlay.flats()[0].relief, "without a builder the painted ground stays");
}

// Models placed in the scene of a ground in depth, the turned eye and what a blast tears out
// The largest ground, as a game shows it: what a piece that comes loose, falls and lands costs the pictures meanwhile (the
// building itself happens on other threads)
void loosePieceOfLargeGround() {
    PixelGround ground;
    std::istringstream size("0 0 4096 2304 2 16"); // 256 x 144 m
    ground.readLine("ground", size);
    ground.fillMaterial = 1;
    const float high = (float)ground.height() * ground.pixelSize();
    for (int c = 100; c < 4000; ++c)
        for (int r = 700; r < 2304; ++r)
            if (r > 2000 || c < 400 || c > 3400) ground.setMaterial(c, r, 1);
    for (int c = 400; c < 1500; ++c)
        for (int r = 700; r < 1100; ++r) ground.setMaterial(c, r, 1); // 1700 m2 that will fall
    const auto none = [](const std::string&) { return ModelData{}; };
    GroundRelief relief;
    relief.update(ground, {}, none, true);
    double most = 0;
    const auto settle = [&] {
        for (int i = 0; i < 200; ++i) {
            const auto began = std::chrono::steady_clock::now();
            relief.update(ground, {}, none, false);
            const double took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
            most = std::max(most, took);
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
    };
    for (int r = 700; r <= 1110; r += 40) ground.carve(400 * ground.pixelSize() + ground.left, ground.top() - (float)r * ground.pixelSize(), 2);
    settle();
    const double crater = std::exchange(most, 0.0);
    const PixelGround::Loosened off = ground.loosen(1, 1, {});
    check(off.pieces == 1, "a large piece");
    settle();
    const double loose = std::exchange(most, 0.0);
    check(!relief.loose().empty(), "shown");
    while (!ground.movePiece(1, 0, -high).blocked) {}
    ground.endPiece(1, true);
    settle();
    std::printf("Ground in depth, 4096 x 2304 pixels: the longest picture of a crater %.2f ms, of a piece that comes loose %.2f ms, becomes ground %.2f ms\n",
                crater, loose, most);
}

// Rock that came down is shot through and a part of it comes loose once more: both parts keep the faces the shot gave them
void looseTwiceInDepth() {
    PixelGround ground;
    ground.detail = 2; // 8 pixels are a metre
    ground.resize(640, 384);
    ground.fillMaterial = 1;
    for (int c = 40; c < 300; ++c)
        for (int r = 300; r < 384; ++r) ground.setMaterial(c, r, 1);
    for (int c = 40; c < 90; ++c)
        for (int r = 60; r < 300; ++r) ground.setMaterial(c, r, 1);
    for (int c = 90; c < 520; ++c)
        for (int r = 60; r < 160; ++r) ground.setMaterial(c, r, 1);
    const auto x = [&](int c) { return ground.left + (float)c * ground.pixelSize(); };
    const auto y = [&](int r) { return ground.top() - (float)r * ground.pixelSize(); };
    const auto none = [](const std::string&) { return ModelData{}; };
    GroundRelief relief;
    const auto vertices = [&] {
        relief.update(ground, {}, none, true);
        std::vector<std::array<float, 3>> at;
        for (const ReliefLoose& l : relief.loose())
            for (const ReliefVertex& v : l.mesh->vertices) at.push_back({v.position.x, v.position.y, v.position.z});
        std::ranges::sort(at);
        return at;
    };
    vertices();
    for (int r = 60; r <= 160; r += 8) ground.dig(x(100), y(r), x(100), y(r), 1.5f);
    vertices();
    check(ground.loosen(1, 1, {}).pieces == 1, "a slab");
    vertices();
    while (!ground.movePiece(1, 0, -0.5f).blocked) {}
    ground.endPiece(1, true);
    check(ground.layers().size() == 1, "it lies there");
    const int down = ground.layers()[0].dy;
    vertices();
    for (int r = 60; r <= 160; r += 8) ground.dig(x(360), y(r + down), x(360), y(r + down), 1.5f);
    const auto cut = vertices();
    check(ground.loosen(1, 1, {}).pieces == 1 && ground.layers().size() == 1, "a part of it comes loose");
    const auto broken = vertices();
    std::vector<std::array<float, 3>> same;
    std::ranges::set_intersection(cut, broken, std::back_inserter(same));
    std::printf("Loose twice: %zu and %zu points of the rock, %zu are the same\n", cut.size(), broken.size(), same.size());
    check(same.size() > cut.size() * 96 / 100 && broken.size() < cut.size() * 103 / 100, "the rock looks as before");
}

// With one thread to build with (two cores), taken by a body nobody waits for any more
void abandonedBodies() {
    PixelGround ground;
    ground.detail = 2;
    ground.resize(512, 256);
    ground.fillMaterial = 1;
    for (int c = 0; c < 512; ++c)
        for (int r = 200; r < 256; ++r) ground.setMaterial(c, r, 1);
    const auto none = [](const std::string&) { return ModelData{}; };
    GroundRelief relief;
    relief.threads = 2;
    relief.update(ground, {}, none, true);
    for (int i = 0; i < 40; ++i) { // (which body is being built when the piece goes: another one every time)
        for (int c = 100; c < 400; ++c)
            for (int r = 40; r < 120; ++r) ground.setMaterial(c, r, r < 41 + i ? 0 : 1); // (never the same shape: that would be known)
        ground.loosen(1, 1, {});
        for (int k = 0; k <= i; ++k) {
            relief.update(ground, {}, none, false);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        ground.endPiece(1, false);
        for (int c = 0; c < 512; ++c) ground.setMaterial(c, 200 + i, 0); // (and there is something to build)
        relief.update(ground, {}, none, true);
        check(relief.loose().empty(), "it is gone");
    }
}

// Pictures printed on a piece go with it, as the models that stand for them
void loosePicturesInDepth() {
    PixelGround ground;
    for (const auto& [key, value] : std::vector<std::pair<std::string, std::string>>{{"ground", "0 0 256 256 2 16"},
             {"groundfill", "1"}, {"material", "plain"}, {"groundbrush", "2 1 2 2 sample.pix"}, {"brushrow", "a"}, {"brushrow", "f"}}) {
        std::istringstream data(value);
        check(ground.readLine(key, data), "ground with a brush");
    }
    for (int c = 0; c < 256; ++c) ground.setMaterial(c, 250, 1);
    ground.stamp(8, 9, 5, 2, true, 0, 1); // an island in the air
    check(ground.print(8, 10.5f, 4, 4, 1, false) > 0, "a picture on it");
    GroundRelief::Look look;
    look.models = "Thing#.glb";
    const auto thing = [](const std::string&) {
        ModelData model;
        model.vertices.resize(3);
        model.vertices[0].position = {-0.4f, 0.2f, 0}, model.vertices[1].position = {0.4f, 0.2f, 0}, model.vertices[2].position = {0, 1, 0};
        model.indices = {0, 1, 2};
        model.parts.emplace_back().indexCount = 3;
        return model;
    };
    const auto models = [](const std::vector<std::shared_ptr<const ReliefMesh>>& meshes, const std::vector<ReliefLoose>& loose) {
        std::vector<float> at; // their corners, where they are shown
        for (const auto& mesh : meshes)
            for (const ReliefVertex& v : mesh->vertices)
                if (v.extra[0] == ReliefVertex::Model) at.push_back(v.position.y);
        for (const ReliefLoose& l : loose)
            for (const ReliefVertex& v : l.mesh->vertices)
                if (v.extra[0] == ReliefVertex::Model) at.push_back(v.position.y - l.down * 0.0625f);
        return at;
    };
    GroundRelief relief;
    const auto before = models(relief.update(ground, look, thing, true), {});
    check(before.size() == 3, "its model");
    const PixelGround::Loosened off = ground.loosen(1, 1, {});
    check(off.pieces == 1 && ground.pieces()[0].prints.size() == 1, "the picture goes with the island");
    check(models(relief.update(ground, look, thing, true), {}).empty() && models({}, relief.loose()) == before, "and so does its model");
    {   // Through the nodes: shown where it is by now, swayed about its centre of mass, and screen.ground_piece says where
        ground.movePiece(1, 0, -1);
        PieceMotion motion;
        const std::vector<uint8_t> pixel{15, 30, 60, 255};
        const FlatGroundImage image{&pixel, 1, 1, 8};
        ScreenGraph::Frame frame;
        frame.terrain = &ground, frame.pieces = &motion;
        frame.ground = [&](int, bool, bool, std::span<const GroundScorch>) -> const FlatGroundImage& { return image; };
        frame.groundBefore = [&]() -> const FlatGroundImage& { return image; };
        frame.groundBody = [&](const GroundRelief::Look&) -> const std::vector<std::shared_ptr<const ReliefMesh>>& { return relief.update(ground, look, thing, true); };
        frame.groundLoose = [&]() -> const std::vector<ReliefLoose>& { return relief.loose(); };
        ScreenGraph screen;
        ScreenStyle style;
        style.graph = graph(R"(node 1 screen.frame 0 0
node 2 screen.ground 0 0
value 2 "width" 16
value 2 "height" 16
node 3 screen.ground_relief 0 0
node 4 screen.sway_ground_piece 0 0
value 4 "piece" 1
value 4 "angle" 30
value 4 "up" 0.5
flow 1 "out" 2
flow 2 "out" 3
flow 3 "out" 4
)");
        screen.load(style);
        Overlay overlay;
        motion.follow(ground, 10, 1 / 60.0f);
        screen.draw(frame, overlay);
        const auto shown = overlay.flats()[0].relief;
        check(shown && shown->instances.size() == relief.loose().size() && shown->loose.empty(), "the bodies of the piece as parts of the scene");
        const PixelGround::PieceBox box = ground.pieceBox(ground.pieces()[0]);
        for (const ReliefInstance& i : shown->instances) {
            check(i.ground && i.rock, "drawn as the rock they are");
            // (its middle, a metre higher where it came loose; and what was a metre above the middle is now right of it)
            const auto to = [&](float x, float y) { return Vec3{i.place[0][0] * x + i.place[0][1] * y + i.place[0][3], i.place[1][0] * x + i.place[1][1] * y + i.place[1][3], 0}; };
            const Vec3 middle = to(box.x, box.y + 1), above = to(box.x, box.y + 2);
            check(std::abs(middle.x - box.x) < 1e-3f && std::abs(middle.y - box.y - 0.5f) < 1e-3f, "about its centre of mass");
            check(std::abs(above.x - box.x - 0.5f) < 1e-3f && std::abs(above.y - box.y - 0.5f - 0.8660f) < 1e-3f, "clockwise");
        }
    }
    while (!ground.movePiece(1, 0, -0.5f).blocked) {}
    check(ground.endPiece(1, true) && ground.prints().size() == 1, "down on the ground");
    const auto after = models(relief.update(ground, look, thing, true), relief.loose());
    check(after.size() == 3 && std::abs(before[0] - after[0] - (float)ground.layers()[0].dy * ground.pixelSize()) < 1e-3f, "its model stands there");
}

// A piece that comes loose, falls and becomes ground again: the ground without it and its own body change in the same
// picture, its rock keeps its look, and nothing of the ground is built anew where it lands
void loosePiecesInDepth() {
    PixelGround ground;
    ground.detail = 2; // 8 pixels are a metre
    ground.resize(1280, 512);
    ground.fillMaterial = 1;
    for (int c = 80; c < 1200; ++c)
        for (int r = 400; r < 480; ++r) ground.setMaterial(c, r, 1);  // the foot: y 4 to 14 m
    for (int c = 80; c < 200; ++c)
        for (int r = 100; r < 400; ++r) ground.setMaterial(c, r, 1);  // a pillar on it
    for (int c = 200; c < 900; ++c)
        for (int r = 100; r < 300; ++r) ground.setMaterial(c, r, 1);  // a slab of 87 x 25 m that hangs on the pillar
    const auto none = [](const std::string&) { return ModelData{}; };
    const GroundRelief::Look look;
    using Meshes = std::vector<std::shared_ptr<const ReliefMesh>>;
    const auto vertices = [](const Meshes& meshes, const std::vector<ReliefLoose>& loose, float left, float right, float low, float high) {
        // The rock in the plane there, as sorted places
        std::vector<std::array<float, 3>> at;
        const auto add = [&](const ReliefMesh& m) {
            for (const ReliefVertex& v : m.vertices)
                if (v.position.x > left && v.position.x < right && v.position.y > low && v.position.y < high) at.push_back({v.position.x, v.position.y, v.position.z});
        };
        for (const auto& m : meshes) add(*m);
        for (const ReliefLoose& l : loose) add(*l.mesh);
        std::ranges::sort(at);
        return at;
    };
    GroundRelief relief, live;
    const Meshes before = relief.update(ground, look, none, true);
    check(relief.loose().empty(), "nothing is loose");
    live.update(ground, look, none, true);
    ground.carve(26, 39, 14.5f); // through the slab at the pillar
    const PixelGround::Anchor foot{40, 6, 2};
    relief.update(ground, look, none, true);
    const Meshes cut = live.update(ground, look, none, true);
    const PixelGround uncut = ground;
    const auto out = ground.loosen(1, 1, {&foot, 1});
    check(out.pieces == 1 && ground.pieces().size() == 1, "the slab comes loose");
    const GroundPiece& piece = ground.pieces()[0];
    const Meshes hole = relief.update(ground, look, none, true);
    const std::vector<ReliefLoose> loose = relief.loose();
    check(!loose.empty(), "it has a body");
    size_t shared = 0;
    for (const ReliefLoose& l : loose) {
        check(l.layer == piece.layers[0].number && l.right == 0 && l.down == 0, "which moves with it");
        shared += std::ranges::find(cut, l.mesh) != cut.end() || std::ranges::any_of(before, [&](const auto& m) { return m->vertices.size() == l.mesh->vertices.size(); });
    }
    check(shared > 0, "tiles in its middle are those of the ground");
    check(vertices(hole, {}, 45, 110, 30, 50).empty(), "the ground has none of it left");
    check(vertices(hole, loose, 45, 110, 34, 50) == vertices(cut, {}, 45, 110, 34, 50), "and nothing of it looks another way");

    // In the game, where nobody waits: old or new, never something between
    int pictures = 0;
    for (; pictures < 5000; ++pictures) {
        const Meshes& now = live.update(ground, look, none, false);
        if (!live.loose().empty()) {
            check(live.loose().size() == loose.size() && now.size() == hole.size(), "all of it at once");
            break;
        }
        check(now == cut, "until then the ground as it was");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    check(pictures < 5000, "in the end it is there");

    // On its way: shown smoothly between the messages, behind them
    PieceMotion motion;
    const uint32_t layer = piece.layers[0].number;
    motion.follow(ground, 100, 1 / 60.0f);
    check(motion.draw(layer).down == 0 && motion.arrived(layer), "where it was");
    float last = 0, real = 0;
    uint32_t tick = 200;
    for (const uint32_t pace : {6u, 2u}) { // the rules move it 10 or 30 times a second, always with 3 m/s
        float longest = 0, shortest = 1e9f;
        const uint32_t begins = tick;
        for (; tick < begins + 96; ++tick) {
            if (tick % pace == 0) ground.movePiece(1, 0, -0.05f * (float)pace);
            motion.follow(ground, tick - tick % pace, 1 / 60.0f);
            const float now = motion.draw(layer).down;
            check(now >= last - 1e-3f, "never back");
            if (tick > begins + 66) longest = std::max(longest, now - last), shortest = std::min(shortest, now - last);
            last = now;
        }
        check(shortest > 0.4f * 0.7f && longest < 0.4f * 1.35f, "at an even speed");
        real = (float)ground.pieces()[0].down / GroundPiece::kUnits;
        check(last < real && last > real - 0.4f * 13, "a little behind");
    }
    check(std::abs(motion.offset(ground, ground.pieces()[0]).y - (real - last) / 8) < 1e-3f, "how far");

    // It becomes ground again: its body stays as it is, and so does all the rest
    while (!ground.movePiece(1, 0, -0.25f).blocked) {}
    check(ground.endPiece(1, true) && ground.pieces().empty() && ground.layers().size() == 1, "it lies on the foot");
    const Meshes landed = relief.update(ground, look, none, true);
    check(landed == hole, "nothing of the ground is built anew");
    check(relief.loose().size() == loose.size(), "the same body");
    for (size_t i = 0; i < loose.size(); ++i) check(relief.loose()[i].mesh == loose[i].mesh, "to the last tile");
    for (int i = 0; !motion.arrived(layer) && i < 60; ++i) motion.follow(ground, tick, 1 / 60.0f);
    check(motion.arrived(layer) && std::abs(motion.at(layer).down - (float)ground.layers()[0].dy) < 0.05f, "it arrives where it lies");
    // A crater in it is open, and the rest of it stays
    const GroundLayer& l = ground.layers()[0];
    const float x = 70, y = 45 - (float)l.dy / 8;
    ground.carve(x, y, 3);
    relief.update(ground, look, none, true);
    size_t kept = 0;
    for (const ReliefLoose& now : relief.loose()) {
        kept += std::ranges::any_of(loose, [&](const ReliefLoose& b) { return b.mesh == now.mesh; });
        for (const ReliefVertex& v : now.mesh->vertices)
            if (v.extra[0] == ReliefVertex::Rock && std::abs(v.position.z) < 0.2f) check(std::hypot(v.position.x - x, v.position.y - 45) > 2.6f, "the crater is open");
    }
    check(kept > 0 && kept < relief.loose().size(), "far from it nothing changes");
    // Another match: all of it as at first
    ground.uncarveAll();
    check(vertices(relief.update(ground, look, none, true), relief.loose(), 0, 200, 0, 100) == vertices(before, {}, 0, 200, 0, 100) && relief.loose().empty(), "the map as it was");
}

void modelsInDepth() {
    ModelData data;
    data.vertices.resize(6);
    for (int i = 0; i < 6; ++i) data.vertices[(size_t)i].position = {i % 3 == 1 ? 1.0f : 0.0f, i % 3 == 2 ? 1.0f : 0.0f, 0}, data.vertices[(size_t)i].normal = {0, 0, 1};
    data.vertices[4].u = 1, data.vertices[5].v = 0.5f;
    data.indices = {0, 1, 2, 3, 4, 5};
    data.parts.resize(2);
    data.parts[0].indexCount = 3, data.parts[0].material = "metal brass";
    data.parts[1].firstIndex = 3, data.parts[1].indexCount = 3, data.parts[1].material = "image-skin";
    const ReliefModel model = reliefModelOf(data);
    check(model.body && model.picture && model.body->indices.size() == 3 && model.body->vertices[0].extra[0] == ReliefVertex::Metal, "colors and picture apart");
    check(model.picture->vertices[1].color[0] == 255 && model.picture->vertices[1].color[1] == 255 && model.picture->vertices[2].color[2] == 128, "places in the picture");
    check(!reliefModelOf({}).body && !reliefModelOf({}).picture, "no model, no mesh");

    auto placed = [](const ReliefPose& pose, const Vec3& p) {
        ReliefInstance i;
        placeRelief(i, pose);
        auto row = [&](int r) { return i.place[r][0] * p.x + i.place[r][1] * p.y + i.place[r][2] * p.z + i.place[r][3]; };
        return Vec3{row(0), row(1), row(2)};
    };
    auto near = [](const Vec3& a, const Vec3& b) { return std::abs(a.x - b.x) + std::abs(a.y - b.y) + std::abs(a.z - b.z) < 1e-4f; };
    const float quarter = 1.5707963f;
    check(near(placed({.position = {5, 6, 7}, .size = 2, .stretch = 3}, {1, 1, 1}), {11, 8, 9}), "size and stretch");
    check(near(placed({.roll = quarter}, {1, 0, 0}), {0, -1, 0}), "roll is clockwise on the screen");
    check(near(placed({.yaw = quarter}, {0, 0, 1}), {1, 0, 0}), "yaw turns the front to the right");
    check(near(placed({.pitch = quarter}, {0, 1, 0}), {0, 0, 1}), "pitch tips the top to the viewer");
    check(near(placed({.yaw = quarter, .mirror = true}, {1, 0, 0}), {0, 0, 1}), "mirrored before turning");
    const Vec3 pressed = placed({.squash = 0.75f, .squashDirection = quarter}, {1, 1, 1});
    check(near(pressed, {2, 0.25f, 2}), "pressed flat, the volume stays");

    ReliefPicture look;
    look.eyeX = 40, look.eyeY = 8, look.distance = 50, look.groundWidth = 80, look.groundTop = 16;
    const ReliefView straight(look, 0, 0, 800);
    check(near(straight.screen({30, 10, 0}), {300, 60, 1}), "a place in the plane");
    check(straight.screen({30, 10, 10}).z > 1.2f && straight.screen({30, 10, 10}).x < 300 && straight.screen({30, 10, -10}).x > 300, "nearer is larger and further out");
    look.pivotX = 30, look.pivotY = 10, look.yaw = 0.4f, look.pitch = 0.2f;
    const ReliefView turned(look, 0, 0, 800);
    check(near(turned.screen({30, 10, 0}), {300, 60, 1}), "what the eye goes around keeps its place");
    check(turned.screen({30, 10, 3}).x < 300 && turned.screen({30, 10, 3}).y > 60, "the eye goes right and up: what stands in front moves left and down");
    check(turned.eye().x > 40 && turned.eye().y > 10, "and it is there in the scene");

    // Strewn over a slab of rock 8 m wide and 3 m deep, whose top lies at 10 m and whose underside at 9 m
    {
        auto slab = std::make_shared<ReliefMesh>();
        for (const float y : {10.0f, 9.0f})
            for (int i = 0; i < 4; ++i)
                slab->vertices.push_back({{i % 2 ? 48.0f : 40.0f, y, i / 2 ? 0.0f : -3.0f}, {0, (int8_t)(y > 9.5f ? 127 : -127), 0, 0}, {}, {ReliefVertex::Rock, 255, 0, 0}});
        slab->indices = {0, 1, 2, 1, 3, 2, 4, 5, 6, 5, 7, 6}, slab->number = nextReliefNumber();
        ReliefPicture scene;
        scene.meshes = {slab};
        ReliefStrewer strewer;
        auto strew = [&] {
            scene.meshes.resize(1);
            strewer.add({.mesh = model.body, .place = ReliefStrewer::Top, .density = 1, .smallest = 0.5f, .largest = 0.5f});
            strewer.add({.mesh = model.body, .place = ReliefStrewer::Hanging, .density = 1, .smallest = 2, .largest = 2, .seed = 3});
            strewer.add({.mesh = model.body, .place = ReliefStrewer::Waterline, .density = 100});
            strewer.strewOver(scene);
            return scene.meshes.size() > 1 ? scene.meshes[1] : nullptr;
        };
        const auto grown = strew();
        check(grown && grown->indices.size() >= 3 * 48 && grown->indices.size() <= 3 * 52, "as many as the density says, none where no such place is");
        check(grown && grown->lo.x > 38 && grown->hi.x < 50 && grown->hi.y > 10.2f && grown->lo.y > 6.8f, "on top and below");
        check(strew() == grown, "built once");
        slab->number = nextReliefNumber();
        const auto again = strew();
        check(again && again != grown && again->vertices.size() == grown->vertices.size() && again->vertices.back().position.x == grown->vertices.back().position.x,
              "the same rock always carries the same");
        strewer.strewOver(scene);
        check(scene.meshes.size() == 2, "nothing added, nothing strewn");
        // What grows keeps to its shore, however high the water stands: nothing vanishes, moves up or comes new
        auto flooded = [&](float water) {
            scene.waterline = water, scene.shore = 9.5f;
            slab->number = nextReliefNumber();
            scene.meshes.resize(1);
            strewer.add({.mesh = model.body, .place = ReliefStrewer::Top, .density = 1, .smallest = 0.5f, .largest = 0.5f});
            strewer.add({.mesh = model.body, .place = ReliefStrewer::Waterline, .density = 100});
            strewer.strewOver(scene);
            return scene.meshes.size() > 1 ? scene.meshes[1]->vertices.size() : 0;
        };
        const auto dry = flooded(9.5f);
        check(dry > 0 && flooded(10.5f) == dry && flooded(14) == dry, "rising water changes nothing that grows");
    }

    // Through the nodes: a model, the eye, pieces of the rock and of a model printed in it
    PixelGround ground;
    ground.detail = 2;
    ground.resize(640, 128);
    for (int c = 80; c < 560; ++c)
        for (int r = 48; r < 112; ++r) ground.setMaterial(c, r, 1); // y 2 to 10 m
    auto body = std::make_shared<ReliefMesh>();
    for (int i = 0; i < 90; ++i)
        body->vertices.push_back({{39.0f + 0.02f * (float)i, 9.5f + (float)(i % 3) * 0.05f, 0}, {}, {}, {ReliefVertex::Model, 255, 255, 0}}), body->indices.push_back((uint32_t)i);
    body->lo = {39, 9.5f, 0}, body->hi = {41, 9.6f, 0}, body->number = nextReliefNumber();
    const std::vector<std::shared_ptr<const ReliefMesh>> bodies{body}, none;
    bool built = true;
    int  painted = 0;
    const std::vector<uint8_t> pixel{15, 30, 60, 255};
    FlatGroundImage image{&pixel, 1, 1, 8};
    ScreenGraph::Frame frame;
    frame.terrain = &ground;
    frame.ground = [&](int, bool, bool, std::span<const GroundScorch>) -> const FlatGroundImage& { return ++painted, image; };
    frame.groundBefore = [&]() -> const FlatGroundImage& { return image; };
    frame.groundBody = [&](const GroundRelief::Look&) -> const std::vector<std::shared_ptr<const ReliefMesh>>& { return built ? bodies : none; };
    int loaded = 0;
    frame.model = [&](const std::string& file) { return ++loaded, file == "Thing.glb" ? data : ModelData{}; };
    ScreenGraph screen;
    Overlay overlay;
    auto draw = [&](double elapsed) {
        ScreenStyle style;
        style.graph = graph(std::string(R"(node 1 screen.frame 0 0
node 2 screen.ground 0 0
value 2 "width" 80
value 2 "height" 16
node 3 screen.ground_relief 0 0
node 4 screen.ground_camera 0 0
value 4 "x" 40
value 4 "yaw" 90
node 5 screen.model 0 0
value 5 "model" "Thing.glb"
value 5 "x" 40
value 5 "opacity" 0.5
value 5 "columns" 4
value 5 "rows" 2
value 5 "frame" 6
node 6 screen.model 0 0
value 6 "model" "None.glb"
node 8 screen.ground_shock 0 0
value 8 "x" 41
value 8 "strength" 9
value 8 "elapsed" 0.5
node 9 screen.ground_shock 0 0
value 9 "elapsed" 60
node 7 screen.ground_debris 0 0
value 7 "event" 1
value 7 "x" 40
value 7 "y" 9.6
value 7 "radius" 2
value 7 "elapsed" )") + std::to_string(elapsed) + R"(
flow 1 "out" 2
flow 2 "out" 3
flow 3 "out" 4
flow 4 "out" 5
flow 5 "out" 6
flow 6 "out" 8
flow 8 "out" 9
flow 9 "out" 7
)");
        if (elapsed < 0) screen.load(style);
        overlay.clear();
        screen.draw(frame, overlay);
        return overlay.flats()[0].relief;
    };
    const auto before = draw(-1);
    check(before && before->instances.size() == 2 && loaded == 2, "a model of two parts, a missing one is left out");
    check(before->instances[1].tint[3] == 0.5f && before->instances[1].cell[0] == 0.25f && before->instances[1].cell[1] == 0.5f, "a cell of its picture");
    check(std::abs(before->yaw - 60 * 0.017453293f) < 1e-5f && before->pivotX == 40, "the eye turns within limits");
    check(before->shocks.size() == 1 && before->shocks[0].x == 41 && before->shocks[0].reach == 8 && before->shocks[0].strength == 2,
          "the pressure of an explosion within limits, none long after it");
    check(painted == 1 && draw(0) && draw(0) && painted == 1, "under a ground in depth the painted one is not composed again");
    built = false;
    check(!draw(0) && painted == 2 && !draw(0) && painted == 3, "without it the painted one is up to date in the same picture");
    built = true;
    check(draw(0) && painted == 3 && draw(0) && painted == 3, "and rests again at once, no picture composed for the body's return");

    ReliefDebris pieces;
    ReliefPicture scene;
    scene.meshes = bodies, scene.depth = 5;
    GroundDebris::Impact hit{1, -1, 40, 9.6f, 2, 20, 24, 10, 1.25f};
    auto thrown = [&](float elapsed) {
        scene.instances.clear();
        hit.elapsed = elapsed;
        pieces.throwInto(scene, ground, hit);
        return scene.instances;
    };
    check(thrown(-1).empty() && thrown(0).empty(), "nothing before the cut arrives");
    ground.carve(40, 9.6f, 2);
    const auto burst = thrown(0.05f), later = thrown(0.25f);
    size_t rock = 0;
    for (const ReliefInstance& i : burst) {
        rock += i.rock;
        check(i.mesh && i.count % 3 == 0 && i.first + i.count <= i.mesh->indices.size() && i.mesh->casters == i.mesh->indices.size(), "whole pieces");
    }
    check(rock > 5 && rock <= 20 && burst.size() > rock, "lumps of the rock and shards of the model");
    check(later.size() == burst.size() && later[0].place[1][3] != burst[0].place[1][3], "they fly");
    check(thrown(1.3f).empty(), "and are gone");
    for (uint32_t i = 0; const ReliefInstance& piece : burst) { // every lump is closed: its faces look away from its middle
        if (!piece.rock || i++ > 3) continue;
        Vec3 middle{};
        for (uint32_t k = 0; k < piece.count; ++k) middle = middle + piece.mesh->vertices[piece.mesh->indices[piece.first + k]].position * (1.0f / (float)piece.count);
        for (uint32_t k = 0; k < piece.count; ++k) {
            const ReliefVertex& v = piece.mesh->vertices[piece.mesh->indices[piece.first + k]];
            check(dot(v.position - middle, Vec3{(float)v.normal[0], (float)v.normal[1], (float)v.normal[2]}) > 0, "outward");
        }
    }
}

// A scene in depth without the ground of the map, and in it the ground of another scene as a small body
void sceneInDepth() {
    Scene level;
    level.flat = true;
    level.ground.detail = 2;
    level.ground.resize(640, 256); // 80 m wide, 32 m high
    for (int c = 120; c < 520; ++c)
        for (int r = 256 - (c < 320 ? 112 : 176); r < 256; ++r) level.ground.setMaterial(c, r, 1); // 14 m high from x = 15, 22 m from x = 40
    // As it travels to the clients: without heights, the ground the same
    std::string error;
    level.terrainMode = Scene::TerrainMode::Custom, level.grid = std::make_shared<HeightGrid>(), level.grid->reset(100, 0);
    check(!Scene::parse(level.text(), {}, error), "a map with a terrain asks for its heights");
    const std::optional<Scene> read = Scene::parse(level.textWithoutHeights(), {}, error);
    check(read && read->flat && read->ground.right() == level.ground.right() && read->ground.probe(50, 30, 0.5f, 20).height == 22, "the plan needs none");
    const auto scene = std::make_shared<const Scene>(*read);

    const Terrain land(1, level.grid);
    ScreenGraph::Frame frame;
    frame.width = 1280, frame.height = 720, frame.scale = 2;
    frame.waitForScene = true;
    frame.land = &land;
    frame.scene = [&](const std::string& name) { return name == "Level" ? scene : nullptr; };
    ScreenStyle style;
    style.graph = graph(R"(node 1 screen.frame 0 0
node 2 screen.depth_scene 0 0
value 2 "y" -500
value 2 "eye_y" 60
value 2 "distance" 70
value 2 "ppm" 10
value 2 "waterline" 0
value 2 "shallows" 0.5
node 3 screen.scene_model 0 0
value 3 "scene" "Level"
value 3 "x" 5
value 3 "z" -20
value 3 "level" 7
value 3 "size" 0.5
node 4 screen.scene_model 0 0
value 4 "scene" "Nowhere"
flow 1 "out" 2
flow 2 "out" 3
flow 3 "out" 4
)");
    ScreenGraph screen;
    screen.load(style);
    Overlay overlay;
    screen.draw(frame, overlay);
    check(overlay.flats().size() == 1 && overlay.flats()[0].relief, "a layer of its own");
    const std::shared_ptr<const ReliefPicture> shown = overlay.flats()[0].relief;
    check(shown->open && shown->meshes.empty() && shown->eyeY == 60 && shown->distance == 70 && shown->shallows == 0.5f, "the eye and the water");
    check(shown->instances.size() == 1, "the island, and nothing for a scene that is not there");
    const ReliefInstance& island = shown->instances[0];
    check(island.place[0][3] == 5 && island.place[2][3] == -20 && island.place[0][0] == 0.5f, "where it was put");
    // Its body: metres of the level around the middle of its ground, 0 at the height asked for; flat land at 7 and 15 m, rounded
    // (stones stick out of it by some metres)
    check(island.mesh->hi.x > 22 && island.mesh->hi.x < 31 && island.mesh->lo.x < -22 && island.mesh->lo.x > -31, "as wide as its land");
    check(island.mesh->hi.y > 13 && island.mesh->hi.y < 17 && island.mesh->lo.y < -3 && island.mesh->lo.y > -20, "its height, and only a little rock below the water");
    check(island.mesh->lo.z > -16 && island.mesh->hi.z < 16 && island.mesh->hi.z > 5, "as deep as asked for");
    overlay.clear();
    screen.draw(frame, overlay);
    check(overlay.flats()[0].relief->instances[0].mesh == island.mesh, "built once");
}

// Fires, their light on the ground and in the water. 20 pixels are a metre, the ground lies at y 280 to 440, x from 560
// Falling water of a scene in depth: what the two nodes hand on, and what they leave out
void fallingWater() {
    std::string text = "node 1 screen.frame 0 0\nnode 2 screen.depth_scene 0 0\nvalue 2 \"distance\" 70\nvalue 2 \"ppm\" 10\nflow 1 \"out\" 2\n";
    int nodes = 2;
    auto add = [&](const std::string& kind, const std::vector<std::pair<std::string, std::string>>& values) {
        const std::string id = std::to_string(++nodes);
        text += "node " + id + " " + kind + " 0 0\n";
        for (const auto& [pin, value] : values) text += "value " + id + " \"" + pin + "\" " + value + "\n";
        text += "flow " + std::to_string(nodes - 1) + " \"out\" " + id + "\n";
    };
    add("screen.cascade", {{"x", "30"}, {"top", "24"}, {"bottom", "7"}, {"width", "4"}, {"time", "12"}, {"gap_x", "31"}, {"gap_y", "15"}, {"gap", "1.2"}, {"foam", "\"ffffff\""}});
    add("screen.cascade", {{"x", "50"}, {"top", "24"}, {"bottom", "7"}, {"begins", "7"}}); // (run dry)
    add("screen.cascade", {{"x", "50"}, {"top", "7"}, {"bottom", "24"}});
    add("screen.spray", {{"x", "30"}, {"y", "7"}, {"strength", "0.5"}});
    add("screen.spray", {{"x", "30"}, {"y", "7"}, {"strength", "0"}});
    const std::string few = text;
    for (int i = 0; i < 40; ++i) add("screen.spray", {{"x", std::to_string(i)}, {"y", "7"}});

    ScreenGraph::Frame frame;
    frame.width = 1280, frame.height = 720, frame.scale = 2, frame.waitForScene = true;
    auto falls = [&](const std::string& nodesText) {
        ScreenStyle style;
        style.graph = graph(nodesText);
        ScreenGraph screen;
        screen.load(style);
        Overlay overlay;
        screen.draw(frame, overlay);
        check(overlay.flats().size() == 1 && overlay.flats()[0].relief, "a scene for the water");
        return overlay.flats()[0].relief->cascades;
    };
    const std::vector<ReliefCascade> water = falls(few);
    check(water.size() == 2 && !water[0].spray && water[1].spray, "a fall and its foot; a dry one, one that rises and a foot without water are none");
    check(water[0].x == 30 && water[0].top == 24 && water[0].bottom == 7 && water[0].width == 4 && water[0].begins > 1000 && water[0].time == 12, "where it falls");
    check(water[0].gap[0] == 31 && water[0].gap[1] == 15 && std::abs(water[0].gap[2] - 1.2f) < 1e-4f, "what it parts around");
    check(water[0].foam[0] == 1 && water[0].color[0] < water[0].color[1] && water[1].flow == 0.5f, "its colors");
    check(falls(text).size() == ReliefPicture::kMaxCascades, "no more than there is room for");
}

// The largest sheet of pictures a ground takes, and one that is too large
void largeBrush() {
    for (const int rows : {16, 17}) {
        PixelGround ground;
        ground.resize(64, 64);
        std::istringstream brush("4 " + std::to_string(rows) + " 256 256 sheet.png");
        ground.readLine("groundbrush", brush);
        check(ground.brush().cols == (rows == 16 ? 4 : 0), "sheets of up to 4096 pixels a side");
    }
}

void firesAndLight() {
    PixelGround ground;
    ground.resize(64, 64);
    auto surface = [&](int fromRow, int firstColumn, int endColumn) {
        for (int c = firstColumn; c < endColumn; ++c)
            for (int r = 0; r < 64; ++r) ground.setMaterial(c, r, r >= fromRow ? 1 : 0);
    };
    surface(32, 0, 40); // 4 m high, a cliff at x = 5 m
    const std::vector<uint8_t> pixels{15, 30, 60, 255};
    FlatGroundImage image{&pixels, 1, 1, 10};
    image.fillW = image.fillH = 8;
    ScreenGraph::Frame frame;
    std::vector<GroundScorch> burnt;
    frame.ground = [&](int, bool, bool, std::span<const GroundScorch> marks) -> const FlatGroundImage& {
        burnt.assign(marks.begin(), marks.end());
        return image;
    };
    frame.terrain = &ground;
    frame.scale = 2;
    // A chain of nodes: each with its values
    ScreenGraph screen;
    Overlay overlay;
    const ScreenSprites* sheet = nullptr;
    auto draw = [&](const std::vector<std::string>& nodes) {
        std::string text = "node 1 screen.frame 0 0\n";
        for (size_t i = 0; i < nodes.size(); ++i) {
            std::istringstream words(nodes[i]);
            const std::string id = std::to_string(i + 2);
            std::string kind, pin, value;
            words >> kind;
            text += "node " + id + " " + kind + " 0 0\n";
            while (words >> pin >> value) text += "value " + id + " \"" + pin + "\" " + value + "\n";
            text += "flow " + std::to_string(i + 1) + " \"out\" " + id + "\n";
        }
        ScreenStyle style;
        style.graph = graph(text);
        screen.load(style, sheet);
        overlay.clear();
        screen.draw(frame, overlay);
    };
    const std::string land = "screen.ground width 80 height 80 material 1 fill_scale 2 daylight 1";
    const std::string fire = "screen.fire x 5 y -8 width 30 height 40 time 2 wind 0.5 seed 3";

    draw({"screen.light x 2 y 4", land, "screen.light x 2 y 4 radius 3 strength 2 color \"ff0080\"", "screen.light x 3 y 4 strength 0",
          "screen.water front 1 ppm 10 waterline 90 shimmer 1.5", "screen.water ppm 10 waterline 90 shimmer 1.5"});
    check(overlay.flats().size() == 3, "a light draws nothing");
    const auto& lights = overlay.flats()[0].lights;
    check(lights.size() == 1 && lights[0].x == 600 && lights[0].y == 360 && lights[0].radius == 60 &&
          lights[0].strength == 2 && lights[0].color[2] == 128 / 255.0f, "light in metres of the map, only on a drawn ground");
    draw({land, "screen.light x 1 y 4 radius 3 along_x 2"});
    const auto& tube = overlay.flats()[0].lights;
    check(tube.size() == 1 && tube[0].x == 600 && tube[0].halfX == 20 && tube[0].halfY == 0, "a tube of light: its middle and the way to one end");
    draw({"screen.light x 2 y 4", land, "screen.light x 2 y 4 radius 3 strength 2 color \"ff0080\"", "screen.light x 3 y 4 strength 0",
          "screen.water front 1 ppm 10 waterline 90 shimmer 1.5", "screen.water ppm 10 waterline 90 shimmer 1.5"});
    const FlatLayer& near_ = overlay.flats()[1];
    check(near_.lights.size() == 1 && near_.lights[0].x == 600 && near_.shimmer == 1.5f, "the near water mirrors the lights");
    check(near_.quads[0].y == 360 + 180 - 5 * 20, "the shimmer reaches five metres up");
    check(overlay.flats()[2].lights.empty() && overlay.flats()[2].shimmer == 0, "the far water does neither");

    std::vector<std::string> many{land};
    for (int i = 0; i < FlatLayer::kMaxLights + 8; ++i) many.push_back("screen.light x " + std::to_string(0.25 * (i % (FlatLayer::kMaxLights / 2))) + " y 4 radius 2");
    draw(many);
    check(overlay.flats()[0].lights.size() == (size_t)FlatLayer::kMaxLights, "lights are bounded");
    float strongest = 0;
    for (const FlatLight& l : overlay.flats()[0].lights) strongest = std::max(strongest, l.strength);
    check(strongest > 1 && strongest < 2.1f, "a light too many makes neighbours one");
    many.resize(1);
    for (int i = 0; i < FlatLayer::kMaxLights; ++i) many.push_back("screen.light x 0." + std::to_string(10 + i) + " y 4 radius 2");
    many.push_back("screen.light x 8 y 2 radius 2");
    many.push_back("screen.light x 90 y 2 radius 2");
    draw(many);
    const auto& spread = overlay.flats()[0].lights;
    check(spread.size() == (size_t)FlatLayer::kMaxLights && spread.back().x == 720 && spread.back().radius == 40,
          "one far from a crowd keeps its place, one off the screen takes none");

    draw({land, fire, "screen.fire x 0 y -8 width 10 height 40", "screen.fire x 5000 y 0", "screen.fire x 0 y 0 strength 0"});
    check(overlay.flats().size() == 2, "fires in a row share a layer");
    const auto& flames = overlay.flats()[1].quads;
    check(flames.size() == 6 + 8, "no fire beyond the cliff, none off the screen or burnt out");
    check(flames[0].kind == FlatLayer::Fire && flames[0].x == 620 && flames[0].y == 304 && flames[0].w == 7.5f &&
          flames[0].h == 80 && flames[0].fx[0] == 3 && flames[0].fx[1] == 2 && flames[0].fx[2] == 0.5f && flames[0].fx[3] == 1,
          "a strip of the fire");
    check(flames[0].color == 0x8080FFFF && flames[5].color == 0x80809900, "on level ground, thinning out towards the cliff");

    // The film of a fire: another layer than the computed ones; a missing image leaves them computed
    ContentPack pack;
    const std::string film = "pixels 4 6\ncolor X #ffffff\nrow XXXX\nrow XXXX\nrow XXXX\nrow XXXX\nrow XXXX\nrow XXXX\n";
    pack.files.push_back({"film.pix", {film.begin(), film.end()}});
    ScreenSprites images;
    images.build(pack);
    sheet = &images;
    draw({land, fire + " image \"film.pix\" columns 2 rows 3 rate 12", fire + " image \"none.pix\""});
    check(overlay.flats().size() == 3, "a film has its own layer");
    const FlatFilm& played = overlay.flats()[1].film;
    check(played.w == 4 && played.h == 6 && played.columns == 2 && played.rows == 3 && played.rate == 12, "the film");
    check(overlay.flats()[2].film.w == 0, "no such image: computed flames");
    // (layers are used again: what comes after a fire must not play its film)
    draw({land, "screen.water ppm 10 waterline 90", land, "screen.clouds"});
    for (const FlatLayer& layer : overlay.flats()) check(layer.film.w == 0, "the film went out with the fire");
    ScreenStyle named;
    named.graph = graph("node 1 screen.frame 0 0\nnode 2 screen.fire 0 0\nvalue 2 \"image\" \"film.pix\"\nflow 1 \"out\" 2\n");
    check(screenImageNames(named) == std::vector<std::string>{"film.pix"}, "the film is loaded with the images of the rune");
    sheet = nullptr;
    // Burnt places reach the picture of the ground of the same frame, not the next one
    draw({"screen.scorch x 2 y 4 radius 1.5 strength 0.5", "screen.scorch x 3 radius 0", land, "screen.scorch x 5 y 4"});
    check(burnt.size() == 1 && burnt[0] == GroundScorch{2, 4, 1.5f, 0.5f}, "marks before the ground");
    draw({land});
    check(burnt.empty(), "gone when they are not drawn any more");

    std::vector<std::string> floating{land};
    for (int i = 0; i < 6; ++i) floating.push_back("screen.fire x 35 y -30 width 10 height 10"), floating.push_back("screen.box");
    draw(floating);
    check(overlay.flats().size() == 1, "fires in the air open no layer");

    surface(24, 40, 64); // a step of 1 m up
    draw({land, fire});
    check(overlay.flats()[1].quads.size() == 8 && overlay.flats()[1].quads[7].color == 0xECECFFFF, "it climbs a step");
    surface(0, 40, 64); // a wall
    draw({land, fire});
    check(overlay.flats()[1].quads.size() == 8 && overlay.flats()[1].quads[7].color == 0x8080FFFF, "it burns in front of a wall");

    draw({fire, "screen.box", fire, "screen.box", fire, "screen.box", fire});
    check(overlay.flats().size() == 2 && overlay.flats()[0].quads.size() == 8 && overlay.flats()[1].quads.size() == 24 &&
          overlay.flats()[1].quads[0].color == 0x8080FFFF, "without a ground too; draw calls are bounded");
}

void groundFragments() {
    PixelGround ground;
    ground.resize(96, 96);
    for (int c = 0; c < 96; ++c)
        for (int r = 32; r < 96; ++r) ground.setMaterial(c, r, 1);
    GroundDebris pieces;
    GroundDebris::Impact hit{1, -1, 6, 8, 2, 20, 24, 10, 1.25f};
    FlatLayer land;
    land.ground.width = land.ground.height = 192;
    land.ground.fillScale = 2;
    land.ground.blendTiles = true;
    land.groundQuad(0, 0, 192, 192);
    auto draw = [&](float elapsed) {
        land.quads.resize(1);
        hit.elapsed = elapsed;
        pieces.draw(land, ground, nullptr, hit);
    };
    draw(-1);
    draw(0);
    check(land.quads.size() == 1, "no debris until the actual cut arrives");
    ground.carve(6, 8, 2);
    draw(.05f);
    const auto burst = land.quads;
    check(burst.size() > 5 && burst.size() <= 21 && burst[0].kind == FlatLayer::Ground,
          "late cut emits a bounded burst without replacing the shoreline");
    for (size_t i = 1; i < burst.size(); ++i) {
        const auto& q = burst[i];
        const float x = q.fx[0] / 16, y = 12 - q.fx[1] / 16;
        check(q.kind == FlatLayer::Fragment && y < 8 && !ground.solidAt(x, y) &&
              ((int)q.flags & FlatLayer::BlendTiles), "sample the cut, excluding air and surviving rock");
    }
    draw(.05f);
    check(land.quads.size() == burst.size() && land.quads[1].y == burst[1].y, "no duplicates or motion while paused");
    draw(.25f);
    check(land.quads[1].y < burst[1].y && land.quads[1].angle != burst[1].angle, "rise and spin");
    draw(1.2f);
    check((land.quads[1].color & 255) < 80, "fade before expiry");
    for (size_t i = 1; i < land.quads.size(); ++i)
        check(land.quads[i].y < 96, "collide with the floor beneath the crater");
    draw(1.25f);
    check(land.quads.size() == 1, "remove expired pieces");
    ++hit.event;
    draw(-1);
    draw(.1f);
    check(land.quads.size() == 1, "no replay of an old hole on the next event");

    // A wide range of sizes gives crumbs and lumps, all within the range.
    ground.uncarveAll();
    hit = {.event = 3, .elapsed = -1, .x = 6, .y = 8, .radius = 5, .count = 48, .gravity = 24, .speed = 10,
           .lifetime = 2.4f, .smallest = .15f, .largest = 1.8f};
    draw(-1);
    ground.carve(6, 8, 5);
    draw(.02f);
    int crumbs = 0, lumps = 0;
    for (size_t i = 1; i < land.quads.size(); ++i) {
        const float w = land.quads[i].w / 16;
        check(w >= .149f && w <= 1.801f, "piece size within the asked range");
        crumbs += w < .5f;
        lumps += w > 1;
    }
    check(lumps >= 3 && crumbs > lumps, "many crumbs and a few lumps");
    draw(2.f);
    check(land.quads.size() > 20 && (land.quads[1].color & 255) > 100, "a longer lifetime keeps the pieces visible");
}

void probeScreenGround() {
    ScreenStyle style;
    style.graph = graph(R"(node 1 screen.frame 0 0
node 2 screen.ground_probe 0 100
value 2 "x" 2
value 2 "y" 6
node 3 flow.branch 300 0
node 4 screen.send_button 600 0
value 4 "name" "Height"
flow 1 "out" 3
data 2 "solid" 3 "condition"
flow 3 "true" 4
data 2 "height" 4 "number"
)");
    ScreenGraph screen;
    screen.load(style);
    ScreenGraph::Frame frame;
    Overlay overlay;
    screen.draw(frame, overlay);
    check(screen.takePresses().empty(), "a screen without a pixel map probes empty space");
    PixelGround terrain;
    terrain.resize(64, 64);
    terrain.setMaterial(16, 16, 1);
    frame.terrain = &terrain;
    screen.draw(frame, overlay);
    const auto events = screen.takePresses();
    check(events.size() == 1 && events[0].number == 6, "screen reads the live ground in world coordinates");
    terrain.carve(2, 6, .3f);
    screen.draw(frame, overlay);
    check(screen.takePresses().empty(), "a screen probe sees a hole immediately");
}

void screenTextShadow() {
    ScreenStyle style;
    style.graph = graph(R"(node 1 screen.frame 0 0
node 2 screen.text 300 0
value 2 "text" "A"
node 3 screen.text 600 0
value 3 "text" "A"
value 3 "shadow" 0
node 4 screen.text 900 0
value 4 "text" "A"
value 4 "shadow" 0
value 4 "wrap" 1
value 4 "width" 80
node 5 screen.text 1200 0
value 5 "text" "A"
value 5 "opacity" 0.5
node 6 screen.text 1500 0
value 6 "text" "A"
value 6 "opacity" 0.5
value 6 "wrap" 1
value 6 "width" 80
flow 1 "out" 2
flow 2 "out" 3
flow 3 "out" 4
flow 4 "out" 5
flow 5 "out" 6
)");
    ScreenGraph screen;
    screen.load(style);
    Overlay overlay;
    screen.draw({}, overlay);
    const auto& q = overlay.quads();
    check(q.size() == 8 && q[0].color != q[1].color && q[1].color == q[2].color && q[2].color == q[3].color,
          "text keeps its default shadow and can omit it for single lines and wrapped paragraphs");
    check((q[1].color & 255) == 255 && (q[4].color & 255) == 96 && (q[5].color & 255) == 128 &&
          q[4].color == q[6].color && q[5].color == q[7].color, "text opacity also fades the shadow with or without wrapping");
}

void screenShapes() {
    ScreenStyle style;
    style.graph = graph(R"(node 1 screen.frame 0 0
node 2 screen.box 300 0
node 3 screen.box 600 0
value 3 "width" 80
value 3 "height" 20
value 3 "radius" 50
value 3 "border" 1.5
value 3 "border_opacity" 0.5
node 4 screen.circle 900 0
value 4 "size" 25
value 4 "stroke" 2
value 4 "share" 0.75
node 5 screen.circle 1200 0
value 5 "share" 0
node 6 screen.circle 1500 0
flow 1 "out" 2
flow 2 "out" 3
flow 3 "out" 4
flow 4 "out" 5
flow 5 "out" 6
)");
    ScreenGraph screen;
    screen.load(style);
    Overlay overlay;
    ScreenGraph::Frame frame;
    frame.scale = 2;
    screen.draw(frame, overlay);
    const auto& q = overlay.quads();
    check(q.size() == 5 && q[0].u0 >= 0, "plain boxes keep their fast path and an empty arc draws nothing");
    check(q[1].u0 == -1 && q[1].w == 160 && q[1].h == 40 && q[1].v0 == 20 && q[1].u1 == 0,
          "corner radius cannot exceed half the shorter side");
    check(q[2].v0 == 20 && q[2].u1 == 3 && (q[2].color & 255) == 128, "scaled translucent inside stroke");
    check(q[3].w == 50 && q[3].v0 == 25 && q[3].u1 == 4 && q[3].v1 == .75f, "scaled partial ring");
    check(q[4].v0 == 40 && q[4].u1 == 0 && q[4].v1 == 1, "default disc works without a sprite atlas");
}

void spriteShelves() {
    ContentPack pack;
    auto add = [&](const std::string& name, const std::string& size) {
        const std::string text = "pixels " + size + "\ncolor X #ffffff\nrow X\n";
        pack.files.push_back({name + ".pix", {text.begin(), text.end()}});
    };
    for (int i = 0; i < 3; ++i) add("tall" + std::to_string(i), "1024 400");
    for (int i = 0; i < 4; ++i) add("wide" + std::to_string(i), "1020 300");
    add("small", "620 200");
    ScreenSprites atlas;
    atlas.build(pack);
    const auto* small = atlas.find("small.pix");
    const auto* tall = atlas.find("tall2.pix");
    check(atlas.count() == 8 && atlas.height() == 704 && small && tall &&
          small->v0 == tall->v0 && small->u0 > tall->u1, "reuse earlier shelf space without losing padding");
    add("under", "920 198");
    add("beside", "120 198");
    atlas.build(pack);
    small = atlas.find("small.pix");
    const auto* under = atlas.find("under.pix");
    const auto* beside = atlas.find("beside.pix");
    const auto* wide = atlas.find("wide0.pix");
    check(atlas.count() == 10 && atlas.height() == 704 && small && under && beside && wide &&
          under->u0 == small->u0 && under->v0 > small->v1 && under->v1 < wide->v0 &&
          beside->u0 > small->u1 && beside->v0 == small->v0, "reuse space below a short sprite and beside it");
    // Too few rows for all of them: the largest shrink, none is missing
    atlas.build(pack, false, {}, 500);
    small = atlas.find("small.pix");
    tall = atlas.find("tall0.pix");
    check(atlas.count() == 10 && atlas.height() <= 500 && small && tall && small->width == 620 && tall->width == 512 &&
          tall->height == 200, "halve the largest images instead of leaving out the last");
}

void spriteSampling() {
    const std::string text = "pixels 24 12\ncolor X #ffffff\nrow X\n";
    ContentPack pack;
    pack.files.push_back({"pair.pix", {text.begin(), text.end()}});
    ScreenSprites atlas;
    atlas.build(pack);
    ScreenStyle style;
    style.graph = graph(R"(node 1 screen.frame 0 0
node 2 screen.image 300 0
value 2 "image" "pair.pix"
value 2 "columns" 2
value 2 "frame" 2
value 2 "width" 81.5
value 2 "mirror" 1
node 3 screen.image 600 0
value 3 "image" "pair.pix"
value 3 "columns" 2
value 3 "frame" 2
value 3 "width" 81.5
value 3 "mirror" 1
value 3 "pixel_art" 1
node 4 screen.image 900 0
value 4 "image" "pair.pix"
value 4 "columns" 2
value 4 "frame" 2
value 4 "mirror" 1
value 4 "crop_x" 0.125
value 4 "crop_width" 0.5
value 4 "fade_x" 0.18
node 5 screen.image 1200 0
value 5 "image" "pair.pix"
value 5 "columns" 2
value 5 "frame" 2
value 5 "height" 80
value 5 "crop_x" 1
value 5 "crop_width" 0.25
value 5 "fade_x" 0.8
node 6 screen.image 1500 0
value 6 "image" "pair.pix"
value 6 "crop_width" 0
flow 1 "out" 2
flow 2 "out" 3
flow 3 "out" 4
flow 4 "out" 5
flow 5 "out" 6
)");
    ScreenGraph screen;
    screen.load(style, &atlas);
    Overlay overlay;
    screen.draw({}, overlay);
    const auto quads = overlay.quads();
    check(quads.size() == 4, "draw both filters and both crops, skipping empty source windows");
    const auto& a = quads[0];
    const auto& b = quads[1];
    check(a.u0 > 4 && a.u0 < 5 && a.u0 > a.u1 && b.u0 == a.u0 + 2 && b.u1 == a.u1 + 2 &&
          a.v0 == b.v0 && a.v1 == b.v1 && a.w == b.w && a.h == b.h, "pixel art keeps the same mirrored sprite frame");
    const auto& crop = quads[2];
    const auto& edge = quads[3];
    const float du = a.u0 - a.u1;
    check(a.fadeX == 0 && crop.fadeX == .18f && crop.w == 6 && crop.h == 12 &&
          crop.u0 == a.u1 + .625f * du && crop.u1 == a.u1 + .125f * du, "crop before mirroring within the selected frame");
    check(edge.w == 20 && edge.h == 80 && edge.u1 == a.u0 && edge.u0 == a.u0 - .25f * du &&
          edge.fadeX == .5f, "clamp the start and fade without shrinking the requested source window");
}

void editText() {
    ScreenStyle style;
    style.graph = graph(R"(node 1 screen.frame 0 0
node 2 screen.edit_text 300 0
value 2 "name" "Line"
value 2 "number" 7
value 2 "list" "Letters"
value 2 "index" 2
value 2 "length" 4
value 2 "radius" 9
node 3 screen.button 600 0
value 3 "name" "Save"
value 3 "radius" 11
value 3 "x" 300
flow 1 "out" 2
flow 2 "out" 3
)");
    ScreenGraph screen;
    screen.load(style);
    screen.setValues({.lists = {{"Letters", {0, 80, 105, 112, 0}}}});
    ScreenGraph::Frame frame;
    Overlay overlay;
    frame.pointerX = frame.width/2;
    frame.pointerY = frame.height/2;
    screen.draw(frame, overlay); // (a click is only for what a picture has shown before)
    frame.clicked = true;
    screen.draw(frame, overlay);
    check(screen.editing(), "focus a text field");
    const auto& q = overlay.quads();
    check(q.size() >= 4 && q[0].u0 == -1 && q[0].v0 == 9 && q[1].v0 == 9 &&
          q.back().u0 == -1 && q.back().v0 == 11, "text field and button draw rounded fills and focus strokes");
    frame.clicked = false;
    frame.typed = "Ölö!?";
    screen.draw(frame, overlay);
    check(!screen.takeSubmission(), "typing alone is local");
    frame.typed = "";
    frame.editBack = true;
    screen.draw(frame, overlay);
    frame.editBack = false;
    frame.pointerX += 300;
    frame.clicked = true;
    screen.draw(frame, overlay);
    auto line = screen.takeSubmission();
    check(line && line->field == 0 && line->number == 7 && line->letters == "\xD6l\xF6" && !screen.editing(),
          "clicking away commits one edited line with a character limit");
    auto presses = screen.takePresses();
    check(presses.size() == 1 && presses[0].button == 1, "clicking away also activates the target button");
    frame.pointerX -= 300;
    screen.draw(frame, overlay);
    frame.clicked = false;
    frame.typed = "new";
    frame.editCancel = true;
    screen.draw(frame, overlay);
    check(!screen.editing() && !screen.takeSubmission(), "escape cancels");
    frame.editCancel = false;
    frame.clicked = true;
    screen.draw(frame, overlay);
    frame.clicked = false;
    frame.editEnter = true;
    screen.draw(frame, overlay);
    const auto submitted = screen.takeSubmission();
    check(!screen.editing() && submitted && submitted->letters == "new", "enter commits");
    // The clipboard: letters of the font only, as many as fit
    frame.editEnter = false, frame.typed = "";
    screen.setValues({.lists = {{"Letters", {0, 80, 214, 112, 0}}}});
    frame.time += 10;
    auto press = [&](bool ScreenGraph::Frame::*key) {
        if (key) frame.*key = true;
        screen.draw(frame, overlay);
        if (key) frame.*key = false;
    };
    press(&ScreenGraph::Frame::clicked);
    press(&ScreenGraph::Frame::editCopy);
    check(screen.takeCopy() == "P\xC3\x96p" && screen.editing(), "copied as UTF-8");
    frame.typed = "a\n\xE2\x82\xAC\xC3\xBC" "bcd";
    press(nullptr);
    frame.typed = "";
    press(&ScreenGraph::Frame::editCopy);
    check(screen.takeCopy() == "a\xC3\xBC" "bc", "pasted over the selection, cut to the length");
    press(&ScreenGraph::Frame::editAll);
    frame.typed = "x";
    press(nullptr);
    frame.typed = "";
    press(&ScreenGraph::Frame::editCut);
    check(screen.takeCopy() == "x", "cut");
    press(&ScreenGraph::Frame::editEnter);
    const auto emptied = screen.takeSubmission();
    check(emptied && emptied->letters.empty(), "an empty line counts too");

    // With a gamepad: chosen like a button, confirm begins and ends, back cancels
    style.graph = graph(R"(node 1 screen.frame 0 0
node 2 screen.edit_text 300 0
value 2 "name" "Line"
value 2 "list" "Letters"
value 2 "length" 4
node 3 screen.button 600 0
value 3 "name" "Save"
value 3 "y" 100
node 4 screen.button_keys 800 0
flow 1 "out" 2
flow 2 "out" 3
flow 3 "out" 4
)");
    ScreenGraph byKeys;
    byKeys.load(style);
    byKeys.setValues({.lists = {{"Letters", {80, 105}}}});
    frame.padUsed = true, frame.mouseUsed = false;
    auto draw = [&](int down = 0) {
        frame.arrowY = down;
        byKeys.draw(frame, overlay);
        frame.arrowY = 0;
    };
    draw();
    draw();
    check(byKeys.takesEnter() && byKeys.requestConfirm(), "the field is chosen");
    draw();
    check(byKeys.editing(), "confirming begins to write");
    draw(1);
    check(byKeys.takesEnter() && byKeys.takesEscape() && byKeys.editing(), "both buttons end it, the arrows do not");
    frame.typed = "Q";
    draw();
    frame.typed = "", frame.editEnter = true;
    draw();
    frame.editEnter = false;
    const auto written = byKeys.takeSubmission();
    check(!byKeys.editing() && written && written->letters == "Q" && byKeys.takePresses().empty(), "confirming sends it");
    byKeys.requestConfirm();
    draw();
    check(byKeys.editing(), "once more");
    frame.editCancel = true;
    draw();
    frame.editCancel = false;
    check(!byKeys.editing() && !byKeys.takeSubmission(), "back leaves it");
    draw(1);
    byKeys.requestConfirm();
    draw();
    check(!byKeys.editing() && byKeys.takePresses().size() == 1, "down to the button");
    InputMsg msg;
    msg.commands.resize(kMaxCommandsPerPacket);
    msg.actions.resize(kMaxPlayerActions, {.kind = PlayerAction::Kind::SubmitText, .index = (uint16_t)(line->field + 300),
                                        .letters = std::string(kMaxFieldLetters, (char)214), .number = line->number});
    auto packet = encode(ClientMessage{msg});
    auto received = decodeClientMessage(packet);
    check(packet.size() <= kMaxPacketSize && received && std::get<InputMsg>(*received).actions.back().letters ==
              msg.actions.back().letters && std::get<InputMsg>(*received).actions.front().number == 7 &&
              std::get<InputMsg>(*received).actions.front().index == line->field + 300,
          "field identity and every letter fit in a full input packet");
    msg.actions[0] = {.kind = PlayerAction::Kind::Button, .index = 3, .number = -kMaxButtonNumber};
    received = decodeClientMessage(encode(ClientMessage{msg}));
    check(received && std::get<InputMsg>(*received).actions.front().number == -kMaxButtonNumber, "a button says a large number");
    msg.actions[0] = msg.actions[1];
    msg.actions[0].letters = "a\nb";
    check(!decodeClientMessage(encode(ClientMessage{msg})), "reject control codes");
}

void pointer() {
    ScreenStyle style;
    style.graph = graph(R"(node 1 screen.frame 0 0
node 2 screen.pointer_position 0 200
node 3 screen.button 300 0
value 3 "name" "Board"
value 3 "hit_only" 1
node 4 flow.branch 600 0
node 5 screen.button 900 0
value 5 "name" "Slider"
value 5 "width" 40
value 5 "hit_only" 1
value 5 "cancel" 1
flow 1 "out" 3
data 2 "x" 3 "number"
flow 3 "out" 4
data 2 "available" 4 "condition"
flow 4 "true" 5
data 2 "y" 5 "number"
node 6 flow.branch 1200 0
node 7 screen.send_button 1500 0
value 7 "name" "Drag"
node 8 screen.pointer 1800 0
value 8 "hidden" 1
flow 5 "out" 6
data 2 "secondary" 6 "condition"
flow 6 "true" 7
data 2 "x" 7 "number"
flow 7 "out" 8
)");
    ScreenGraph screen;
    screen.load(style);
    ScreenGraph::Frame frame;
    frame.scale = 2;
    frame.clicked = true;
    Overlay overlay;
    screen.draw(frame, overlay);
    check(screen.drawn() == 1 && screen.takePresses().empty(), "absent pointer");
    check(!screen.requestCancel(), "a hidden control leaves Escape to the pause menu");
    frame.pointerX = 540;
    frame.pointerY = 344;
    screen.draw(frame, overlay);
    auto presses = screen.takePresses();
    check(presses.size() == 1 && presses[0].number == 270, "scaled horizontal position");
    frame.pointerX = 622;
    screen.draw(frame, overlay);
    presses = screen.takePresses();
    check(presses.size() == 1 && presses[0].number == 172, "topmost hit area and scaled vertical position");
    frame.secondaryDown = true;
    screen.draw(frame, overlay);
    presses = screen.takePresses();
    check(presses.size() == 1 && presses[0].number == 311, "a later drag overrides a click in the same frame");
    check(screen.asksPointer() && screen.hidesPointer(), "hide the cursor while keeping absolute input");
    frame.clicked = false;
    screen.draw(frame, overlay);
    presses = screen.takePresses();
    check(presses.size() == 1 && presses[0].number == 311, "a drag sends a button event without a click");
    check(overlay.quads().empty(), "custom controls do not draw default buttons");
    frame.secondaryDown = false;
    screen.draw(frame, overlay);
    check(!screen.hidesPointer(), "cursor visibility resets each frame");
    check(screen.requestCancel(), "a visible cancel button consumes Escape");
    screen.draw(frame, overlay);
    presses = screen.takePresses();
    check(presses.size() == 1 && presses[0].number == 172, "Escape presses the cancel button without clicking");
    screen.draw(frame, overlay);
    check(screen.takePresses().empty(), "Escape fires once");
    frame.pointerX = -1;
    screen.draw(frame, overlay);
    check(!screen.requestCancel(), "a dismissed control releases Escape");
    frame.pointerX = 622;

    style.graph = graph(R"(node 1 screen.frame 0 0
node 2 screen.pointer_position 0 200
node 3 flow.branch 300 0
node 4 screen.send_button 600 0
value 4 "name" "Context"
flow 1 "out" 3
data 2 "secondary_pressed" 3 "condition"
flow 3 "true" 4
)");
    screen.load(style);
    frame.secondaryPressed = true;
    screen.draw(frame, overlay);
    check(screen.takePresses().size() == 1, "short right tap with the button already up");
    frame.typing = true;
    screen.draw(frame, overlay);
    check(screen.takePresses().empty(), "no right click during chat");
    frame.typing = false;
    frame.secondaryPressed = false;
    frame.secondaryDown = true;
    screen.draw(frame, overlay);
    check(screen.takePresses().empty(), "holding the right button does not repeat the press");
    frame.secondaryDown = false;

    style.graph = graph(R"(node 1 screen.frame 0 0
node 2 screen.pointer 300 0
flow 1 "out" 2
)");
    screen.load(style);
    screen.draw(frame, overlay);
    check(screen.asksPointer() && !screen.hidesPointer(), "existing pointer nodes keep the cursor visible");

    style.graph = graph(R"(node 1 screen.frame 0 0
node 2 screen.pointer_position 0 200
node 3 flow.branch 300 0
node 4 screen.sound 600 0
value 4 "sound" "Start"
value 4 "loudness" 0.4
node 5 flow.branch 900 0
node 6 screen.send_button 1200 0
value 6 "name" "Drag"
node 7 flow.branch 1500 0
node 8 screen.send_button 1800 0
value 8 "name" "Drop"
value 8 "number" 22
node 9 flow.sequence 0 400
flow 1 "out" 9
flow 9 "then1" 3
data 2 "pressed" 3 "condition"
flow 3 "true" 4
flow 9 "then2" 5
data 2 "primary" 5 "condition"
flow 5 "true" 6
flow 9 "then3" 7
data 2 "released" 7 "condition"
flow 7 "true" 8
)");
    screen.load(style);
    frame.clicked = frame.primaryDown = true;
    screen.draw(frame, overlay);
    check(screen.effect().sound == "Start" && screen.effect().loudness == .4f && screen.takePresses().size() == 1,
          "press plays local effect and starts drag");
    frame.clicked = false;
    screen.draw(frame, overlay);
    check(screen.effect().sound.empty() && screen.takePresses().size() == 1, "held without repeating press");
    frame.primaryDown = false;
    frame.released = true;
    screen.draw(frame, overlay);
    presses = screen.takePresses();
    check(presses.size() == 1 && presses[0].number == 22, "explicit release");
    frame.clicked = true;
    screen.draw(frame, overlay);
    check(screen.effect().sound == "Start" && screen.takePresses().size() == 1, "tap within a frame");
    frame.typing = true;
    screen.draw(frame, overlay);
    check(screen.effect().sound.empty() && screen.takePresses().empty(), "chat consumes pointer actions");
    frame.typing = false;
    frame.pointerX = -1;
    screen.draw(frame, overlay);
    check(screen.effect().sound.empty() && screen.takePresses().empty(), "no edges without pointer");
}
// The waves of the sea: the same time gives the same sea, however one gets there; they move, stay low and are rougher
// the more of them a level averages away
void seaWaves() {
    SeaWaves one, other;
    auto copy = [](std::span<const std::byte> from) { return std::vector<std::byte>(from.begin(), from.end()); };
    const auto first = copy(one.at(5.0)), moved = copy(one.at(5.5)), again = copy(one.at(5.0));
    other.at(900.0);
    check(first.size() == SeaWaves::offset(SeaWaves::kTiles, 0), "all levels of all tiles are there");
    check(first == again && first == copy(other.at(5.0)), "the sea follows from the time alone");
    check(first != moved, "the sea moves");
    // The way of the waves: how the heights of one moment fit those of the next, moved to either side
    auto heights = [&](double time, float wind) {
        const auto tiles = one.at(time, wind);
        const uint16_t* half = reinterpret_cast<const uint16_t*>(tiles.data());
        std::vector<float> h;
        for (int i = 0; i < SeaWaves::kSize * SeaWaves::kSize; ++i) {
            const int bits = half[i * 4], exponent = (bits >> 10) & 31;
            h.push_back((bits & 0x8000 ? -1.0f : 1.0f) * (exponent ? std::ldexp(1.0f + (float)(bits & 1023) / 1024.0f, exponent - 15) : 0.0f));
        }
        return h;
    };
    auto towardsRight = [&](float wind) {
        const auto from = heights(5.0, wind), to = heights(5.6, wind);
        double sum = 0;
        for (int row = 0; row < SeaWaves::kSize; ++row)
            for (int col = 0; col < SeaWaves::kSize; ++col) {
                const auto at = [&](int c) { return (size_t)(row * SeaWaves::kSize + (c + SeaWaves::kSize) % SeaWaves::kSize); };
                sum += (double)from[at(col)] * (to[at(col + 3)] - to[at(col - 3)]);
            }
        return sum;
    };
    check(towardsRight(1) > 0 && towardsRight(-1) < 0, "the waves run with the wind");
    check(copy(one.at(5.0, 1)) != first && copy(one.at(5.0)) == first, "a wind changes the sea, a calm brings it back");
    const uint16_t* texel = reinterpret_cast<const uint16_t*>(first.data());
    float highest = 0;
    for (int i = 0; i < SeaWaves::kSize * SeaWaves::kSize; ++i) { // (half floats: sign, 5 bits exponent, 10 bits)
        const uint16_t h = texel[i * 4];
        const int exponent = (h >> 10) & 31;
        highest = std::max(highest, exponent ? std::ldexp(1.0f + (float)(h & 1023) / 1024.0f, exponent - 15) : 0.0f);
    }
    check(highest > 0.15f && highest < 0.8f, "the swell of a light wind is knee-high");
    for (int tile = 0; tile < SeaWaves::kTiles; ++tile) {
        check(one.lostSlope(tile, 0) == 0, "the finest level shows every wave");
        for (int level = 1; level < SeaWaves::kLevels; ++level)
            check(one.lostSlope(tile, level) >= one.lostSlope(tile, level - 1), "coarser levels lose more of the slopes");
    }
}
} // namespace

int main() {
    copies();
    seaWaves();
    surface();
    fineGrid();
    stamps();
    outlines();
    picturesTakenOut();
    keptGround();
    otherHeights();
    rigidBody();
    rollingBall();
    groundImage();
    detailedPrint();
    pictures();
    fullAndPartialUpdates();
    loosePieceInImage();
    largePieceInImage();
    mappedGround();
    runes();
    scorchedGround();
    bodyInDepth();
    loosePiecesInDepth();
    loosePicturesInDepth();
    looseTwiceInDepth();
    abandonedBodies();
    loosePieceOfLargeGround();
    modelsInDepth();
    sceneInDepth();
    firesAndLight();
    groundFragments();
    probeScreenGround();
    pointer();
    screenTextShadow();
    screenShapes();
    spriteShelves();
    spriteSampling();
    editText();
    std::puts("Screen ground OK");
}
