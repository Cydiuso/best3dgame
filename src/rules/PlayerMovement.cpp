#include "rules/PlayerMovement.h"

#include <algorithm>
#include <cmath>

#include "rules/Defense.h"
#include "rules/SideScroller.h"
#include "world/World.h"

namespace {
constexpr float kRadius      = kPlayerRadius;
constexpr float kWalkSpeed   = 5.0f;   // m/s
constexpr float kSprintSpeed = 9.0f;   // m/s
constexpr float kWaterSlow   = 0.5f;   // Faktor beim Waten
constexpr float kAccel       = 12.0f;  // wie schnell die Zielgeschwindigkeit erreicht wird
constexpr float kGravity     = 20.0f;  // m/s² (etwas mehr als real, fühlt sich knackiger an)
constexpr float kJumpSpeed   = 7.0f;   // m/s -> Sprunghöhe v²/2g ≈ 1,2 m
constexpr float kGroundSnap  = 0.4f;   // bergab am Boden bleiben, solange der Abstand kleiner ist
constexpr float kBodyHeight  = 1.8f;   // m, für Überschneidung mit anderen Figuren und Stämmen
constexpr float kStepUp      = 0.4f;   // m: so hohe Stämme werden einfach überstiegen (dickere: springen)
constexpr float kSteepNormalY = 0.74f; // Normale flacher als das (Hang steiler als ~42°): nicht begehbar
constexpr float kSlideSpeed  = 4.0f;   // m/s, so schnell rutscht man auf sehr steilem Hang hinab
// Schwimmen: ab Brusttiefe (Anteil der Augenhöhe) treibt die Figur an der Oberfläche, Füße so tief darunter
constexpr float kSwimDepthOfEye = 0.75f;
constexpr float kSwimSpeed      = 2.2f;  // m/s; schnell schwimmen (Shift) kostet Ausdauer wie Sprinten
constexpr float kSwimFastSpeed  = 3.6f;  // m/s
constexpr float kFloatRate      = 6.0f;  // 1/s: so schnell gleicht sich die Höhe dem Wasserspiegel an
constexpr float kFlySpeed       = 6.0f;  // m/s, Schweben (Debug); mit Shift kFlyFastSpeed
constexpr float kFlyFastSpeed   = 24.0f; // m/s
constexpr float kFlyMinY = -500.0f, kFlyMaxY = 3000.0f; // m, so weit darf man schwebend hinab/hinauf

// Steile Hänge kommt man nicht hinauf: vom Schritt (mx, mz in m) fällt der Anteil bergauf weg – entlang des Hangs
// und bergab geht es weiter. Wer auf so einem Hang steht, rutscht langsam hinab (je steiler, desto schneller).
// Die Berge um das Tal sind so nur an flacheren Stellen zu ersteigen.
void limitSlope(const Terrain& terrain, const Vec3& feet, float& mx, float& mz, float dt) {
    const Vec3 n = terrain.normalAt(feet.x + mx, feet.z + mz, 0.5f);
    if (n.y >= kSteepNormalY) return;
    const float horizontal = std::sqrt(n.x * n.x + n.z * n.z);
    if (horizontal < 1e-5f) return;
    const float downX = n.x / horizontal, downZ = n.z / horizontal; // waagrechter Anteil der Normalen zeigt bergab
    const float uphill = -(mx * downX + mz * downZ);
    if (uphill > 0.0f) {
        mx += downX * uphill;
        mz += downZ * uphill;
    }
    const float slide = kSlideSpeed * dt * smoothstep(kSteepNormalY, kSteepNormalY - 0.15f, n.y);
    mx += downX * slide;
    mz += downZ * slide;
}

// Nächster Punkt der Stamm-Mittellinie zu (x, z), waagrecht gemessen; liefert den Punkt und den Abstand
Vec3 closestOnLog(const LogCollider& log, float x, float z, float& distance) {
    const float dx = log.b.x - log.a.x, dz = log.b.z - log.a.z;
    const float lenSq = dx * dx + dz * dz;
    const float t = lenSq > 1e-6f ? std::clamp(((x - log.a.x) * dx + (z - log.a.z) * dz) / lenSq, 0.0f, 1.0f) : 0.0f;
    const Vec3 p = log.a + (log.b - log.a) * t;
    distance = std::sqrt((x - p.x) * (x - p.x) + (z - p.z) * (z - p.z));
    return p;
}

// Punkt (x, z) in den Rahmen eines gedrehten Kastens (lokal x quer, z längs) und zurück; Drehung wie model.vert und
// rotY in models/ModelKit.h: Welt = Mitte + (c x - s z, s x + c z)
void toBox(const TurnedBox& box, float x, float z, float& lx, float& lz) {
    const float c = std::cos(box.yaw), s = std::sin(box.yaw), dx = x - box.x, dz = z - box.z;
    lx = c * dx + s * dz;
    lz = -s * dx + c * dz;
}
void fromBox(const TurnedBox& box, float lx, float lz, float& x, float& z) {
    const float c = std::cos(box.yaw), s = std::sin(box.yaw);
    x = box.x + c * lx - s * lz;
    z = box.z + s * lx + c * lz;
}
bool overBox(const TurnedBox& box, const Vec3& feet) {
    float lx, lz;
    toBox(box, feet.x, feet.z, lx, lz);
    return std::abs(lx) <= box.halfWidth && std::abs(lz) <= box.halfLength;
}

// Aus anderen Figuren und Stämmen herausschieben (nur waagrecht). Stämme, deren Oberkante höchstens kStepUp
// über den Füßen liegt, blockieren nicht: auf sie steigt man (siehe groundHeight).
void resolveObstacles(Vec3& feet, const MoveObstacles& obstacles) {
    for (size_t i = 0; i < obstacles.players.size() + obstacles.crowd.size(); ++i) {
        const bool crowd = i >= obstacles.players.size();
        const Vec3& other = crowd ? obstacles.crowd[i - obstacles.players.size()] : obstacles.players[i];
        if (std::abs(other.y - feet.y) > kBodyHeight) continue; // über- bzw. untereinander
        const float dx = feet.x - other.x, dz = feet.z - other.z;
        const float minDist = crowd ? obstacles.crowdDistance : 2.0f * kRadius;
        const float distSq = dx * dx + dz * dz;
        if (distSq >= minDist * minDist) continue;
        const float dist = std::sqrt(distSq);
        if (dist < 1e-4f) { // genau übereinander (z. B. gleichzeitig wiederbelebt): fest zur Seite
            feet.x += minDist;
            continue;
        }
        feet.x += dx / dist * (minDist - dist);
        feet.z += dz / dist * (minDist - dist);
    }
    // Bauteile: aus dem Kasten (um den Körperradius vergrößert) auf dem kürzesten Weg hinaus
    for (const BoxCollider& box : obstacles.boxes) {
        if ((box.door && obstacles.throughDoors) || feet.y + kBodyHeight <= box.bottom || feet.y >= box.top) continue;
        const float cx = std::clamp(feet.x, box.minX, box.maxX), cz = std::clamp(feet.z, box.minZ, box.maxZ);
        const float dx = feet.x - cx, dz = feet.z - cz, distSq = dx * dx + dz * dz;
        if (distSq >= kRadius * kRadius) continue;
        if (distSq > 1e-8f) { // außerhalb, aber zu nah: von der nächsten Stelle wegschieben
            const float dist = std::sqrt(distSq);
            feet.x = cx + dx / dist * kRadius;
            feet.z = cz + dz / dist * kRadius;
            continue;
        }
        // Mitten drin: zur nächsten Seite hinaus
        const float left = feet.x - box.minX, right = box.maxX - feet.x, front = feet.z - box.minZ, back = box.maxZ - feet.z;
        const float least = std::min({left, right, front, back});
        if (least == left) feet.x = box.minX - kRadius;
        else if (least == right) feet.x = box.maxX + kRadius;
        else if (least == front) feet.z = box.minZ - kRadius;
        else feet.z = box.maxZ + kRadius;
    }
    // Möbel: wie die Bauteile, nur im gedrehten Rahmen des Kastens. Wer oben drauf steht, wird nicht geschoben
    for (const TurnedBox& box : obstacles.furniture) {
        if (feet.y + kBodyHeight <= box.bottom || feet.y >= box.top - 0.01f) continue;
        float lx, lz;
        toBox(box, feet.x, feet.z, lx, lz);
        const float cx = std::clamp(lx, -box.halfWidth, box.halfWidth), cz = std::clamp(lz, -box.halfLength, box.halfLength);
        const float dx = lx - cx, dz = lz - cz, distSq = dx * dx + dz * dz;
        if (distSq >= kRadius * kRadius) continue;
        if (distSq > 1e-8f) {
            const float dist = std::sqrt(distSq);
            lx = cx + dx / dist * kRadius;
            lz = cz + dz / dist * kRadius;
        } else { // mitten drin: zur nächsten Seite hinaus
            const float side = box.halfWidth - std::abs(lx), end = box.halfLength - std::abs(lz);
            if (side <= end) lx = (lx < 0 ? -1.0f : 1.0f) * (box.halfWidth + kRadius);
            else lz = (lz < 0 ? -1.0f : 1.0f) * (box.halfLength + kRadius);
        }
        fromBox(box, lx, lz, feet.x, feet.z);
    }
    for (const LogCollider& log : obstacles.logs) {
        float dist = 0;
        const Vec3 p = closestOnLog(log, feet.x, feet.z, dist);
        const float minDist = log.radius + kRadius;
        if (dist >= minDist) continue;
        const float top = p.y + log.radius, bottom = p.y - log.radius;
        if ((log.walkable && feet.y >= top - kStepUp) || feet.y + kBodyHeight <= bottom) continue; // darauf/darunter
        Vec3 away{feet.x - p.x, 0, feet.z - p.z};
        if (dist < 1e-4f) away = Vec3{-(log.b.z - log.a.z), 0, log.b.x - log.a.x}; // quer zum Stamm
        away = normalize(away);
        feet.x = p.x + away.x * minDist;
        feet.z = p.z + away.z * minDist;
    }
}

// Höhe, auf der die Füße stehen können: Gelände oder ein Stamm darunter (wenn man nicht zu tief darunter ist)
float groundHeight(const World& world, const Vec3& feet, const MoveObstacles& obstacles) {
    float ground = std::max(world.terrain().heightAt(feet.x, feet.z), world.stumpGround(feet, obstacles.felled, kStepUp));
    for (const LogCollider& log : obstacles.logs) {
        if (!log.walkable) continue;
        float dist = 0;
        const Vec3 p = closestOnLog(log, feet.x, feet.z, dist);
        if (dist >= log.radius) continue;
        // Oberfläche des runden Stamms an dieser Stelle
        const float top = p.y + std::sqrt(std::max(0.0f, log.radius * log.radius - dist * dist));
        if (feet.y >= top - kStepUp) ground = std::max(ground, top);
    }
    // Auf Möbeln stehen (hinaufgesprungen); von der Seite schiebt resolveObstacles hinaus
    for (const TurnedBox& box : obstacles.furniture)
        if (feet.y >= box.top - kStepUp && overBox(box, feet)) ground = std::max(ground, box.top);
    return ground;
}

float axis(uint8_t buttons, uint8_t positive, uint8_t negative) {
    return ((buttons & positive) ? 1.0f : 0.0f) - ((buttons & negative) ? 1.0f : 0.0f);
}
} // namespace

// Aufstehen aus dem Bett: neben das Bett, auf die Seite, zu der man gerade schaut, etwa auf Hüfthöhe des Liegenden.
// Steht dort etwas im Weg, schiebt der nächste Schritt wie üblich hinaus
void standUpFromBed(PlayerState& s, float viewYaw, const World& world, const MoveObstacles& obstacles) {
    const Terrain& terrain = world.terrain();
    s.lying = false;
    s.velForward = s.velRight = s.velY = 0;
    for (const TurnedBox& box : obstacles.furniture) {
        if (!overBox(box, s.feet)) continue;
        // Blickrichtung im Rahmen des Betts: nach lokal +x oder -x aussteigen
        float lx, lz;
        toBox(box, box.x + std::sin(viewYaw), box.z - std::cos(viewYaw), lx, lz);
        const float side = lx < 0 ? -1.0f : 1.0f;
        fromBox(box, side * (box.halfWidth + kRadius + 0.05f), 0.25f * box.halfLength, s.feet.x, s.feet.z);
        s.feet.y = terrain.heightAt(s.feet.x, s.feet.z);
        s.onGround = true;
        return;
    }
    // Bett nicht (mehr) da: einfach aufstehen, wo man ist (fällt dann auf den Boden)
}

float PlayerState::horizontalSpeed() const { return std::sqrt(velForward * velForward + velRight * velRight); }

PlayerState spawnPlayerState(const World& world, float x, float z, float yaw, float pitch) {
    PlayerState s;
    x = std::clamp(x, -World::kPlayerLimit, World::kPlayerLimit);
    z = std::clamp(z, -World::kPlayerLimit, World::kPlayerLimit);
    s.feet = {x, world.terrain().heightAt(x, z), z};
    s.yaw = yaw;
    s.pitch = std::clamp(pitch, -kPlayerMaxPitch, kPlayerMaxPitch);
    return s;
}

static float swimFeetHeight(const World& world, Race race, float x, float z) { // Füße beim Schwimmen (m)
    const float level = world.terrain().waterLevelAt(x, z);
    return level == WaterSystem::kNoWater ? WaterSystem::kNoWater : level - kSwimDepthOfEye * raceDef(race).eyeHeight;
}

bool isSwimming(const PlayerState& s, const World& world, Race race) {
    const float floatAt = swimFeetHeight(world, race, s.feet.x, s.feet.z);
    return floatAt != WaterSystem::kNoWater && s.feet.y <= floatAt + 0.1f &&
           floatAt > world.terrain().heightAt(s.feet.x, s.feet.z) + 0.05f;
}

// Schweben (Debug, F4): fliegt dorthin, wohin man schaut (W/S), seitlich (A/D), Leertaste steigt, Q sinkt – durch
// Gelände und Bäume hindurch. Läuft wie normales Gehen über simulatePlayer, also mit Vorhersage und auf dem Server:
// alle sehen die Figur schweben. Danach fällt sie mit der Geschwindigkeit von eben weiter (velY) bis zum Boden
// (liegt sie im Gelände, steht sie im nächsten Schritt oben drauf).
static void flyStep(PlayerState& s, const PlayerCommand& cmd, Race race, float dt) {
    const float sy = std::sin(s.yaw), cy = std::cos(s.yaw), sp = std::sin(s.pitch), cp = std::cos(s.pitch);
    const float fwd = axis(cmd.buttons, kButtonForward, kButtonBack);
    const float right = axis(cmd.buttons, kButtonRight, kButtonLeft);
    const float up = axis(cmd.buttons, kButtonJump, kButtonDown);
    // Richtung in Weltkoordinaten (vorn wie forwardFromYawPitch, rechts waagerecht)
    Vec3 dir{fwd * sy * cp + right * cy, fwd * sp + up, -fwd * cy * cp + right * sy};
    const float len = length(dir);
    const float speed = ((cmd.buttons & kButtonSprint) ? kFlyFastSpeed : kFlySpeed) * raceDef(race).moveSpeed;
    if (len > 0) dir = dir * (speed / len);
    // Zielgeschwindigkeit in Figurkoordinaten (vorwärts/rechts waagerecht, wie beim Gehen – Animation passt)
    const float targetForward = dir.x * sy - dir.z * cy, targetRight = dir.x * cy + dir.z * sy;
    const float k = 1.0f - std::exp(-kAccel * dt);
    s.velForward += (targetForward - s.velForward) * k;
    s.velRight += (targetRight - s.velRight) * k;
    s.velY += (dir.y - s.velY) * k;
    s.feet.x += (sy * s.velForward + cy * s.velRight) * dt;
    s.feet.z += (-cy * s.velForward + sy * s.velRight) * dt;
    s.feet.y += s.velY * dt;
    s.feet.x = std::clamp(s.feet.x, -World::kPlayerLimit, World::kPlayerLimit);
    s.feet.z = std::clamp(s.feet.z, -World::kPlayerLimit, World::kPlayerLimit);
    s.feet.y = std::clamp(s.feet.y, kFlyMinY, kFlyMaxY);
    s.onGround = false;
    s.stamina = (uint16_t)std::min(kMaxStamina, (int)s.stamina + raceDef(race).staminaRegen);
}

// Spielart Seitenansicht (rules/SideScroller.h): Laufen und Springen in der Ebene z = laneZ. Tasten: links/rechts,
// Springen. Die Figur ist ein Rechteck (2 x kRadius breit, kBodyHeight hoch), die Welt besteht aus achsparallelen
// Kästen (Blöcke) über dem Gelände. Erst waagrecht bewegen und hinausschieben, dann senkrecht – so bleibt man an keiner
// Fuge zwischen zwei Blöcken hängen. Blickrichtung (yaw) ist +x oder -x, velForward das Tempo in Blickrichtung
static void sideStep(PlayerState& s, const PlayerCommand& cmd, const World& world, Race race,
                     const MoveObstacles& obstacles, float dt) {
    constexpr float kSkin = 0.01f;        // m Spielraum, damit "genau darauf" nicht als "darin" zählt
    constexpr float kLedgeLift = 0.35f;   // m: so knapp unter einer Kante wird man hinaufgehoben
    constexpr float kCornerNudge = 0.3f;  // m: so wenig Überstand am Kopf wird zur Seite korrigiert
    constexpr float kApexSpeed = 2.5f;    // m/s: darunter gilt am Scheitel halbe Schwerkraft (Taste gehalten)
    const SideRules& r = *obstacles.side;
    const SideCharacter& who = sideCharacter(figureOf(s.figure, race)); // jede Figur spielt sich anders
    const Terrain& terrain = world.terrain();
    s.stamina = (uint16_t)std::min(kMaxStamina, (int)s.stamina + raceDef(race).staminaRegen); // kostet hier nichts
    s.pitch = 0;
    s.velRight = 0;
    s.feet.z = r.laneZ;

    // --- Waagrecht: Zieltempo aus den Tasten, Beschleunigen und Bremsen mit festen Raten (nicht exponentiell: das
    // Tempo ist nach einer festen Zeit erreicht, wie man es aus 2D-Spielen kennt) ---
    const float dir = axis(cmd.buttons, kButtonRight, kButtonLeft);
    float facing = s.yaw >= 0 ? 1.0f : -1.0f;
    float velX = facing * s.velForward;
    if (dir != 0) facing = dir;
    const float target = dir * r.runSpeed * who.speed * obstacles.speedFactor;
    float rate = (dir == 0 || velX * dir < 0 ? r.groundBrake : r.groundAccel) * (s.onGround ? 1.0f : r.airControl) * who.control;
    velX += std::clamp(target - velX, -rate * dt, rate * dt);
    const float beforeX = s.feet.x;
    s.feet.x += velX * dt;
    auto inLane = [&](const BoxCollider& box) {
        return !(box.door && obstacles.throughDoors) && r.laneZ >= box.minZ && r.laneZ <= box.maxZ;
    };
    for (const BoxCollider& box : obstacles.boxes) {
        if (!inLane(box) || s.feet.y >= box.top - kSkin || s.feet.y + kBodyHeight <= box.bottom + kSkin) continue;
        if (s.feet.x + kRadius <= box.minX || s.feet.x - kRadius >= box.maxX) continue;
        if (box.top - s.feet.y <= kLedgeLift) { // Kante knapp verfehlt: hinauf statt abprallen ...
            bool free = true;                    // ... wenn dort oben Platz ist (kein Block darüber: Wand aus Blöcken)
            for (const BoxCollider& above : obstacles.boxes)
                free &= !(inLane(above) && above.top > box.top + kSkin && above.bottom < box.top + kBodyHeight &&
                          s.feet.x + kRadius > above.minX && s.feet.x - kRadius < above.maxX);
            if (free) {
                s.feet.y = box.top;
                s.velY = std::max(s.velY, 0.0f);
                continue;
            }
        }
        s.feet.x = beforeX < (box.minX + box.maxX) * 0.5f ? box.minX - kRadius : box.maxX + kRadius;
        velX = 0;
    }
    s.feet.x = std::clamp(s.feet.x, -World::kPlayerLimit, World::kPlayerLimit);
    if (world.settings().defense() && !obstacles.roamFree) {
        float z = r.laneZ;
        clampToArea(world.settings(), s.feet.x, z);
    }

    // --- Springen: neuer Tastendruck füllt den Puffer; gesprungen wird, solange Puffer und Kojotenzeit offen sind ---
    const bool held = (cmd.buttons & kButtonJump) != 0, pressed = held && !(s.sideFlags & kSideJumpHeld);
    s.sideFlags = (uint8_t)(held ? s.sideFlags | kSideJumpHeld : s.sideFlags & ~kSideJumpHeld);
    if (pressed) s.jumpBuffer = 0;
    else if (s.jumpBuffer < 255) ++s.jumpBuffer;
    if (s.onGround) {
        s.airTicks = 0;
        s.sideFlags &= (uint8_t)~kSideAirJumped;
    } else if (s.airTicks < 255) {
        ++s.airTicks;
    }
    const int coyote = (int)std::lround(r.coyoteSeconds * (float)kTickRate);
    const int buffer = (int)std::lround(r.bufferSeconds * (float)kTickRate);
    // Höhe mal who.height bei gleicher Schwerkraft: Absprung mit der Wurzel daraus schneller
    const float jumpSpeed = r.jumpSpeed() * std::sqrt(who.height);
    if (s.jumpBuffer <= buffer && s.airTicks <= coyote) {
        s.velY = jumpSpeed;
        s.onGround = false;
        s.sideFlags |= kSideRising;
        s.jumpBuffer = 255;
        s.airTicks = (uint8_t)std::min(255, coyote + 1); // kein zweiter Sprung aus derselben Kojotenzeit
    } else if (pressed && !s.onGround && (s.powers & kPowerDoubleJump) && !(s.sideFlags & kSideAirJumped)) {
        s.velY = jumpSpeed * 0.9f; // zweiter Sprung in der Luft
        s.sideFlags |= kSideRising | kSideAirJumped;
        s.jumpBuffer = 255;
    }
    // Variable Höhe: Taste im Aufstieg losgelassen -> der Aufstieg wird einmal gekappt
    if ((s.sideFlags & kSideRising) && !held && s.velY > 0) {
        s.velY *= r.jumpCut;
        s.sideFlags &= (uint8_t)~kSideRising;
    }
    if (s.velY <= 0) s.sideFlags &= (uint8_t)~kSideRising;
    // Schwerkraft: am Scheitel halb (Taste gehalten), im Fallen stärker; Fallgrenze
    float gravity = r.gravity();
    if (held && !s.onGround && std::abs(s.velY) < kApexSpeed) gravity *= 0.5f;
    else if (s.velY < 0) gravity *= std::max(1.0f, r.fallGravity * who.fall);
    s.velY = std::max(s.velY - gravity * dt, -r.maxFall);
    const float beforeY = s.feet.y;
    s.feet.y += s.velY * dt;

    // --- Senkrecht: landen auf Blöcken und Gelände, Kopf stößt an ---
    bool landed = false;
    float ground = terrain.heightAt(s.feet.x, r.laneZ);
    for (const BoxCollider& box : obstacles.boxes) {
        if (!inLane(box) || s.feet.x + kRadius <= box.minX + kSkin || s.feet.x - kRadius >= box.maxX - kSkin) continue;
        if (s.velY <= 0 && beforeY >= box.top - kSkin && s.feet.y <= box.top) {
            ground = std::max(ground, box.top);
        } else if (s.velY > 0 && beforeY + kBodyHeight <= box.bottom + kSkin && s.feet.y + kBodyHeight > box.bottom) {
            // Ecken-Korrektur: streift der Kopf nur eine Ecke, rückt die Figur zur Seite und steigt weiter
            const float overLeft = s.feet.x + kRadius - box.minX, overRight = box.maxX - (s.feet.x - kRadius);
            if (overLeft < kCornerNudge) {
                s.feet.x = box.minX - kRadius - kSkin;
            } else if (overRight < kCornerNudge) {
                s.feet.x = box.maxX + kRadius + kSkin;
            } else {
                s.feet.y = box.bottom - kBodyHeight;
                s.velY = 0;
                s.sideFlags &= (uint8_t)~kSideRising;
            }
        }
    }
    if (s.velY <= 0 && s.feet.y <= ground) {
        s.feet.y = ground;
        s.velY = 0;
        landed = true;
    }
    s.onGround = landed;
    s.yaw = facing > 0 ? kPi * 0.5f : -kPi * 0.5f;
    s.velForward = velX * facing;
}

void simulatePlayer(PlayerState& s, const PlayerCommand& cmd, const World& world, Race race,
                    const MoveObstacles& obstacles, float dt) {
    if (obstacles.side && !s.lying && !(cmd.buttons & kButtonFly)) {
        sideStep(s, cmd, world, race, obstacles, dt);
        return;
    }
    const Terrain& terrain = world.terrain();
    const RaceDef& traits = raceDef(race);

    // Im Bett: still liegen (Blick und Lage bleiben, Ausdauer kommt wieder), bis man läuft oder springt
    if (s.lying) {
        constexpr uint8_t kGetUp = kButtonForward | kButtonBack | kButtonLeft | kButtonRight | kButtonJump | kButtonFly;
        if (!(cmd.buttons & kGetUp)) {
            s.velForward = s.velRight = s.velY = 0;
            s.onGround = true;
            s.stamina = (uint16_t)std::min(kMaxStamina, (int)s.stamina + traits.staminaRegen);
            return;
        }
        standUpFromBed(s, std::isfinite(cmd.yaw) ? cmd.yaw : s.yaw, world, obstacles); // und gleich weiter wie üblich
    }

    // Im tiefen Wasser: schwimmen (langsam, kein Sprint, kein Sprung, kostet etwas Ausdauer)
    const bool swimming = isSwimming(s, world, race);

    // Blickrichtung kommt fertig vom Client (Maus wird dort pro Bild ausgewertet)
    s.yaw = std::isfinite(cmd.yaw) ? std::remainder(cmd.yaw, 2.0f * kPi) : s.yaw;
    s.pitch = std::isfinite(cmd.pitch) ? std::clamp(cmd.pitch, -kPlayerMaxPitch, kPlayerMaxPitch) : s.pitch;

    if (cmd.buttons & kButtonFly) {
        flyStep(s, cmd, race, dt);
        return;
    }

    // Zielgeschwindigkeit aus WASD, diagonal nicht schneller
    float fwd = axis(cmd.buttons, kButtonForward, kButtonBack);
    float right = axis(cmd.buttons, kButtonRight, kButtonLeft);

    // Sprinten kostet Ausdauer; wer schon sprintet, darf bis 0 weiterlaufen, neu loslegen erst mit etwas Vorrat
    const bool moving = fwd != 0 || right != 0;
    // Schwimmen: in Bewegung kommt keine Ausdauer zurück, schnelles Schwimmen (Shift) verbraucht sie wie Sprinten
    const bool wantsSprint = (cmd.buttons & kButtonSprint) && moving;
    const float normalSpeed = (swimming ? kSwimSpeed : kWalkSpeed) * traits.moveSpeed * obstacles.speedFactor;
    const bool alreadyFast = s.horizontalSpeed() > normalSpeed * 1.05f;
    const bool sprinting = wantsSprint && s.stamina > 0 && (alreadyFast || s.stamina >= kSprintStartStamina);
    if (sprinting) s.stamina = (uint16_t)std::max(0, (int)s.stamina - kSprintStaminaPerTick);
    else if (!(swimming && moving)) s.stamina = (uint16_t)std::min(kMaxStamina, (int)s.stamina + traits.staminaRegen);

    float speed = (sprinting ? kSprintSpeed : kWalkSpeed) * traits.moveSpeed * obstacles.speedFactor;
    if (swimming) speed = (sprinting ? kSwimFastSpeed : kSwimSpeed) * traits.moveSpeed * obstacles.speedFactor;
    else if (s.onGround && terrain.isUnderWater(s.feet.x, s.feet.z)) speed *= kWaterSlow;
    float len = std::sqrt(fwd * fwd + right * right);
    if (len > 0) {
        fwd = fwd / len * speed;
        right = right / len * speed;
    }

    // sanftes Beschleunigen/Abbremsen
    float k = 1.0f - std::exp(-kAccel * dt);
    s.velForward += (fwd - s.velForward) * k;
    s.velRight += (right - s.velRight) * k;

    // Waagerecht bewegen, dann aus Baumstämmen herausschieben
    float sy = std::sin(s.yaw), cy = std::cos(s.yaw);
    float mx = (sy * s.velForward + cy * s.velRight) * dt;
    float mz = (-cy * s.velForward + sy * s.velRight) * dt;
    if (s.onGround || swimming) limitSlope(terrain, s.feet, mx, mz, dt); // auch nicht aus dem Wasser eine Wand hinauf
    s.feet.x += mx;
    s.feet.z += mz;
    world.resolveCollision(s.feet, kRadius, obstacles.felled, kStepUp);
    resolveObstacles(s.feet, obstacles);
    s.feet.x = std::clamp(s.feet.x, -World::kPlayerLimit, World::kPlayerLimit);
    s.feet.z = std::clamp(s.feet.z, -World::kPlayerLimit, World::kPlayerLimit);
    // Verteidigung: Spieler bleiben im Spielergebiet (unsichtbare Grenze); Gegner kommen von draußen
    if (world.settings().defense() && !obstacles.roamFree) clampToArea(world.settings(), s.feet.x, s.feet.z);

    // Schwimmen: an der Oberfläche treiben (Spiegel an der neuen Stelle – Flüsse fallen ab); wird es flacher, steht
    // man wieder (der Grund hebt die Füße). onGround bleibt wahr: Animation und Ton wie beim Gehen, kein Fallen
    if (swimming) {
        const float floatAt = swimFeetHeight(world, race, s.feet.x, s.feet.z);
        if (floatAt != WaterSystem::kNoWater) s.feet.y += (floatAt - s.feet.y) * (1.0f - std::exp(-kFloatRate * dt));
        s.velY = 0;
        s.onGround = true;
        s.feet.y = std::max(s.feet.y, groundHeight(world, s.feet, obstacles));
        return;
    }

    // Springen und Schwerkraft
    if (s.onGround && (cmd.buttons & kButtonJump) && s.stamina >= kJumpStamina) {
        s.velY = kJumpSpeed * traits.jumpSpeed;
        s.onGround = false;
        s.stamina = (uint16_t)(s.stamina - kJumpStamina);
    }
    s.velY -= kGravity * dt;
    s.feet.y += s.velY * dt;

    float ground = groundHeight(world, s.feet, obstacles);
    if (s.feet.y <= ground) {                                    // gelandet oder bergauf
        s.feet.y = ground;
        s.velY = 0;
        s.onGround = true;
    } else if (s.onGround && s.feet.y - ground < kGroundSnap) { // bergab: am Boden kleben
        s.feet.y = ground;
        s.velY = 0;
    } else {
        s.onGround = false;
    }
}
