#include "rules/NpcAi.h"

#include <algorithm>
#include <cmath>

#include "rules/Combat.h"

namespace {
constexpr float kTurnSpeed = 7.0f;       // Bogenmaß/s: dreht sich zügig, aber nicht schlagartig
constexpr float kSprintDistance = 12.0f; // m: weiter weg wird gesprintet (solange die Ausdauer reicht)
constexpr float kStuckSeconds = 0.35f;   // so lange ohne Fortschritt gilt er als festgefahren
constexpr float kDetourSeconds = 0.9f;   // so lange weicht er dann aus
constexpr float kDetourAngle = 1.3f;     // Bogenmaß neben der direkten Richtung
constexpr float kHomeRadius = 4.0f;      // m: so nah am Banner gilt er als daheim
constexpr float kFightDistance = 1.6f;   // m: Abstand, den er im Kampf hält (innerhalb der Reichweite)
constexpr float kTooClose = 1.1f;        // m: noch näher -> ein Stück zurückweichen
constexpr float kBrakeTime = 0.12f;      // s: so viel Schwung rechnet er beim Anhalten ein (Bremsweg)
} // namespace

Faction npcFactionAgainst(Faction player) { return factionFromIndex(((int)player + 1) % kFactionCount); }

Race npcRace(Faction faction) {
    return faction == Faction::Grove ? Race::Elf : faction == Faction::Iron ? Race::Human : Race::Orc;
}

std::string npcName(Faction faction) { return std::string(factionDef(faction).name) + "-Krieger"; }

NpcAction thinkNpc(NpcBrain& brain, const PlayerState& self, const Vec3& home, std::span<const NpcTarget> enemies,
                   float swingSeconds, bool paused) {
    NpcAction action;
    action.command.sequence = ++brain.sequence;
    action.command.yaw = self.yaw;
    action.command.pitch = 0;

    brain.swingCooldown = std::max(0.0f, brain.swingCooldown - kTickDt);
    const Vec3 moved = self.feet - brain.lastFeet;
    brain.lastFeet = self.feet;
    if (paused) {
        brain.stuckSeconds = brain.detourSeconds = 0;
        return action;
    }

    // Ziel: der nächste Gegner (waagrecht gemessen), sonst das eigene Lager
    const NpcTarget* target = nullptr;
    float distance = 1e9f;
    for (const NpcTarget& e : enemies) {
        const float d = length(Vec3{e.feet.x - self.feet.x, 0, e.feet.z - self.feet.z});
        if (d < distance) {
            distance = d;
            target = &e;
        }
    }
    const Vec3 goal = target ? target->feet : home;
    const Vec3 to{goal.x - self.feet.x, 0, goal.z - self.feet.z};
    if (!target) distance = length(to);
    const float targetYaw = std::atan2(to.x, -to.z); // Blickrichtung (sin yaw, -cos yaw) zeigt auf das Ziel

    // Festgefahren (z. B. an einem Stamm)? Dann eine Weile seitlich vorbei, beim nächsten Mal andersherum
    // Mit Bremsweg rechnen, sonst rennt er beim Anhalten in sein Ziel hinein
    const float brake = self.horizontalSpeed() * kBrakeTime;
    const bool wantsToMove = distance > (target ? kFightDistance + brake : kHomeRadius);
    const float progress = length(Vec3{moved.x, 0, moved.z});
    if (wantsToMove && brain.detourSeconds <= 0 && progress < 1.0f * kTickDt) brain.stuckSeconds += kTickDt;
    else brain.stuckSeconds = 0;
    if (brain.stuckSeconds > kStuckSeconds) {
        brain.detourSeconds = kDetourSeconds;
        brain.detourSide = -brain.detourSide;
        brain.stuckSeconds = 0;
    }
    float wantedYaw = targetYaw;
    if (brain.detourSeconds > 0) {
        brain.detourSeconds -= kTickDt;
        wantedYaw += brain.detourSide * kDetourAngle;
    }
    if (!wantsToMove && !target) return action; // daheim: stehen bleiben, Blick behalten

    // Drehen mit begrenztem Tempo
    const float turn = std::remainder(wantedYaw - self.yaw, 2.0f * kPi);
    const float step = kTurnSpeed * kTickDt;
    action.command.yaw = std::remainder(self.yaw + std::clamp(turn, -step, step), 2.0f * kPi);

    if (target && distance < kTooClose) action.command.buttons |= kButtonBack;
    if (wantsToMove) {
        action.command.buttons |= kButtonForward;
        if (target && distance > kSprintDistance) action.command.buttons |= kButtonSprint; // heimwärts ohne Eile
        if (brain.detourSeconds > kDetourSeconds * 0.8f && self.stamina > kJumpStamina * 3)
            action.command.buttons |= kButtonJump; // über kleine Hindernisse
    }

    // Zuschlagen, wenn das Ziel in Reichweite und ungefähr vor ihm steht
    const float aimError = std::abs(std::remainder(targetYaw - action.command.yaw, 2.0f * kPi));
    if (target && brain.swingCooldown <= 0 && distance <= kAttackReach * 0.95f && aimError < kAttackAim * 0.8f) {
        action.attackTarget = target->id;
        brain.swingCooldown = swingSeconds;
    }
    return action;
}

NpcAction steerNpc(NpcBrain& brain, const PlayerState& self, const Vec3& target, float& stuckFor) {
    NpcAction action;
    action.command.sequence = ++brain.sequence;
    action.command.yaw = self.yaw;
    brain.swingCooldown = std::max(0.0f, brain.swingCooldown - kTickDt);
    const Vec3 moved = self.feet - brain.lastFeet;
    brain.lastFeet = self.feet;
    const Vec3 to{target.x - self.feet.x, 0, target.z - self.feet.z};
    float wantedYaw = std::atan2(to.x, -to.z);
    // Festgefahren: eine Weile seitlich vorbei (wie thinkNpc); stuckFor zählt weiter, solange es nicht vorangeht
    const float progress = length(Vec3{moved.x, 0, moved.z});
    if (progress < 0.5f * kTickDt) stuckFor += kTickDt;
    else stuckFor = std::max(0.0f, stuckFor - 2.0f * kTickDt);
    if (brain.detourSeconds <= 0 && progress < 0.5f * kTickDt) brain.stuckSeconds += kTickDt;
    else brain.stuckSeconds = 0;
    if (brain.stuckSeconds > kStuckSeconds) {
        brain.detourSeconds = kDetourSeconds;
        brain.detourSide = -brain.detourSide;
        brain.stuckSeconds = 0;
    }
    if (brain.detourSeconds > 0) {
        brain.detourSeconds -= kTickDt;
        wantedYaw += brain.detourSide * kDetourAngle;
    }
    const float turn = std::remainder(wantedYaw - self.yaw, 2.0f * kPi);
    const float step = kTurnSpeed * kTickDt;
    action.command.yaw = std::remainder(self.yaw + std::clamp(turn, -step, step), 2.0f * kPi);
    action.command.buttons |= kButtonForward;
    return action;
}
