#include "rules/DriveAi.h"

#include <algorithm>
#include <cmath>

#include "rules/SideScroller.h" // powers

namespace {
constexpr float kLookBase = 7.0f;      // m ahead it aims at when slow
constexpr float kLookPerSpeed = 0.42f; // s: plus this much per m/s
constexpr float kEdgeKeep = 2.5f;      // m it stays away from the outer edge of the curb
constexpr float kPassAhead = 16.0f;    // m: a vehicle this close in front is passed beside it
constexpr float kPassWidth = 2.8f;     // m between the middles of two vehicles driving side by side
constexpr float kStuckSpeed = 1.0f;    // m/s: slower than this although it gives gas = stuck
constexpr float kStuckSeconds = 1.2f;  // s stuck until it backs up
constexpr float kReverseSeconds = 1.1f;
constexpr float kLostSeconds = 4.0f;   // s lost until it is put back on the road
constexpr float kLostBeside = 14.0f;   // m beside a road that count as having lost it
constexpr float kSideSpeed = 4.0f;     // m/s it moves its line aside to pass (and back)
constexpr float kSteerFollow = 0.08f;  // s: time constant of the steering it wants following the arc through its point
constexpr float kSteerGain = 1.5f;     // steering beyond what the arc through the point needs (the steering lags behind)

float pieceLength(const RoadSegment& r) { return std::hypot(r.bx - r.ax, r.bz - r.az); }

// The pieces of one road follow each other in the list: its first and one past its last
void roadRange(std::span<const RoadSegment> roads, int piece, int& first, int& end) {
    first = end = piece;
    while (first > 0 && roads[(size_t)first - 1].road == roads[(size_t)piece].road) --first;
    while (end < (int)roads.size() && roads[(size_t)end].road == roads[(size_t)piece].road) ++end;
}

// A point this far along the road from the start of a piece, and the direction of the road there. Beyond the end of an
// open road: its last point
struct RoadAhead {
    float x = 0, z = 0, y = 0, dx = 0, dz = -1, halfWidth = 0;
};
RoadAhead pointAhead(std::span<const RoadSegment> roads, int piece, float fromStart) {
    int first, end;
    roadRange(roads, piece, first, end);
    int   at = piece;
    float left = fromStart;
    for (int guard = 0; guard < end - first + 1; ++guard) {
        const float length = pieceLength(roads[(size_t)at]);
        if (left <= length) break;
        const int next = at + 1 < end ? at + 1 : (roads[(size_t)at].closed ? first : -1);
        if (next < 0) {
            left = length;
            break;
        }
        left -= length;
        at = next;
    }
    const RoadSegment& r = roads[(size_t)at];
    const float length = std::max(pieceLength(r), 1e-3f), t = std::clamp(left / length, 0.0f, 1.0f);
    return {r.ax + (r.bx - r.ax) * t, r.az + (r.bz - r.az) * t, r.ay + (r.by - r.ay) * t, (r.bx - r.ax) / length,
            (r.bz - r.az) / length, r.halfWidth};
}

// Nearest point of a piece to the feet: share along it and distance (horizontal)
float nearestOnPiece(const RoadSegment& r, const Vec3& feet, float& t) {
    const float dx = r.bx - r.ax, dz = r.bz - r.az, lenSq = dx * dx + dz * dz;
    t = lenSq > 1e-6f ? std::clamp(((feet.x - r.ax) * dx + (feet.z - r.az) * dz) / lenSq, 0.0f, 1.0f) : 0.0f;
    return std::hypot(feet.x - (r.ax + dx * t), feet.z - (r.az + dz * t));
}
} // namespace

bool roadUnder(std::span<const RoadSegment> roads, const Vec3& feet, RoadSpot& spot) {
    RoadSpot  spots[kMaxRoadSpots];
    const int count = roadSpots(roads, feet, 60.0f, spots);
    float     best = 1e9f;
    for (int i = 0; i < count; ++i) {
        // Beside the road counts by the meter, above or below it double: the deck of a bridge and the road beneath lie
        // on top of each other
        const float off = std::max(0.0f, spots[i].dist - spots[i].piece->halfWidth) + 2.0f * std::abs(feet.y - spots[i].surface);
        if (off < best) {
            best = off;
            spot = spots[i];
        }
    }
    return count > 0;
}

DriveAiAction driveAlongRoad(DriveBrain& brain, const PlayerState& self, const DriveRules& rules,
                             std::span<const RoadSegment> roads, std::span<const VehicleBody> others) {
    DriveAiAction action;
    action.command.sequence = ++brain.sequence;
    action.command.yaw = self.yaw;
    if (roads.empty()) return action;
    brain.time += kTickDt;

    // Where on the road it is: along from the piece it was on (a road that crosses itself stays the right pass);
    // new or far off: wherever it is nearest
    float t = 0, beside = 1e9f;
    if (brain.piece >= 0 && brain.piece < (int)roads.size()) {
        int first, end;
        roadRange(roads, brain.piece, first, end);
        int best = brain.piece;
        for (int step = -3; step <= 14; ++step) {
            int at = brain.piece + step;
            if (at < first) at = roads[(size_t)first].closed ? at + (end - first) : first;
            if (at >= end) at = roads[(size_t)first].closed ? at - (end - first) : end - 1;
            float       share;
            const float dist = nearestOnPiece(roads[(size_t)at], self.feet, share);
            if (dist < beside) beside = dist, best = at, t = share;
        }
        brain.piece = best;
    }
    if (brain.piece < 0 || brain.piece >= (int)roads.size() || beside > roads[(size_t)brain.piece].halfWidth + kLostBeside) {
        RoadSpot spot;
        if (!roadUnder(roads, self.feet, spot)) return action; // no road anywhere near: it stands
        brain.piece = (int)(spot.piece - roads.data());
        t = spot.t;
        beside = spot.dist;
    }
    const RoadSegment& here = roads[(size_t)brain.piece];
    const float        along = t * pieceLength(here);

    // Held at the start or spinning out (powers of the rules): nothing to decide
    if (self.powers & (kPowerHold | kPowerSpin)) {
        brain.stuckFor = brain.reverseFor = brain.lostFor = 0;
        return action;
    }

    const float speed = self.velForward;
    const float sy = std::sin(self.yaw), cy = std::cos(self.yaw); // forward = (sy, -cy), right = (cy, sy)

    // The point it steers at: ahead on the road, beside the middle by its line – and beside a vehicle in front of it
    const RoadAhead ahead = pointAhead(roads, brain.piece, along + kLookBase + kLookPerSpeed * std::max(speed, 0.0f));
    const float room = std::max(0.0f, ahead.halfWidth - kEdgeKeep);
    float offset = (brain.line + 0.25f * std::sin(brain.time * 0.31f + brain.line * 9.0f)) * room; // (its line sways a little)
    for (const VehicleBody& other : others) {
        const float rx = other.feet.x - self.feet.x, rz = other.feet.z - self.feet.z;
        const float front = rx * sy - rz * cy, side = rx * cy + rz * sy;
        if (std::abs(other.feet.y - self.feet.y) > 2.5f || front < 0.5f || front > kPassAhead || std::abs(side) > kPassWidth) continue;
        const float closing = speed - (other.vx * sy - other.vz * cy); // m/s it comes closer
        if (std::abs(side) < 1.6f && front < 30.0f) action.wantsAction = true;
        if (closing < -1.0f) continue; // it pulls away anyway
        // Pass on the side it already is on (the other's middle seen across the road), by what is missing
        const float missing = kPassWidth - std::abs(side);
        offset += (side > 0 ? -1.0f : 1.0f) * missing * 1.4f;
    }
    offset = std::clamp(offset, -room, room);
    const float side = kSideSpeed * kTickDt; // (a lane change, not a jump)
    brain.offset = std::clamp(std::clamp(offset, brain.offset - side, brain.offset + side), -room, room);
    offset = brain.offset;
    const float tx = ahead.x - ahead.dz * offset - self.feet.x, tz = ahead.z + ahead.dx * offset - self.feet.z; // right of the road = (-dz, dx)
    const float error = std::remainder(std::atan2(tx, -tz) - self.yaw, 2.0f * kPi); // > 0: the point lies to the right

    // How fast the road ahead allows: every bend up to where it could still brake for it limits the speed there –
    // a vehicle turns at most `steering` rad/s, so a bend of 1/R needs speed <= steering * R
    float allowed = rules.topSpeed * 2.0f;
    {
        const float brake = std::max(rules.braking * 0.6f, 1.0f);
        const float reach = std::clamp(speed * speed / (2.0f * brake) + 12.0f, 12.0f, 160.0f);
        RoadAhead   before = pointAhead(roads, brain.piece, along + 2.0f);
        for (float d = 8.0f; d <= reach; d += 6.0f) {
            const RoadAhead next = pointAhead(roads, brain.piece, along + d);
            const float turn = std::abs(std::atan2(before.dx * next.dz - before.dz * next.dx, before.dx * next.dx + before.dz * next.dz));
            before = next;
            if (turn < 0.02f) continue;
            const float bend = turn / 6.0f; // 1/m
            const float there = brain.skill * 0.8f * rules.steering / bend;
            allowed = std::min(allowed, std::sqrt(there * there + 2.0f * brake * std::max(d - 8.0f, 0.0f)));
        }
    }
    if (std::abs(error) > 1.0f) allowed = std::min(allowed, rules.steerSpeed * 1.2f); // facing away: slowly around
    allowed *= 0.9f + 0.1f * brain.skill;
    // On a free road: its pace (not every driver uses all its vehicle has); a boost lifts that like the top speed
    const float cruise = rules.topSpeed * brain.pace * ((self.powers & kPowerBoost) ? std::max(rules.boostSpeed, 1.0f) : 1.0f);

    // Stuck (against a rail, another vehicle, a dam): back up with the wheels the other way, then try again
    const bool wantsOn = brain.reverseFor <= 0;
    if (wantsOn && std::abs(speed) < kStuckSpeed) brain.stuckFor += kTickDt;
    else if (std::abs(speed) > 3.0f) brain.stuckFor = 0;
    if (brain.stuckFor > kStuckSeconds && brain.reverseFor <= 0) {
        brain.reverseFor = kReverseSeconds;
        brain.stuckFor = 0;
        brain.lostFor += kStuckSeconds + kReverseSeconds; // (stuck again and again counts as lost in the end)
    }
    // Lost: far beside the road, or it does not get free
    if (beside > here.halfWidth + kLostBeside * 0.5f) brain.lostFor += kTickDt;
    else if (brain.reverseFor <= 0 && std::abs(speed) > 6.0f) brain.lostFor = std::max(0.0f, brain.lostFor - kTickDt);
    if (brain.lostFor > kLostSeconds) {
        const RoadAhead back = pointAhead(roads, brain.piece, along);
        action.lost = true;
        action.backAt = {back.x, back.y, back.z};
        action.backYaw = std::atan2(back.dx, -back.dz);
        brain.lostFor = brain.stuckFor = brain.reverseFor = 0;
        return action;
    }

    uint8_t buttons = 0;
    if (brain.reverseFor > 0) {
        brain.reverseFor -= kTickDt;
        brain.steer = 0; // (backing up it steers by the keys)
        buttons |= kButtonBack;
        // (backwards the steering works the other way round: the key away from the point turns the nose towards it)
        if (error > 0.05f) buttons |= kButtonLeft;
        else if (error < -0.05f) buttons |= kButtonRight;
    } else {
        // Steering: the arc through the point (pure pursuit: curvature 2 sin(error) / distance) gives how far the
        // steering should stand – it gives that directly (PlayerCommand::steer; the steering moves there over
        // DriveRules::steerIn/steerOut). So it holds a bend with an even steering: tapping a key whenever the point
        // lay aside made it turn in jolts, and keys can only hold a steering between none and full by switching
        const float distance = std::max(std::sqrt(tx * tx + tz * tz), 1.0f);
        const float rolling = std::clamp(std::abs(speed) / std::max(rules.steerSpeed, 0.1f), 0.05f, 1.0f);
        const float turnWanted = 2.0f * std::sin(std::clamp(error, -1.5f, 1.5f)) / distance * std::max(std::abs(speed), 1.0f);
        const float share = std::clamp(kSteerGain * turnWanted / (rules.steering * rolling), -1.0f, 1.0f);
        brain.steer += (share - brain.steer) * (1.0f - std::exp(-kTickDt / kSteerFollow));
        action.command.steer = (int16_t)std::lround(brain.steer * (float)kFullSteer);
        if (speed > allowed + 1.5f) buttons |= kButtonBack; // brake for the bend
        else if (speed < std::min(allowed, cruise)) buttons |= kButtonForward;
    }
    action.command.buttons = buttons;
    return action;
}
