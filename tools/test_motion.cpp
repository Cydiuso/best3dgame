// The mathematics of motion vectors (renderer/MotionHistory.h), without a GPU
#include <cstdio>
#include <cstdlib>

#include "renderer/Camera.h"
#include "renderer/MotionHistory.h"
#include "renderer/overlay/ReliefData.h"

namespace {
void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}
struct Clip {
    float x, y, z;
};
Clip clip(const Mat4& m, float x, float y, float z) {
    float v[4];
    for (int r = 0; r < 4; ++r) v[r] = m.m[r] * x + m.m[4 + r] * y + m.m[8 + r] * z + m.m[12 + r];
    return {v[0] / v[3], v[1] / v[3], v[2] / v[3]};
}
bool near(float a, float b, float far = 1e-4f) { return std::abs(a - b) < far; }
Mat4 at(float x, float y, float z) {
    Mat4 m;
    m.m[0] = m.m[5] = m.m[10] = m.m[15] = 1;
    m.m[12] = x, m.m[13] = y, m.m[14] = z;
    return m;
}

// A place of the world, seen now, is found where it was seen before - also far from the middle of the world
void camera() {
    Camera before{.position = {3000, 20, -2500}, .yaw = 0.7f, .pitch = -0.1f}, now = before;
    now.position = {3000.2f, 20.1f, -2500.3f}, now.yaw = 0.72f, now.pitch = -0.08f, now.roll = 0.05f;
    const Mat4 a = before.projection(1.5f) * before.view(), b = now.projection(1.5f) * now.view();
    const Mat4 back = clipToBefore(a, b);
    const Vec3 ahead = forwardFromYawPitch(now.yaw, now.pitch);
    for (const float far : {1.0f, 12.0f, 300.0f}) {
        const Vec3 p = now.position + ahead * far + Vec3{0.1f * far, 0.05f * far, 0};
        const Clip seen = clip(b, p.x, p.y, p.z), was = clip(a, p.x, p.y, p.z), found = clip(back, seen.x, seen.y, seen.z);
        check(near(was.x, found.x, 2e-3f) && near(was.y, found.y, 2e-3f), "a place is not found in the picture before");
    }
    const Mat4 none = clipToBefore(a, Mat4{});
    check(none.m[0] == 1 && none.m[5] == 1 && none.m[1] == 0, "a matrix that cannot be undone gives the unit matrix");
}

// The projection of a ground in depth as a matrix says the same as its view (ReliefView::screen)
void relief() {
    ReliefPicture look;
    look.groundLeft = -10, look.groundTop = 20, look.groundWidth = 100;
    look.eyeX = 31, look.eyeY = 9, look.distance = 45;
    look.yaw = 0.2f, look.pitch = 0.1f, look.pivotX = 30, look.pivotY = 8;
    const ReliefView view(look, -300, 40, 2500);
    const Mat4 m = view.viewProj(1280, 720, 6);
    for (const Vec3 p : {Vec3{30, 8, 0}, Vec3{12, 3, -7}, Vec3{44, 15, 2.5f}}) {
        const Vec3 pixel = view.screen(p);
        const Clip c = clip(m, p.x, p.y, p.z);
        check(near((c.x + 1) * 640, pixel.x, 0.01f) && near((c.y + 1) * 360, pixel.y, 0.01f), "the matrix of a ground in depth shows another place");
        check(near(c.z, (45.0f - 6) / 45 * pixel.z), "... or another depth");
    }
}

void jitter() {
    const Mat4 m = shiftedClip(perspectiveVk(1, 1, 0.1f, 100), 0.25f, -0.5f), plain = perspectiveVk(1, 1, 0.1f, 100);
    const Clip a = clip(plain, 1, 2, -7), b = clip(m, 1, 2, -7);
    check(near(b.x - a.x, 0.25f) && near(b.y - a.y, -0.5f) && near(a.z, b.z), "a shifted picture is the same one, shifted");
    float x = 0, y = 0;
    for (uint32_t i = 0; i < 16; ++i) {
        const PixelOffset o = upscalerJitter(i, 16);
        check(std::abs(o.x) <= 0.5f && std::abs(o.y) <= 0.5f, "an offset leaves its pixel");
        x += o.x / 16, y += o.y / 16;
    }
    check(std::abs(x) < 0.06f && std::abs(y) < 0.06f, "the offsets do not lie around the middle");
    check(upscalerJitter(3, 16).x == upscalerJitter(19, 16).x, "the offsets do not repeat");
}

void history() {
    MotionHistory h;
    h.begin();
    for (int i = 0; i < 5; ++i) check(!h.track(7, at((float)i, 0, 0)), "nothing was there before the first picture");
    h.begin(); // the second one has gone, the last one has moved
    const float now[] = {0, 2, 3, 4.5f}, was[] = {0, 2, 3, 4};
    for (int i = 0; i < 4; ++i) {
        const auto old = h.track(7, at(now[i], 0, 0));
        check(old && old->m[12] == was[i], "the wrong one is taken for the one before");
    }
    check(!h.track(8, at(0, 0, 0)), "another mesh is another thing");
    h.begin(); // one came in front, one jumped away
    check(!h.track(7, at(-9, 0, 0)), "who comes from nowhere has no place before");
    for (const float x : {0.1f, 2.0f, 3.0f}) {
        const auto old = h.track(7, at(x, 0, 0));
        check(old && old->m[12] == std::round(x), "one that came in front puts the others out of step");
    }
    check(!h.track(7, at(40, 0, 0)), "a jump is taken for a motion");
    h.begin();
    h.begin();
    check(!h.track(7, at(0, 0, 0)), "only the picture before counts");
}
} // namespace

int main() {
    camera();
    relief();
    jitter();
    history();
    std::puts("motion: all checks passed");
}
