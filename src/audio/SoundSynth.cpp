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
    addTone(out, start, rng.range(400, 900), amp * 0.4f, 0.0005f, 0.01f);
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

// Axt in Holz: harter Anschlag, hohler Holzkörper (wenige abklingende Eigentöne), etwas Faserrauschen
std::vector<float> axeWood(Rng& rng) {
    auto out = silence(0.35f);
    const float pitch = rng.range(0.9f, 1.12f);
    addNoise(out, rng, 0, Biquad::make(Kind::Highpass, 2500, 0.7f), 0.9f, 0.0003f, 0.004f);
    addTone(out, 0, 185 * pitch, 1.0f, 0.001f, 0.085f);
    addTone(out, 0, 415 * pitch, 0.55f, 0.001f, 0.05f);
    addTone(out, 0, 790 * pitch, 0.3f, 0.001f, 0.03f);
    addNoise(out, rng, 0, Biquad::make(Kind::Bandpass, 1100 * pitch, 1.2f), 1.6f, 0.001f, 0.05f);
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

// Knarzen: Haft-Gleit-Reibung im Holz als Folge kleiner Stöße mit schwankendem Abstand (60-100 Hz), dazu reißende
// Fasern, die zum Ende dichter werden – dann bricht der Stamm
std::vector<float> treeCreak(Rng& rng) {
    const float seconds = 1.5f;
    auto out = silence(seconds);
    std::vector<float> pulses(out.size(), 0.0f);
    float next = 0.05f;
    while (next < seconds - 0.2f) {
        const float t = next / seconds;
        const float rate = 60.0f + 35.0f * std::sin(t * 5.0f + rng.range(0, 1)) + rng.range(-8, 8);
        pulses[(size_t)(next * kRate)] = 1.0f;
        next += 1.0f / rate;
    }
    Biquad body1 = Biquad::make(Kind::Bandpass, rng.range(300, 380), 3.0f);
    Biquad body2 = Biquad::make(Kind::Bandpass, rng.range(850, 1000), 4.0f);
    for (size_t i = 0; i < out.size(); ++i) {
        const float t = timeOf(i);
        const float level = std::min(t / 0.3f, 1.0f) * (t < seconds - 0.25f ? 1.0f : std::max(0.0f, (seconds - t) / 0.25f));
        out[i] = (body1(pulses[i]) * 6.0f + body2(pulses[i]) * 3.0f) * level;
    }
    for (int k = 0; k < 18; ++k) {
        const float at = seconds * std::sqrt(rng.uniform()) * 0.95f; // häufiger gegen Ende
        addCrack(out, rng, at, 0.25f + 0.35f * at / seconds);
    }
    return finish(out, 0.75f);
}

// Aufprall: tiefer Schlag, Rumpeln, rauschendes Laub und brechende Äste
std::vector<float> treeCrash(Rng& rng) {
    auto out = silence(2.2f);
    addTone(out, 0, rng.range(44, 52), 1.0f, 0.004f, 0.45f);
    addTone(out, 0, rng.range(68, 80), 0.6f, 0.004f, 0.3f);
    addNoise(out, rng, 0, Biquad::make(Kind::Lowpass, 280, 0.7f), 2.2f, 0.003f, 0.3f);
    // Laub: Rauschen, dessen Lautstärke selbst zufällig flackert (viele Blätter)
    Biquad leaves = Biquad::make(Kind::Highpass, 1800, 0.6f);
    Biquad flicker = Biquad::make(Kind::Lowpass, 25, 0.7f);
    for (size_t i = 0; i < out.size(); ++i) {
        const float t = timeOf(i);
        const float rustle = 0.5f + 6.0f * std::abs(flicker(rng.noise()));
        out[i] += leaves(rng.noise()) * rustle * envelope(t, 0.02f, 0.7f) * 0.35f;
    }
    for (int k = 0; k < 9; ++k) addCrack(out, rng, rng.range(0.0f, 0.7f), rng.range(0.2f, 0.5f));
    return finish(out, 0.95f);
}

// Schritt im Gras: kurzes Rascheln und ein weicher, tiefer Tritt
std::vector<float> step(Rng& rng) {
    auto out = silence(0.2f);
    addNoise(out, rng, 0, Biquad::make(Kind::Bandpass, rng.range(2000, 3200), 0.7f), 1.0f, 0.006f, 0.045f);
    addNoise(out, rng, 0.01f, Biquad::make(Kind::Bandpass, rng.range(4500, 6500), 1.0f), 0.5f, 0.002f, 0.02f);
    addTone(out, 0, rng.range(75, 95), 0.6f, 0.003f, 0.03f);
    return finish(out, 0.5f);
}

// Absprung: Rascheln unter dem Fuß und Stoffbewegung
std::vector<float> jump(Rng& rng) {
    auto out = silence(0.3f);
    addNoise(out, rng, 0, Biquad::make(Kind::Bandpass, rng.range(2200, 3000), 0.7f), 1.0f, 0.004f, 0.06f);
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
    case Sound::Count: break;
    }
    return {};
}
