#include "game/PlayerModel.h"

#include <cmath>

namespace {

// Farben (linear)
const Vec3 kSkin = linearColorFromHex(0xE0AC86);
const Vec3 kPants = linearColorFromHex(0x34405A);
const Vec3 kShoes = linearColorFromHex(0x2A2420);
const Vec3 kEyes = linearColorFromHex(0x1A1A22);
const Vec3 kHair = linearColorFromHex(0x4A3020);

// Körperteil, das um einen Gelenkpunkt kippt (Drehung um die seitliche x-Achse des Körpers)
struct Joint {
    Vec3  pivot;     // im Körpersystem
    float angle = 0; // Bogenmaß, positiv = Unterseite schwingt nach vorne
};

// Körpersystem -> Welt: x = rechts, y = oben, z = hinten (Blickrichtung ist -z)
struct BodyFrame {
    Vec3 origin, right, back;

    Vec3 point(const Vec3& p) const { return origin + right * p.x + Vec3{0, p.y, 0} + back * p.z; }
    Vec3 dir(const Vec3& d) const { return right * d.x + Vec3{0, d.y, 0} + back * d.z; }
};

Vec3 rotateAroundJoint(const Vec3& p, const Joint& j) {
    Vec3 q = p - j.pivot;
    float c = std::cos(j.angle), s = std::sin(j.angle);
    // positiver Winkel schwingt das untere Ende nach vorne (-z)
    return j.pivot + Vec3{q.x, q.y * c - q.z * s, q.y * s + q.z * c};
}

Vec3 rotateDir(const Vec3& d, float angle) {
    float c = std::cos(angle), s = std::sin(angle);
    return {d.x, d.y * c - d.z * s, d.y * s + d.z * c};
}

// Quader von lo bis hi im Gelenk-/Körpersystem, sechs flach schattierte Seiten
void addBox(MeshData& mesh, const BodyFrame& body, const Joint& joint, const Vec3& lo, const Vec3& hi,
            const Vec3& color) {
    struct Face {
        Vec3 normal;
        int  corners[4]; // Bits: x = 1, y = 2, z = 4
    };
    static const Face kFaces[6] = {
        {{1, 0, 0}, {1, 3, 7, 5}},  {{-1, 0, 0}, {0, 4, 6, 2}}, {{0, 1, 0}, {2, 6, 7, 3}},
        {{0, -1, 0}, {0, 1, 5, 4}}, {{0, 0, 1}, {4, 5, 7, 6}},  {{0, 0, -1}, {0, 2, 3, 1}},
    };
    for (const Face& f : kFaces) {
        uint32_t base = (uint32_t)mesh.vertices.size();
        Vec3 n = body.dir(rotateDir(f.normal, joint.angle));
        for (int c : f.corners) {
            Vec3 p{(c & 1) ? hi.x : lo.x, (c & 2) ? hi.y : lo.y, (c & 4) ? hi.z : lo.z};
            mesh.vertices.push_back({body.point(rotateAroundJoint(p, joint)), n, color});
        }
        mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
}

} // namespace

void appendPlayerModel(MeshData& mesh, const PlayerPose& pose) {
    const float sy = std::sin(pose.yaw), cy = std::cos(pose.yaw);
    const BodyFrame body{pose.feet, {cy, 0, sy}, {-sy, 0, cy}};

    // Schrittbewegung; in der Luft Beine leicht angewinkelt
    float swing = std::sin(pose.walkPhase) * 0.7f * pose.walkAmount;
    float bob = std::abs(std::cos(pose.walkPhase)) * 0.05f * pose.walkAmount;
    if (pose.inAir) swing = 0.35f;
    const Joint none{};

    // Beine (Hüfte auf 0,85 m)
    const float hip = 0.85f + bob;
    for (int side = -1; side <= 1; side += 2) {
        float x = 0.11f * (float)side;
        float a = pose.inAir ? swing * (side < 0 ? 1.0f : -0.4f) : swing * (float)side;
        Joint leg{{x, hip, 0}, a};
        addBox(mesh, body, leg, {x - 0.09f, bob + 0.12f, -0.1f}, {x + 0.09f, hip, 0.1f}, kPants);
        addBox(mesh, body, leg, {x - 0.1f, bob, -0.16f}, {x + 0.1f, bob + 0.12f, 0.11f}, kShoes);
    }

    // Körper
    addBox(mesh, body, none, {-0.25f, hip - 0.04f, -0.14f}, {0.25f, hip + 0.6f, 0.14f}, pose.shirtColor);

    // Arme (Schulter auf ~1,4 m), schwingen gegengleich zu den Beinen
    const float shoulder = hip + 0.56f;
    for (int side = -1; side <= 1; side += 2) {
        float x = 0.33f * (float)side;
        float a = pose.inAir ? 0.5f : -swing * (float)side * 0.8f;
        Joint arm{{x, shoulder, 0}, a};
        addBox(mesh, body, arm, {x - 0.08f, shoulder - 0.42f, -0.08f}, {x + 0.08f, shoulder + 0.04f, 0.08f},
               pose.shirtColor * 0.85f);
        addBox(mesh, body, arm, {x - 0.07f, shoulder - 0.6f, -0.07f}, {x + 0.07f, shoulder - 0.42f, 0.07f}, kSkin);
    }

    // Kopf nickt mit der Blickrichtung (pitch > 0 = nach oben)
    const float neck = hip + 0.62f;
    Joint head{{0, neck, 0}, pose.pitch * 0.8f};
    addBox(mesh, body, head, {-0.15f, neck, -0.15f}, {0.15f, neck + 0.32f, 0.15f}, kSkin);
    addBox(mesh, body, head, {-0.16f, neck + 0.26f, -0.16f}, {0.16f, neck + 0.35f, 0.16f}, kHair);
    for (int side = -1; side <= 1; side += 2) {
        float x = 0.07f * (float)side;
        addBox(mesh, body, head, {x - 0.035f, neck + 0.15f, -0.165f}, {x + 0.035f, neck + 0.21f, -0.149f}, kEyes);
    }
}
