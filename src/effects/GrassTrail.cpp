#include "effects/GrassTrail.h"

#include <algorithm>
#include <cmath>

#include "world/Terrain.h"

namespace {
constexpr float kStepSpacing = 0.5f; // m between two footprints
constexpr float kPressed = 0.6f;     // s: the grass stays fully pressed down this long
constexpr float kRecovered = 3.5f;   // s: after that it stands again
constexpr float kRange = 45.0f;      // m: farther away the bending cannot be seen
} // namespace

void GrassTrail::update(std::span<const Walker> walkers, float time, const Vec3& camera, const Terrain& terrain) {
    for (Trail& t : trails_) t.seen = false;
    for (const Walker& w : walkers) {
        auto it = std::ranges::find(trails_, w.id, &Trail::id);
        if (it == trails_.end()) {
            trails_.push_back({.id = w.id});
            it = trails_.end() - 1;
        }
        Trail& t = *it;
        t.seen = true;
        t.feet = w.feet;
        // Nobody presses grass down while jumping
        t.onGround = w.feet.y - terrain.heightAt(w.feet.x, w.feet.z) < 0.25f;
        if (t.onGround && (t.steps.empty() || length(w.feet - t.steps.back().position) >= kStepSpacing))
            t.steps.push_back({w.feet, time});
    }
    // Forget grass that has risen again, likewise figures that are gone (their trail still grows out)
    for (Trail& t : trails_)
        std::erase_if(t.steps, [&](const Step& s) { return time - s.time > kRecovered || time < s.time; });
    std::erase_if(trails_, [](const Trail& t) { return !t.seen && t.steps.empty(); });

    // Points for the shader: where the figures stand right now (full), behind them the trail that fades
    benders_.clear();
    for (const Trail& t : trails_) {
        if (t.seen && t.onGround) benders_.push_back({t.feet, 1.0f});
        for (const Step& s : t.steps) {
            const float strength = 1.0f - smoothstep(kPressed, kRecovered, time - s.time);
            if (strength > 0.02f) benders_.push_back({s.position, strength});
        }
    }
    std::erase_if(benders_, [&](const GrassBender& b) { return length(b.position - camera) > kRange; });
    if (benders_.size() > (size_t)kMaxGrassBenders) { // too many: the strongest (freshest) near the camera
        std::ranges::sort(benders_, {}, [&](const GrassBender& b) {
            return length(b.position - camera) * (2.0f - b.strength);
        });
        benders_.resize(kMaxGrassBenders);
    }
}
