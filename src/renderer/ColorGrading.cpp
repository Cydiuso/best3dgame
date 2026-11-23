#include "renderer/ColorGrading.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

#include "renderer/image/ImageFile.h"

namespace {

// --- Controls of the built-in moods (art design: stylized, strong and imaginative, rich shadows, no neon) ---
// All offsets in sRGB space (the way you shift colors in an image editor).
struct Look {
    // Contrast of the midtones as an S-curve: slope 1 + k in the middle, 1 - k at black and white
    float contrast;
    // More saturation for pale colors, less for already strong ones (vibrance) – so nothing tips into garish; plus a
    // share for all
    float vibrance, saturation;
    // Tint of the shadows and the highlights – strongest at one third and two thirds of the brightness, black and white
    // stay pure
    float shadowTint[3], highlightTint[3];
    // More varied green: lit green gets yellower (sunny meadow), shaded green blue-green (emerald)
    float greenWarm, greenCool;
    // Pale midtones (haze, fog, rock, cloud shadows) get their own tint – aerial perspective: the distance gets blue
    // instead of gray
    float greyTint[3];
    // Exclude warm tones (fire, torchlight) from the tint: 1 = fully
    float keepWarm;
};

constexpr Look kLooks[kGradingMoods] = {
    // Day: golden lights, deep blue-green shadows, rich meadows, blue haze in the distance
    {.contrast = 0.10f, .vibrance = 0.55f, .saturation = 0.12f,
     .shadowTint = {-0.035f, 0.008f, 0.050f}, .highlightTint = {0.045f, 0.025f, -0.030f},
     .greenWarm = 0.10f, .greenCool = 0.08f, .greyTint = {-0.030f, 0.004f, 0.040f}, .keepWarm = 0.0f},
    // Golden hour: lights orange to pink, shadows violet-blue, haze pink-violet. Green in the sun greener again
    // (greenWarm < 0): orange light on leaves would otherwise give mustard and olive
    {.contrast = 0.10f, .vibrance = 0.55f, .saturation = 0.20f,
     .shadowTint = {0.010f, -0.025f, 0.065f}, .highlightTint = {0.075f, 0.010f, 0.005f},
     .greenWarm = -0.06f, .greenCool = 0.05f, .greyTint = {0.025f, -0.020f, 0.035f}, .keepWarm = 0.0f},
    // Night: deep blue to violet, cool lights (moon); fire stays warm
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

    // Saturation linear (as light mixes)
    float c[3];
    for (int i = 0; i < 3; ++i) c[i] = toLinear(std::clamp(s[i], 0.0f, 1.0f));
    const float l = luma(c);
    const float hi = std::max({c[0], c[1], c[2]}), lo = std::min({c[0], c[1], c[2]});
    const float saturation = hi > 1e-5f ? (hi - lo) / hi : 0.0f;
    const float gain = 1.0f + look.saturation + look.vibrance * (1.0f - saturation);
    for (int i = 0; i < 3; ++i) s[i] = toSrgb(std::max(l + (c[i] - l) * gain, 0.0f));

    const float y = std::clamp(luma(s), 0.0f, 1.0f);
    const float shadows = 6.75f * y * (1.0f - y) * (1.0f - y);  // 1 at y = 1/3, 0 at the ends
    const float highlights = 6.75f * y * y * (1.0f - y);       // 1 at y = 2/3
    const float top = std::max({s[0], s[1], s[2]});
    // How green or how warm (red above blue, e.g. fire) the color is, 0..1
    // Green includes yellow-green and olive (leaves in the evening sun): green clearly above blue, red at most just
    // above it
    const float green = top > 1e-3f ? std::clamp((s[1] - std::max(s[0] * 0.85f, s[2])) / top * 2.0f, 0.0f, 1.0f) : 0.0f;
    const float warm = top > 1e-3f ? std::clamp((s[0] - s[2]) / top * 1.5f, 0.0f, 1.0f) : 0.0f;
    const float tint = 1.0f - look.keepWarm * warm;
    for (int i = 0; i < 3; ++i) s[i] += (look.shadowTint[i] * shadows + look.highlightTint[i] * highlights) * tint;
    s[0] += green * (look.greenWarm * highlights - 0.5f * look.greenCool * shadows);
    s[1] += green * look.greenWarm * 0.3f * highlights;
    s[2] += green * look.greenCool * shadows;
    // Pale = little saturation (measured before grading); strongest in the midtones, black and white stay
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
    case GradingMood::Golden: return "grading-golden-hour";
    case GradingMood::Night: return "grading-night";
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
    file[26] = 1;  // planes
    file[28] = 24; // bits per pixel
    put32(34, rowSize * h);
    for (uint32_t y = 0; y < h; ++y) {
        uint8_t* dst = &file[54 + (size_t)(h - 1 - y) * rowSize]; // BMP: rows from bottom to top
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
