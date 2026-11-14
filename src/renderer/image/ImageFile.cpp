#include "renderer/image/ImageFile.h"

#include <fstream>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO // Datei selbst lesen: Pfade unter Windows sind UTF-16, stbi_load nimmt nur char*
#include <stb/stb_image.h>

ImageFile loadImageFile(const std::filesystem::path& path, int channels) {
    ImageFile image;
    std::ifstream file(path, std::ios::binary);
    if (!file) return image;
    const std::vector<char> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    int w = 0, h = 0, n = 0;
    stbi_uc* data = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(bytes.data()), (int)bytes.size(), &w, &h,
                                          &n, channels);
    if (!data) return image;
    image.width = w;
    image.height = h;
    image.channels = channels;
    image.pixels.assign(data, data + (size_t)w * h * channels);
    stbi_image_free(data);
    return image;
}
