#include "rules/NpcAi.h"

#include <algorithm>
#include <cmath>

#include "rules/Combat.h"

namespace {
constexpr float kTurnSpeed = 7.0f;       // radians/s: turns briskly but not abruptly
constexpr float kSprintDistance = 12.0f; // m: farther away it sprints (as long as stamina lasts)
constexpr float kStuckSeconds = 0.35f;   // this long without progress it counts as stuck
constexpr float kDetourSeconds = 0.9f;   // this long it then evades
constexpr float kDetourAngle = 1.3f;     // radians beside the direct direction
constexpr float kHomeRadius = 4.0f;      // m: this close to the banner it counts as home
constexpr float kFightDistance = 1.6f;   // m: distance it keeps in combat (within reach)
constexpr float kTooClose = 1.1f;        // m: even closer -> back off a bit
constexpr float kBrakeTime = 0.12f;      // s: this much momentum it accounts for when stopping (braking distance)
} // namespace

// (a project with a single faction: the opponent is of a second one without a template - neutral, at the north)
Faction npcFactionAgainst(Faction player) { return factionFromIndex(((int)player + 1) % std::max(2, factionCount())); }

const NpcTarget* nearestNpcTarget(const PlayerState& self, std::span<const NpcTarget> enemies) {
    const NpcTarget* target = nullptr;
    float distance = 1e9f;
    for (const NpcTarget& e : enemies) {
        const float d = length(Vec3{e.feet.x - self.feet.x, 0, e.feet.z - self.feet.z});
        if (d < distance) {
            distance = d;
            target = &e;
        }
    }
    return target;
}

NpcAction thinkNpc(NpcBrain& brain, const PlayerState& self, const Vec3& home, std::span<const NpcTarget> enemies,
                   float swingSeconds, bool paused, const FlowField* way) {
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

    // Target: the nearest enemy (measured horizontally), otherwise the own camp
    const NpcTarget* target = nearestNpcTarget(self, enemies);
    const Vec3 goal = target ? target->feet : home;
    const Vec3 to{goal.x - self.feet.x, 0, goal.z - self.feet.z};
    const float distance = length(to);
    float targetYaw = std::atan2(to.x, -to.z); // view direction (sin yaw, -cos yaw) points at the target
    // Around walls and buildings: towards the next cell of the way, until the goal is near (then straight at it). A
    // way that leads through a structure (no other one, or a much longer one) names it: that one is struck down
    uint16_t blocking = 0;
    float    toNext = 0;
    if (way && distance > 2.0f * kFightDistance && way->covers(self.feet.x, self.feet.z)) {
        Vec3 next = goal;
        way->steer(self.feet, next, blocking);
        const Vec3 step{next.x - self.feet.x, 0, next.z - self.feet.z};
        toNext = length(step);
        if (toNext > 0.01f) targetYaw = std::atan2(step.x, -step.z);
    }

    // Stuck (e.g. at a trunk)? Then sideways past it for a while, the other way round next time
    // Account for the braking distance, otherwise it runs into its target when stopping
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
    if (!wantsToMove && !target) return action; // home: stand still, keep the view

    // Turn with limited speed
    const float turn = std::remainder(wantedYaw - self.yaw, 2.0f * kPi);
    const float step = kTurnSpeed * kTickDt;
    action.command.yaw = std::remainder(self.yaw + std::clamp(turn, -step, step), 2.0f * kPi);

    if (target && distance < kTooClose) action.command.buttons |= kButtonBack;
    if (wantsToMove) {
        action.command.buttons |= kButtonForward;
        if (target && distance > kSprintDistance) action.command.buttons |= kButtonSprint; // homewards without hurry
        if (brain.detourSeconds > kDetourSeconds * 0.8f && self.stamina > kJumpStamina * 3)
            action.command.buttons |= kButtonJump; // over small obstacles
    }

    // Strike when the target is within reach and roughly in front of it
    const float aimError = std::abs(std::remainder(targetYaw - action.command.yaw, 2.0f * kPi));
    if (target && brain.swingCooldown <= 0 && distance <= kAttackReach * 0.95f && aimError < kAttackAim * 0.8f) {
        action.attackTarget = target->id;
        brain.swingCooldown = swingSeconds;
    } else if (target && blocking != 0 && brain.swingCooldown <= 0 && toNext <= kAttackReach * 1.5f &&
               aimError < kAttackAim) { // (only on its way to a target: homewards it never breaks a wall)
        action.attackStructure = blocking; // (the next cell lies behind it: the structure stands right in front)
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
    // Stuck: sideways past it for a while (like thinkNpc); stuckFor keeps counting as long as it does not progress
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
