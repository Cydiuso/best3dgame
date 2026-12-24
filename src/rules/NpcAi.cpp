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
constexpr float kOtherLevel = 1.5f;      // m higher or lower: another level (a gallery, a floor)
constexpr float kLevelWeight = 3.0f;     // so many m of the way count per m of height to another level
constexpr float kTooClose = 1.1f;        // m: even closer -> back off a bit
constexpr float kBrakeTime = 0.12f;      // s: this much momentum it accounts for when stopping (braking distance)
constexpr float kAimSpeed = 9.0f;        // radians/s: how fast it turns its aim onto a target in sight
constexpr float kAimReady = 0.05f;       // radians: this close to its aim it presses
constexpr float kStrafeSeconds = 1.2f;   // s: so long it steps to one side (a little more or less each time)
constexpr float kBackOffShare = 0.45f;   // closer than this share of its distance: it steps back while it shoots
// How far away a goal is for the decisions (m): across the ground - and one on another level (a gallery above, the
// hall below: more than kOtherLevel higher or lower) counts as much farther, the way there leads over stairs
float npcDistance(const Vec3& from, const Vec3& to) {
    const float across = std::hypot(to.x - from.x, to.z - from.z), rise = std::abs(to.y - from.y);
    return rise > kOtherLevel ? std::hypot(across, rise * kLevelWeight) : across;
}
} // namespace

// (a project with a single faction: the opponent is of a second one without a template - neutral, at the north)
Faction npcFactionAgainst(Faction player) { return factionFromIndex(((int)player + 1) % std::max(2, factionCount())); }

const NpcTarget* nearestNpcTarget(const PlayerState& self, std::span<const NpcTarget> enemies) {
    const NpcTarget* target = nullptr;
    float distance = 1e9f;
    for (const NpcTarget& e : enemies) {
        const float d = npcDistance(self.feet, e.feet);
        if (d < distance) {
            distance = d;
            target = &e;
        }
    }
    return target;
}

NpcAction thinkNpc(NpcBrain& brain, const PlayerState& self, const Vec3& home, std::span<const NpcTarget> enemies,
                   float swingSeconds, bool paused, const FlowField* way, const Vec3* waypoint,
                   float reach) {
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

    // Target: the nearest enemy (one on another level counts farther: npcDistance), otherwise the own camp
    const NpcTarget* target = nearestNpcTarget(self, enemies);
    if (target) action.chasing = target->id;
    const Vec3 goal = target ? target->feet : home;
    const Vec3 to{goal.x - self.feet.x, 0, goal.z - self.feet.z};
    const float distance = npcDistance(self.feet, goal); // (a target right above it: still the way up)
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
    } else if (waypoint && distance > 2.0f * kFightDistance) { // along a way over the map (halls, stairs, doors)
        const Vec3 step{waypoint->x - self.feet.x, 0, waypoint->z - self.feet.z};
        if (length(step) > 0.01f) targetYaw = std::atan2(step.x, -step.z);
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
        if (brain.detourSeconds > kDetourSeconds * 0.8f && self.stamina > 360) // (enough for three jumps)
            action.command.buttons |= kButtonJump; // over small obstacles
    }

    // Strike when the target is within reach and roughly in front of it
    const float aimError = std::abs(std::remainder(targetYaw - action.command.yaw, 2.0f * kPi));
    if (target && brain.swingCooldown <= 0 && distance <= reach * 0.95f && aimError < kAttackAim * 0.8f) {
        action.attackTarget = target->id;
        brain.swingCooldown = swingSeconds;
    } else if (target && blocking != 0 && brain.swingCooldown <= 0 && toNext <= reach * 1.5f &&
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

bool aimNpc(NpcBrain& brain, const PlayerState& self, const Vec3& eyes, const Vec3& target, bool sees, float range,
            float pressSeconds, float randomA, float randomB, bool leftFree, bool rightFree, bool backFree,
            NpcAction& action) {
    brain.shotCooldown = std::max(0.0f, brain.shotCooldown - kTickDt);
    action.attackTarget = -1; // (no blows: it fights with the action)
    const Vec3 to = target - eyes;
    const float flat = std::hypot(to.x, to.z);
    if (!sees || flat > range) return false; // (walking towards it as thinkNpc decided)
    // Turn the view and the pitch onto the target, with the error of this shot (where thinkNpc wanted to walk stays
    // its way: walkYaw)
    const float walkYaw = action.command.yaw;
    const float wantYaw = std::atan2(to.x, -to.z) + brain.aimOffYaw;
    const float wantPitch = std::atan2(to.y, std::max(flat, 0.1f)) + brain.aimOffPitch;
    const float step = kAimSpeed * kTickDt;
    const float turn = std::remainder(wantYaw - self.yaw, 2.0f * kPi);
    action.command.yaw = std::remainder(self.yaw + std::clamp(turn, -step, step), 2.0f * kPi);
    action.command.pitch = self.pitch + std::clamp(wantPitch - self.pitch, -step, step);
    // Close enough on its level (its distance: a share of the range of its own): it stops and steps to one side now
    // and then (to the other one at an edge or a wall), much closer it backs off. Farther, or the target above or
    // below it (a gallery, stairs): it keeps walking its way while it looks at the target - the keys that move it
    // along walkYaw seen from its view (forward, back and the sides)
    const bool level = std::abs(to.y) < 2.0f;
    const float keep = range * std::clamp(brain.keepShare, 0.1f, 0.95f);
    if (level && flat < keep) {
        action.command.buttons &= ~(kButtonForward | kButtonBack | kButtonSprint | kButtonJump);
        if (flat < keep * kBackOffShare && backFree) action.command.buttons |= kButtonBack;
        brain.strafeSeconds -= kTickDt;
        if (brain.strafeSeconds <= 0) {
            brain.strafeSide = randomA < 0.5f ? -1.0f : 1.0f;
            brain.strafeSeconds = kStrafeSeconds * (0.5f + randomB);
        }
        if (brain.strafeSide > 0 && !rightFree) brain.strafeSide = -1.0f;
        else if (brain.strafeSide < 0 && !leftFree) brain.strafeSide = 1.0f;
        if (brain.strafeSide > 0 ? rightFree : leftFree) action.command.buttons |= brain.strafeSide > 0 ? kButtonRight : kButtonLeft;
    } else if (action.command.buttons & kButtonForward) {
        const float delta = std::remainder(walkYaw - action.command.yaw, 2.0f * kPi); // > 0: the way lies to the right
        action.command.buttons &= ~(kButtonForward | kButtonBack | kButtonLeft | kButtonRight | kButtonSprint);
        constexpr float kKey = 0.38f; // (sin 22.5 degrees: eight directions)
        if (std::cos(delta) > kKey) action.command.buttons |= kButtonForward;
        else if (std::cos(delta) < -kKey) action.command.buttons |= kButtonBack;
        if (std::sin(delta) > kKey) action.command.buttons |= kButtonRight;
        else if (std::sin(delta) < -kKey) action.command.buttons |= kButtonLeft;
    }
    // Press when the aim is there; the next shot gets a new error
    const float off = std::abs(std::remainder(wantYaw - action.command.yaw, 2.0f * kPi)) + std::abs(wantPitch - action.command.pitch);
    if (brain.shotCooldown > 0 || off > kAimReady) return false;
    brain.shotCooldown = pressSeconds;
    brain.aimOffYaw = (randomA * 2.0f - 1.0f) * brain.aimSpread;
    brain.aimOffPitch = (randomB * 2.0f - 1.0f) * brain.aimSpread * 0.5f;
    return true;
}
