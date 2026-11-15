// Prozedurale Klänge: alles aus Rauschen, Filtern, abklingenden Sinustönen und Hüllkurven.
// Ziel ist kein Fotorealismus, sondern derselbe Stil wie die Optik: kräftig, klar, etwas überzeichnet.
// Jede Abwandlung (variant) nutzt einen eigenen Zufalls-Seed und leicht andere Tonhöhen – deterministisch,
// damit alle Spieler dasselbe hören.
#include "audio/SoundBank.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "platform/AudioDevice.h"

namespace {

constexpr float kRate = (float)AudioDevice::kSampleRate;

// ---------------------------------------------------------------------------
// Bausteine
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
    float noise() { return uniform() * 2.0f - 1.0f; }           // weißes Rauschen -1..1
    float range(float lo, float hi) { return lo + (hi - lo) * uniform(); }
};

// Biquad-Filter (Formeln nach R. Bristow-Johnson, "Audio EQ Cookbook"); fc in Hz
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
        case Kind::Bandpass: b0 = alpha; b1 = 0; b2 = -alpha; break; // Spitze 0 dB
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

// Hüllkurve: linear an in attack s, dann exponentiell ab (decay = Zeit bis auf 1/e)
float envelope(float t, float attack, float decay) {
    if (t < 0) return 0;
    return t < attack ? t / attack : std::exp(-(t - attack) / decay);
}

// Abklingender Sinus bei start s, Frequenz f Hz
void addTone(std::vector<float>& out, float start, float f, float amp, float attack, float decay) {
    float phase = 0;
    for (size_t i = (size_t)(start * kRate); i < out.size(); ++i) {
        const float t = timeOf(i) - start;
        out[i] += amp * std::sin(phase) * envelope(t, attack, decay);
        phase += 2.0f * kPi * f / kRate;
    }
}

// Gefiltertes Rauschen ab start s
void addNoise(std::vector<float>& out, Rng& rng, float start, Biquad filter, float amp, float attack, float decay) {
    for (size_t i = (size_t)(start * kRate); i < out.size(); ++i) {
        const float t = timeOf(i) - start;
        out[i] += amp * filter(rng.noise()) * envelope(t, attack, decay);
    }
}

// Kurzes Knacken (Ast bricht, Holzfaser reißt)
void addCrack(std::vector<float>& out, Rng& rng, float start, float amp) {
    addNoise(out, rng, start, Biquad::make(Kind::Highpass, rng.range(1500, 3500), 0.8f), amp, 0.0005f, 0.004f);
    addTone(out, start, rng.range(400, 900), amp * 0.15f, 0.0005f, 0.006f);
}

// Weich nach oben begrenzen (Holz, Erde und Laub zischen nicht): einpoliger Tiefpass zweimal
void soften(std::vector<float>& out, float fc) {
    Biquad a = Biquad::make(Kind::Lowpass, fc, 0.7f), b = Biquad::make(Kind::Lowpass, fc, 0.7f);
    for (float& v : out) v = b(a(v));
}

// Spitzenpegel auf peak bringen und die letzten Millisekunden ausblenden (kein Knacken am Ende)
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
// Klänge
// ---------------------------------------------------------------------------

// Axt in Holz: ein dumpfes "Tock" statt eines klingenden Tons. Holz dämpft stark – seine Eigenschwingungen liegen
// unharmonisch und klingen in wenigen Hundertstelsekunden ab. Daher Modalsynthese: ein kurzer Rauschstoß (die Klinge
// schlägt ein) regt einige Resonatoren mit niedriger Güte an; dazu ein tiefer Schlag in die Masse des Stamms, der
// harte Anschlag und Fasern, die nach dem Eindringen noch kurz knistern und reißen
std::vector<float> axeWood(Rng& rng) {
    auto out = silence(0.3f);
    const float pitch = rng.range(0.92f, 1.1f);
    // Anregung: 3 ms Rauschen, scharf abfallend
    std::vector<float> strike(out.size(), 0.0f);
    for (size_t i = 0; i < (size_t)(0.003f * kRate); ++i) strike[i] = rng.noise() * (1.0f - timeOf(i) / 0.003f);
    // Holzkörper: unharmonische Eigenfrequenzen (Hz), Güte und Lautstärke – tief und dumpf, die hohen schwach
    struct Mode {
        float f, q, gain;
    };
    const Mode modes[] = {{230, 12, 1.0f}, {480, 10, 0.8f}, {820, 8, 0.55f}, {1270, 6, 0.35f}, {2050, 4, 0.2f}};
    for (const Mode& m : modes) {
        Biquad res = Biquad::make(Kind::Bandpass, m.f * pitch * rng.range(0.95f, 1.05f), m.q);
        for (size_t i = 0; i < out.size(); ++i) out[i] += res(strike[i]) * m.gain * 40.0f;
    }
    // Masse des Stamms: tiefer, kurzer Schlag mit fallender Tonhöhe
    float phase = 0;
    for (size_t i = 0; i < out.size(); ++i) {
        const float t = timeOf(i);
        out[i] += 0.07f * std::sin(phase) * envelope(t, 0.001f, 0.03f);
        phase += 2.0f * kPi * (95.0f + 60.0f * std::exp(-t / 0.015f)) * pitch / kRate;
    }
    // Harter Anschlag der Schneide (sehr kurz, hell)
    addNoise(out, rng, 0, Biquad::make(Kind::Highpass, 3000, 0.7f), 0.5f, 0.0002f, 0.0025f);
    // Dumpfes Rauschen im Körper ("chunk")
    addNoise(out, rng, 0, Biquad::make(Kind::Bandpass, 600 * pitch, 0.9f), 0.7f, 0.001f, 0.03f);
    // Fasern: einige winzige Knackser in den ersten 70 ms, leiser werdend
    for (int k = 0; k < 5; ++k) {
        const float at = rng.range(0.008f, 0.07f);
        addNoise(out, rng, at, Biquad::make(Kind::Bandpass, rng.range(2200, 4200), 2.0f), 0.25f * (1.0f - at / 0.08f),
                 0.0003f, 0.003f);
    }
    // Weich nach oben begrenzen: Holz klingt nicht hell
    Biquad soften = Biquad::make(Kind::Lowpass, 5000, 0.7f);
    for (float& v : out) v = soften(v);
    return finish(out, 0.9f);
}

// Schwung: Rauschen durch ein Bandpass, dessen Mitte mit der Geschwindigkeit der Klinge auf- und absteigt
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

// Baum beginnt zu fallen: der Stamm ächzt (Haft-Gleit-Reibung als Folge kleiner Stöße; je weiter der Spalt
// aufgeht, desto langsamer und tiefer), Fasern reißen immer dichter, dann bricht die Bruchleiste mit einem lauten
// Knall – danach rauscht die Krone durch die Luft, immer schneller
std::vector<float> treeCreak(Rng& rng) {
    const float seconds = 2.0f, snapAt = rng.range(0.85f, 1.0f);
    auto out = silence(seconds);
    // Ächzen bis zum Bruch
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
    // Fasern reißen, gegen den Bruch hin dichter und lauter
    for (int k = 0; k < 16; ++k) {
        const float at = snapAt * std::sqrt(rng.uniform());
        addCrack(out, rng, at, 0.15f + 0.3f * at / snapAt);
    }
    // Bruch: lauter Knall mit Nachsplittern und einem dumpfen Stoß durch den Stamm
    addNoise(out, rng, snapAt, Biquad::make(Kind::Highpass, 1200, 0.7f), 1.2f, 0.0005f, 0.012f);
    addNoise(out, rng, snapAt, Biquad::make(Kind::Bandpass, 700, 1.0f), 1.0f, 0.001f, 0.04f);
    addTone(out, snapAt, rng.range(85, 100), 0.25f, 0.002f, 0.06f);
    for (int k = 0; k < 6; ++k) addCrack(out, rng, snapAt + rng.range(0.005f, 0.12f), rng.range(0.3f, 0.6f));
    // Die Krone rauscht durch die Luft: Rauschen, dessen Band und Lautstärke mit dem Tempo steigen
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

// Aufprall: der Stamm schlägt dumpf auf und federt einmal nach (zweiter, kleinerer Schlag), der Boden dröhnt kurz;
// Äste brechen und das Laub rauscht noch eine Weile nach
std::vector<float> treeCrash(Rng& rng) {
    auto out = silence(2.2f);
    const float bounce = rng.range(0.22f, 0.32f);
    for (const auto& [at, amp] : {std::pair{0.0f, 1.0f}, std::pair{bounce, 0.45f}}) {
        // Schlag: tiefes Rauschen und ein Ton, der beim Aufprall nach unten rutscht
        addNoise(out, rng, at, Biquad::make(Kind::Lowpass, 220, 0.7f), 1.6f * amp, 0.003f, 0.12f);
        float phase = 0;
        for (size_t i = (size_t)(at * kRate); i < out.size(); ++i) {
            const float t = timeOf(i) - at;
            if (t > 0.6f) break;
            out[i] += amp * 0.35f * std::sin(phase) * envelope(t, 0.003f, 0.16f);
            phase += 2.0f * kPi * (45.0f + 40.0f * std::exp(-t / 0.05f)) / kRate;
        }
        // Holz des Stamms: dumpfe Eigentöne
        for (const float f : {120.0f, 260.0f, 470.0f})
            addNoise(out, rng, at, Biquad::make(Kind::Bandpass, f * rng.range(0.9f, 1.1f), 5.0f), 7.0f * amp, 0.002f,
                     0.08f);
    }
    // Laub: Rauschen, dessen Lautstärke selbst zufällig flackert (viele Blätter)
    Biquad leaves = Biquad::make(Kind::Highpass, 1500, 0.6f);
    Biquad flicker = Biquad::make(Kind::Lowpass, 25, 0.7f);
    for (size_t i = 0; i < out.size(); ++i) {
        const float t = timeOf(i);
        const float rustle = 0.5f + 6.0f * std::abs(flicker(rng.noise()));
        out[i] += leaves(rng.noise()) * rustle * envelope(t, 0.02f, 0.6f) * 0.18f;
    }
    // Äste brechen: gleich viele, dann vereinzelt
    for (int k = 0; k < 14; ++k) addCrack(out, rng, 0.9f * rng.uniform() * rng.uniform(), rng.range(0.2f, 0.55f));
    soften(out, 4000);
    return finish(out, 0.95f);
}

// Gemeinsames Ende aller Schritte – damit sie nicht wie trockene Synth-Klicks klingen: die Sohle schlurft kurz
// über den Boden, die Höhen sind gedämpft (man hört die Füße aus ~1,7 m, Kleidung und Körper schlucken). Bewusst
// ohne schmale Bänder, lange Resonanzen oder kurze Verzögerungen (Kammfilter): die klingen nach Metall
std::vector<float> finishStep(std::vector<float> out, Rng& rng, float peak, float brightness = 4500) {
    addNoise(out, rng, rng.range(0.02f, 0.04f), Biquad::make(Kind::Bandpass, rng.range(700, 1100), 0.7f), 0.25f, 0.02f,
             0.03f); // Schlurfen
    soften(out, brightness);
    return finish(out, peak);
}

// Schritt im Gras: kurzes Rascheln und ein weicher, tiefer Tritt
std::vector<float> step(Rng& rng) {
    auto out = silence(0.2f);
    addNoise(out, rng, 0, Biquad::make(Kind::Bandpass, rng.range(2000, 3200), 0.7f), 1.0f, 0.006f, 0.045f);
    addNoise(out, rng, 0.01f, Biquad::make(Kind::Bandpass, rng.range(3000, 4200), 1.0f), 0.3f, 0.004f, 0.025f);
    addTone(out, 0, rng.range(75, 95), 0.6f, 0.003f, 0.03f);
    return finishStep(std::move(out), rng, 0.5f, 4500);
}

// Gemeinsam für alle Schritte: der Fuß setzt auf (weicher, tiefer Druck – Ferse, dann Ballen kurz danach)
void addFootfall(std::vector<float>& out, Rng& rng, float amp, float lowpass) {
    addNoise(out, rng, 0, Biquad::make(Kind::Lowpass, lowpass, 0.7f), amp, 0.004f, 0.025f);
    addNoise(out, rng, rng.range(0.035f, 0.055f), Biquad::make(Kind::Lowpass, lowpass * 1.3f, 0.7f), amp * 0.6f, 0.004f,
             0.02f);
}

// Viele kurze Knackser in einem Zeitfenster (Laub, Kies, Schnee): count Körner, Band um f Hz
void addGrains(std::vector<float>& out, Rng& rng, float from, float to, int count, float f, float spread, float q,
               float amp, float decay) {
    for (int k = 0; k < count; ++k) {
        const float at = rng.range(from, to);
        const float fade = 1.0f - 0.6f * (at - from) / std::max(to - from, 1e-3f);
        // Güte höchstens 1,2: schmalere Bänder klingen wie kleine Glocken (metallisch)
        addNoise(out, rng, at, Biquad::make(Kind::Bandpass, f * rng.range(1.0f - spread, 1.0f + spread), std::min(q, 1.2f)),
                 amp * fade * rng.range(0.5f, 1.0f), 0.001f, decay);
    }
}

// Waldboden: trockenes Laub knistert unter dem Fuß, dazu weicher Grund
std::vector<float> stepLeaves(Rng& rng) {
    auto out = silence(0.3f);
    addFootfall(out, rng, 0.9f, 500);
    addGrains(out, rng, 0.0f, 0.12f, 26, 3200, 0.45f, 1.5f, 0.45f, 0.006f);
    addNoise(out, rng, 0.01f, Biquad::make(Kind::Bandpass, 1800, 0.8f), 0.35f, 0.01f, 0.05f);
    return finishStep(std::move(out), rng, 0.5f, 5000);
}

// Erde: dumpf, kaum Höhen, ein wenig Krümeln
std::vector<float> stepDirt(Rng& rng) {
    auto out = silence(0.22f);
    addFootfall(out, rng, 1.4f, 650);
    addTone(out, 0, rng.range(70, 90), 0.35f, 0.003f, 0.03f);
    addGrains(out, rng, 0.0f, 0.06f, 6, 1500, 0.3f, 1.2f, 0.25f, 0.005f);
    return finishStep(std::move(out), rng, 0.75f, 3500);
}

// Geröll und Kies: Steinchen knirschen und rollen (viele helle, harte Körner)
std::vector<float> stepGravel(Rng& rng) {
    auto out = silence(0.3f);
    addFootfall(out, rng, 0.8f, 700);
    addGrains(out, rng, 0.0f, 0.14f, 40, 4200, 0.4f, 3.0f, 0.5f, 0.004f);
    addGrains(out, rng, 0.02f, 0.1f, 10, 1800, 0.3f, 4.0f, 0.4f, 0.008f); // größere Steine, tiefer
    addTone(out, 0, rng.range(80, 100), 0.2f, 0.003f, 0.025f);
    return finishStep(std::move(out), rng, 0.5f, 5500);
}

// Fels: harter, kurzer Tritt der Sohle auf Stein (etwas Hall im Stein), kaum Rascheln
std::vector<float> stepRock(Rng& rng) {
    auto out = silence(0.2f);
    addNoise(out, rng, 0, Biquad::make(Kind::Bandpass, rng.range(1200, 1800), 0.8f), 0.8f, 0.001f, 0.012f);
    addNoise(out, rng, 0, Biquad::make(Kind::Lowpass, 900, 0.7f), 1.1f, 0.001f, 0.02f);
    addTone(out, 0, rng.range(90, 120), 0.15f, 0.001f, 0.02f); // Gewicht des Absatzes
    addNoise(out, rng, rng.range(0.03f, 0.05f), Biquad::make(Kind::Bandpass, rng.range(1500, 2200), 0.8f), 0.3f, 0.001f,
             0.01f);
    addGrains(out, rng, 0.0f, 0.04f, 4, 5000, 0.3f, 3.0f, 0.2f, 0.003f); // etwas Sand
    return finishStep(std::move(out), rng, 0.7f, 5000);
}

// Schnee: gedämpftes, quietschendes Knirschen, das mit dem Gewicht zunimmt
std::vector<float> stepSnow(Rng& rng) {
    auto out = silence(0.32f);
    addFootfall(out, rng, 0.6f, 400);
    addGrains(out, rng, 0.0f, 0.18f, 45, 1300, 0.45f, 1.0f, 0.45f, 0.006f);
    addNoise(out, rng, 0.0f, Biquad::make(Kind::Bandpass, 900, 1.0f), 0.3f, 0.06f, 0.06f);
    return finishStep(std::move(out), rng, 0.45f, 4500);
}

// Schlamm: der Fuß sinkt ein und schmatzt beim Herausziehen (Saugen: fallender Ton durch Rauschen)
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

// Seichtes Wasser: Platschen (helles Rauschen) und ein paar Tropfen mit steigender Tonhöhe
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
            phase += 2.0f * kPi * f * (1.0f + t * 12.0f) / kRate; // Blase: Ton steigt
        }
    }
    return finishStep(std::move(out), rng, 0.5f, 5500);
}

// Holz (Stamm, Stumpf, Bauteile): hohles Klopfen – kurze, gedämpfte Holzresonanzen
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

// Absprung: Stoff und Ausrüstung bewegen sich, kurzes Ausatmen (den Untergrund spielt GameAudio dazu)
std::vector<float> jump(Rng& rng) {
    auto out = silence(0.3f);
    addNoise(out, rng, 0.0f, Biquad::make(Kind::Bandpass, rng.range(900, 1400), 0.8f), 0.8f, 0.03f, 0.07f);
    addNoise(out, rng, 0.02f, Biquad::make(Kind::Lowpass, 700, 0.7f), 1.2f, 0.04f, 0.08f);
    return finish(out, 0.4f);
}

// Landung: dumpfer Tritt mit beiden Füßen
std::vector<float> land(Rng& rng) {
    auto out = silence(0.3f);
    addTone(out, 0, rng.range(60, 72), 1.0f, 0.002f, 0.07f);
    addNoise(out, rng, 0, Biquad::make(Kind::Lowpass, 500, 0.7f), 1.5f, 0.002f, 0.05f);
    addNoise(out, rng, 0.005f, Biquad::make(Kind::Bandpass, 2600, 0.7f), 0.8f, 0.004f, 0.07f);
    return finish(out, 0.65f);
}

// Treffer: Schlag in den Körper, kurzes Reißen der Klinge, Knirschen
std::vector<float> hit(Rng& rng) {
    auto out = silence(0.32f);
    addTone(out, 0, rng.range(95, 125), 1.0f, 0.001f, 0.06f);
    addNoise(out, rng, 0, Biquad::make(Kind::Lowpass, 1400, 0.7f), 1.6f, 0.001f, 0.035f);
    addNoise(out, rng, 0, Biquad::make(Kind::Highpass, 3200, 0.7f), 0.6f, 0.0005f, 0.014f);
    addNoise(out, rng, 0.005f, Biquad::make(Kind::Bandpass, rng.range(500, 750), 2.0f), 2.0f, 0.002f, 0.03f);
    return finish(out, 0.9f);
}

// Tod: Figur sackt zusammen – Knie, dann Körper auf dem Boden, Rascheln im Gras
std::vector<float> death(Rng& rng) {
    auto out = silence(1.1f);
    const float second = rng.range(0.3f, 0.42f);
    addTone(out, 0, 80, 0.6f, 0.002f, 0.07f);
    addTone(out, second, rng.range(52, 62), 1.0f, 0.003f, 0.14f);
    addNoise(out, rng, second, Biquad::make(Kind::Lowpass, 400, 0.7f), 1.8f, 0.003f, 0.1f);
    addNoise(out, rng, second, Biquad::make(Kind::Bandpass, 2500, 0.6f), 0.7f, 0.01f, 0.25f);
    return finish(out, 0.85f);
}

// Klick: kurzer, gedämpfter Holzklang (passend zu Leder und Holz der Oberfläche)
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

// Vogelruf: 2-5 kurze Pfiffe mit Tonhöhenbogen und leichtem Tremolo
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

// Plätschern: eine Luftblase (Ton steigt rasch an, klingt schnell ab) und etwas Wasserrauschen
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

// Eulenruf (wie ein Waldkauz): ein langes, weiches "huu", Pause, dann ein zitterndes "hu-hu-huuu". Tiefer
// Grundton mit Oberton, leises Hauchen; die Tonhöhe sinkt am Ende jeder Silbe etwas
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

// Froschquaken: schnelle Folge kurzer Stöße (Kehlsack), durch einen Bandpass geformt – klingt knarrend.
// 2-4 Quaker hintereinander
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
            if (i < pulses.size()) pulses[i] = std::sin(kPi * x); // ein Stoß je Periode
        }
        t0 += length + rng.range(0.08f, 0.2f);
    }
    // Stöße durch zwei Resonanzen (Kehle) schicken
    auto out = silence(1.8f);
    Biquad low = Biquad::make(Kind::Bandpass, formant, 6.0f), high = Biquad::make(Kind::Bandpass, formant * 2.3f, 5.0f);
    for (size_t i = 0; i < out.size(); ++i) out[i] = low(pulses[i]) + 0.4f * high(pulses[i]);
    out.resize(std::min(out.size(), (size_t)((t0 + 0.1f) * kRate)));
    return finish(out, 0.3f);
}

// Endlosschleife: das Stück raw (loop + overlap Sekunden) so kürzen, dass das Ende nahtlos in den Anfang übergeht
std::vector<float> seamlessLoop(const std::vector<float>& raw, float loop, float overlap) {
    const size_t length = (size_t)(loop * kRate), fade = (size_t)(overlap * kRate);
    std::vector<float> out(raw.begin(), raw.begin() + (std::ptrdiff_t)length);
    for (size_t i = 0; i < fade; ++i) { // Anfang mischt sich mit dem, was nach dem Ende käme
        const float x = (float)i / (float)fade;
        out[i] = out[i] * std::sqrt(x) + raw[length + i] * std::sqrt(1.0f - x);
    }
    return out;
}

// Sturm: heulender Wind – schmale Bänder, die langsam in der Tonhöhe auf- und abgleiten, dazu Zischen. 10 s lang,
// nahtlos wiederholbar; die Lautstärke regelt das Spiel nach der Windstärke (GameAudio)
// Grillen: mehrere Tiere, jedes zirpt in eigenem Takt und eigener Tonhöhe (4-5 kHz). Ein Zirpen = 3-4 kurze Pulse
// des Tons in schneller Folge. 8 s, nahtlos; die Lautstärke regelt das Spiel nach der Tageszeit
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

// Laubrauschen: helles, flatterndes Rauschen vieler Blätter (schnelle, unregelmäßige Lautstärke), 8 s lang, nahtlos
std::vector<float> rustle(Rng& rng) {
    const float loop = 8.0f, overlap = 1.0f;
    auto raw = silence(loop + overlap);
    Biquad high = Biquad::make(Kind::Highpass, 1800, 0.7f), top = Biquad::make(Kind::Lowpass, 7000, 0.7f);
    Biquad flutterLp = Biquad::make(Kind::Lowpass, 14, 0.7f); // langsames Rauschen = Flattern der Blätter
    for (size_t i = 0; i < raw.size(); ++i) {
        const float t = timeOf(i);
        const float flutter = std::max(0.0f, 0.5f + 35.0f * flutterLp(rng.noise()));
        const float swell = 0.65f + 0.35f * std::sin(t * 0.9f + 0.7f) * std::sin(t * 0.37f);
        raw[i] = top(high(rng.noise())) * flutter * swell;
    }
    return finish(seamlessLoop(raw, loop, overlap), 0.4f);
}

// Wind: tiefes Rauschen mit langsamen Böen, 12 s lang und nahtlos wiederholbar (Ende in den Anfang überblendet)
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
    case Sound::Count: break;
    }
    return {};
}
