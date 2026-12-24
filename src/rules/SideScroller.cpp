#include "rules/SideScroller.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <sstream>

#include "core/Text.h"
#include "rules/PlayerMovement.h"
#include "world/PixelGround.h"
#include "world/Terrain.h"

SideRules::DigStroke SideRules::digStroke(const Vec3& feet, float facing, float tall, bool crouched) const {
    constexpr float kPixel = PixelGround::kPixel;
    DigStroke d;
    if (crouched) { // (a shaft: from the knees down; its round top only widens the hole around the legs)
        d.radius = kPlayerRadius + 2 * kPixel;
        d.x0 = d.x1 = feet.x;
        d.y0 = feet.y - d.radius * 0.5f;
        d.y1 = std::min(feet.y - attackDig + d.radius, d.y0);
        return d;
    }
    // (a passage: the line at mid height, its radius half the body and a pixel - the bottom ends on the feet. It starts
    // at the front of the body, so it is as tall as the body right there; its round end behind reaches a little past
    // the back of the body, where the figure came from)
    d.radius = tall * 0.5f + kPixel;
    d.y0 = d.y1 = feet.y + d.radius;
    d.x0 = feet.x + facing * kPlayerRadius;
    d.x1 = d.x0 + facing * attackDig;
    return d;
}

std::span<const SideField> sideFields() {
    static const SideField fields[] = {
        {"run_speed", trKey("Run speed"), &SideRules::runSpeed, 2.0f, 16.0f, "m/s", trKey("Top speed when running.")},
        {"acceleration", trKey("Acceleration"), &SideRules::groundAccel, 10.0f, 300.0f, "m/s²",
         trKey("On the ground: how fast the run speed is reached. High = direct, low = sluggish as on ice.")},
        {"braking", trKey("Braking"), &SideRules::groundBrake, 10.0f, 300.0f, "m/s²", trKey("When letting go and when turning around.")},
        {"air_control", trKey("Air control"), &SideRules::airControl, 0.0f, 1.0f, "", trKey("Share of the acceleration during a jump (0 = none).")},
        {"jump_height", trKey("Jump height"), &SideRules::jumpHeight, 0.5f, 10.0f, "m", trKey("Height with the key held.")},
        {"jump_duration", trKey("Jump duration"), &SideRules::jumpSeconds, 0.15f, 1.0f, "s", trKey("Time to the apex. Short = snappy, long = floating.")},
        {"fall_gravity", trKey("Fall gravity"), &SideRules::fallGravity, 1.0f, 4.0f, "x", trKey("Factor on gravity when falling.")},
        {"jump_cut", trKey("Jump cut"), &SideRules::jumpCut, 0.0f, 1.0f, "",
         trKey("Rest of the rising speed when the key is released (1 = always full height).")},
        {"max_fall", trKey("Fall limit"), &SideRules::maxFall, 5.0f, 60.0f, "m/s", trKey("Nobody falls faster.")},
        {"coyote_time", trKey("Coyote time"), &SideRules::coyoteSeconds, 0.0f, 0.4f, "s", trKey("For this long after an edge the jump still works.")},
        {"jump_buffer", trKey("Jump buffer"), &SideRules::bufferSeconds, 0.0f, 0.4f, "s",
         trKey("Pressed shortly before landing: the jump follows on touchdown.")},
        {"lane_z", trKey("Play plane"), &SideRules::laneZ, -1200.0f, 1200.0f, "m",
         trKey("z of the plane the jump and run is played in: switching to this character puts the figure there.")},
        {"crouch_height", trKey("Crouch height"), &SideRules::crouchHeight, 0.0f, 1.8f, "m",
         trKey("Height of the figure while it crouches (key down, on the ground): it fits under what is this high. 0 = "
               "it cannot crouch.")},
        {"crawl_speed", trKey("Crawl speed"), &SideRules::crawlSpeed, 0.0f, 16.0f, "m/s",
         trKey("Top speed while crouching (0 = it stays in place).")},
        {"attack_damage", trKey("Blow damage"), &SideRules::attackDamage, 0.0f, 1000.0f, "",
         trKey("Health points a blow ahead (key \"attack\") takes from an enemy. 0 = the figure does not strike.")},
        {"attack_reach", trKey("Blow reach"), &SideRules::attackReach, 0.3f, 6.0f, "m",
         trKey("How far ahead of the figure a blow reaches.")},
        {"attack_seconds", trKey("Blow pause"), &SideRules::attackSeconds, 0.1f, 3.0f, "s",
         trKey("Time at least between two blows.")},
        {"attack_push", trKey("Blow push"), &SideRules::attackPush, 0.0f, 4.0f, "m",
         trKey("How far an enemy that is hit slides back. 0 = it stays where it is.")},
        {"attack_dig", trKey("Blow digs"), &SideRules::attackDig, 0.0f, 4.0f, "m",
         trKey("How far a blow digs into a ground of pixels: ahead a passage as tall as the figure, crouching a shaft "
               "below the feet. 0 = it digs nothing.")},
        {"stomp", trKey("Jumping on enemies"), &SideRules::stomp, 0.0f, 1.0f, "",
         trKey("A touch from above defeats an enemy and the figure bounces off. Off: it hurts like every other touch."), true},
        {"stomp_bounce", trKey("Bounce off enemies"), &SideRules::stompBounce, 0.0f, 3.0f, "x",
         trKey("Share of the take-off speed of a jump the figure has after jumping on an enemy. 0 = it does not bounce.")},
        {"touch_protection", trKey("Safe after a touch"), &SideRules::touchProtect, 0.0f, 60.0f, "s",
         trKey("No hit counts for this long after an enemy has hurt the figure.")},
        {"abyss", trKey("Abyss"), &SideRules::abyss, -100.0f, 100.0f, "m", trKey("Whoever falls deeper has fallen off (event of the logic).")},
    };
    return fields;
}

namespace {
thread_local std::shared_ptr<const FigureCatalog> currentFigures; // (empty: the project has no figures)
} // namespace

void useFigures(std::shared_ptr<const FigureCatalog> catalog) { currentFigures = std::move(catalog); }

const FigureCatalog* figureCatalog() { return currentFigures.get(); }

const FigureDef& figureDef(uint8_t pick) {
    static const FigureDef neutral;
    return currentFigures && pick < currentFigures->figures.size() ? currentFigures->figures[pick] : neutral;
}

const FigureShape& figureShape(uint8_t figure, uint8_t pick, Race race) {
    if (isFixedFigure(figure) && currentFigures && pick < currentFigures->figures.size()) return currentFigures->figures[pick].shape;
    return figure == kFigurePerson ? neutralFigure() : raceDef(race).shape;
}

bool parsePlayRulesLine(const std::vector<std::string>& w, PlayRules& rules) {
    if (w.size() >= 2 && w[0] == "play") {
        rules.sideView = w[1] == "side";
        return true;
    }
    if (w.size() >= 3 && w[0] == "rule") {
        for (const SideField& f : sideFields()) {
            if (w[1] != f.key) continue;
            char* end = nullptr; // strtof instead of from_chars: libc++ (Android) cannot do that for floating-point numbers yet
            const float value = std::strtof(w[2].c_str(), &end);
            if (end != w[2].c_str() && std::isfinite(value)) rules.side.*f.member = std::clamp(value, f.min, f.max);
        }
        return true; // unknown rule of a newer version: skip
    }
    return false;
}

float standHeight(std::span<const BoxCollider> boxes, const Terrain& terrain, float x, float z, float maxY,
                  const PixelGround* ground) {
    float height = terrain.heightAt(x, z);
    if (ground) height = std::max(height, ground->surfaceBelow(x - 0.01f, x + 0.01f, maxY, std::max(maxY - ground->bottom, 0.0f) + 1.0f));
    for (const BoxCollider& box : boxes)
        if (!box.door && x >= box.minX && x <= box.maxX && z >= box.minZ && z <= box.maxZ && box.top <= maxY)
            height = std::max(height, box.top);
    return height;
}
