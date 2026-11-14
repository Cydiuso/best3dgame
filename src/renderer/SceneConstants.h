#pragma once

#include "math/Math.h"

// Push-Constants für alle Welt-Shader (Himmel, Gelände, Bäume, Wasser).
// Muss zum push_constant-Block in shaders/common.glsl passen. 128 Byte = garantiertes Minimum.
struct SceneConstants {
    Mat4  viewProj;
    float cameraPosTime[4]; // xyz = Kamera, w = Zeit in Sekunden
    float fogColor[4];      // rgb = Horizont-/Nebelfarbe (linear), a = Nahebene der Kamera (m)
    float sunDir[4];        // xyz = normierte Richtung zur Sonne, w = 1: SceneCopy hat in diesem Frame die Tiefe
    float zenithColor[4];   // rgb = Himmelsfarbe oben (linear), a = Fernebene der Kamera (m)
    // (Nah-/Fernebene stecken in sonst ungenutzten Komponenten, weil 128 Byte das garantierte Maximum sind;
    //  der Wasser-Shader rechnet damit Werte des Tiefenpuffers in Meter um)
};
static_assert(sizeof(SceneConstants) == 128, "Layout muss zu common.glsl passen");
