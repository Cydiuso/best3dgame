#include "effects/GrassTrail.h"

#include <algorithm>
#include <cmath>

#include "world/Terrain.h"

namespace {
constexpr float kStepSpacing = 0.5f; // m zwischen zwei Trittpunkten
constexpr float kPressed = 0.6f;     // s: so lange bleibt das Gras ganz niedergedrückt
constexpr float kRecovered = 3.5f;   // s: danach steht es wieder
constexpr float kRange = 45.0f;      // m: weiter weg sieht man das Biegen nicht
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
        // Im Sprung drückt niemand Gras nieder
        t.onGround = w.feet.y - terrain.heightAt(w.feet.x, w.feet.z) < 0.25f;
        if (t.onGround && (t.steps.empty() || length(w.feet - t.steps.back().position) >= kStepSpacing))
            t.steps.push_back({w.feet, time});
    }
    // Aufgerichtetes Gras vergessen, ebenso Figuren, die weg sind (deren Spur wächst noch aus)
    for (Trail& t : trails_)
        std::erase_if(t.steps, [&](const Step& s) { return time - s.time > kRecovered || time < s.time; });
    std::erase_if(trails_, [](const Trail& t) { return !t.seen && t.steps.empty(); });

    // Punkte für den Shader: wo die Figuren gerade stehen (voll), dahinter die Spur, die nachlässt
    benders_.clear();
    for (const Trail& t : trails_) {
        if (t.seen && t.onGround) benders_.push_back({t.feet, 1.0f});
        for (const Step& s : t.steps) {
            const float strength = 1.0f - smoothstep(kPressed, kRecovered, time - s.time);
            if (strength > 0.02f) benders_.push_back({s.position, strength});
        }
    }
    std::erase_if(benders_, [&](const GrassBender& b) { return length(b.position - camera) > kRange; });
    if (benders_.size() > (size_t)kMaxGrassBenders) { // zu viele: die stärksten (frischesten) nah der Kamera
        std::ranges::sort(benders_, {}, [&](const GrassBender& b) {
            return length(b.position - camera) * (2.0f - b.strength);
        });
        benders_.resize(kMaxGrassBenders);
    }
}
