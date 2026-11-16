#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <vector>

// Farbabstimmung des fertigen Bildes als 3D-Tabellen (LUT, "Look-Up Table"): für jede Farbe (sRGB-Wert nach dem
// Tonemapping) steht darin, welche Farbe herauskommt. post.frag liest sie mit je einem Texturzugriff (linear gefiltert
// zwischen den Einträgen) – beliebig aufwendige Abstimmung kostet so nicht mehr.
//
// Drei Stimmungen, die post.frag nach dem Sonnenstand mischt (Renderer: Gewichte aus Environment):
//   Tag          satte, gelbgrüne Wiesen, goldene Lichter, tiefe blaugrüne Schatten
//   Goldstunde   Morgen und Abend: Lichter orange bis rosa, Schatten violettblau
//   Nacht        tiefes Blau bis Violett, kühles Mondlicht; Feuer bleibt warm (warme Töne werden nicht verschoben)
//
// Woher die Tabellen kommen:
//   1. textures/grading.png, grading-goldstunde.png, grading-nacht.png (oder .jpg/.bmp) neben dem Programm, falls
//      vorhanden: je ein Streifen aus size Kacheln von size x size Pixeln (Breite size², Höhe size). In Kachel b steht
//      Rot waagrecht, Grün senkrecht (oben 0), Blau = b. So lässt sich eine Stimmung in einem Bildprogramm bauen:
//      --grading-export schreibt die eingebauten Tabellen als Streifen, dann ein Bild des Spiels samt Streifen mit
//      Kurven/Farbton bearbeiten und nur den Streifen speichern.
//   2. sonst buildGradingLut: aus den Reglern der Stimmung in ColorGrading.cpp
struct GradingLut {
    int                  size = 0;
    std::vector<uint8_t> rgba; // size³ Einträge zu 4 Byte (sRGB-Werte), Index (b * size + g) * size + r

    bool valid() const { return size >= 2 && rgba.size() == (size_t)size * size * size * 4; }
};

enum class GradingMood : uint8_t { Day, Golden, Night };
constexpr int kGradingMoods = 3;
// Teil des Dateinamens je Stimmung ("grading" + Endung, also grading.png, grading-goldstunde.png, grading-nacht.png)
const char* gradingFileStem(GradingMood mood);

GradingLut buildGradingLut(GradingMood mood, int size = 32);
GradingLut neutralGradingLut(int size = 32); // ändert nichts (zum Vergleichen)
// Leeres Ergebnis, wenn die Datei fehlt oder nicht das Streifenformat hat
GradingLut loadGradingLut(const std::filesystem::path& path);
// Als Streifen speichern (24-Bit-BMP, öffnet jedes Bildprogramm); true bei Erfolg
bool saveGradingLutBmp(const GradingLut& lut, const std::filesystem::path& path);
