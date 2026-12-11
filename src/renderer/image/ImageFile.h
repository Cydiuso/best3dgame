#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>
#include <vector>

// Read an image file (PNG, JPG, BMP) – via stb_image (third_party/stb, public domain). For textures next to the
// program. Also a pixel picture: pixel art written as text (decodePixelPicture, file *.pix).
struct ImageFile {
    int                  width = 0, height = 0;
    int                  channels = 0;  // per pixel (as requested)
    std::vector<uint8_t> pixels;        // row by row from the top, channels bytes per pixel
    int                  frames = 1;    // pictures side by side, each width / frames wide (a pixel picture says it)

    bool valid() const { return !pixels.empty(); }
};

// channels: 1 = gray, 3 = RGB, 4 = RGBA (converted). Empty result if the file is missing or broken.
ImageFile loadImageFile(const std::filesystem::path& path, int channels);
// As above, from the content of an image file in memory (e.g. embedded in a glTF model). A pixel picture too
ImageFile decodeImageFile(std::span<const uint8_t> encoded, int channels);

// A pixel picture: pixel art as text, line by line (a map in 2D draws its built-in looks so, assets/pixel/looks.txt;
// a project may bring its own as images/NAME.pix):
//   pixels W H [FRAMES]   size of one frame in pixels; FRAMES frames lie side by side (W * FRAMES wide)
//   color C #RRGGBB       what the character C stands for ('.' is always transparent; a later line wins)
//   row TEXT              one row from the top, W * FRAMES characters (missing ones are transparent); H rows
// Other lines are left out (# comments). RGBA; empty if "pixels" is missing or the size is out of 1..1024.
ImageFile decodePixelPicture(std::string_view text);
