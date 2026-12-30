// The tools that draw the ground of pixels of a map (world/PixelEdit.h) and what undo keeps of them
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "world/PixelEdit.h"

using namespace pixeledit;

namespace {
void require(bool ok, const char* what) {
    if (ok) return;
    std::fprintf(stderr, "FAILED: %s\n", what);
    std::exit(1);
}

// A ground of w x h pixels at 8 per m with its top left corner at (0, h / 8)
PixelGround ground(int w, int h) {
    PixelGround g;
    g.materials = {{"a.png", {}}, {"b.png", {}}};
    g.resize(w, h);
    return g;
}
void fill(PixelGround& g, int c0, int r0, int c1, int r1, int material = 1) {
    for (int r = r0; r <= r1; ++r)
        for (int c = c0; c <= c1; ++c) g.setMaterial(c, r, material);
}
int solidCount(const PixelGround& g) {
    int n = 0;
    for (const uint8_t v : g.mapPixels()) n += v != 0;
    return n;
}
float xOf(const PixelGround& g, int col) { return g.left + ((float)col + 0.5f) * g.pixelSize(); }
float yOf(const PixelGround& g, int row) { return g.top() - ((float)row + 0.5f) * g.pixelSize(); }

void testStroke() {
    PixelGround g = ground(200, 100);
    // A long, fast stroke: no gaps along it
    const Patch p = stroke(g, xOf(g, 10), yOf(g, 50), xOf(g, 190), yOf(g, 50), 0.4f, 2);
    const Count n = count(g, p);
    require(n.added > 180 * 6 && n.removed == 0, "a stroke adds along all of its way");
    const uint64_t before = g.changes();
    require(apply(g, p) == n.added && g.changes() != before, "apply writes what the count said");
    for (int c = 10; c <= 190; ++c) require(g.material(c, 50) == 2 && g.material(c, 52) == 2, "no gaps in a stroke");
    const PixelGround::Area a = g.changedSince(before);
    require(a.x0 >= 6 && a.x1 <= 194 && a.y0 >= 46 && a.y1 <= 54, "one change, only of the box of the stroke");
    require(apply(g, p) == 0, "the same stroke again changes nothing");
    require(trimmed(g, p).empty(), "a patch without effect is empty");
    // Erasing, and taking it off the edge of the map does not break
    apply(g, stroke(g, -5, yOf(g, 50), xOf(g, 30), yOf(g, 50), 1.0f, 0));
    require(g.material(10, 50) == 0 && g.material(100, 50) == 2, "erasing takes away only there");
    apply(g, stroke(g, 1000, 1000, 1001, 1000, 2, 1));
}

void testShape() {
    PixelGround g = ground(100, 100);
    const PixelGround::OutlinePoint square[] = {{xOf(g, 20), yOf(g, 20), true}, {xOf(g, 60), yOf(g, 20), true},
                                                {xOf(g, 60), yOf(g, 60), true}, {xOf(g, 20), yOf(g, 60), true}};
    const Patch p = shape(g, square, 1, 0, 1);
    require(apply(g, p) >= 39 * 39 && solidCount(g) <= 41 * 41, "a square of points fills a square");
    require(g.solid(40, 40) && !g.solid(10, 10), "inside and outside of the square");
    // The same as the match operation on an empty ground with a material to fill
    PixelGround h = ground(100, 100);
    h.fillMaterial = 1;
    h.outline(square, true, 0.3f, 5);
    PixelGround i = ground(100, 100);
    apply(i, shape(i, square, 1, 0.3f, 5));
    for (int r = 0; r < 100; ++r)
        for (int c = 0; c < 100; ++c) require(h.solid(c, r) == i.solid(c, r), "shape and outline() agree");
    require(shape(g, std::span(square, 2), 1, 0, 1).empty(), "two points are no shape");
}

void testFlood() {
    PixelGround g = ground(100, 60);
    fill(g, 10, 10, 50, 40);
    fill(g, 20, 20, 30, 30, 0); // a closed hollow
    Patch p;
    require(flood(g, 25, 25, 2, p) == Fill::Done && count(g, p).added == 11 * 11, "a closed hollow is filled");
    apply(g, p);
    require(flood(g, 25, 25, 0, p) == Fill::Done && count(g, p).removed == 41 * 31, "a whole piece is found and erased");
    require(flood(g, 0, 0, 1, p) == Fill::Open && p.empty(), "open air is not filled");
    require(flood(g, -1, 0, 1, p) == Fill::Outside, "outside");
    Mask air;
    require(flood(g, 5, 5, 1, p, kFillLimit, &air) == Fill::Open && air.at(5, 5) && !air.at(25, 25), "the air that was looked at");
    for (int r = air.y0; r < air.y0 + air.h; ++r)
        for (int c = air.x0; c < air.x0 + air.w; ++c)
            if (air.at(c, r)) require(flood(g, c, r, 1, p) == Fill::Open, "open from all of it");
    fill(g, 20, 20, 30, 30, 0);
    require(flood(g, 25, 25, 1, p, 50, &air) == Fill::TooLarge && air.at(25, 25), "the limit of a hollow");
    require(flood(g, 25, 25, 1, p, kFillLimit, &air) == Fill::Done && air.empty(), "filled: nothing is refused");
    // A diagonal gap does not leak: pixels join at their sides
    PixelGround h = ground(20, 20);
    fill(h, 5, 5, 14, 14);
    fill(h, 7, 7, 12, 12, 0);
    h.setMaterial(5, 5, 0), h.setMaterial(6, 6, 0);
    require(flood(h, 9, 9, 1, p) == Fill::Done && count(h, p).added == 36, "a corner gap does not leak");
}

void testSmooth() {
    for (int strength = 0; strength < 3; ++strength) {
        PixelGround g = ground(120, 80);
        fill(g, 0, 40, 119, 79);
        fill(g, 30, 36, 30, 39);        // a spike
        fill(g, 60, 40, 61, 42, 0);     // a small notch
        const int before = solidCount(g);
        for (int i = 0; i < 6; ++i) apply(g, smooth(g, xOf(g, 0), yOf(g, 40), xOf(g, 119), yOf(g, 40), 1.5f, strength));
        require(!g.solid(30, 36) && !g.solid(30, 37), "the spike goes");
        require(g.solid(60, 41) && g.solid(61, 41), "the notch closes");
        for (int c = 0; c < 120; ++c)
            if (c < 26 || (c > 34 && c < 55) || c > 66) require(g.solid(c, 40) && !g.solid(c, 39), "a straight edge stays");
        require(std::abs(solidCount(g) - before) < 40, "smoothing moves little");
        // A bridge of 1 and of 2 pixels between two blocks stays one piece
        for (const int thick : {1, 2, 4}) {
            PixelGround b = ground(120, 80);
            fill(b, 10, 20, 30, 50);
            fill(b, 80, 20, 100, 50);
            fill(b, 31, 30, 79, 30 + thick - 1);
            for (int i = 0; i < 10; ++i) apply(b, smooth(b, xOf(b, 20), yOf(b, 30), xOf(b, 90), yOf(b, 30), 2.0f, strength));
            const Mask one = piece(b, 15, 30);
            require(one.at(90, 30), "a thin bridge is never cut");
            if (strength == 0 && thick >= 2)
                for (int c = 35; c < 75; ++c) require(b.solid(c, 30) && b.solid(c, 31), "a light touch keeps a bridge of two");
        }
    }
}

// Bumps and notches of half a metre go with a stronger pass, and a bar half a metre thick keeps its thickness
void testSmoothCoarse() {
    PixelGround g = ground(200, 120);
    fill(g, 0, 60, 199, 119);
    for (int c = 20; c < 180; c += 16) fill(g, c, 57, c + 5, 59); // teeth
    const int before = solidCount(g);
    for (int i = 0; i < 20; ++i) apply(g, smooth(g, xOf(g, 30), yOf(g, 58), xOf(g, 170), yOf(g, 58), 1.5f, 2));
    int high = 0;
    for (int c = 40; c < 160; ++c) high += g.solid(c, 57);
    require(high == 0 && solidCount(g) < before, "the teeth go");
    PixelGround b = ground(200, 120);
    fill(b, 20, 50, 179, 54);
    for (int i = 0; i < 20; ++i) apply(b, smooth(b, xOf(b, 60), yOf(b, 52), xOf(b, 140), yOf(b, 52), 2.0f, 2));
    for (int c = 60; c < 140; ++c) require(b.solid(c, 51) && b.solid(c, 52) && b.solid(c, 53), "a bar keeps its thickness");
}

void testRoughen() {
    PixelGround g = ground(300, 120);
    fill(g, 0, 60, 299, 119);
    const PixelGround from = g;
    const Patch p = roughen(from, xOf(g, 20), yOf(g, 60), xOf(g, 280), yOf(g, 60), 1.5f, 0.6f, 3);
    const Count n = count(g, p);
    require(n.added > 100 && n.removed > 100, "the edge breaks to both sides");
    apply(g, p);
    require(count(g, roughen(from, xOf(g, 20), yOf(g, 60), xOf(g, 280), yOf(g, 60), 1.5f, 0.6f, 3)).all() == 0,
            "passing again with the same original changes nothing");
    for (int c = 0; c < 300; ++c) require(!g.solid(c, 60 - 8) && g.solid(c, 60 + 8), "it stays within its size");
    require(from.material(5, 52) == 0 && g.material(150, 110) == 1, "the deep stays");
}

void testSelect() {
    PixelGround g = ground(100, 60);
    fill(g, 10, 10, 19, 19, 1);
    g.setMaterial(10, 10, 2);
    fill(g, 40, 10, 45, 15);
    const Mask one = piece(g, 12, 12);
    require(one.count() == 100 && one.x0 == 10 && one.w == 10, "a piece");
    require(piece(g, 0, 0).empty(), "air is no piece");
    require(solidIn(g, 0, 0, 99, 59).count() == 100 + 36, "a frame takes the solid pixels");
    require(united(one, piece(g, 41, 11)).count() == 136, "two pieces");
    const Piece lifted = lift(g, one);
    PixelGround moved = g;
    apply(moved, place(moved, lifted, 15, 30, &one));
    require(!moved.solid(12, 12) && moved.material(15, 30) == 2 && moved.solid(24, 39), "moving takes and sets");
    require(solidCount(moved) == solidCount(g), "moving loses nothing");
    PixelGround copied = g;
    apply(copied, place(copied, lifted, 60, 30));
    require(solidCount(copied) == solidCount(g) + 100, "copying keeps the source");
    PixelGround flipped = g;
    apply(flipped, place(flipped, mirrored(lifted), one.x0, one.y0, &one));
    require(flipped.material(19, 10) == 2 && flipped.material(10, 10) == 1, "mirrored left and right");
    apply(moved, place(moved, lifted, -5, -5));
    require(moved.solid(0, 0), "a piece over the edge is cut");
}

void testCrumbs() {
    PixelGround g = ground(100, 60);
    fill(g, 10, 10, 40, 40);
    fill(g, 60, 10, 61, 11);
    fill(g, 70, 10, 70, 10, 2);
    g.materials[1].hard = true;
    int pieces = 0;
    const Patch p = crumbs(g, 16, &pieces);
    require(pieces == 2 && count(g, p).removed == 5, "two crumbs");
    apply(g, p);
    require(solidCount(g) == 31 * 31, "the land stays");
    require(crumbs(g, 16, &pieces).empty() && pieces == 0, "nothing left");
}

void testUndo() {
    PixelGround g = ground(4096, 2304);
    fill(g, 0, 1500, 4095, 1520);
    Kept kept;
    kept.keep(g);
    const std::vector<uint8_t> start(g.mapPixels().begin(), g.mapPixels().end());
    apply(g, stroke(g, xOf(g, 100), yOf(g, 1000), xOf(g, 400), yOf(g, 1100), 3, 2));
    const std::vector<uint8_t> after(g.mapPixels().begin(), g.mapPixels().end());
    const Undo u = note(kept, g);
    require(!u.empty() && u.bytes() < 20000, "a stroke takes little memory to undo");
    require(note(kept, g).empty(), "nothing new");
    replay(kept, u, false);
    require(kept.pixels == start, "undo");
    replay(kept, u, true);
    require(kept.pixels == after, "redo");
    // Another size
    g.reframe(g.left, g.bottom, 1000, 800);
    const Undo resize = note(kept, g);
    require(kept.w == 1000 && resize.w0 == 4096, "a new size is noted");
    replay(kept, resize, false);
    require(kept.w == 4096 && kept.pixels == after, "undo of a new size");
}

// How long the tools take on the largest ground (printed, a generous limit)
void testTimes() {
    PixelGround g = ground(4096, 2304);
    fill(g, 0, 1200, 4095, 2303);
    auto timed = [](const char* what, auto&& fn) {
        const auto t0 = std::chrono::steady_clock::now();
        fn();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("  %-28s %7.2f ms\n", what, ms);
        require(ms < 2000, what);
    };
    Kept kept;
    timed("keep", [&] { kept.keep(g); });
    timed("stroke 4 m, long", [&] { apply(g, stroke(g, 10, 120, 40, 140, 4, 1)); });
    timed("note a stroke", [&] { note(kept, g); });
    timed("smooth 4 m", [&] { apply(g, smooth(g, 100, 138, 101, 138, 4, 2)); });
    timed("roughen 4 m", [&] { apply(g, roughen(g, 100, 138, 101, 138, 4, 0.6f, 1)); });
    timed("select the whole land", [&] { piece(g, 2000, 2000); });
    timed("fill the whole land", [&] { Patch p; flood(g, 2000, 2000, 2, p); apply(g, p); });
    timed("crumbs", [&] { crumbs(g, 64); });
    timed("open air (refused)", [&] { Patch p; Mask air; flood(g, 5, 5, 1, p, kFillLimit, &air); });
    fill(g, 40, 1240, 4055, 2263, 0);
    timed("a cave too large", [&] { Patch p; Mask air; require(flood(g, 2000, 2000, 1, p, kFillLimit, &air) == Fill::TooLarge && air.at(2000, 2000), "too large"); });
}
} // namespace

int main() {
    testStroke();
    testShape();
    testFlood();
    testSmooth();
    testSmoothCoarse();
    testRoughen();
    testSelect();
    testCrumbs();
    testUndo();
    testTimes();
    std::printf("pixel edit: ok\n");
}
