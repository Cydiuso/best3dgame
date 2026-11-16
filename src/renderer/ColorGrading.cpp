#include "renderer/ColorGrading.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

#include "renderer/image/ImageFile.h"

namespace {

// --- Regler der eingebauten Stimmungen (Art Design: stilisiert, kräftig und phantasievoll, satte Schatten, kein Neon) ---
// Alle Versätze im sRGB-Raum (so, wie man in einem Bildprogramm Farben dreht).
struct Look {
    // Kontrast der Mitten als S-Kurve: Steigung in der Mitte 1 + k, an Schwarz und Weiß 1 - k
    float contrast;
    // Mehr Sättigung für blasse Farben, weniger für schon kräftige (Vibrance) – so kippt nichts ins Grelle; dazu ein
    // Anteil für alle
    float vibrance, saturation;
    // Farbstich der Schatten und der Lichter – am stärksten bei einem Drittel bzw. zwei Dritteln der Helligkeit,
    // Schwarz und Weiß bleiben rein
    float shadowTint[3], highlightTint[3];
    // Grün abwechslungsreicher: beschienenes Grün wird gelblicher (sonnige Wiese), beschattetes blaugrün (Smaragd)
    float greenWarm, greenCool;
    // Blasse Mitteltöne (Dunst, Nebel, Fels, Wolkenschatten) bekommen einen eigenen Stich – Luftperspektive: die Ferne
    // wird blau statt grau
    float greyTint[3];
    // Warme Töne (Feuer, Fackelschein) vom Farbstich ausnehmen: 1 = ganz
    float keepWarm;
};

constexpr Look kLooks[kGradingMoods] = {
    // Tag: goldene Lichter, tiefe blaugrüne Schatten, satte Wiesen, blauer Dunst in der Ferne
    {.contrast = 0.10f, .vibrance = 0.55f, .saturation = 0.12f,
     .shadowTint = {-0.035f, 0.008f, 0.050f}, .highlightTint = {0.045f, 0.025f, -0.030f},
     .greenWarm = 0.10f, .greenCool = 0.08f, .greyTint = {-0.030f, 0.004f, 0.040f}, .keepWarm = 0.0f},
    // Goldstunde: Lichter orange bis rosa, Schatten violettblau, Dunst rosa-violett. Grün in der Sonne wieder grüner
    // (greenWarm < 0): oranges Licht auf Laub gäbe sonst Senf und Oliv
    {.contrast = 0.10f, .vibrance = 0.55f, .saturation = 0.20f,
     .shadowTint = {0.010f, -0.025f, 0.065f}, .highlightTint = {0.075f, 0.010f, 0.005f},
     .greenWarm = -0.06f, .greenCool = 0.05f, .greyTint = {0.025f, -0.020f, 0.035f}, .keepWarm = 0.0f},
    // Nacht: tiefes Blau bis Violett, kühle Lichter (Mond); Feuer bleibt warm
    {.contrast = 0.04f, .vibrance = 0.35f, .saturation = 0.04f,
     .shadowTint = {0.000f, -0.004f, 0.065f}, .highlightTint = {-0.020f, 0.015f, 0.040f},
     .greenWarm = 0.0f, .greenCool = 0.06f, .greyTint = {-0.010f, 0.000f, 0.040f}, .keepWarm = 1.0f},
};

float toLinear(float s) { return s <= 0.04045f ? s / 12.92f : std::pow((s + 0.055f) / 1.055f, 2.4f); }
float toSrgb(float c) { return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f; }
float luma(const float c[3]) { return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2]; }

void grade(const Look& look, float s[3]) {
    constexpr float kTau = 6.2831853f;
    for (int i = 0; i < 3; ++i) s[i] -= look.contrast * std::sin(kTau * s[i]) / kTau;

    // Sättigung linear (wie das Licht sich mischt)
    float c[3];
    for (int i = 0; i < 3; ++i) c[i] = toLinear(std::clamp(s[i], 0.0f, 1.0f));
    const float l = luma(c);
    const float hi = std::max({c[0], c[1], c[2]}), lo = std::min({c[0], c[1], c[2]});
    const float saturation = hi > 1e-5f ? (hi - lo) / hi : 0.0f;
    const float gain = 1.0f + look.saturation + look.vibrance * (1.0f - saturation);
    for (int i = 0; i < 3; ++i) s[i] = toSrgb(std::max(l + (c[i] - l) * gain, 0.0f));

    const float y = std::clamp(luma(s), 0.0f, 1.0f);
    const float shadows = 6.75f * y * (1.0f - y) * (1.0f - y);  // 1 bei y = 1/3, 0 an den Enden
    const float highlights = 6.75f * y * y * (1.0f - y);       // 1 bei y = 2/3
    const float top = std::max({s[0], s[1], s[2]});
    // Wie grün bzw. wie warm (Rot über Blau, z. B. Feuer) die Farbe ist, 0..1
    // Grün schließt Gelbgrün und Oliv ein (Laub in Abendsonne): Grün deutlich über Blau, Rot höchstens knapp darüber
    const float green = top > 1e-3f ? std::clamp((s[1] - std::max(s[0] * 0.85f, s[2])) / top * 2.0f, 0.0f, 1.0f) : 0.0f;
    const float warm = top > 1e-3f ? std::clamp((s[0] - s[2]) / top * 1.5f, 0.0f, 1.0f) : 0.0f;
    const float tint = 1.0f - look.keepWarm * warm;
    for (int i = 0; i < 3; ++i) s[i] += (look.shadowTint[i] * shadows + look.highlightTint[i] * highlights) * tint;
    s[0] += green * (look.greenWarm * highlights - 0.5f * look.greenCool * shadows);
    s[1] += green * look.greenWarm * 0.3f * highlights;
    s[2] += green * look.greenCool * shadows;
    // Blass = wenig Sättigung (vor der Abstimmung gemessen); Mitten am stärksten, Schwarz und Weiß bleiben
    const float pale = (1.0f - std::clamp(saturation * 3.0f, 0.0f, 1.0f)) * 4.0f * y * (1.0f - y);
    for (int i = 0; i < 3; ++i) s[i] += look.greyTint[i] * pale * tint;
}

uint8_t toByte(float v) { return (uint8_t)std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f); }

template <typename F> GradingLut makeLut(int size, F&& map) {
    GradingLut lut;
    lut.size = size;
    lut.rgba.resize((size_t)size * size * size * 4);
    for (int b = 0; b < size; ++b)
        for (int g = 0; g < size; ++g)
            for (int r = 0; r < size; ++r) {
                float s[3] = {(float)r / (size - 1), (float)g / (size - 1), (float)b / (size - 1)};
                map(s);
                uint8_t* out = &lut.rgba[(((size_t)b * size + g) * size + r) * 4];
                out[0] = toByte(s[0]);
                out[1] = toByte(s[1]);
                out[2] = toByte(s[2]);
                out[3] = 255;
            }
    return lut;
}

} // namespace

const char* gradingFileStem(GradingMood mood) {
    switch (mood) {
    case GradingMood::Golden: return "grading-goldstunde";
    case GradingMood::Night: return "grading-nacht";
    default: return "grading";
    }
}

GradingLut buildGradingLut(GradingMood mood, int size) {
    const Look& look = kLooks[(int)mood];
    return makeLut(size, [&](float* s) { grade(look, s); });
}

GradingLut neutralGradingLut(int size) {
    return makeLut(size, [](float*) {});
}

GradingLut loadGradingLut(const std::filesystem::path& path) {
    const ImageFile image = loadImageFile(path, 4);
    if (!image.valid()) return {};
    const int size = image.height;
    if (size < 2 || size > 64 || image.width != size * size) return {};
    GradingLut lut;
    lut.size = size;
    lut.rgba.resize((size_t)size * size * size * 4);
    for (int b = 0; b < size; ++b)
        for (int g = 0; g < size; ++g)
            for (int r = 0; r < size; ++r) {
                const uint8_t* in = &image.pixels[((size_t)g * image.width + (size_t)b * size + r) * 4];
                uint8_t* out = &lut.rgba[(((size_t)b * size + g) * size + r) * 4];
                memcpy(out, in, 3);
                out[3] = 255;
            }
    return lut;
}

bool saveGradingLutBmp(const GradingLut& lut, const std::filesystem::path& path) {
    if (!lut.valid()) return false;
    const uint32_t w = (uint32_t)(lut.size * lut.size), h = (uint32_t)lut.size;
    const uint32_t rowSize = (w * 3 + 3) & ~3u;
    std::vector<uint8_t> file(54 + (size_t)rowSize * h, 0);
    auto put32 = [&](size_t at, uint32_t v) { memcpy(&file[at], &v, 4); };
    file[0] = 'B';
    file[1] = 'M';
    put32(2, (uint32_t)file.size());
    put32(10, 54);
    put32(14, 40);
    put32(18, w);
    put32(22, h);
    file[26] = 1;  // Ebenen
    file[28] = 24; // Bit pro Pixel
    put32(34, rowSize * h);
    for (uint32_t y = 0; y < h; ++y) {
        uint8_t* dst = &file[54 + (size_t)(h - 1 - y) * rowSize]; // BMP: Zeilen von unten nach oben
        for (uint32_t x = 0; x < w; ++x) {
            const uint32_t b = x / h, r = x % h;
            const uint8_t* p = &lut.rgba[(((size_t)b * h + y) * h + r) * 4];
            dst[x * 3 + 0] = p[2];
            dst[x * 3 + 1] = p[1];
            dst[x * 3 + 2] = p[0];
        }
    }
    std::ofstream out(path, std::ios::binary);
    return (bool)out.write((const char*)file.data(), (std::streamsize)file.size());
}
