#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

// Farbabstimmung des fertigen Bildes als 3D-Tabelle (LUT, "Look-Up Table"): für jede Farbe (sRGB-Wert nach dem
// Tonemapping) steht darin, welche Farbe herauskommt. post.frag liest sie mit einem einzigen Texturzugriff (linear
// gefiltert zwischen den Einträgen) – beliebig aufwendige Abstimmung kostet so nicht mehr.
//
// Woher die Tabelle kommt:
//   1. textures/grading.png (oder .jpg/.bmp) neben dem Programm, falls vorhanden: ein Streifen aus size Kacheln von
//      size x size Pixeln (Breite size², Höhe size). In Kachel b steht Rot waagrecht, Grün senkrecht (oben 0), Blau = b.
//      So lässt sich die Abstimmung in einem Bildprogramm bauen: --grading-export schreibt die aktuelle Tabelle als
//      Streifen, dann ein Bild des Spiels samt Streifen mit Kurven/Farbton bearbeiten und nur den Streifen speichern.
//   2. sonst buildGradingLut: aus den Reglern in ColorGrading.cpp (Kontrast, Sättigung, Schatten kühl, Lichter warm)
struct GradingLut {
    int                  size = 0;
    std::vector<uint8_t> rgba; // size³ Einträge zu 4 Byte (sRGB-Werte), Index (b * size + g) * size + r

    bool valid() const { return size >= 2 && rgba.size() == (size_t)size * size * size * 4; }
};

GradingLut buildGradingLut(int size = 32);
GradingLut neutralGradingLut(int size = 32); // ändert nichts (zum Vergleichen, Farbabstimmung aus)
// Leeres Ergebnis, wenn die Datei fehlt oder nicht das Streifenformat hat
GradingLut loadGradingLut(const std::filesystem::path& path);
// Als Streifen speichern (24-Bit-BMP, öffnet jedes Bildprogramm); true bei Erfolg
bool saveGradingLutBmp(const GradingLut& lut, const std::filesystem::path& path);
