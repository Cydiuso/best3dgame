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
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/ContactListener.h>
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
#include "math/Noise.h"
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

// Ebenen: feste Umgebung (Gelände, Bäume, Bauteile) und bewegte Teile (Stämme, Scheite). Feste stoßen nie aneinander
namespace Layers {
constexpr JPH::ObjectLayer kStatic = 0;
constexpr JPH::ObjectLayer kMoving = 1;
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

// Kennung im UserData der Körper: Art (oben) und Baum (unten) – so erkennt der Kontakt, wer wen trifft
constexpr uint64_t kTagTree = 1ull << 32; // stehender Baum
constexpr uint64_t kTagLog = 2ull << 32;  // liegender (rollender) Stamm
uint64_t tagKind(const JPH::Body& b) { return b.GetUserData() & ~0xFFFFFFFFull; }
uint16_t tagTree(const JPH::Body& b) { return (uint16_t)(b.GetUserData() & 0xFFFF); }

// Stöße rollender Stämme an stehende Bäume sammeln (während Update; der Job-Ablauf ist einfädig)
class HitListener final : public JPH::ContactListener {
public:
    struct Hit {
        uint16_t log, tree;
        float    energy; // J
        Vec3     velocity; // des Stamms an der Stoßstelle (m/s)
    };
    std::vector<Hit> hits;

    void OnContactAdded(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& manifold,
                        JPH::ContactSettings&) override {
        const JPH::Body* log = &a;
        const JPH::Body* tree = &b;
        JPH::Vec3 normal = manifold.mWorldSpaceNormal; // von Körper 1 zu Körper 2
        if (tagKind(a) != kTagLog) {
            std::swap(log, tree);
            normal = -normal;
        }
        if (tagKind(*log) != kTagLog || tagKind(*tree) != kTagTree || manifold.mRelativeContactPointsOn1.empty()) return;
        const JPH::Vec3 velocity = log->GetPointVelocity(manifold.GetWorldSpaceContactPointOn1(0));
        const float approach = velocity.Dot(normal); // Tempo auf den Baum zu
        if (approach < kMinHitSpeed) return;
        const float mass = 1.0f / std::max(log->GetMotionPropertiesUnchecked()->GetInverseMass(), 1e-6f);
        hits.push_back({tagTree(*log), tagTree(*tree), 0.5f * mass * approach * approach,
                        {velocity.GetX(), velocity.GetY(), velocity.GetZ()}});
    }
};

// Drehung, die die Hochachse auf dir legt (dir normiert)
Quat upTo(const Vec3& dir) {
    const Vec3 k = cross(Vec3{0, 1, 0}, dir);
    const float s = length(k);
    if (s > 1e-5f) return quatFromAxisAngle(k * (1.0f / s), std::atan2(s, dir.y));
    return dir.y < 0 ? quatFromAxisAngle({1, 0, 0}, kPi) : Quat{};
}

// Stamm als Kette von (verjüngten) Kapseln entlang der Punkte (Koordinaten des Körpers) – folgt krummen Stämmen.
// Auf dem Heap: Jolt zählt Verweise auf Settings und gibt sie selbst frei (nie auf den Stack legen)
JPH::ShapeSettings::ShapeResult trunkShape(const std::vector<TrunkPoint>& path, float density, float topLimit) {
    JPH::Ref<JPH::StaticCompoundShapeSettings> compound = new JPH::StaticCompoundShapeSettings();
    for (size_t k = 0; k + 1 < path.size(); ++k) {
        const TrunkPoint& a = path[k];
        const TrunkPoint& b = path[k + 1];
        if (a.pos.y > topLimit) break;
        const Vec3 d = b.pos - a.pos;
        const float len = length(d);
        if (len < 0.05f) continue;
        const float ra = std::max(a.radius, 0.03f), rb = std::max(b.radius, 0.03f);
        const float half = len * 0.5f;
        JPH::Ref<JPH::ConvexShapeSettings> part;
        // Verjüngt nur, wenn die Kugeln nicht ineinander stecken (sonst gerade Kapsel mit mittlerem Radius)
        if (std::abs(ra - rb) > 0.005f && std::abs(ra - rb) < len * 0.9f)
            part = new JPH::TaperedCapsuleShapeSettings(half, rb, ra); // oben = b, unten = a
        else
            part = new JPH::CapsuleShapeSettings(half, (ra + rb) * 0.5f);
        part->SetDensity(density);
        compound->AddShape(toJolt((a.pos + b.pos) * 0.5f), toJolt(upTo(d * (1.0f / len))), part);
    }
    return compound->Create();
}

} // namespace

struct LogPhysics::Impl {
    JPH::TempAllocatorImpl       temp{4 * 1024 * 1024};
    JPH::JobSystemSingleThreaded jobs{JPH::cMaxPhysicsJobs};
    BroadPhaseLayers             broadLayers;
    ObjectVsBroadPhase           objectVsBroad;
    ObjectPairs                  objectPairs;
    JPH::PhysicsSystem           system;
    HitListener                  listener;

    // Umgebung: Höhenfeld und feste Hindernisse darin
    struct Area {
        float                    centerX = 0, centerZ = 0;
        JPH::BodyID              ground;
        std::vector<int>         trees;      // Bäume im Feld
        std::vector<uint8_t>     treeFelled; // ihr Zustand, als die Körper angelegt wurden
        std::vector<JPH::BodyID> treeBodies;
        std::vector<JPH::BodyID> extras;     // Bauteile und Felsen
        uint64_t                 extrasHash = 0;
    };
    // Alles Bewegte eines gefällten Baums: der Stamm, solange er liegt, und seine Scheite (Krone, Zerhacken)
    struct Pile {
        Area        area;
        JPH::BodyID log;
        JPH::BodyID billets[kMaxBillets];
        std::vector<uint16_t> hit; // Bäume, die der Stamm schon gestoßen hat (jeden nur einmal)
    };
    std::unordered_map<uint16_t, Pile> piles;
    std::vector<uint16_t>              lying;
    std::vector<Forest::BilletPile>    billetPiles;
    std::vector<TrunkPoint>            path;

    Impl() {
        system.Init(2048, 0, 4096, 2048, broadLayers, objectVsBroad, objectPairs);
        system.SetGravity(JPH::Vec3(0, -9.81f, 0));
        system.SetContactListener(&listener);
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
    Vec3 centerOfMass(JPH::BodyID id) { return fromJolt(JPH::Vec3(bodies().GetCenterOfMassPosition(id))); }

    // Fester Körper für Baum i: stehend der krumme Stamm (bis kTrunkColliderHeight), gefällt der Stumpf. Der eigene Stumpf
    // eines Stamms liegt etwas tiefer: dessen unteres Ende liegt beim Aufschlag noch auf der Schnittfläche und soll
    // sanft abrutschen, statt herausgestoßen zu werden
    JPH::BodyID treeBody(const World& world, int i, bool felled, int ownTree) {
        const Tree& t = world.trees()[(size_t)i];
        const float r = std::max(t.trunkRadius, 0.05f);
        if (!felled) {
            world.trunkPath(t, path);
            const Vec3 foot{t.x, t.y, t.z};
            for (TrunkPoint& p : path) p.pos = p.pos - foot;
            const JPH::ShapeSettings::ShapeResult shape = trunkShape(path, 1000.0f, kTrunkColliderHeight);
            const float half = std::max(std::min(treeHeight(t) * 0.5f, kTrunkColliderHeight) * 0.5f, 0.2f);
            const JPH::BodyID id = !shape.HasError()
                                       ? addStatic(shape.Get(), foot)
                                       : addStatic(new JPH::CapsuleShape(half, r), {t.trunkX, t.y + half, t.trunkZ});
            if (!id.IsInvalid()) bodies().SetUserData(id, kTagTree | (uint64_t)i);
            return id;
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
            const Quat turn = len > 1e-3f ? upTo(axis * (1.0f / len)) : Quat{};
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
    JPH::BodyID addLog(const World& world, const Forest& forest, uint16_t tree, double now) {
        const Tree& t = world.trees()[tree];
        float yaw = 0, landing = 0;
        double seconds = 0;
        if (!forest.fallOf(tree, now, yaw, landing, seconds)) return JPH::BodyID();
        // Krumm wie im Modell: Kette von Kapseln ab der Schnittfläche (Ursprung des Körpers)
        logLocalPath(world, t, path);
        const JPH::ShapeSettings::ShapeResult result = trunkShape(path, kWoodDensity, 1e9f);
        if (result.HasError()) {
            logInfo("Physik: Stamm {} fehlerhaft: {}", tree, result.GetError().c_str());
            return JPH::BodyID();
        }
        const float impact = forest.impactSeconds(tree);
        float speed = 0;
        const float tilt = fallTilt(t, landing, std::max(impact - 1.0f / 240.0f, 0.0f), nullptr, &speed);
        const Vec3 pivot = logPivot(t);
        JPH::BodyCreationSettings settings(result.Get(), JPH::RVec3(pivot.x, pivot.y, pivot.z),
                                           toJolt(tiltTurn(tilt, yaw)), JPH::EMotionType::Dynamic, Layers::kMoving);
        settings.mFriction = 0.7f;
        settings.mRestitution = 0.15f;
        settings.mLinearDamping = 0.05f;
        settings.mAngularDamping = 0.25f; // Ersatz für Rollwiderstand (Rinde, Aststummel, Unebenheiten)
        settings.mMotionQuality = JPH::EMotionQuality::LinearCast; // schnell fallend nicht durchs Gelände
        settings.mUserData = kTagLog | tree;
        const JPH::BodyID id = bodies().CreateAndAddBody(settings, JPH::EActivation::Activate);
        // Drehung um die Schnittfläche wie die Kurve: ω quer zur Fallrichtung; der Schwerpunkt bewegt sich dabei mit
        const Vec3 dir{std::sin(yaw), 0, -std::cos(yaw)};
        const Vec3 omega = Vec3{dir.z, 0, -dir.x} * speed;
        bodies().SetLinearAndAngularVelocity(id, toJolt(cross(omega, centerOfMass(id) - pivot)), toJolt(omega));
        return id;
    }

    // Scheit: kleiner Quader, entsteht mit Lage und Schwung aus Forest::billetStart
    JPH::BodyID addBillet(const World& world, const Forest& forest, uint16_t tree, int index) {
        const Tree& t = world.trees()[tree];
        const BilletStart start = forest.billetStart(world, tree, index);
        JPH::Ref<JPH::BoxShapeSettings> box = new JPH::BoxShapeSettings(toJolt(billetHalf(t)), 0.02f);
        box->SetDensity(kWoodDensity);
        const JPH::ShapeSettings::ShapeResult shape = box->Create();
        if (shape.HasError()) return JPH::BodyID();
        JPH::BodyCreationSettings settings(shape.Get(), JPH::RVec3(start.pos.x, start.pos.y, start.pos.z),
                                           toJolt(start.turn), JPH::EMotionType::Dynamic, Layers::kMoving);
        settings.mFriction = 0.8f;
        settings.mRestitution = 0.25f;
        settings.mAngularDamping = 0.3f;
        settings.mMotionQuality = JPH::EMotionQuality::LinearCast; // klein und schnell: nicht durchs Gelände
        const JPH::BodyID id = bodies().CreateAndAddBody(settings, JPH::EActivation::Activate);
        // Etwas Drall, je Scheit verschieden (aus Baum und Nummer – überall gleich)
        const Vec3 spin{hashToUnit(tree, index, 921) - 0.5f, hashToUnit(tree, index, 922) - 0.5f,
                        hashToUnit(tree, index, 923) - 0.5f};
        bodies().SetLinearAndAngularVelocity(id, toJolt(start.velocity), toJolt(spin * 8.0f));
        return id;
    }

    void removePile(Pile& p) {
        remove(p.log);
        for (JPH::BodyID& id : p.billets) remove(id);
        destroyArea(p.area);
    }

    // Wo das Feld liegen soll: um den Stamm, sonst um das erste Scheit
    bool pileCenter(const Pile& p, Vec3& out) {
        if (!p.log.IsInvalid()) {
            out = centerOfMass(p.log);
            return true;
        }
        for (const JPH::BodyID& id : p.billets)
            if (!id.IsInvalid()) {
                out = centerOfMass(id);
                return true;
            }
        return false;
    }
};

LogPhysics::LogPhysics() {
    initJolt();
    impl_ = std::make_unique<Impl>();
}

LogPhysics::~LogPhysics() {
    if (!impl_) return;
    for (auto& [tree, pile] : impl_->piles) impl_->removePile(pile);
}

bool LogPhysics::empty() const { return impl_->piles.empty(); }

void LogPhysics::movingLogs(std::vector<uint16_t>& out) const {
    out.clear();
    for (const auto& [tree, pile] : impl_->piles)
        if (!pile.log.IsInvalid() && impl_->system.GetBodyInterfaceNoLock().IsActive(pile.log)) out.push_back(tree);
    std::sort(out.begin(), out.end());
}

void LogPhysics::movingBillets(std::vector<std::pair<uint16_t, int>>& out) const {
    out.clear();
    for (const auto& [tree, pile] : impl_->piles)
        for (int i = 0; i < kMaxBillets; ++i)
            if (!pile.billets[i].IsInvalid() && impl_->system.GetBodyInterfaceNoLock().IsActive(pile.billets[i]))
                out.push_back({tree, i});
    std::sort(out.begin(), out.end());
}

void LogPhysics::step(const World& world, Forest& forest, double now, float dt, std::span<const BoxCollider> boxes,
                      std::span<const LogCollider> rocks) {
    Impl& m = *impl_;
    // Fallende Bäume treffen stehende (Zeitpunkte aus der Fallkurve, Forest::planFallHits)
    forest.applyFallHits(world, now);
    // Was gibt es? Liegende Stämme und Scheite; alles andere entfernen
    forest.lyingLogs(now, m.lying);
    forest.piles(m.billetPiles);
    auto lyingHas = [&](uint16_t tree) { return std::binary_search(m.lying.begin(), m.lying.end(), tree); };
    auto billetsOf = [&](uint16_t tree) -> uint16_t {
        for (const Forest::BilletPile& p : m.billetPiles)
            if (p.tree == tree) return p.mask;
        return 0;
    };
    for (auto it = m.piles.begin(); it != m.piles.end();) {
        Impl::Pile& p = it->second;
        if (!lyingHas(it->first)) m.remove(p.log);
        const uint16_t mask = billetsOf(it->first);
        for (int i = 0; i < kMaxBillets; ++i)
            if (!(mask & (1u << i))) m.remove(p.billets[i]); // aufgehoben oder verschwunden
        Vec3 unused;
        if (!m.pileCenter(p, unused)) {
            m.removePile(p);
            it = m.piles.erase(it);
        } else {
            ++it;
        }
    }

    // Neu: Stamm ab dem Aufschlag (dabei zerfällt die Krone in Scheite), Scheite vom Zerhacken
    for (uint16_t tree : m.lying) {
        auto [it, added] = m.piles.try_emplace(tree);
        Impl::Pile& p = it->second;
        if (!p.log.IsInvalid()) continue;
        if (added) {
            const Vec3 pivot = logPivot(world.trees()[tree]);
            m.buildArea(p.area, world, forest, pivot.x, pivot.z, tree, boxes, rocks);
            forest.spawnCrownBillets(world, tree, now);
            forest.piles(m.billetPiles);
        }
        p.log = m.addLog(world, forest, tree, now);
    }
    for (const Forest::BilletPile& bp : m.billetPiles) {
        auto [it, added] = m.piles.try_emplace(bp.tree);
        Impl::Pile& p = it->second;
        for (int i = 0; i < kMaxBillets; ++i) {
            if (!(bp.mask & (1u << i)) || !p.billets[i].IsInvalid()) continue;
            if (p.area.ground.IsInvalid()) {
                const BilletStart s = forest.billetStart(world, bp.tree, i);
                m.buildArea(p.area, world, forest, s.pos.x, s.pos.z, bp.tree, boxes, rocks);
            }
            p.billets[i] = m.addBillet(world, forest, bp.tree, i);
        }
    }
    if (m.piles.empty()) return;

    // Umgebung aktuell halten: Stamm (oder Scheit) am Rand -> Feld neu um ihn; Baum daneben gefällt, Bauteil gebaut
    // oder zerstört
    const std::span<const uint8_t> felled = forest.felledFlags();
    for (auto& [tree, p] : m.piles) {
        Vec3 center;
        if (!m.pileCenter(p, center)) continue;
        bool changed = false;
        if (!m.inArea(p.area, center.x, center.z, -kAreaMargin)) {
            m.buildArea(p.area, world, forest, center.x, center.z, tree, boxes, rocks);
            changed = true;
        }
        for (size_t k = 0; k < p.area.trees.size(); ++k) {
            const int i = p.area.trees[k];
            const uint8_t state = (size_t)i < felled.size() ? felled[(size_t)i] : 0;
            if (state == p.area.treeFelled[k]) continue;
            m.remove(p.area.treeBodies[k]);
            p.area.treeBodies[k] = m.treeBody(world, i, state != 0, tree);
            p.area.treeFelled[k] = state;
            changed = true;
        }
        if (Impl::hashExtras(p.area, boxes, rocks) != p.area.extrasHash) {
            m.buildExtras(p.area, boxes, rocks);
            changed = true;
        }
        if (changed) { // liegt vielleicht nicht mehr auf
            if (!p.log.IsInvalid()) m.bodies().ActivateBody(p.log);
            for (const JPH::BodyID& id : p.billets)
                if (!id.IsInvalid()) m.bodies().ActivateBody(id);
        }
    }

    m.listener.hits.clear();
    m.system.Update(dt, 1, &m.temp, &m.jobs);

    // Rollende Stämme, die einen stehenden Baum mit Wucht treffen: Hiebpunkte nach der Energie, evtl. fällt er
    for (const HitListener::Hit& h : m.listener.hits) {
        auto it = m.piles.find(h.log);
        if (it == m.piles.end() || forest.fallHits(h.log, h.tree)) continue; // im Fall schon getroffen
        std::vector<uint16_t>& hit = it->second.hit;
        if (std::find(hit.begin(), hit.end(), h.tree) != hit.end()) continue;
        hit.push_back(h.tree);
        const int damage = (int)std::lround(h.energy / kJoulesPerChopPoint);
        const float yaw = std::atan2(h.velocity.x, -h.velocity.z);
        if (forest.hitTree(world, h.tree, damage, yaw, now))
            logInfo("Physik: rollender Stamm {} fällt Baum {} ({:.0f} J)", h.log, h.tree, h.energy);
    }

    // Lagen eintragen; fällt etwas doch durchs Gelände (sollte nicht), zurück darauf setzen
    auto readPose = [&](JPH::BodyID id, float lift) {
        JPH::RVec3 position;
        JPH::Quat rotation;
        m.bodies().GetPositionAndRotation(id, position, rotation);
        LogPose pose{{(float)position.GetX(), (float)position.GetY(), (float)position.GetZ()}, fromJolt(rotation)};
        const float ground = world.terrain().heightAt(pose.base.x, pose.base.z);
        if (pose.base.y < ground - 2.0f || !std::isfinite(pose.base.y)) {
            pose.base.y = ground + lift;
            m.bodies().SetPosition(id, JPH::RVec3(pose.base.x, pose.base.y, pose.base.z), JPH::EActivation::Activate);
            m.bodies().SetLinearAndAngularVelocity(id, JPH::Vec3::sZero(), JPH::Vec3::sZero());
        }
        return pose;
    };
    for (auto& [tree, p] : m.piles) {
        const Tree& t = world.trees()[tree];
        if (!p.log.IsInvalid()) forest.setLogPose(tree, readPose(p.log, logShape(t).bottomRadius + 0.05f));
        for (int i = 0; i < kMaxBillets; ++i)
            if (!p.billets[i].IsInvalid()) forest.setBilletPose(tree, i, readPose(p.billets[i], billetHalf(t).y + 0.05f));
    }
}
