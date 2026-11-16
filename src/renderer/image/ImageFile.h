#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

// Bilddatei (PNG, JPG, BMP) lesen – über stb_image (third_party/stb, gemeinfrei). Für Texturen neben dem Programm.
struct ImageFile {
    int                  width = 0, height = 0;
    int                  channels = 0;  // je Pixel (wie angefordert)
    std::vector<uint8_t> pixels;        // Zeile für Zeile von oben, channels Bytes je Pixel

    bool valid() const { return !pixels.empty(); }
};

// channels: 1 = Grau, 3 = RGB, 4 = RGBA (wird umgewandelt). Leeres Ergebnis, wenn die Datei fehlt oder kaputt ist.
ImageFile loadImageFile(const std::filesystem::path& path, int channels);
// Wie oben, aus dem Inhalt einer Bilddatei im Speicher (z. B. in ein glTF-Modell eingebettet)
ImageFile decodeImageFile(std::span<const uint8_t> encoded, int channels);
