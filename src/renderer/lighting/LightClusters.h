#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "renderer/Camera.h"
#include "renderer/LightData.h"

// Clustered Forward Shading: Das Sichtfeld der Kamera ist in kTilesX x kTilesY Kacheln und kSlices Tiefenscheiben
// geteilt (Cluster). Je Cluster steht fest, welche Punktlichter ihn erreichen; ein Pixel liest nur die Lichter seines
// Clusters statt aller. So kostet ein Licht nur dort, wo es leuchtet – wichtig für das Gras, dessen Halme sich
// vielfach überdecken.
//
// Vorbild: "Practical Clustered Shading" (Persson, Avalanche, SIGGRAPH 2013) und Bevy: Zuordnung auf dem CPU (bei
// einigen hundert Lichtern ~0,1 ms), feste Cluster ohne Tiefen-Vorpass, Tiefenscheiben exponentiell (nah fein, fern
// grob). Erst bei tausenden Lichtern lohnt ein Compute-Shader.
//
// Der Shader bestimmt seinen Cluster aus der Weltposition und der hier gespeicherten Kamera (nicht aus
// gl_FragCoord). Durchgänge mit anderer Kamera (Spiegel-Probe) landen dadurch außerhalb und gehen dann alle Lichter
// durch – richtig, nur langsamer; dort wird selten gezeichnet.
class LightClusters {
public:
    static constexpr int   kTilesX = 16, kTilesY = 9, kSlices = 24;
    static constexpr int   kClusters = kTilesX * kTilesY * kSlices;
    static constexpr float kNear = 0.5f;   // m: davor alles in Scheibe 0
    static constexpr float kFar = 300.0f;  // m: dahinter keine Punktlichter mehr (zu klein, um zu zählen)
    static constexpr int   kMaxLights = 256;     // je Frame; die nächsten zur Kamera gewinnen
    static constexpr int   kMaxPerCluster = 32;  // mehr Lichter in einem Cluster werden weggelassen
    static constexpr int   kMaxIndices = 16384;  // Summe über alle Cluster

    // Ordnet die Lichter den Clustern der Kamera zu und schreibt das Ergebnis im GPU-Format nach out
    // (mindestens bufferSize() Byte). Liefert, wie viele Byte gültig sind.
    size_t build(const Camera& camera, float aspect, std::span<const PointLight> lights, void* out);

    static constexpr size_t bufferSize();

    int lightCount() const { return lightCount_; }
    int droppedLinks() const { return droppedLinks_; } // Licht-Cluster-Paare, die nicht mehr hineinpassten

private:
    struct Box {
        Vec3 lo, hi; // Ansichtsraum, z = Abstand vor der Kamera (positiv)
    };
    void updateBoxes(float tanX, float tanY);
    int  sliceOf(float depth) const;

    std::array<Box, kClusters> boxes_{};
    float boxesTanX_ = 0, boxesTanY_ = 0; // für welches Sichtfeld boxes_ gilt
    std::array<uint8_t, kClusters> counts_{};
    std::array<std::array<uint8_t, kMaxPerCluster>, kClusters> lists_{};
    int lightCount_ = 0, droppedLinks_ = 0;
};

// GPU-Format (std430), muss zu PointLights in shaders/common.glsl passen
struct GpuPointLights {
    Mat4     view;          // Kamera, für die die Cluster gelten
    float    frustum[4];    // x = tan(halbes Sichtfeld waagerecht), y = senkrecht, z = Scheiben je ln(Tiefe), w = kNear
    uint32_t counts[4];     // x = Anzahl Lichter
    float    lights[LightClusters::kMaxLights][8]; // xyz Lage, w Reichweite; rgb Farbe, a Schatten-Index
    uint32_t clusters[LightClusters::kClusters];   // Bits 0-23: erster Index in indices, 24-31: Anzahl
    uint32_t indices[LightClusters::kMaxIndices];  // Lichtnummern, je Cluster zusammenhängend
};

constexpr size_t LightClusters::bufferSize() { return sizeof(GpuPointLights); }
