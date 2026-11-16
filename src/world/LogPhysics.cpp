#include "world/LogPhysics.h"

#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/TaperedCapsuleShape.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <unordered_map>

#include "core/Log.h"
#include "world/Forest.h"
#include "world/World.h"

namespace {

// --- Jolt einmal je Prozess anmelden (Spiel und gehosteter Server teilen nur diese unveränderliche Typentabelle) ---
void initJolt() {
    static std::once_flag once;
    std::call_once(once, [] {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
    });
}

// Ebenen: feste Umgebung (Gelände, Bäume, Bauteile) und bewegte Stämme. Feste stoßen nie aneinander
namespace Layers {
constexpr JPH::ObjectLayer kStatic = 0;
constexpr JPH::ObjectLayer kMoving = 1;
constexpr JPH::ObjectLayer kCount = 2;
} // namespace Layers

class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface {
public:
    JPH::uint GetNumBroadPhaseLayers() const override { return 2; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override {
        return JPH::BroadPhaseLayer((JPH::BroadPhaseLayer::Type)layer);
    }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override {
        return (JPH::BroadPhaseLayer::Type)layer == 0 ? "fest" : "bewegt";
    }
#endif
};

class ObjectVsBroadPhase final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer broad) const override {
        return layer == Layers::kMoving || (JPH::BroadPhaseLayer::Type)broad == Layers::kMoving;
    }
};

class ObjectPairs final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override {
        return a == Layers::kMoving || b == Layers::kMoving;
    }
};

JPH::Vec3 toJolt(const Vec3& v) { return {v.x, v.y, v.z}; }
Vec3      fromJolt(JPH::Vec3Arg v) { return {v.GetX(), v.GetY(), v.GetZ()}; }
JPH::Quat toJolt(const Quat& q) { return {q.x, q.y, q.z, q.w}; }
Quat      fromJolt(JPH::QuatArg q) { return {q.GetX(), q.GetY(), q.GetZ(), q.GetW()}; }

constexpr int   kAreaSamples = 64;     // Punkte je Kante des Höhenfelds (Vielfaches der Blockgröße 2)
constexpr float kWoodDensity = 650.0f; // kg/m³, frisches Nadel- und Laubholz
constexpr float kTrunkCollider = 8.0f; // m: so hoch hat ein stehender Baum Kollision (darüber trifft kein Stamm)

} // namespace

struct LogPhysics::Impl {
    JPH::TempAllocatorImpl         temp{4 * 1024 * 1024};
    JPH::JobSystemSingleThreaded   jobs{JPH::cMaxPhysicsJobs};
    BroadPhaseLayers               broadLayers;
    ObjectVsBroadPhase             objectVsBroad;
    ObjectPairs                    objectPairs;
    JPH::PhysicsSystem             system;

    // Umgebung eines Stamms: Höhenfeld und feste Hindernisse darin
    struct Area {
        float                      centerX = 0, centerZ = 0;
        JPH::BodyID                ground;
        std::vector<int>           trees;       // Bäume im Feld
        std::vector<uint8_t>       treeFelled;  // ihr Zustand, als die Körper angelegt wurden
        std::vector<JPH::BodyID>   treeBodies;
        std::vector<JPH::BodyID>   extras;      // Bauteile und Felsen
        uint64_t                   extrasHash = 0;
    };
    struct Log {
        JPH::BodyID body;
        Area        area;
    };
    std::unordered_map<uint16_t, Log> logs;
    std::vector<uint16_t>             scratch;

    Impl() {
        system.Init(1024, 0, 2048, 1024, broadLayers, objectVsBroad, objectPairs);
        system.SetGravity(JPH::Vec3(0, -9.81f, 0));
    }

    JPH::BodyInterface& bodies() { return system.GetBodyInterfaceNoLock(); }

    JPH::BodyID addStatic(const JPH::Shape* shape, const Vec3& position, const Quat& rotation = {}) {
        JPH::BodyCreationSettings settings(shape, JPH::RVec3(position.x, position.y, position.z), toJolt(rotation),
                                           JPH::EMotionType::Static, Layers::kStatic);
        settings.mFriction = 0.8f;
        settings.mRestitution = 0.1f;
        return bodies().CreateAndAddBody(settings, JPH::EActivation::DontActivate);
    }
    void remove(JPH::BodyID& id) {
        if (id.IsInvalid()) return;
        bodies().RemoveBody(id);
        bodies().DestroyBody(id);
        id = JPH::BodyID();
    }

    // Fester Körper für Baum i: stehend der Stamm (bis kTrunkCollider), gefällt der Stumpf. Der eigene Stumpf eines
    // Stamms liegt etwas tiefer: dessen unteres Ende liegt beim Aufschlag noch auf der Schnittfläche und soll sanft
    // abrutschen, statt herausgestoßen zu werden
    JPH::BodyID treeBody(const World& world, int i, bool felled, int ownTree) {
        const Tree& t = world.trees()[(size_t)i];
        const float r = std::max(t.trunkRadius, 0.05f);
        if (!felled) {
            const float half = std::max(std::min(treeHeight(t) * 0.5f, kTrunkCollider) * 0.5f, 0.2f);
            return addStatic(new JPH::CapsuleShape(half, r), {t.trunkX, t.y + half, t.trunkZ});
        }
        float top = kStumpHeight * t.scale;
        if (i == ownTree) top -= logShape(t).bottomRadius;
        if (top < 0.06f) return JPH::BodyID();
        return addStatic(new JPH::CylinderShape(top * 0.5f, r, std::min(0.05f, top * 0.2f)),
                         {t.trunkX, t.y + top * 0.5f, t.trunkZ});
    }

    bool inArea(const Area& a, float x, float z, float pad = 0.0f) const {
        const float half = kAreaSize * 0.5f + pad;
        return std::abs(x - a.centerX) <= half && std::abs(z - a.centerZ) <= half;
    }

    static uint64_t hashExtras(const Area& a, std::span<const BoxCollider> boxes, std::span<const LogCollider> rocks) {
        uint64_t h = 1469598103934665603ull;
        auto mix = [&](float v) {
            uint32_t bits;
            std::memcpy(&bits, &v, 4);
            h = (h ^ bits) * 1099511628211ull;
        };
        const float half = kAreaSize * 0.5f + 2.0f;
        for (const BoxCollider& b : boxes) {
            if (b.maxX < a.centerX - half || b.minX > a.centerX + half || b.maxZ < a.centerZ - half ||
                b.minZ > a.centerZ + half)
                continue;
            for (float v : {b.minX, b.minZ, b.maxX, b.maxZ, b.bottom, b.top}) mix(v);
        }
        for (const LogCollider& r : rocks) {
            if (std::abs(r.a.x - a.centerX) > half || std::abs(r.a.z - a.centerZ) > half) continue;
            for (float v : {r.a.x, r.a.y, r.a.z, r.b.x, r.b.y, r.b.z, r.radius}) mix(v);
        }
        return h;
    }

    void buildExtras(Area& a, std::span<const BoxCollider> boxes, std::span<const LogCollider> rocks) {
        for (JPH::BodyID& id : a.extras) remove(id);
        a.extras.clear();
        a.extrasHash = hashExtras(a, boxes, rocks);
        const float half = kAreaSize * 0.5f + 2.0f;
        for (const BoxCollider& b : boxes) {
            if (b.maxX < a.centerX - half || b.minX > a.centerX + half || b.maxZ < a.centerZ - half ||
                b.minZ > a.centerZ + half)
                continue;
            const Vec3 size{(b.maxX - b.minX) * 0.5f, (b.top - b.bottom) * 0.5f, (b.maxZ - b.minZ) * 0.5f};
            if (size.x < 0.01f || size.y < 0.01f || size.z < 0.01f) continue;
            a.extras.push_back(addStatic(new JPH::BoxShape(toJolt(size), std::min({size.x, size.y, size.z, 0.05f})),
                                         {(b.minX + b.maxX) * 0.5f, (b.bottom + b.top) * 0.5f, (b.minZ + b.maxZ) * 0.5f}));
        }
        for (const LogCollider& r : rocks) {
            if (std::abs(r.a.x - a.centerX) > half || std::abs(r.a.z - a.centerZ) > half) continue;
            const Vec3 axis = r.b - r.a;
            const float len = length(axis);
            // Kapsel entlang der Hochachse, auf die Achse a -> b gedreht
            Quat turn{};
            if (len > 1e-3f) {
                const Vec3 dir = axis * (1.0f / len);
                const Vec3 k = cross(Vec3{0, 1, 0}, dir);
                const float s = length(k);
                if (s > 1e-4f) turn = quatFromAxisAngle(k * (1.0f / s), std::atan2(s, dir.y));
                else if (dir.y < 0) turn = quatFromAxisAngle({1, 0, 0}, kPi);
            }
            a.extras.push_back(addStatic(new JPH::CapsuleShape(std::max(len * 0.5f, 0.01f), std::max(r.radius, 0.05f)),
                                         (r.a + r.b) * 0.5f, turn));
        }
    }

    void destroyArea(Area& a) {
        remove(a.ground);
        for (JPH::BodyID& id : a.treeBodies) remove(id);
        for (JPH::BodyID& id : a.extras) remove(id);
        a = {};
    }

    void buildArea(Area& a, const World& world, const Forest& forest, float x, float z, int ownTree,
                   std::span<const BoxCollider> boxes, std::span<const LogCollider> rocks) {
        destroyArea(a);
        a.centerX = x;
        a.centerZ = z;
        // Höhenfeld aus dem Gelände (dieselbe Höhe, auf der die Figuren gehen)
        const float step = kAreaSize / (float)(kAreaSamples - 1);
        const float x0 = x - kAreaSize * 0.5f, z0 = z - kAreaSize * 0.5f;
        std::vector<float> samples((size_t)kAreaSamples * kAreaSamples);
        for (int row = 0; row < kAreaSamples; ++row)
            for (int col = 0; col < kAreaSamples; ++col)
                samples[(size_t)row * kAreaSamples + col] =
                    world.terrain().heightAt(x0 + (float)col * step, z0 + (float)row * step);
        JPH::Ref<JPH::HeightFieldShapeSettings> ground = new JPH::HeightFieldShapeSettings(
            samples.data(), JPH::Vec3(x0, 0, z0), JPH::Vec3(step, 1, step), kAreaSamples);
        const JPH::ShapeSettings::ShapeResult shape = ground->Create();
        if (shape.HasError()) logInfo("Physik: Höhenfeld fehlerhaft: {}", shape.GetError().c_str());
        else a.ground = addStatic(shape.Get(), {});

        const std::span<const Tree> trees = world.trees();
        const std::span<const uint8_t> felled = forest.felledFlags();
        for (size_t i = 0; i < trees.size(); ++i) {
            if (!inArea(a, trees[i].trunkX, trees[i].trunkZ, 1.0f)) continue;
            const bool isFelled = i < felled.size() && felled[i];
            a.trees.push_back((int)i);
            a.treeFelled.push_back(isFelled ? 1 : 0);
            a.treeBodies.push_back(treeBody(world, (int)i, isFelled, ownTree));
        }
        buildExtras(a, boxes, rocks);
    }

    // Stamm ab dem Aufschlag: Lage und Drehgeschwindigkeit der Fallkurve übernehmen
    void addLog(const World& world, Forest& forest, uint16_t tree, double now, std::span<const BoxCollider> boxes,
                std::span<const LogCollider> rocks) {
        const Tree& t = world.trees()[tree];
        float yaw = 0, landing = 0;
        double seconds = 0;
        if (!forest.fallOf(tree, now, yaw, landing, seconds)) return;
        const LogShape shape = logShape(t);
        // Verjüngte Kapsel entlang der Längsachse (+y), unteres Ende auf der Schnittfläche (Ursprung des Körpers)
        const float half = std::max((shape.length - shape.bottomRadius - shape.topRadius) * 0.5f,
                                    std::abs(shape.bottomRadius - shape.topRadius) * 0.6f + 0.05f);
        // Auf dem Heap: Jolt zählt Verweise auf Settings und gibt sie selbst frei (nie auf den Stack legen)
        JPH::Ref<JPH::TaperedCapsuleShapeSettings> capsule =
            new JPH::TaperedCapsuleShapeSettings(half, shape.topRadius, shape.bottomRadius);
        capsule->SetDensity(kWoodDensity);
        JPH::Ref<JPH::RotatedTranslatedShapeSettings> placed = new JPH::RotatedTranslatedShapeSettings(
            JPH::Vec3(0, shape.bottomRadius + half, 0), JPH::Quat::sIdentity(), capsule);
        const JPH::ShapeSettings::ShapeResult result = placed->Create();
        if (result.HasError()) {
            logInfo("Physik: Stamm {} fehlerhaft: {}", tree, result.GetError().c_str());
            return;
        }
        const float impact = forest.impactSeconds(tree);
        float speed = 0;
        bool landed = false;
        const float tilt = fallTilt(t, landing, std::max(impact - 1.0f / 240.0f, 0.0f), &landed, &speed);
        const Quat turn = tiltTurn(tilt, yaw);
        const Vec3 pivot = logPivot(t);
        JPH::BodyCreationSettings settings(result.Get(), JPH::RVec3(pivot.x, pivot.y, pivot.z), toJolt(turn),
                                           JPH::EMotionType::Dynamic, Layers::kMoving);
        settings.mFriction = 0.7f;
        settings.mRestitution = 0.15f;
        settings.mLinearDamping = 0.05f;
        settings.mAngularDamping = 0.25f; // Ersatz für Rollwiderstand (Rinde, Äste, Unebenheiten)
        settings.mMotionQuality = JPH::EMotionQuality::LinearCast; // schnell fallend nicht durchs Gelände
        // Drehung um die Schnittfläche wie die Kurve: ω quer zur Fallrichtung; der Schwerpunkt bewegt sich dabei mit
        const Vec3 dir{std::sin(yaw), 0, -std::cos(yaw)};
        const Vec3 omega = Vec3{dir.z, 0, -dir.x} * speed;
        Log log;
        buildArea(log.area, world, forest, pivot.x, pivot.z, tree, boxes, rocks);
        log.body = bodies().CreateAndAddBody(settings, JPH::EActivation::Activate);
        const Vec3 com = fromJolt(JPH::Vec3(bodies().GetCenterOfMassPosition(log.body)));
        bodies().SetLinearAndAngularVelocity(log.body, toJolt(cross(omega, com - pivot)), toJolt(omega));
        logs[tree] = std::move(log);
    }

    void removeLog(Log& log) {
        remove(log.body);
        destroyArea(log.area);
    }
};

LogPhysics::LogPhysics() {
    initJolt();
    impl_ = std::make_unique<Impl>();
}

LogPhysics::~LogPhysics() {
    if (!impl_) return;
    for (auto& [tree, log] : impl_->logs) impl_->removeLog(log);
}

bool LogPhysics::empty() const { return impl_->logs.empty(); }

void LogPhysics::movingLogs(std::vector<uint16_t>& out) const {
    out.clear();
    for (const auto& [tree, log] : impl_->logs)
        if (impl_->system.GetBodyInterfaceNoLock().IsActive(log.body)) out.push_back(tree);
    std::sort(out.begin(), out.end());
}

void LogPhysics::step(const World& world, Forest& forest, double now, float dt, std::span<const BoxCollider> boxes,
                      std::span<const LogCollider> rocks) {
    Impl& m = *impl_;
    // Welche Stämme liegen? Zerhackte, verschwundene und nachgewachsene entfernen, neue ab dem Aufschlag aufnehmen
    forest.lyingLogs(now, m.scratch);
    for (auto it = m.logs.begin(); it != m.logs.end();) {
        if (!std::binary_search(m.scratch.begin(), m.scratch.end(), it->first)) {
            m.removeLog(it->second);
            it = m.logs.erase(it);
        } else {
            ++it;
        }
    }
    for (uint16_t tree : m.scratch)
        if (!m.logs.contains(tree)) m.addLog(world, forest, tree, now, boxes, rocks);
    if (m.logs.empty()) return;

    // Umgebung aktuell halten: Stamm am Rand -> Feld neu um ihn; Baum daneben gefällt, Bauteil gebaut oder zerstört
    const std::span<const uint8_t> felled = forest.felledFlags();
    for (auto& [tree, log] : m.logs) {
        const Vec3 com = fromJolt(JPH::Vec3(m.bodies().GetCenterOfMassPosition(log.body)));
        bool changed = false;
        if (!m.inArea(log.area, com.x, com.z, -kAreaMargin)) {
            m.buildArea(log.area, world, forest, com.x, com.z, tree, boxes, rocks);
            changed = true;
        }
        for (size_t k = 0; k < log.area.trees.size(); ++k) {
            const int i = log.area.trees[k];
            const uint8_t state = (size_t)i < felled.size() ? felled[(size_t)i] : 0;
            if (state == log.area.treeFelled[k]) continue;
            m.remove(log.area.treeBodies[k]);
            log.area.treeBodies[k] = m.treeBody(world, i, state != 0, tree);
            log.area.treeFelled[k] = state;
            changed = true;
        }
        if (Impl::hashExtras(log.area, boxes, rocks) != log.area.extrasHash) {
            m.buildExtras(log.area, boxes, rocks);
            changed = true;
        }
        if (changed) m.bodies().ActivateBody(log.body); // liegt vielleicht nicht mehr auf
    }

    m.system.Update(dt, 1, &m.temp, &m.jobs);

    // Lagen eintragen; fällt einer doch durchs Gelände (sollte nicht), zurück darauf setzen
    for (auto& [tree, log] : m.logs) {
        JPH::RVec3 position;
        JPH::Quat rotation;
        m.bodies().GetPositionAndRotation(log.body, position, rotation);
        LogPose pose{{(float)position.GetX(), (float)position.GetY(), (float)position.GetZ()}, fromJolt(rotation)};
        const float ground = world.terrain().heightAt(pose.base.x, pose.base.z);
        if (pose.base.y < ground - 2.0f || !std::isfinite(pose.base.y)) {
            pose.base.y = ground + logShape(world.trees()[tree]).bottomRadius + 0.05f;
            m.bodies().SetPosition(log.body, JPH::RVec3(pose.base.x, pose.base.y, pose.base.z),
                                   JPH::EActivation::Activate);
            m.bodies().SetLinearAndAngularVelocity(log.body, JPH::Vec3::sZero(), JPH::Vec3::sZero());
        }
        forest.setLogPose(tree, pose);
    }
}
