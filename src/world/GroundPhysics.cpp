#include "world/GroundPhysics.h"

#include <Jolt/Jolt.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayerInterfaceTable.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "world/LogPhysics.h" // initJolt
#include "world/PixelGround.h"

namespace {
// Build only the reachable part of the live mask, including holes and overhangs.
// Merge consecutive rows of equal runs so a flat platform needs a single box.
JPH::RefConst<JPH::Shape> terrain(const PixelGround& g, float x, float y, float halfWidth, float halfHeight) {
    if (g.empty() || x + halfWidth <= g.left || x - halfWidth >= g.right() ||
        y + halfHeight <= g.bottom || y - halfHeight >= g.top()) return {};
    const int left = std::max(0, g.colOf(x - halfWidth)), right = std::min(g.width(), g.colOf(x + halfWidth) + 1);
    const int top = std::max(0, g.rowOf(y + halfHeight)), bottom = std::min(g.height(), g.rowOf(y - halfHeight) + 1);
    struct Run { int start, end, first, last; };
    std::vector<Run> runs;
    std::vector<int> byColumn((size_t)(right - left), -1);
    for (int row = top; row < bottom; ++row) {
        for (int col = left; col < right;) {
            if (!g.solid(col, row)) {
                ++col;
                continue;
            }
            const int start = col++;
            while (col < right && g.solid(col, row)) ++col;
            int& index = byColumn[(size_t)(start - left)];
            if (index >= 0 && runs[(size_t)index].last == row && runs[(size_t)index].end == col)
                ++runs[(size_t)index].last;
            else {
                index = (int)runs.size();
                runs.push_back({start, col, row, row + 1});
            }
        }
    }
    if (runs.empty()) return {};
    const float h = g.pixelSize() * .5f;
    JPH::StaticCompoundShapeSettings shape;
    for (const Run& r : runs) {
        const JPH::Vec3 centre(g.left + (r.start + r.end) * h, g.top() - (r.first + r.last) * h, 0);
        const JPH::Vec3 half((r.end - r.start) * h, (r.last - r.first) * h, 1);
        shape.AddShape(centre, JPH::Quat::sIdentity(), new JPH::BoxShape(half, 0));
    }
    return shape.Create().Get();
}
} // namespace

// Reuse Jolt's working memory on this server. Each call creates an isolated pair of
// bodies, so the order the rules iterate through objects cannot affect their paths.
struct GroundPhysics::Impl {
    JPH::TempAllocatorImplWithMallocFallback temp{512 * 1024};
    JPH::JobSystemSingleThreaded jobs{JPH::cMaxPhysicsJobs};
    JPH::BroadPhaseLayerInterfaceTable layers{1, 1};
    JPH::ObjectVsBroadPhaseLayerFilter broad;
    JPH::ObjectLayerPairFilter pairs;
    JPH::PhysicsSystem system;

    Impl() {
        system.Init(8, 0, 16, 64, layers, broad, pairs);
        auto settings = system.GetPhysicsSettings();
        settings.mPenetrationSlop = .002f;
        settings.mSpeculativeContactDistance = .008f;
        settings.mLinearCastThreshold = .25f;
        system.SetPhysicsSettings(settings);
    }
};

GroundPhysics::GroundPhysics() = default;
GroundPhysics::~GroundPhysics() = default;

GroundPhysics::Result GroundPhysics::step(const PixelGround& ground, Body b, Settings s) {
    for (double n : {b.x, b.y, b.vx, b.vy, s.halfWidth, s.height, s.seconds, s.gravity, s.bounce, s.friction})
        if (!std::isfinite(n)) return {{0, 0, 0, 0}, false};
    if (s.seconds <= 0 || std::abs(b.x) > 100000 || std::abs(b.y) > 100000) return {b, false};
    if (!impl_) {
        initJolt();
        impl_ = std::make_unique<Impl>();
    }
    auto& system = impl_->system;
    auto& bodies = system.GetBodyInterfaceNoLock();
    const float w = (float)std::clamp(s.halfWidth, .05, 2.);
    const float h = (float)std::clamp(s.height * .5, .05, 2.);
    const float dt = (float)std::min(s.seconds, .1);
    const float gravity = (float)std::clamp(s.gravity, 0., 64.);
    const float friction = (float)std::clamp(s.friction, 0., 1.);
    const JPH::Vec3 velocity((float)std::clamp(b.vx, -48., 48.), (float)std::clamp(b.vy, -48., 48.), 0);
    const JPH::RVec3 centre((float)b.x, (float)b.y + h, 0);
    // Include possible changes of direction after a rebound.
    const float reach = (velocity.Length() + gravity * dt) * dt + .05f;
    const auto fixed = terrain(ground, centre.GetX(), centre.GetY(), w + reach, h + reach);
    JPH::BodyID surface;
    if (fixed) {
        JPH::BodyCreationSettings map(fixed, JPH::RVec3::sZero(), JPH::Quat::sIdentity(), JPH::EMotionType::Static, 0);
        map.mFriction = friction;
        surface = bodies.CreateAndAddBody(map, JPH::EActivation::DontActivate);
    }
    JPH::BodyCreationSettings moving(new JPH::BoxShape({w, h, .5f}, .005f), centre, JPH::Quat::sIdentity(),
                                     JPH::EMotionType::Dynamic, 0);
    moving.mAllowedDOFs = JPH::EAllowedDOFs::TranslationX | JPH::EAllowedDOFs::TranslationY;
    moving.mMotionQuality = JPH::EMotionQuality::LinearCast;
    moving.mLinearVelocity = velocity;
    moving.mLinearDamping = 0;
    moving.mFriction = friction;
    moving.mRestitution = (float)std::clamp(s.bounce, 0., 1.);
    const auto id = bodies.CreateAndAddBody(moving, JPH::EActivation::Activate);
    system.SetGravity({0, -gravity, 0});
    system.Update(dt, std::max(1, (int)std::ceil(dt * 120)), &impl_->temp, &impl_->jobs);
    const auto p = bodies.GetPosition(id);
    const auto v = bodies.GetLinearVelocity(id);
    for (const auto body : {id, surface}) {
        if (body.IsInvalid()) continue;
        bodies.RemoveBody(body);
        bodies.DestroyBody(body);
    }
    // A slow body at the top of an arc is still moving. Only settle at an actual
    // pixel surface, removing the solver's small contact tolerance at the feet.
    const float x = p.GetX(), y = p.GetY() - h;
    if (fixed && v.LengthSq() < .15f * .15f) {
        const float floor = ground.surfaceBelow(x - w, x + w, y + .02f, .04f);
        if (floor != PixelGround::kNone) return {{x, floor, 0, 0}, true};
    }
    return {{x, y, v.GetX(), v.GetY()}, false};
}
