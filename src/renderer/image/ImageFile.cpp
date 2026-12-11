#include "renderer/image/ImageFile.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP // color table (textures/grading.bmp, as --grading-export writes it)
#define STBI_NO_STDIO // read the file itself: paths on Windows are UTF-16, stbi_load only takes char*
#include <stb/stb_image.h>

ImageFile decodeImageFile(std::span<const uint8_t> encoded, int channels) {
    ImageFile image;
    if (encoded.empty()) return image;
    const std::string_view text(reinterpret_cast<const char*>(encoded.data()), encoded.size());
    if (text.starts_with("pixels") || text.starts_with("#")) { // a pixel picture (its comments come first, if any)
        image = decodePixelPicture(text);
        if (image.valid() && channels != 4) { // (RGBA to what was asked for)
            std::vector<uint8_t> out;
            out.reserve((size_t)image.width * image.height * (size_t)channels);
            for (size_t i = 0; i < image.pixels.size(); i += 4)
                for (int c = 0; c < channels; ++c) out.push_back(image.pixels[i + (size_t)std::min(c, 2)]);
            image.pixels = std::move(out);
            image.channels = channels;
        }
        if (image.valid() || text.starts_with("pixels")) return image;
    }
    int w = 0, h = 0, n = 0;
    stbi_uc* data = stbi_load_from_memory(encoded.data(), (int)encoded.size(), &w, &h, &n, channels);
    if (!data) return image;
    image.width = w;
    image.height = h;
    image.channels = channels;
    image.pixels.assign(data, data + (size_t)w * h * channels);
    stbi_image_free(data);
    return image;
}

ImageFile decodePixelPicture(std::string_view text) {
    ImageFile image;
    int width = 0, height = 0, frames = 1;
    std::array<uint32_t, 256> colors{}; // RGBA (byte order R, G, B, A in memory) per character, 0 = transparent
    std::vector<std::string> rows;
    std::istringstream in{std::string(text)};
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.starts_with("pixels ")) {
            std::istringstream words(line.substr(7));
            words >> width >> height;
            if (!(words >> frames)) frames = 1;
        } else if (line.starts_with("color ") && line.size() >= 15 && line[7] == ' ' && line[8] == '#') {
            unsigned rgb = 0;
            if (std::from_chars(line.data() + 9, line.data() + 15, rgb, 16).ec == std::errc{} && line[6] != '.')
                colors[(unsigned char)line[6]] = 0xFF000000u | (rgb & 0xFFu) << 16 | (rgb & 0xFF00u) | (rgb >> 16 & 0xFFu);
        } else if (line.starts_with("row ")) {
            rows.push_back(line.substr(4));
        }
    }
    frames = std::clamp(frames, 1, 64);
    if (width < 1 || height < 1 || width * frames > 1024 || height > 1024) return image;
    image.width = width * frames;
    image.height = height;
    image.channels = 4;
    image.frames = frames;
    image.pixels.assign((size_t)image.width * (size_t)height * 4, 0);
    for (int y = 0; y < height && y < (int)rows.size(); ++y)
        for (int x = 0; x < image.width && x < (int)rows[(size_t)y].size(); ++x) {
            const uint32_t c = colors[(unsigned char)rows[(size_t)y][(size_t)x]];
            std::memcpy(&image.pixels[((size_t)y * (size_t)image.width + (size_t)x) * 4], &c, 4);
        }
    return image;
}

ImageFile loadImageFile(const std::filesystem::path& path, int channels) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return {};
    const std::vector<char> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return decodeImageFile(std::span(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()), channels);
}
