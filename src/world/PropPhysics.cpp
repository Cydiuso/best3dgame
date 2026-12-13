// Loose objects of a map with Jolt Physics: cones and crates that vehicles and figures shove (see PropPhysics.h)
#include "world/PropPhysics.h"

#include <Jolt/Jolt.h>

#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/Shape/TaperedCylinderShape.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <algorithm>
#include <cmath>
#include <unordered_map>

#include "core/Log.h"
#include "world/LogPhysics.h" // initJolt
#include "world/Terrain.h"

namespace {

// Layers: fixed surroundings, the loose objects, and the movers (vehicles, figures). Movers only meet objects – they
// are moved by the movement of the game, the physics only lets them push
namespace Layers {
constexpr JPH::ObjectLayer kStatic = 0;
constexpr JPH::ObjectLayer kProp = 1;
constexpr JPH::ObjectLayer kMover = 2;
} // namespace Layers

class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface {
public:
    JPH::uint GetNumBroadPhaseLayers() const override { return 3; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override {
        return JPH::BroadPhaseLayer((JPH::BroadPhaseLayer::Type)layer);
    }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override {
        static const char* names[] = {"static", "prop", "mover"};
        return names[(JPH::BroadPhaseLayer::Type)layer];
    }
#endif
};

bool layersMeet(JPH::ObjectLayer a, JPH::ObjectLayer b) { return a == Layers::kProp || b == Layers::kProp; }

class ObjectVsBroadPhase final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer broad) const override {
        return layersMeet(layer, (JPH::ObjectLayer)(JPH::BroadPhaseLayer::Type)broad);
    }
};

class ObjectPairs final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override { return layersMeet(a, b); }
};

JPH::Vec3 toJolt(const Vec3& v) { return {v.x, v.y, v.z}; }
Vec3      fromJolt(JPH::Vec3Arg v) { return {v.GetX(), v.GetY(), v.GetZ()}; }
JPH::Quat toJolt(const Quat& q) { return {q.x, q.y, q.z, q.w}; }
Quat      fromJolt(JPH::QuatArg q) { return {q.GetX(), q.GetY(), q.GetZ(), q.GetW()}; }

constexpr float kMargin = 40.0f;   // m of terrain around the objects in the height field
constexpr int   kMaxSamples = 256; // points per edge of the height field at most (then coarser than 1 m)

// A hit object (per m/s of the mover): along its way, to the side it was hit on, upwards; tumbling (rad/s); and how
// long it flies over the mover that hit it (s)
constexpr float kForward = 0.8f, kSideways = 0.3f, kLaunch = 0.35f, kTumble = 0.4f, kFlyOver = 1.0f;

// UserData of the bodies: movers carry their id with this mark, objects their number
constexpr uint64_t kTagMover = 1ull << 40;

// Shape of an object, with its origin at the foot point
JPH::RefConst<JPH::Shape> propShape(LooseKind kind) {
    JPH::Ref<JPH::StaticCompoundShapeSettings> compound = new JPH::StaticCompoundShapeSettings();
    if (kind == LooseKind::Crate) { // a wooden crate of 0.8 m (~25 kg)
        JPH::Ref<JPH::BoxShapeSettings> box = new JPH::BoxShapeSettings(JPH::Vec3(0.4f, 0.4f, 0.4f), 0.04f);
        box->SetDensity(50.0f);
        compound->AddShape(JPH::Vec3(0, 0.4f, 0), JPH::Quat::sIdentity(), box);
    } else { // traffic cone: a heavy square foot and the cone of 0.66 m on it (~4 kg, it tips but stands up again)
        JPH::Ref<JPH::BoxShapeSettings> foot = new JPH::BoxShapeSettings(JPH::Vec3(0.2f, 0.02f, 0.2f), 0.01f);
        foot->SetDensity(450.0f);
        compound->AddShape(JPH::Vec3(0, 0.02f, 0), JPH::Quat::sIdentity(), foot);
        JPH::Ref<JPH::TaperedCylinderShapeSettings> cone = new JPH::TaperedCylinderShapeSettings(0.33f, 0.035f, 0.16f, 0.02f);
        cone->SetDensity(60.0f);
        compound->AddShape(JPH::Vec3(0, 0.04f + 0.33f, 0), JPH::Quat::sIdentity(), cone);
    }
    const JPH::ShapeSettings::ShapeResult result = compound->Create();
    if (result.HasError()) logInfo("Physics: shape of a loose object broken: {}", result.GetError().c_str());
    return result.Get();
}

// Remembers which mover touched which object (during Update; the job system is single-threaded)
class TouchListener final : public JPH::ContactListener {
public:
    struct Touch {
        uint32_t mover = 0;
        uint64_t step = 0;
    };
    std::vector<std::vector<Touch>>* touches = nullptr; // per object
    uint64_t                         step = 0;
    struct Hit {
        size_t   prop;
        uint32_t mover;
        Vec3     moverCenter, moverVelocity; // m, m/s
    };
    std::vector<Hit>   hits;    // new contacts of this step (launched afterwards)
    std::vector<Touch> ignore;  // per object: the mover it flies over (Touch::step = until which step)

    JPH::ValidateResult OnContactValidate(const JPH::Body& a, const JPH::Body& b, JPH::RVec3Arg,
                                          const JPH::CollideShapeResult&) override {
        const JPH::Body* mover = (a.GetUserData() & kTagMover) ? &a : &b;
        const JPH::Body* prop = mover == &a ? &b : &a;
        if (!(mover->GetUserData() & kTagMover) || prop->GetObjectLayer() != Layers::kProp) return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
        const size_t index = (size_t)prop->GetUserData();
        if (index < ignore.size() && ignore[index].mover == (uint32_t)(mover->GetUserData() & 0xFFFFFFFFu) &&
            step < ignore[index].step)
            return JPH::ValidateResult::RejectAllContactsForThisBodyPair;
        return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
    }
    void OnContactAdded(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold&, JPH::ContactSettings&) override {
        note(a, b);
        const JPH::Body* mover = (a.GetUserData() & kTagMover) ? &a : &b;
        const JPH::Body* prop = mover == &a ? &b : &a;
        if ((mover->GetUserData() & kTagMover) && prop->GetObjectLayer() == Layers::kProp)
            hits.push_back({(size_t)prop->GetUserData(), (uint32_t)(mover->GetUserData() & 0xFFFFFFFFu),
                            fromJolt(JPH::Vec3(mover->GetPosition())), fromJolt(mover->GetLinearVelocity())});
    }
    void OnContactPersisted(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold&, JPH::ContactSettings&) override {
        note(a, b);
    }

private:
    void note(const JPH::Body& a, const JPH::Body& b) {
        const JPH::Body* mover = &a;
        const JPH::Body* prop = &b;
        if (!(a.GetUserData() & kTagMover)) std::swap(mover, prop);
        if (!(mover->GetUserData() & kTagMover) || (prop->GetUserData() & kTagMover) || !touches) return;
        const size_t index = (size_t)prop->GetUserData();
        if (prop->GetObjectLayer() != Layers::kProp || index >= touches->size()) return;
        const uint32_t id = (uint32_t)(mover->GetUserData() & 0xFFFFFFFFu);
        auto& list = (*touches)[index];
        for (Touch& t : list)
            if (t.mover == id) {
                t.step = step;
                return;
            }
        list.push_back({id, step});
    }
};

} // namespace

struct PropPhysics::Impl {
    JPH::TempAllocatorImpl       temp{2 * 1024 * 1024};
    JPH::JobSystemSingleThreaded jobs{JPH::cMaxPhysicsJobs};
    BroadPhaseLayers             broadLayers;
    ObjectVsBroadPhase           objectVsBroad;
    ObjectPairs                  objectPairs;
    JPH::PhysicsSystem           system;
    TouchListener                listener;

    struct Prop {
        LooseKind   kind = LooseKind::Cone;
        Vec3        home;
        Quat        homeRotation;
        JPH::BodyID body;
        float       restAway = 0; // s at rest away from its place
    };
    std::vector<Prop>                                prop;
    std::vector<std::vector<TouchListener::Touch>>   touches;
    std::vector<JPH::BodyID>                         statics;
    std::unordered_map<uint32_t, JPH::BodyID>        movers;
    std::unordered_map<uint32_t, uint64_t>           moverSeen; // step a mover was last given
    uint64_t                                         steps = 0;
    float                                            stepSeconds = 1.0f / 60.0f;
    bool                                             plane = false; // a map in 2D (build)

    Impl() {
        system.Init(1024, 0, 2048, 1024, broadLayers, objectVsBroad, objectPairs);
        system.SetGravity(JPH::Vec3(0, -9.81f, 0));
        listener.touches = &touches;
        system.SetContactListener(&listener);
    }
    JPH::BodyInterface& bodies() { return system.GetBodyInterfaceNoLock(); }
    const JPH::BodyInterface& bodies() const { return system.GetBodyInterfaceNoLock(); }

    void remove(JPH::BodyID id) {
        if (id.IsInvalid()) return;
        bodies().RemoveBody(id);
        bodies().DestroyBody(id);
    }
    void clear() {
        for (Prop& p : prop) remove(p.body);
        for (JPH::BodyID id : statics) remove(id);
        for (auto& [id, body] : movers) remove(body);
        prop.clear();
        touches.clear();
        listener.ignore.clear();
        statics.clear();
        movers.clear();
        moverSeen.clear();
    }

    void addStatic(const JPH::Shape* shape, const Vec3& position, const Quat& rotation = {}) {
        JPH::BodyCreationSettings settings(shape, JPH::RVec3(position.x, position.y, position.z), toJolt(rotation),
                                           JPH::EMotionType::Static, Layers::kStatic);
        settings.mFriction = 0.7f;
        settings.mRestitution = 0.15f;
        statics.push_back(bodies().CreateAndAddBody(settings, JPH::EActivation::DontActivate));
    }
};

PropPhysics::PropPhysics() {
    initJolt();
    impl_ = std::make_unique<Impl>();
}

PropPhysics::~PropPhysics() {
    if (impl_) impl_->clear();
}

void PropPhysics::clear() { impl_->clear(); }

size_t PropPhysics::size() const { return impl_->prop.size(); }
LooseKind PropPhysics::kind(size_t i) const { return impl_->prop[i].kind; }

void PropPhysics::build(const Terrain& terrain, std::span<const LooseSpot> spots, std::span<const RoadSegment> roads,
                        std::span<const ShapeCollider> shapes, std::span<const BoxCollider> blocks, bool plane) {
    Impl& m = *impl_;
    m.clear();
    m.plane = plane;
    if (spots.empty()) return;
    spots = spots.first(std::min(spots.size(), (size_t)kMaxProps));

    // Height field over the objects and kMargin around them (square, at most kMaxSamples points per edge)
    float minX = 1e9f, maxX = -1e9f, minZ = 1e9f, maxZ = -1e9f;
    for (const LooseSpot& s : spots) {
        minX = std::min(minX, s.position.x), maxX = std::max(maxX, s.position.x);
        minZ = std::min(minZ, s.position.z), maxZ = std::max(maxZ, s.position.z);
    }
    const float edge = std::max(maxX - minX, maxZ - minZ) + 2.0f * kMargin;
    const int   samples = std::clamp(((int)std::ceil(edge) + 1 + 3) / 4 * 4, 8, kMaxSamples);
    const float step = edge / (float)(samples - 1);
    const float x0 = (minX + maxX) * 0.5f - edge * 0.5f, z0 = (minZ + maxZ) * 0.5f - edge * 0.5f;
    std::vector<float> heights((size_t)samples * samples);
    for (int row = 0; row < samples; ++row)
        for (int col = 0; col < samples; ++col)
            heights[(size_t)row * samples + col] = terrain.heightAt(x0 + (float)col * step, z0 + (float)row * step);
    JPH::Ref<JPH::HeightFieldShapeSettings> ground =
        new JPH::HeightFieldShapeSettings(heights.data(), JPH::Vec3(x0, 0, z0), JPH::Vec3(step, 1, step), (JPH::uint32)samples);
    if (const auto shape = ground->Create(); !shape.HasError()) m.addStatic(shape.Get(), {});
    auto near = [&](float x, float z, float pad) {
        return x > x0 - pad && x < x0 + edge + pad && z > z0 - pad && z < z0 + edge + pad;
    };

    // Raised roads: the deck of a bridge (from kRoadUnderpassDepth up: below it a lower road may run), a dam below
    // the lower parts
    for (const RoadSegment& r : roads) {
        if (std::max(r.raisedA, r.raisedB) < 0.05f || !near((r.ax + r.bx) * 0.5f, (r.az + r.bz) * 0.5f, 10.0f)) continue;
        const float dx = r.bx - r.ax, dz = r.bz - r.az, length = std::hypot(dx, dz);
        if (length < 0.01f) continue;
        const float top = std::max(r.ay, r.by), raised = std::min(r.raisedA, r.raisedB);
        const float bottom = raised >= kRoadUnderpassDepth ? top - 0.8f : top - std::max(r.raisedA, r.raisedB) - 0.2f;
        const Vec3  half{r.halfWidth, (top - bottom) * 0.5f, length * 0.5f + 0.1f};
        const Quat  turn = quatFromAxisAngle({0, 1, 0}, std::atan2(-dx, -dz)); // local -z along the piece
        m.addStatic(new JPH::BoxShape(toJolt(half), 0.05f), {(r.ax + r.bx) * 0.5f, (top + bottom) * 0.5f, (r.az + r.bz) * 0.5f},
                    turn);
    }
    // Shapes and blocks of the map (a slanted top face as the box up to its highest corner)
    for (const ShapeCollider& s : shapes) {
        if (!near(s.x, s.z, 10.0f)) continue;
        if (s.radius > 0) {
            m.addStatic(new JPH::SphereShape(s.radius), {s.x, s.bottom + s.radius, s.z});
            continue;
        }
        const float top = std::max({s.top[0], s.top[1], s.top[2], s.top[3]});
        const Vec3  half{std::max(s.halfWidth, 0.02f), std::max((top - s.bottom) * 0.5f, 0.02f), std::max(s.halfLength, 0.02f)};
        m.addStatic(new JPH::BoxShape(toJolt(half), std::min({half.x, half.y, half.z, 0.05f})),
                    {s.x, (top + s.bottom) * 0.5f, s.z}, quatFromAxisAngle({0, 1, 0}, -s.yaw));
    }
    for (const BoxCollider& b : blocks) {
        if (!near((b.minX + b.maxX) * 0.5f, (b.minZ + b.maxZ) * 0.5f, 10.0f)) continue;
        const Vec3 half{(b.maxX - b.minX) * 0.5f, (b.top - b.bottom) * 0.5f, (b.maxZ - b.minZ) * 0.5f};
        if (half.x < 0.01f || half.y < 0.01f || half.z < 0.01f) continue;
        m.addStatic(new JPH::BoxShape(toJolt(half), std::min({half.x, half.y, half.z, 0.05f})),
                    {(b.minX + b.maxX) * 0.5f, (b.bottom + b.top) * 0.5f, (b.minZ + b.maxZ) * 0.5f});
    }

    // The objects themselves, at rest at their places
    JPH::RefConst<JPH::Shape> kinds[(int)LooseKind::Count] = {propShape(LooseKind::Cone), propShape(LooseKind::Crate)};
    for (const LooseSpot& s : spots) {
        Impl::Prop p;
        p.kind = s.kind;
        p.home = s.position;
        p.homeRotation = quatFromAxisAngle({0, 1, 0}, -s.yaw);
        JPH::BodyCreationSettings settings(kinds[(int)s.kind], JPH::RVec3(s.position.x, s.position.y, s.position.z),
                                           toJolt(p.homeRotation), JPH::EMotionType::Dynamic, Layers::kProp);
        settings.mFriction = 0.6f;
        settings.mRestitution = 0.3f;
        settings.mLinearDamping = 0.1f;
        settings.mAngularDamping = 0.3f;
        if (plane) settings.mAllowedDOFs = JPH::EAllowedDOFs::Plane2D; // (x, y and the turn about z)
        settings.mUserData = m.prop.size();
        p.body = m.bodies().CreateAndAddBody(settings, JPH::EActivation::DontActivate);
        m.prop.push_back(p);
    }
    m.touches.assign(m.prop.size(), {});
    m.listener.ignore.assign(m.prop.size(), {});
    m.system.OptimizeBroadPhase();
}

void PropPhysics::step(std::span<const PropMover> movers, float dt, bool returnHome) {
    Impl& m = *impl_;
    if (m.prop.empty() || dt <= 0) return;
    m.stepSeconds = dt;
    ++m.steps;
    m.listener.step = m.steps;
    JPH::BodyInterface& bodies = m.bodies();
    // Movers: an upright cylinder or the box of a vehicle each, moved kinematically to where the movement put it (it
    // gets the velocity of that move, so it shoves with its speed); far jumps (teleport, revival) are a jump without
    // shoving
    for (const PropMover& mover : movers) {
        const bool  box = mover.halfLength > mover.radius + 0.01f;
        const float half = box ? mover.height * 0.5f : std::max(mover.height * 0.5f, mover.radius + 0.01f);
        // (a map in 2D: the body begins a little above the feet - a figure that stands on a crate does not touch it,
        // it only shoves what it runs into)
        const float lift = m.plane && !box ? kStandGap : 0.0f;
        const JPH::RVec3 center(mover.feet.x, mover.feet.y + lift + half, mover.feet.z);
        // The front of the box is local -z; yaw turns it to (sin yaw, 0, -cos yaw): around y by -yaw
        const JPH::Quat turn = box ? JPH::Quat::sRotation(JPH::Vec3::sAxisY(), -mover.yaw) : JPH::Quat::sIdentity();
        auto found = m.movers.find(mover.id);
        if (found == m.movers.end()) {
            JPH::ShapeRefC shape;
            if (box) shape = new JPH::BoxShape(JPH::Vec3(mover.radius, half, mover.halfLength), 0.05f);
            else shape = new JPH::CylinderShape(half, mover.radius, 0.05f);
            JPH::BodyCreationSettings settings(shape, center, turn, JPH::EMotionType::Kinematic, Layers::kMover);
            settings.mUserData = kTagMover | mover.id;
            settings.mFriction = 0.5f;
            settings.mRestitution = 0.2f;
            found = m.movers.emplace(mover.id, bodies.CreateAndAddBody(settings, JPH::EActivation::Activate)).first;
        } else if ((JPH::Vec3(bodies.GetPosition(found->second) - center)).Length() > 5.0f) {
            bodies.SetPositionAndRotation(found->second, center, turn, JPH::EActivation::Activate);
        } else {
            bodies.MoveKinematic(found->second, center, turn, dt);
        }
        m.moverSeen[mover.id] = m.steps;
    }
    for (auto it = m.moverSeen.begin(); it != m.moverSeen.end();) { // gone: its body goes too
        if (it->second == m.steps) {
            ++it;
            continue;
        }
        m.remove(m.movers[it->first]);
        m.movers.erase(it->first);
        it = m.moverSeen.erase(it);
    }

    m.listener.hits.clear();
    m.system.Update(dt, 1, &m.temp, &m.jobs);
    // A fast mover knocks what it hits up and to the side, at most as fast as itself, and the object flies over it for
    // a moment (a bumper catches things low, they go over the bonnet): otherwise an object right in front would fly
    // ahead faster than the mover, land in its way and be pushed along the whole road
    for (const TouchListener::Hit& hit : m.listener.hits) {
        if (hit.prop >= m.prop.size()) continue;
        const float speed = std::hypot(hit.moverVelocity.x, hit.moverVelocity.z);
        if (speed < 2.0f) continue;
        const JPH::BodyID id = m.prop[hit.prop].body;
        const Vec3 dir{hit.moverVelocity.x / speed, 0, hit.moverVelocity.z / speed}, side{-dir.z, 0, dir.x};
        const Vec3 offset = fromJolt(JPH::Vec3(bodies.GetPosition(id))) - hit.moverCenter;
        const float sideSign = offset.x * side.x + offset.z * side.z >= 0 ? 1.0f : -1.0f; // the side it was hit on
        const Vec3 velocity = dir * (kForward * speed) + side * (sideSign * kSideways * speed) + Vec3{0, kLaunch * speed, 0};
        const Vec3 tumble = Vec3{dir.z, 0, -dir.x} * (kTumble * speed);
        bodies.SetLinearAndAngularVelocity(id, toJolt(velocity), bodies.GetAngularVelocity(id) + toJolt(tumble));
        m.listener.ignore[hit.prop] = {hit.mover, m.steps + (uint64_t)std::lround(kFlyOver / dt)};
    }
    // Back to the place: after a while at rest somewhere else, or when it fell off the world
    for (Impl::Prop& p : m.prop) {
        const Vec3 at = fromJolt(JPH::Vec3(bodies.GetPosition(p.body)));
        const bool fell = at.y < p.home.y - 50.0f;
        const bool away = length(at - p.home) > 0.3f ||
                          rotate(fromJolt(bodies.GetRotation(p.body)), {0, 1, 0}).y < 0.95f;
        p.restAway = returnHome && away && !bodies.IsActive(p.body) ? p.restAway + dt : 0.0f;
        if (returnHome && (fell || p.restAway >= kReturnSeconds)) {
            bodies.SetPositionRotationAndVelocity(p.body, toJolt(p.home), toJolt(p.homeRotation), JPH::Vec3::sZero(),
                                                  JPH::Vec3::sZero());
            bodies.DeactivateBody(p.body);
            p.restAway = 0;
        }
    }
}

PropPose PropPhysics::pose(size_t i) const {
    const JPH::BodyInterface& bodies = impl_->bodies();
    const JPH::BodyID id = impl_->prop[i].body;
    JPH::RVec3 position;
    JPH::Quat  rotation;
    bodies.GetPositionAndRotation(id, position, rotation);
    return {fromJolt(JPH::Vec3(position)), fromJolt(rotation), fromJolt(bodies.GetLinearVelocity(id)),
            fromJolt(bodies.GetAngularVelocity(id))};
}

void PropPhysics::setPose(size_t i, const PropPose& pose) {
    JPH::BodyInterface& bodies = impl_->bodies();
    const JPH::BodyID id = impl_->prop[i].body;
    const bool still = length(pose.velocity) < 0.01f && length(pose.spin) < 0.01f;
    bodies.SetPositionRotationAndVelocity(id, toJolt(pose.position), toJolt(normalize(pose.rotation)),
                                          toJolt(pose.velocity), toJolt(pose.spin));
    if (still) bodies.DeactivateBody(id);
    else bodies.ActivateBody(id);
}

bool PropPhysics::moving(size_t i) const { return impl_->bodies().IsActive(impl_->prop[i].body); }

void PropPhysics::standTops(std::vector<BoxCollider>& out) const {
    if (!impl_->plane) return;
    constexpr float kHalf = 0.4f; // m: half the edge of a crate (propShape)
    for (size_t i = 0; i < impl_->prop.size(); ++i) {
        // (only one at rest: one that slides or tumbles is where the client's own physics has it, a moment before the
        // server's - landing on it would differ between the two)
        if (impl_->prop[i].kind != LooseKind::Crate || moving(i)) continue;
        const PropPose p = pose(i);
        // (in the plane it only turns about z; its middle is kHalf above the foot point, turned with it)
        const float angle = 2.0f * std::atan2(p.rotation.z, p.rotation.w);
        const float quarter = std::remainder(angle, kPi * 0.5f); // turn from the nearest side lying down
        if (std::abs(quarter) > kStandTilt) continue;
        const Vec3 middle = p.position + rotate(p.rotation, {0, kHalf, 0});
        const float reach = kHalf * std::cos(quarter);
        const float top = middle.y + reach;
        out.push_back({.minX = middle.x - reach, .minZ = middle.z - kHalf, .maxX = middle.x + reach,
                       .maxZ = middle.z + kHalf, .bottom = top - 0.1f, .top = top});
    }
}

float PropPhysics::touchedAgo(size_t i, uint32_t mover) const {
    for (const TouchListener::Touch& t : impl_->touches[i])
        if (t.mover == mover) return (float)(impl_->steps - t.step) * impl_->stepSeconds;
    return 1e9f;
}
