#pragma once

#include "math/Math.h"

// Punktlicht (Fackel, Lagerfeuer, Zauber ...) für einen Frame. Das Spiel stellt die Liste je Frame zusammen
// (game/TorchFire), der Renderer ordnet die Lichter den Clustern zu (lighting/LightClusters) und jeder beleuchtete
// Shader addiert sie (pointLighting in shaders/common.glsl).
struct PointLight {
    Vec3  position;    // m
    float radius = 8;  // m: bis hierhin reicht das Licht, weich auf 0 auslaufend (kleiner = billiger)
    Vec3  color;       // linear, schon mit der Stärke multipliziert (Fackel etwa (1, 0.5, 0.2) * 3)
    int   shadow = -1; // Platz für später (Räume, Höhlen): Index einer Schattenquelle, -1 = wirft keinen Schatten
};
