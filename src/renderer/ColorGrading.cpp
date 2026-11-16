#include "renderer/ColorGrading.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

#include "renderer/image/ImageFile.h"

namespace {

// --- Regler der eingebauten Abstimmung (Art Design: stilisiert, satte Schatten, kräftig aber nicht grell) ---
// Kontrast der Mitten als S-Kurve im sRGB-Raum: Steigung in der Mitte 1 + k, an Schwarz und Weiß 1 - k. Klein halten:
// nachts liegt fast alles in den dunklen Tönen, die die Kurve absenkt
constexpr float kContrast = 0.05f;
// Mehr Sättigung für blasse Farben, kaum für schon kräftige (Vibrance): so kippt nichts ins Grelle
constexpr float kVibrance = 0.12f;
constexpr float kSaturation = 0.02f;
// Farbstich der Schatten (kühl, leicht blaugrün) und der Lichter (warm) als Versatz im sRGB-Raum – am stärksten bei
// einem Drittel bzw. zwei Dritteln der Helligkeit, Schwarz und Weiß bleiben rein
constexpr float kShadowTint[3] = {-0.007f, 0.001f, 0.014f};
constexpr float kHighlightTint[3] = {0.018f, 0.007f, -0.014f};

float toLinear(float s) { return s <= 0.04045f ? s / 12.92f : std::pow((s + 0.055f) / 1.055f, 2.4f); }
float toSrgb(float c) { return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f; }
float luma(const float c[3]) { return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2]; }

void grade(float s[3]) {
    constexpr float kTau = 6.2831853f;
    for (int i = 0; i < 3; ++i) s[i] -= kContrast * std::sin(kTau * s[i]) / kTau;

    // Sättigung linear (wie das Licht sich mischt)
    float c[3];
    for (int i = 0; i < 3; ++i) c[i] = toLinear(std::clamp(s[i], 0.0f, 1.0f));
    const float l = luma(c);
    const float hi = std::max({c[0], c[1], c[2]}), lo = std::min({c[0], c[1], c[2]});
    const float saturation = hi > 1e-5f ? (hi - lo) / hi : 0.0f;
    const float gain = 1.0f + kSaturation + kVibrance * (1.0f - saturation);
    for (int i = 0; i < 3; ++i) s[i] = toSrgb(std::max(l + (c[i] - l) * gain, 0.0f));

    const float y = std::clamp(luma(s), 0.0f, 1.0f);
    const float shadows = 6.75f * y * (1.0f - y) * (1.0f - y);  // 1 bei y = 1/3, 0 an den Enden
    const float highlights = 6.75f * y * y * (1.0f - y);       // 1 bei y = 2/3
    for (int i = 0; i < 3; ++i) s[i] += kShadowTint[i] * shadows + kHighlightTint[i] * highlights;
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

GradingLut buildGradingLut(int size) { return makeLut(size, grade); }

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
