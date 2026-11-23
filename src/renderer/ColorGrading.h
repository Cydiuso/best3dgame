#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <vector>

// Color grading of the finished image as 3D tables (LUT, "look-up table"): for every color (sRGB value after
// tonemapping) it states which color comes out. post.frag reads them with one texture access each (linearly filtered
// between the entries) – so arbitrarily elaborate grading costs no more.
//
// Three moods that post.frag mixes by the position of the sun (Renderer: weights from Environment):
//   day          rich, yellow-green meadows, golden lights, deep blue-green shadows
//   golden hour  morning and evening: lights orange to pink, shadows violet-blue
//   night        deep blue to violet, cool moonlight; fire stays warm (warm tones are not shifted)
//
// Where the tables come from:
//   1. textures/grading.png, grading-golden-hour.png, grading-night.png (or .jpg/.bmp) next to the program, if present:
//   each a strip of size tiles of size x size pixels (width size², height size). In tile b red is horizontal, green
//   vertical (0 at the top), blue = b. This way a mood can be built in an image editor: --grading-export writes the
//   built-in tables as strips, then edit a picture of the game together with the strip with curves/hue and save only
//   the strip.
//   2. otherwise buildGradingLut: from the controls of the mood in ColorGrading.cpp
struct GradingLut {
    int                  size = 0;
    std::vector<uint8_t> rgba; // size³ entries of 4 bytes (sRGB values), index (b * size + g) * size + r

    bool valid() const { return size >= 2 && rgba.size() == (size_t)size * size * size * 4; }
};

enum class GradingMood : uint8_t { Day, Golden, Night };
constexpr int kGradingMoods = 3;
// Part of the file name per mood ("grading" + suffix, i.e. grading.png, grading-golden-hour.png, grading-night.png)
const char* gradingFileStem(GradingMood mood);

GradingLut buildGradingLut(GradingMood mood, int size = 32);
GradingLut neutralGradingLut(int size = 32); // changes nothing (for comparison)
// Empty result if the file is missing or does not have the strip format
GradingLut loadGradingLut(const std::filesystem::path& path);
// Save as a strip (24-bit BMP, opens in every image editor); true on success
bool saveGradingLutBmp(const GradingLut& lut, const std::filesystem::path& path);
