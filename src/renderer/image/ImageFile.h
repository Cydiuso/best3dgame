#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

// Read an image file (PNG, JPG, BMP) – via stb_image (third_party/stb, public domain). For textures next to the
// program.
struct ImageFile {
    int                  width = 0, height = 0;
    int                  channels = 0;  // per pixel (as requested)
    std::vector<uint8_t> pixels;        // row by row from the top, channels bytes per pixel

    bool valid() const { return !pixels.empty(); }
};

// channels: 1 = gray, 3 = RGB, 4 = RGBA (converted). Empty result if the file is missing or broken.
ImageFile loadImageFile(const std::filesystem::path& path, int channels);
// As above, from the content of an image file in memory (e.g. embedded in a glTF model)
ImageFile decodeImageFile(std::span<const uint8_t> encoded, int channels);
