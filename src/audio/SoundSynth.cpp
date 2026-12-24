// Procedural sounds: everything from noise, filters, decaying sine tones and envelopes.
// The goal is not photorealism but the same style as the visuals: strong, clear, somewhat exaggerated. Each variation
// (variant) uses its own random seed and slightly different pitches – deterministic, so all players hear the same.
#include "audio/SoundBank.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "platform/AudioDevice.h"

namespace {

constexpr float kRate = (float)AudioDevice::kSampleRate;

// ---------------------------------------------------------------------------
// Building blocks
// ---------------------------------------------------------------------------
struct Rng {
    uint32_t state;
    explicit Rng(uint32_t seed) : state(seed * 2654435761u + 0x9E3779B9u) {}
    float uniform() { // 0..1
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return (float)(state >> 8) * (1.0f / 16777216.0f);
    }
    float noise() { return uniform() * 2.0f - 1.0f; }           // white noise -1..1
    float range(float lo, float hi) { return lo + (hi - lo) * uniform(); }
};

// Biquad filter (formulas after R. Bristow-Johnson, "Audio EQ Cookbook"); fc in Hz
struct Biquad {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    float x1 = 0, x2 = 0, y1 = 0, y2 = 0;

    enum class Kind { Lowpass, Highpass, Bandpass };
    void set(Kind kind, float fc, float q) {
        const float w = 2.0f * kPi * std::clamp(fc, 10.0f, kRate * 0.45f) / kRate;
        const float alpha = std::sin(w) / (2.0f * q), c = std::cos(w), a0 = 1.0f + alpha;
        switch (kind) {
        case Kind::Lowpass: b0 = (1 - c) / 2; b1 = 1 - c; b2 = (1 - c) / 2; break;
        case Kind::Highpass: b0 = (1 + c) / 2; b1 = -(1 + c); b2 = (1 + c) / 2; break;
        case Kind::Bandpass: b0 = alpha; b1 = 0; b2 = -alpha; break; // peak 0 dB
        }
        b0 /= a0;
        b1 /= a0;
        b2 /= a0;
        a1 = -2.0f * c / a0;
        a2 = (1.0f - alpha) / a0;
    }
    static Biquad make(Kind kind, float fc, float q) {
        Biquad f;
        f.set(kind, fc, q);
        return f;
    }
    float operator()(float x) {
        const float y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1;
        x1 = x;
        y2 = y1;
        y1 = y;
        return y;
    }
};
using Kind = Biquad::Kind;

std::vector<float> silence(float seconds) { return std::vector<float>((size_t)(seconds * kRate), 0.0f); }
float timeOf(size_t i) { return (float)i / kRate; }

// Envelope: linear rise in attack s, then exponential decay (decay = time to 1/e)
float envelope(float t, float attack, float decay) {
    if (t < 0) return 0;
    return t < attack ? t / attack : std::exp(-(t - attack) / decay);
}

// Decaying sine at start s, frequency f Hz
void addTone(std::vector<float>& out, float start, float f, float amp, float attack, float decay) {
    float phase = 0;
    for (size_t i = (size_t)(start * kRate); i < out.size(); ++i) {
        const float t = timeOf(i) - start;
        out[i] += amp * std::sin(phase) * envelope(t, attack, decay);
        phase += 2.0f * kPi * f / kRate;
    }
}

// Filtered noise from start s
void addNoise(std::vector<float>& out, Rng& rng, float start, Biquad filter, float amp, float attack, float decay) {
    for (size_t i = (size_t)(start * kRate); i < out.size(); ++i) {
        const float t = timeOf(i) - start;
        out[i] += amp * filter(rng.noise()) * envelope(t, attack, decay);
    }
}

// Short crack (branch breaks, wood fiber tears)
void addCrack(std::vector<float>& out, Rng& rng, float start, float amp) {
    addNoise(out, rng, start, Biquad::make(Kind::Highpass, rng.range(1500, 3500), 0.8f), amp, 0.0005f, 0.004f);
    addTone(out, start, rng.range(400, 900), amp * 0.15f, 0.0005f, 0.006f);
}

// Soft upper limit (wood, earth and leaves do not hiss): one-pole low-pass twice
void soften(std::vector<float>& out, float fc) {
    Biquad a = Biquad::make(Kind::Lowpass, fc, 0.7f), b = Biquad::make(Kind::Lowpass, fc, 0.7f);
    for (float& v : out) v = b(a(v));
}

// Bring the peak level to peak and fade out the last milliseconds (no click at the end)
std::vector<float> finish(std::vector<float> out, float peak) {
    float max = 1e-6f;
    for (float v : out) max = std::max(max, std::abs(v));
    const size_t fade = std::min(out.size(), (size_t)(0.005f * kRate));
    for (size_t i = 0; i < out.size(); ++i) {
        out[i] *= peak / max;
        if (i >= out.size() - fade) out[i] *= (float)(out.size() - i) / (float)fade;
    }
    return out;
}

// ---------------------------------------------------------------------------
// Sounds
// ---------------------------------------------------------------------------
// Axe into wood: a dull "tock" instead of a ringing tone. Wood damps strongly – its natural modes are inharmonic and
// decay within a few hundredths of a second. Hence modal synthesis: a short noise burst (the blade strikes) excites a
// few low-Q resonators; plus a deep thump into the mass of the trunk, the hard impact and fibers that crackle and tear
// briefly after penetration
std::vector<float> axeWood(Rng& rng) {
    auto out = silence(0.3f);
    const float pitch = rng.range(0.92f, 1.1f);
    // Excitation: 3 ms of noise, falling off sharply
    std::vector<float> strike(out.size(), 0.0f);
    for (size_t i = 0; i < (size_t)(0.003f * kRate); ++i) strike[i] = rng.noise() * (1.0f - timeOf(i) / 0.003f);
    // Wood body: inharmonic natural frequencies (Hz), Q and volume – deep and dull, the high ones weak
    struct Mode {
        float f, q, gain;
    };
    const Mode modes[] = {{230, 12, 1.0f}, {480, 10, 0.8f}, {820, 8, 0.55f}, {1270, 6, 0.35f}, {2050, 4, 0.2f}};
    for (const Mode& m : modes) {
        Biquad res = Biquad::make(Kind::Bandpass, m.f * pitch * rng.range(0.95f, 1.05f), m.q);
        for (size_t i = 0; i < out.size(); ++i) out[i] += res(strike[i]) * m.gain * 40.0f;
    }
    // Mass of the trunk: deep, short thump with falling pitch
    float phase = 0;
    for (size_t i = 0; i < out.size(); ++i) {
        const float t = timeOf(i);
        out[i] += 0.07f * std::sin(phase) * envelope(t, 0.001f, 0.03f);
        phase += 2.0f * kPi * (95.0f + 60.0f * std::exp(-t / 0.015f)) * pitch / kRate;
    }
    // Hard impact of the edge (very short, bright)
    addNoise(out, rng, 0, Biquad::make(Kind::Highpass, 3000, 0.7f), 0.5f, 0.0002f, 0.0025f);
    // Dull noise in the body ("chunk")
    addNoise(out, rng, 0, Biquad::make(Kind::Bandpass, 600 * pitch, 0.9f), 0.7f, 0.001f, 0.03f);
    // Fibers: a few tiny cracks in the first 70 ms, getting quieter
    for (int k = 0; k < 5; ++k) {
        const float at = rng.range(0.008f, 0.07f);
        addNoise(out, rng, at, Biquad::make(Kind::Bandpass, rng.range(2200, 4200), 2.0f), 0.25f * (1.0f - at / 0.08f),
                 0.0003f, 0.003f);
    }
    // Soft upper limit: wood does not sound bright
    Biquad soften = Biquad::make(Kind::Lowpass, 5000, 0.7f);
    for (float& v : out) v = soften(v);
    return finish(out, 0.9f);
}

// Swing: noise through a band-pass whose center rises and falls with the speed of the blade
std::vector<float> swing(Rng& rng) {
    const float seconds = rng.range(0.26f, 0.34f);
    auto out = silence(seconds);
    Biquad band;
    const float top = rng.range(1100, 1600);
    for (size_t i = 0; i < out.size(); ++i) {
        const float x = timeOf(i) / seconds; // 0..1
        const float speed = std::pow(std::sin(kPi * x), 2.0f);
        if (i % 32 == 0) band.set(Kind::Bandpass, 350 + top * speed, 1.6f);
        out[i] = band(rng.noise()) * speed;
    }
    return finish(out, 0.55f);
}

// Tree starts to fall: the trunk groans (stick-slip friction as a series of small impulses; the wider the gap opens,
// the slower and deeper), fibers tear ever more densely, then the hinge breaks with a loud crack – after that the crown
// rushes through the air, faster and faster
std::vector<float> treeCreak(Rng& rng) {
    const float seconds = 2.0f, snapAt = rng.range(0.85f, 1.0f);
    auto out = silence(seconds);
    // Groaning until the break
    std::vector<float> pulses(out.size(), 0.0f);
    for (float next = 0.03f; next < snapAt;) {
        const float t = next / snapAt;
        const float rate = 105.0f - 55.0f * t + 12.0f * std::sin(t * 9.0f + rng.range(0, 1)) + rng.range(-6, 6);
        pulses[(size_t)(next * kRate)] = rng.range(0.7f, 1.0f);
        next += 1.0f / rate;
    }
    Biquad body1 = Biquad::make(Kind::Bandpass, rng.range(210, 260), 5.0f);
    Biquad body2 = Biquad::make(Kind::Bandpass, rng.range(480, 560), 5.0f);
    Biquad body3 = Biquad::make(Kind::Bandpass, rng.range(1000, 1200), 4.0f);
    for (size_t i = 0; i < out.size(); ++i) {
        const float t = timeOf(i);
        const float level = std::min(t / 0.15f, 1.0f) * (0.6f + 0.4f * t / snapAt);
        out[i] = (body1(pulses[i]) * 9.0f + body2(pulses[i]) * 6.0f + body3(pulses[i]) * 3.0f) * level;
    }
    // Fibers tear, denser and louder towards the break
    for (int k = 0; k < 16; ++k) {
        const float at = snapAt * std::sqrt(rng.uniform());
        addCrack(out, rng, at, 0.15f + 0.3f * at / snapAt);
    }
    // Break: loud crack with splintering and a dull jolt through the trunk
    addNoise(out, rng, snapAt, Biquad::make(Kind::Highpass, 1200, 0.7f), 1.2f, 0.0005f, 0.012f);
    addNoise(out, rng, snapAt, Biquad::make(Kind::Bandpass, 700, 1.0f), 1.0f, 0.001f, 0.04f);
    addTone(out, snapAt, rng.range(85, 100), 0.25f, 0.002f, 0.06f);
    for (int k = 0; k < 6; ++k) addCrack(out, rng, snapAt + rng.range(0.005f, 0.12f), rng.range(0.3f, 0.6f));
    // The crown rushes through the air: noise whose band and volume rise with the speed
    Biquad air;
    for (size_t i = (size_t)(snapAt * kRate); i < out.size(); ++i) {
        const float t = (timeOf(i) - snapAt) / (seconds - snapAt); // 0..1
        if (i % 32 == 0) air.set(Kind::Bandpass, 350 + 700 * t, 0.8f);
        const float level = t * t * (t < 0.92f ? 1.0f : (1.0f - t) / 0.08f);
        out[i] += air(rng.noise()) * level * 0.9f;
    }
    soften(out, 4500);
    return finish(out, 0.8f);
}

// Impact: the trunk lands dully and bounces once (second, smaller thump), the ground booms briefly; branches break and
// the leaves keep rustling for a while
std::vector<float> treeCrash(Rng& rng) {
    auto out = silence(2.2f);
    const float bounce = rng.range(0.22f, 0.32f);
    for (const auto& [at, amp] : {std::pair{0.0f, 1.0f}, std::pair{bounce, 0.45f}}) {
        // Thump: deep noise and a tone that slides down at impact
        addNoise(out, rng, at, Biquad::make(Kind::Lowpass, 220, 0.7f), 1.6f * amp, 0.003f, 0.12f);
        float phase = 0;
        for (size_t i = (size_t)(at * kRate); i < out.size(); ++i) {
            const float t = timeOf(i) - at;
            if (t > 0.6f) break;
            out[i] += amp * 0.35f * std::sin(phase) * envelope(t, 0.003f, 0.16f);
            phase += 2.0f * kPi * (45.0f + 40.0f * std::exp(-t / 0.05f)) / kRate;
        }
        // Wood of the trunk: dull natural tones
        for (const float f : {120.0f, 260.0f, 470.0f})
            addNoise(out, rng, at, Biquad::make(Kind::Bandpass, f * rng.range(0.9f, 1.1f), 5.0f), 7.0f * amp, 0.002f,
                     0.08f);
    }
    // Leaves: noise whose volume itself flickers randomly (many leaves)
    Biquad leaves = Biquad::make(Kind::Highpass, 1500, 0.6f);
    Biquad flicker = Biquad::make(Kind::Lowpass, 25, 0.7f);
    for (size_t i = 0; i < out.size(); ++i) {
        const float t = timeOf(i);
        const float rustle = 0.5f + 6.0f * std::abs(flicker(rng.noise()));
        out[i] += leaves(rng.noise()) * rustle * envelope(t, 0.02f, 0.6f) * 0.18f;
    }
    // Branches break: many at once, then a few here and there
    for (int k = 0; k < 14; ++k) addCrack(out, rng, 0.9f * rng.uniform() * rng.uniform(), rng.range(0.2f, 0.55f));
    soften(out, 4000);
    return finish(out, 0.95f);
}

// Common ending of all footsteps – so they do not sound like dry synth clicks: the sole shuffles briefly over the
// ground, the highs are damped (the feet are heard from ~1.7 m, clothing and body absorb). Deliberately without narrow
// bands, long resonances or short delays (comb filters): those sound metallic
std::vector<float> finishStep(std::vector<float> out, Rng& rng, float peak, float brightness = 4500) {
    addNoise(out, rng, rng.range(0.02f, 0.04f), Biquad::make(Kind::Bandpass, rng.range(700, 1100), 0.7f), 0.25f, 0.02f,
             0.03f); // shuffle
    soften(out, brightness);
    return finish(out, peak);
}

// Footstep in grass: short rustle and a soft, deep step
std::vector<float> step(Rng& rng) {
    auto out = silence(0.2f);
    addNoise(out, rng, 0, Biquad::make(Kind::Bandpass, rng.range(2000, 3200), 0.7f), 1.0f, 0.006f, 0.045f);
    addNoise(out, rng, 0.01f, Biquad::make(Kind::Bandpass, rng.range(3000, 4200), 1.0f), 0.3f, 0.004f, 0.025f);
    addTone(out, 0, rng.range(75, 95), 0.6f, 0.003f, 0.03f);
    return finishStep(std::move(out), rng, 0.5f, 4500);
}

// Common to all footsteps: the foot lands (soft, deep pressure – heel, then ball shortly after)
void addFootfall(std::vector<float>& out, Rng& rng, float amp, float lowpass) {
    addNoise(out, rng, 0, Biquad::make(Kind::Lowpass, lowpass, 0.7f), amp, 0.004f, 0.025f);
    addNoise(out, rng, rng.range(0.035f, 0.055f), Biquad::make(Kind::Lowpass, lowpass * 1.3f, 0.7f), amp * 0.6f, 0.004f,
             0.02f);
}

// Many short cracks within a time window (leaves, gravel, snow): count grains, band around f Hz
void addGrains(std::vector<float>& out, Rng& rng, float from, float to, int count, float f, float spread, float q,
               float amp, float decay) {
    for (int k = 0; k < count; ++k) {
        const float at = rng.range(from, to);
        const float fade = 1.0f - 0.6f * (at - from) / std::max(to - from, 1e-3f);
        // Q at most 1.2: narrower bands sound like little bells (metallic)
        addNoise(out, rng, at, Biquad::make(Kind::Bandpass, f * rng.range(1.0f - spread, 1.0f + spread), std::min(q, 1.2f)),
                 amp * fade * rng.range(0.5f, 1.0f), 0.001f, decay);
    }
}

// Felling floor: dry leaves crackle underfoot, plus soft ground
std::vector<float> stepLeaves(Rng& rng) {
    auto out = silence(0.3f);
    addFootfall(out, rng, 0.9f, 500);
    addGrains(out, rng, 0.0f, 0.12f, 26, 3200, 0.45f, 1.5f, 0.45f, 0.006f);
    addNoise(out, rng, 0.01f, Biquad::make(Kind::Bandpass, 1800, 0.8f), 0.35f, 0.01f, 0.05f);
    return finishStep(std::move(out), rng, 0.5f, 5000);
}

// Earth: dull, hardly any highs, a little crumbling
std::vector<float> stepDirt(Rng& rng) {
    auto out = silence(0.22f);
    addFootfall(out, rng, 1.4f, 650);
    addTone(out, 0, rng.range(70, 90), 0.35f, 0.003f, 0.03f);
    addGrains(out, rng, 0.0f, 0.06f, 6, 1500, 0.3f, 1.2f, 0.25f, 0.005f);
    return finishStep(std::move(out), rng, 0.75f, 3500);
}

// Scree and gravel: pebbles crunch and roll (many bright, hard grains)
std::vector<float> stepGravel(Rng& rng) {
    auto out = silence(0.3f);
    addFootfall(out, rng, 0.8f, 700);
    addGrains(out, rng, 0.0f, 0.14f, 40, 4200, 0.4f, 3.0f, 0.5f, 0.004f);
    addGrains(out, rng, 0.02f, 0.1f, 10, 1800, 0.3f, 4.0f, 0.4f, 0.008f); // larger stones, deeper
    addTone(out, 0, rng.range(80, 100), 0.2f, 0.003f, 0.025f);
    return finishStep(std::move(out), rng, 0.5f, 5500);
}

// Rock: hard, short step of the sole on stone (a little ring in the stone), hardly any rustling
std::vector<float> stepRock(Rng& rng) {
    auto out = silence(0.2f);
    addNoise(out, rng, 0, Biquad::make(Kind::Bandpass, rng.range(1200, 1800), 0.8f), 0.8f, 0.001f, 0.012f);
    addNoise(out, rng, 0, Biquad::make(Kind::Lowpass, 900, 0.7f), 1.1f, 0.001f, 0.02f);
    addTone(out, 0, rng.range(90, 120), 0.15f, 0.001f, 0.02f); // weight of the heel
    addNoise(out, rng, rng.range(0.03f, 0.05f), Biquad::make(Kind::Bandpass, rng.range(1500, 2200), 0.8f), 0.3f, 0.001f,
             0.01f);
    addGrains(out, rng, 0.0f, 0.04f, 4, 5000, 0.3f, 3.0f, 0.2f, 0.003f); // some sand
    return finishStep(std::move(out), rng, 0.7f, 5000);
}

// A blow on stone: modal synthesis as for the axe, but stone is hard and rings a little - higher, narrower modes that
// still die within some hundredths of a second (narrow and long would sound like a bell), a very short bright crack of
// the impact, then grit and small chips that trickle down
std::vector<float> strikeStone(Rng& rng) {
    auto out = silence(0.35f);
    const float pitch = rng.range(0.9f, 1.12f);
    std::vector<float> strike(out.size(), 0.0f);
    for (size_t i = 0; i < (size_t)(0.0015f * kRate); ++i) strike[i] = rng.noise() * (1.0f - timeOf(i) / 0.0015f);
    struct Mode {
        float f, q, gain;
    };
    const Mode modes[] = {{620, 14, 0.8f}, {1350, 16, 1.0f}, {2280, 14, 0.7f}, {3350, 10, 0.45f}, {4700, 8, 0.25f}};
    for (const Mode& m : modes) {
        Biquad res = Biquad::make(Kind::Bandpass, m.f * pitch * rng.range(0.96f, 1.04f), m.q);
        for (size_t i = 0; i < out.size(); ++i) out[i] += res(strike[i]) * m.gain * 30.0f;
    }
    addNoise(out, rng, 0, Biquad::make(Kind::Highpass, 4000, 0.7f), 0.7f, 0.0002f, 0.002f); // the crack of the impact
    addNoise(out, rng, 0, Biquad::make(Kind::Lowpass, 700, 0.7f), 0.6f, 0.0008f, 0.015f);   // the weight of the blow
    addGrains(out, rng, 0.02f, 0.22f, 14, 3600, 0.4f, 3.0f, 0.3f, 0.004f);                  // grit falling
    addGrains(out, rng, 0.04f, 0.18f, 4, 1700, 0.3f, 3.0f, 0.25f, 0.007f);                  // a few chips, deeper
    soften(out, 9000);
    return finish(out, 0.85f);
}

// A blow into earth: dull, the highs damped - a thump into the mass and crumbs that fall after it
std::vector<float> digEarth(Rng& rng) {
    auto out = silence(0.3f);
    addNoise(out, rng, 0, Biquad::make(Kind::Lowpass, 450, 0.7f), 1.6f, 0.002f, 0.035f);
    addTone(out, 0, rng.range(65, 85), 0.45f, 0.002f, 0.04f);
    addNoise(out, rng, 0.003f, Biquad::make(Kind::Bandpass, rng.range(900, 1300), 0.8f), 0.35f, 0.003f, 0.03f);
    addGrains(out, rng, 0.02f, 0.2f, 12, 1400, 0.35f, 1.2f, 0.3f, 0.006f);
    soften(out, 3200);
    return finish(out, 0.8f);
}

// Snow: muffled, squeaking crunch that grows with the weight
std::vector<float> stepSnow(Rng& rng) {
    auto out = silence(0.32f);
    addFootfall(out, rng, 0.6f, 400);
    addGrains(out, rng, 0.0f, 0.18f, 45, 1300, 0.45f, 1.0f, 0.45f, 0.006f);
    addNoise(out, rng, 0.0f, Biquad::make(Kind::Bandpass, 900, 1.0f), 0.3f, 0.06f, 0.06f);
    return finishStep(std::move(out), rng, 0.45f, 4500);
}

// Mud: the foot sinks in and smacks when pulled out (suction: falling tone through noise)
std::vector<float> stepMud(Rng& rng) {
    auto out = silence(0.35f);
    addFootfall(out, rng, 1.2f, 450);
    Biquad suck;
    const float start = rng.range(0.08f, 0.12f), length = rng.range(0.1f, 0.14f);
    for (size_t i = (size_t)(start * kRate); i < out.size(); ++i) {
        const float t = (timeOf(i) - start) / length;
        if (t > 1.0f) break;
        if (i % 16 == 0) suck.set(Kind::Bandpass, 900.0f - 600.0f * t, 4.0f);
        out[i] += suck(rng.noise()) * std::sin(kPi * t) * 1.4f;
    }
    return finishStep(std::move(out), rng, 0.45f, 3500);
}

// Shallow water: splash (bright noise) and a few drops with rising pitch
std::vector<float> stepWater(Rng& rng) {
    auto out = silence(0.4f);
    addNoise(out, rng, 0, Biquad::make(Kind::Bandpass, rng.range(1200, 1800), 0.6f), 1.0f, 0.004f, 0.07f);
    addNoise(out, rng, 0, Biquad::make(Kind::Lowpass, 500, 0.7f), 0.6f, 0.003f, 0.04f);
    for (int k = 0; k < 6; ++k) {
        const float at = rng.range(0.02f, 0.25f), f = rng.range(450, 1000);
        float phase = 0;
        for (size_t i = (size_t)(at * kRate); i < out.size(); ++i) {
            const float t = timeOf(i) - at;
            if (t > 0.05f) break;
            out[i] += 0.1f * std::sin(phase) * envelope(t, 0.002f, 0.01f);
            phase += 2.0f * kPi * f * (1.0f + t * 12.0f) / kRate; // bubble: tone rises
        }
    }
    return finishStep(std::move(out), rng, 0.5f, 5500);
}

// Wood (trunk, stump, building pieces): hollow knock – short, damped wood resonances
std::vector<float> stepWood(Rng& rng) {
    auto out = silence(0.22f);
    std::vector<float> strike(out.size(), 0.0f);
    for (size_t i = 0; i < (size_t)(0.004f * kRate); ++i) strike[i] = rng.noise() * (1.0f - timeOf(i) / 0.004f);
    const float pitch = rng.range(0.9f, 1.1f);
    const float modes[][3] = {{160, 5, 1.0f}, {370, 4.5f, 0.7f}, {720, 3.5f, 0.35f}, {1300, 2.5f, 0.15f}};
    for (const auto& m : modes) {
        Biquad res = Biquad::make(Kind::Bandpass, m[0] * pitch, m[1]);
        for (size_t i = 0; i < out.size(); ++i) out[i] += res(strike[i]) * m[2] * 30.0f;
    }
    addFootfall(out, rng, 0.5f, 600);
    return finishStep(std::move(out), rng, 0.75f, 4000);
}

// Jump-off: fabric and gear move, a short exhale (GameAudio adds the ground sound)
std::vector<float> jump(Rng& rng) {
    auto out = silence(0.3f);
    addNoise(out, rng, 0.0f, Biquad::make(Kind::Bandpass, rng.range(900, 1400), 0.8f), 0.8f, 0.03f, 0.07f);
    addNoise(out, rng, 0.02f, Biquad::make(Kind::Lowpass, 700, 0.7f), 1.2f, 0.04f, 0.08f);
    return finish(out, 0.4f);
}

// Landing: dull step with both feet
std::vector<float> land(Rng& rng) {
    auto out = silence(0.3f);
    addTone(out, 0, rng.range(60, 72), 1.0f, 0.002f, 0.07f);
    addNoise(out, rng, 0, Biquad::make(Kind::Lowpass, 500, 0.7f), 1.5f, 0.002f, 0.05f);
    addNoise(out, rng, 0.005f, Biquad::make(Kind::Bandpass, 2600, 0.7f), 0.8f, 0.004f, 0.07f);
    return finish(out, 0.65f);
}

// Hit: blow into the body, short tear of the blade, crunch
std::vector<float> hit(Rng& rng) {
    auto out = silence(0.32f);
    addTone(out, 0, rng.range(95, 125), 1.0f, 0.001f, 0.06f);
    addNoise(out, rng, 0, Biquad::make(Kind::Lowpass, 1400, 0.7f), 1.6f, 0.001f, 0.035f);
    addNoise(out, rng, 0, Biquad::make(Kind::Highpass, 3200, 0.7f), 0.6f, 0.0005f, 0.014f);
    addNoise(out, rng, 0.005f, Biquad::make(Kind::Bandpass, rng.range(500, 750), 2.0f), 2.0f, 0.002f, 0.03f);
    return finish(out, 0.9f);
}

// Death: the figure slumps – knees, then the body on the ground, rustling in the grass
std::vector<float> death(Rng& rng) {
    auto out = silence(1.1f);
    const float second = rng.range(0.3f, 0.42f);
    addTone(out, 0, 80, 0.6f, 0.002f, 0.07f);
    addTone(out, second, rng.range(52, 62), 1.0f, 0.003f, 0.14f);
    addNoise(out, rng, second, Biquad::make(Kind::Lowpass, 400, 0.7f), 1.8f, 0.003f, 0.1f);
    addNoise(out, rng, second, Biquad::make(Kind::Bandpass, 2500, 0.6f), 0.7f, 0.01f, 0.25f);
    return finish(out, 0.85f);
}

// Click: short, damped wooden sound (matching the leather and wood of the UI)
std::vector<float> uiClick(Rng& rng) {
    auto out = silence(0.06f);
    addTone(out, 0, 620, 1.0f, 0.0005f, 0.012f);
    addTone(out, 0, 1430, 0.5f, 0.0005f, 0.006f);
    addNoise(out, rng, 0, Biquad::make(Kind::Highpass, 3000, 0.7f), 0.3f, 0.0002f, 0.002f);
    return finish(out, 0.3f);
}

std::vector<float> uiHover(Rng&) {
    auto out = silence(0.035f);
    addTone(out, 0, 1900, 1.0f, 0.0008f, 0.006f);
    return finish(out, 0.08f);
}

// Bird call: 2-5 short whistles with a pitch arc and slight tremolo
std::vector<float> bird(Rng& rng) {
    const int notes = 2 + (int)(rng.uniform() * 4.0f);
    const float base = rng.range(2600, 4000);
    auto out = silence(1.0f);
    float t0 = 0.01f, phase = 0;
    for (int n = 0; n < notes && t0 < 0.85f; ++n) {
        const float length = rng.range(0.05f, 0.12f);
        const float from = base * rng.range(0.85f, 1.1f), to = from * rng.range(0.7f, 1.4f);
        for (size_t i = (size_t)(t0 * kRate); i < (size_t)((t0 + length) * kRate) && i < out.size(); ++i) {
            const float x = (timeOf(i) - t0) / length;
            const float f = from + (to - from) * x + 120.0f * std::sin(x * 40.0f);
            phase += 2.0f * kPi * f / kRate;
            out[i] += std::sin(phase) * std::sin(kPi * x) * (0.8f + 0.2f * std::sin(x * 90.0f));
        }
        t0 += length + rng.range(0.02f, 0.08f);
    }
    out.resize(std::min(out.size(), (size_t)((t0 + 0.02f) * kRate)));
    return finish(out, 0.35f);
}

// Splash: an air bubble (tone rises quickly, decays fast) and some water noise
std::vector<float> waterLap(Rng& rng) {
    auto out = silence(0.3f);
    const float f0 = rng.range(380, 750);
    float phase = 0;
    for (size_t i = 0; i < out.size(); ++i) {
        const float t = timeOf(i);
        phase += 2.0f * kPi * f0 * (1.0f + 4.0f * t) / kRate;
        out[i] = std::sin(phase) * envelope(t, 0.002f, 0.035f);
    }
    addNoise(out, rng, 0, Biquad::make(Kind::Lowpass, 700, 0.7f), 1.2f, 0.01f, 0.07f);
    return finish(out, 0.3f);
}

// Owl call (like a tawny owl): a long, soft "hoo", a pause, then a quavering "hoo-hoo-hooo". Deep fundamental with an
// overtone, a soft breath; the pitch drops a little at the end of each syllable
std::vector<float> owl(Rng& rng) {
    const float base = rng.range(380, 460);
    auto out = silence(2.6f);
    float phase = 0;
    auto hoot = [&](float start, float length, float pitch, float amp, float wobble) {
        for (size_t i = (size_t)(start * kRate); i < (size_t)((start + length) * kRate) && i < out.size(); ++i) {
            const float x = (timeOf(i) - start) / length;
            const float f = base * pitch * (1.0f - 0.08f * x * x) * (1.0f + wobble * std::sin(x * 2.0f * kPi * 9.0f));
            phase += 2.0f * kPi * f / kRate;
            const float env = smoothstep(0.0f, 0.15f, x) * (1.0f - smoothstep(0.6f, 1.0f, x));
            out[i] += amp * env * (std::sin(phase) + 0.18f * std::sin(2.0f * phase));
        }
        addNoise(out, rng, start, Biquad::make(Kind::Bandpass, base * pitch * 2.0f, 1.2f), 0.06f * amp, length * 0.2f,
                 length * 0.5f);
    };
    hoot(0.02f, 0.75f, 1.0f, 1.0f, 0.0f);
    const float second = rng.range(1.1f, 1.35f);
    hoot(second, 0.14f, 1.05f, 0.6f, 0.0f);
    hoot(second + 0.2f, 0.14f, 1.02f, 0.6f, 0.0f);
    hoot(second + 0.4f, 0.75f, 1.0f, 0.85f, 0.025f);
    return finish(out, 0.45f);
}

// Frog croak: rapid sequence of short pulses (vocal sac), shaped by a band-pass – sounds rasping. 2-4 croaks in a row
std::vector<float> frog(Rng& rng) {
    const int croaks = 2 + (int)(rng.uniform() * 3.0f);
    const float rate = rng.range(28, 45), formant = rng.range(500, 900);
    auto pulses = silence(1.8f);
    float t0 = 0.01f;
    for (int c = 0; c < croaks && t0 < 1.4f; ++c) {
        const float length = rng.range(0.12f, 0.22f);
        for (float t = t0; t < t0 + length; t += 1.0f / rate) {
            const size_t i = (size_t)(t * kRate);
            const float x = (t - t0) / length;
            if (i < pulses.size()) pulses[i] = std::sin(kPi * x); // one pulse per period
        }
        t0 += length + rng.range(0.08f, 0.2f);
    }
    // Send the pulses through two resonances (throat)
    auto out = silence(1.8f);
    Biquad low = Biquad::make(Kind::Bandpass, formant, 6.0f), high = Biquad::make(Kind::Bandpass, formant * 2.3f, 5.0f);
    for (size_t i = 0; i < out.size(); ++i) out[i] = low(pulses[i]) + 0.4f * high(pulses[i]);
    out.resize(std::min(out.size(), (size_t)((t0 + 0.1f) * kRate)));
    return finish(out, 0.3f);
}

// Loop: trim the piece raw (loop + overlap seconds) so that its end flows seamlessly into its start
std::vector<float> seamlessLoop(const std::vector<float>& raw, float loop, float overlap) {
    const size_t length = (size_t)(loop * kRate), fade = (size_t)(overlap * kRate);
    std::vector<float> out(raw.begin(), raw.begin() + (std::ptrdiff_t)length);
    for (size_t i = 0; i < fade; ++i) { // the start mixes with what would follow after the end
        const float x = (float)i / (float)fade;
        out[i] = out[i] * std::sqrt(x) + raw[length + i] * std::sqrt(1.0f - x);
    }
    return out;
}

// Storm: howling wind – narrow bands that slowly glide up and down in pitch, plus hiss. 10 s long, seamlessly
// repeatable; the game sets the volume by wind strength (GameAudio)
// Crickets: several animals, each chirps at its own rate and pitch (4-5 kHz). One chirp = 3-4 short pulses of the tone
// in quick succession. 8 s, seamless; the game sets the volume by time of day
std::vector<float> crickets(Rng& rng) {
    const float loop = 8.0f, overlap = 1.0f;
    auto raw = silence(loop + overlap);
    for (int k = 0; k < 7; ++k) {
        const float f = rng.range(4200, 5200), every = rng.range(0.45f, 0.9f), amp = rng.range(0.25f, 1.0f);
        const int pulseCount = 3 + (int)(rng.uniform() * 2.0f);
        float phase = rng.uniform() * 2.0f * kPi;
        for (float t = rng.uniform() * every; t < loop + overlap; t += every * rng.range(0.95f, 1.05f)) {
            for (int p = 0; p < pulseCount; ++p) {
                const float start = t + (float)p * 0.028f, length = 0.018f;
                for (size_t i = (size_t)(start * kRate); i < (size_t)((start + length) * kRate) && i < raw.size(); ++i) {
                    const float x = (timeOf(i) - start) / length;
                    raw[i] += amp * std::sin(kPi * x) * std::sin(phase + 2.0f * kPi * f * timeOf(i));
                }
            }
        }
    }
    return finish(seamlessLoop(raw, loop, overlap), 0.35f);
}

// Bring the peak level to peak without fading the end out (a short loop that must close without a gap)
std::vector<float> leveled(std::vector<float> out, float peak) {
    float mean = 0, max = 1e-6f;
    for (float v : out) mean += v;
    mean /= (float)std::max<size_t>(out.size(), 1);
    for (float& v : out) {
        v -= mean;
        max = std::max(max, std::abs(v));
    }
    for (float& v : out) v *= peak / max;
    return out;
}

// Engine of a vehicle: one pulse per firing – a sharp rise, a soft decay –, the cylinders a little uneven, plus the
// tone of the firing rate and half of it and some rasp. Half a second with a whole number of firings, so it repeats
// without a seam at any pitch; the game shifts the pitch with the speed (GameAudio::trackVehicles)
std::vector<float> engine(Rng& rng) {
    const float loop = 0.5f, fire = 56.0f; // firings per second at pitch 1: 28 in the loop
    const size_t count = (size_t)(loop * kRate);
    std::vector<float> out(count);
    Biquad body = Biquad::make(Kind::Lowpass, 620, 0.8f), growl = Biquad::make(Kind::Bandpass, 230, 2.0f);
    for (int pass = 0; pass < 2; ++pass) // (the second time around the filters have settled: the loop closes)
        for (size_t i = 0; i < count; ++i) {
            const float t = timeOf(i), x = fire * t, phase = x - std::floor(x);
            const int   cylinder = (int)std::floor(x) % 4;
            const float strength = cylinder == 1 ? 0.72f : cylinder == 3 ? 0.86f : 1.0f;
            const float pulse = (1.0f - std::exp(-phase * 40.0f)) * std::exp(-phase * 4.5f) * strength;
            const float tone = 0.35f * std::sin(2.0f * kPi * fire * t) + 0.22f * std::sin(kPi * fire * t);
            const float v = pulse + tone + 0.2f * rng.noise() * pulse;
            out[i] = body(v) + 0.6f * growl(v);
        }
    return leveled(std::move(out), 0.6f);
}

// Tires sliding sideways: a hissing band of noise with a howl in it that flutters a little. Seamless; the game sets
// the volume by how fast the vehicle slides
std::vector<float> skid(Rng& rng) {
    const float loop = 1.2f, overlap = 0.3f;
    auto raw = silence(loop + overlap);
    Biquad hiss = Biquad::make(Kind::Bandpass, 1500, 2.5f), howl = Biquad::make(Kind::Bandpass, 880, 9.0f);
    Biquad low = Biquad::make(Kind::Highpass, 400, 0.7f);
    for (size_t i = 0; i < raw.size(); ++i) {
        const float t = timeOf(i), n = rng.noise();
        const float flutter = 1.0f + 0.22f * std::sin(2.0f * kPi * 11.0f * t) + 0.12f * std::sin(2.0f * kPi * 3.4f * t);
        raw[i] = low(hiss(n) + 1.6f * howl(n)) * flutter;
    }
    return leveled(seamlessLoop(raw, loop, overlap), 0.5f);
}

std::vector<float> storm(Rng& rng) {
    const float loop = 10.0f, overlap = 1.5f;
    auto raw = silence(loop + overlap);
    Biquad howlA = Biquad::make(Kind::Bandpass, 500, 6.0f), howlB = Biquad::make(Kind::Bandpass, 800, 5.0f);
    Biquad hiss = Biquad::make(Kind::Highpass, 2500, 0.7f), body = Biquad::make(Kind::Lowpass, 600, 0.6f);
    for (size_t i = 0; i < raw.size(); ++i) {
        const float t = timeOf(i);
        const float swell = 0.6f + 0.25f * std::sin(t * 0.63f + 0.5f) + 0.15f * std::sin(t * 1.7f + 1.3f);
        if (i % 64 == 0) {
            howlA.set(Kind::Bandpass, 420 + 220 * std::sin(t * 0.41f) + 80 * std::sin(t * 1.13f), 6.0f);
            howlB.set(Kind::Bandpass, 760 + 260 * std::sin(t * 0.29f + 2.0f), 5.0f);
        }
        const float n = rng.noise();
        raw[i] = (howlA(n) * 1.6f + howlB(n) * 1.0f) * swell * swell + hiss(n) * 0.18f * swell + body(n) * 0.9f * swell;
    }
    return finish(seamlessLoop(raw, loop, overlap), 0.5f);
}

// Rustling leaves: bright, fluttering noise of many leaves (fast, irregular volume), 8 s long, seamless
std::vector<float> rustle(Rng& rng) {
    const float loop = 8.0f, overlap = 1.0f;
    auto raw = silence(loop + overlap);
    Biquad high = Biquad::make(Kind::Highpass, 1800, 0.7f), top = Biquad::make(Kind::Lowpass, 7000, 0.7f);
    Biquad flutterLp = Biquad::make(Kind::Lowpass, 14, 0.7f); // slow noise = fluttering of the leaves
    for (size_t i = 0; i < raw.size(); ++i) {
        const float t = timeOf(i);
        const float flutter = std::max(0.0f, 0.5f + 35.0f * flutterLp(rng.noise()));
        const float swell = 0.65f + 0.35f * std::sin(t * 0.9f + 0.7f) * std::sin(t * 0.37f);
        raw[i] = top(high(rng.noise())) * flutter * swell;
    }
    return finish(seamlessLoop(raw, loop, overlap), 0.4f);
}

// Wind: deep noise with slow gusts, 12 s long and seamlessly repeatable (end crossfaded into the start)
std::vector<float> wind(Rng& rng) {
    const float loop = 12.0f, overlap = 1.5f;
    auto raw = silence(loop + overlap);
    Biquad low = Biquad::make(Kind::Lowpass, 380, 0.6f);
    Biquad whistle = Biquad::make(Kind::Bandpass, 900, 0.8f);
    for (size_t i = 0; i < raw.size(); ++i) {
        const float t = timeOf(i);
        const float gust = 0.55f + 0.25f * std::sin(t * 0.52f + 1.0f) + 0.15f * std::sin(t * 1.31f) +
                           0.05f * std::sin(t * 2.9f + 2.0f);
        const float n = rng.noise();
        if (i % 64 == 0) whistle.set(Kind::Bandpass, 700 + 500 * gust, 1.2f);
        raw[i] = low(n) * 1.6f * gust + whistle(n) * 0.25f * gust * gust;
    }
    return finish(seamlessLoop(raw, loop, overlap), 0.5f);
}

// Rain: a soft hiss of many far drops (noise between 500 Hz and 6 kHz, swelling slowly) and the ticks of near ones
// (a few hundred per second, each a bright click of a few ms), 8 s long, seamless
std::vector<float> rain(Rng& rng) {
    const float loop = 8.0f, overlap = 1.0f;
    auto raw = silence(loop + overlap);
    Biquad high = Biquad::make(Kind::Highpass, 500, 0.6f), top = Biquad::make(Kind::Lowpass, 6000, 0.6f);
    for (size_t i = 0; i < raw.size(); ++i) {
        const float t = timeOf(i);
        const float swell = 0.8f + 0.12f * std::sin(t * 0.7f + 0.4f) + 0.08f * std::sin(t * 1.9f);
        raw[i] = top(high(rng.noise())) * swell;
    }
    // (each tick only over its own few ms: addNoise would run every one to the end of the loop)
    for (float t = 0; t < loop + overlap; t += rng.range(0.0005f, 0.006f)) {
        Biquad tick = Biquad::make(Kind::Bandpass, rng.range(2500, 7000), 2.0f);
        const float amp = rng.range(0.3f, 1.4f), decay = rng.range(0.002f, 0.006f);
        const size_t start = (size_t)(t * kRate), end = std::min(raw.size(), start + (size_t)(decay * 8.0f * kRate));
        for (size_t i = start; i < end; ++i) raw[i] += amp * tick(rng.noise()) * envelope(timeOf(i) - t, 0.0003f, decay);
    }
    return finish(seamlessLoop(raw, loop, overlap), 0.45f);
}

} // namespace

std::vector<float> synthesizeSound(Sound sound, int variant) {
    Rng rng((uint32_t)sound * 1000u + (uint32_t)variant + 1u);
    switch (sound) {
    case Sound::AxeWood: return axeWood(rng);
    case Sound::Swing: return swing(rng);
    case Sound::TreeCreak: return treeCreak(rng);
    case Sound::TreeCrash: return treeCrash(rng);
    case Sound::Step: return step(rng);
    case Sound::Jump: return jump(rng);
    case Sound::Land: return land(rng);
    case Sound::Hit: return hit(rng);
    case Sound::Death: return death(rng);
    case Sound::UiClick: return uiClick(rng);
    case Sound::UiHover: return uiHover(rng);
    case Sound::Bird: return bird(rng);
    case Sound::WaterLap: return waterLap(rng);
    case Sound::Wind: return wind(rng);
    case Sound::Storm: return storm(rng);
    case Sound::Rustle: return rustle(rng);
    case Sound::Crickets: return crickets(rng);
    case Sound::Owl: return owl(rng);
    case Sound::Frog: return frog(rng);
    case Sound::StepLeaves: return stepLeaves(rng);
    case Sound::StepDirt: return stepDirt(rng);
    case Sound::StepGravel: return stepGravel(rng);
    case Sound::StepRock: return stepRock(rng);
    case Sound::StepSnow: return stepSnow(rng);
    case Sound::StepMud: return stepMud(rng);
    case Sound::StepWater: return stepWater(rng);
    case Sound::StepWood: return stepWood(rng);
    case Sound::Engine: return engine(rng);
    case Sound::Skid: return skid(rng);
    case Sound::StrikeStone: return strikeStone(rng);
    case Sound::DigEarth: return digEarth(rng);
    case Sound::Rain: return rain(rng);
    case Sound::Count: break;
    }
    return {};
}
