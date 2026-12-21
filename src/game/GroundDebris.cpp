#include "game/GroundDebris.h"

#include <algorithm>
#include <cmath>

#include "game/ScreenGraph.h"
#include "math/Random.h"
#include "renderer/overlay/FlatLayer.h"

void GroundDebris::draw(FlatLayer& layer, const PixelGround& ground, const ScreenSprites* atlas, Impact hit) {
    if (event_ != hit.event || before_.width() != ground.width() || before_.height() != ground.height() ||
        hit.elapsed < 0) {
        pieces_.clear();
        sampled_ = 0;
        tick_ = 0;
        event_ = hit.event;
        // PixelGround shares the material grid and brush. Copy the change
        // masks only on a revision, never once per rendered frame.
        if (ground.changes() != before_.changes()) before_ = ground;
        return;
    }
    if (hit.elapsed >= hit.lifetime || hit.radius <= 0 || !hit.count) return;
    const auto& paint = layer.ground;
    const float density = (float)ground.pixelsPerMeter();
    const float scale = (float)paint.width / (float)ground.width();
    // Chunks and the event may arrive separately. Re-evaluate the same
    // deterministic samples against the new mask during the initial burst.
    if (sampled_ != ground.changes() && (sampled_ == 0 || hit.elapsed < .35f)) {
        sampled_ = ground.changes();
        tick_ = 0;
        pieces_.clear();
        const auto& brush = before_.brush();
        const auto* sheet = atlas && !brush.mask.empty() ? atlas->find(brush.image) : nullptr;
        Random rng((uint64_t)(int)hit.event);
        for (int attempt = 0; attempt < hit.count * 24 && (int)pieces_.size() < hit.count; ++attempt) {
            const float dx = rng.range(-1, 1), dy = rng.range(-1, 1);
            if (dx * dx + dy * dy > 1) continue;
            const float x = hit.x + dx * hit.radius, y = hit.y + dy * hit.radius;
            const int c = ground.colOf(x), r = ground.rowOf(y);
            if (!before_.solid(c, r) || ground.solid(c, r)) continue;
            // Rock breaks into a few big lumps and many crumbs. The lumps come
            // first while there is room, the crumbs fill the gaps between them.
            const float grade = std::pow(1 - ((float)pieces_.size() + rng.range(0, 1)) / (float)hit.count, 1.35f);
            const float ratio = std::max(1.f, hit.largest / hit.smallest);
            float w = std::min(hit.radius * .42f, hit.smallest * std::pow(ratio, grade));
            float h = w * rng.range(.56f, 1.08f);
            if (std::ranges::any_of(pieces_, [&](const Piece& p) {
                const float a = p.x - x, b = p.y - y;
                return a * a + b * b < .12f * (w + p.width) * (w + p.width);
            })) continue;
            // Keep the material anchored to the source point while the
            // fragment moves. The shader uses the ground's exact tile blend.
            // The same blast throws a heavy lump less far and turns it slower.
            const float push = hit.speed * (1.15f - .45f * grade);
            Piece p{x, y, (dx * .88f + rng.range(-.42f, .42f)) * push,
                    (rng.range(.42f, 1.15f) + .22f * dy) * push, w, h,
                    0, rng.range(-12, 12) * (1.25f - .7f * grade), (x - ground.left) * density * scale,
                    (ground.top() - y) * density * scale, w * density * scale, h * density * scale, false};
            // Printed scenery has its own paint, including mirrored stamps.
            if (sheet) for (auto it = before_.prints().rbegin(); it != before_.prints().rend(); ++it) {
                const int u = c - it->x, v = r - it->y, width = std::abs((int)it->width);
                if (u < 0 || u >= width || v < 0 || v >= it->height) continue;
                const int index = brush.sample(*it, u, v);
                if (!brush.mask[(size_t)index]) continue;
                const float sw = (sheet->u1 - sheet->u0) / (float)brush.cols;
                const float sh = (sheet->v1 - sheet->v0) / (float)brush.rows;
                p.u = sheet->u0 + ((float)(index % (brush.cols * brush.w)) + .5f) * sw / (float)brush.w;
                p.v = sheet->v0 + ((float)(index / (brush.cols * brush.w)) + .5f) * sh / (float)brush.h;
                p.du = sw * std::min(w * density, (float)std::min(u, width - u - 1) * 2 + 1) / (float)it->width;
                p.dv = sh * std::min(h * density, (float)std::min(v, it->height - v - 1) * 2 + 1) / (float)it->height;
                p.picture = true;
                break;
            }
            if (!p.picture && paint.fillScale <= 0) {
                const int m = before_.material(c, r);
                if (!atlas || m < 1 || m > (int)before_.materials.size()) continue;
                const auto* tile = atlas->find(before_.materials[(size_t)m - 1].fill);
                if (!tile || tile->width < 1 || tile->height < 1) continue;
                const float tw = (float)tile->width, th = (float)tile->height;
                const float du = (tile->u1 - tile->u0) / tw, dv = (tile->v1 - tile->v0) / th;
                p.u = tile->u0 + (std::fmod(p.u, tw) + .5f) * du;
                p.v = tile->v0 + (std::fmod(p.v, th) + .5f) * dv;
                p.du = std::min(p.du * du, 2 * std::min(p.u - tile->u0, tile->u1 - p.u));
                p.dv = std::min(p.dv * dv, 2 * std::min(p.v - tile->v0, tile->v1 - p.v));
                p.picture = true;
            }
            pieces_.push_back(p);
        }
    }
    if (pieces_.empty()) return;
    // Fixed time steps make bounce and spin independent of render rate.
    // Sweep each axis in substeps smaller than one collision cell.
    constexpr float dt = 1.f / 120;
    const int goal = (int)(hit.elapsed / dt);
    while (tick_ < goal) {
        ++tick_;
        for (auto& p : pieces_) {
            p.vy -= hit.gravity * dt;
            const int n = 1 + (int)(std::max(std::abs(p.vx), std::abs(p.vy)) * dt * density);
            const float step = dt / (float)n;
            for (int i = 0; i < n; ++i) {
                const float x = p.x + p.vx * step, y = p.y + p.vy * step;
                if (ground.solidAt(x + std::copysign(p.width * .32f, p.vx), p.y)) {
                    p.vx *= -.43f;
                    p.spin *= -.7f;
                } else p.x = x;
                if (ground.solidAt(p.x, y + std::copysign(p.height * .38f, p.vy))) {
                    p.vy *= -.38f;
                    p.vx *= .76f;
                    p.spin *= .6f;
                } else p.y = y;
                p.angle += p.spin * step;
            }
        }
    }
    const FlatQuad plane = layer.quads.front();
    const float sx = plane.w / (ground.right() - ground.left), sy = plane.h / (ground.top() - ground.bottom);
    const float opacity = std::clamp((1 - hit.elapsed / hit.lifetime) * 3.5f, 0.f, 1.f);
    for (const auto& p : pieces_) {
        const float x = plane.x + (p.x - ground.left) * sx, y = plane.y + (ground.top() - p.y) * sy;
        const float w = sx * p.width, h = sy * p.height;
        layer.quads.push_back({x - w * .5f, y - h * .5f, w, h, 0, 0, 1, 1,
            0xffffff00u | (uint32_t)(255 * opacity), p.angle, (float)FlatLayer::Fragment,
            (float)((p.picture ? 0 : FlatLayer::Normals) | (paint.blendTiles ? FlatLayer::BlendTiles : 0)),
            {p.u, p.v, p.du, p.dv}});
    }
}
