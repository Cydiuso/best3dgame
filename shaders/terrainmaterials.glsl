// Bodenmaterialien: Ebenen der gebackenen Texturen (terrainbake.frag, src/renderer/passes/TerrainTextures.h) und
// wie groß eine Kachel in der Welt ist. Muss zu TerrainTextures::kLayers passen.
#ifndef TERRAINMATERIALS_GLSL
#define TERRAINMATERIALS_GLSL

const int kMatMeadow = 0;  // Wiese (unter dem Gras, Bergmatten)
const int kMatDirt = 1;    // Erde mit Kieseln (steile Hänge, Wege)
const int kMatForest = 2;  // Waldboden: Laub, Nadeln, Zweige (unter den Kronen)
const int kMatRock = 3;    // Fels: Platten, Risse, Flechten
const int kMatScree = 4;   // Geröll
const int kMatSnow = 5;    // Schnee
const int kMatMud = 6;     // Uferschlamm
const int kMatCount = 7;

// Kantenlänge einer Kachel in m (1024 Pixel): so groß wie die Vorlagen von ambientCG (assets/terrain/QUELLEN.txt),
// wo angegeben; Fels etwas größer, damit die Schichtung zu den Bergen passt
const float kMatTile[kMatCount] = float[kMatCount](1.6, 2.5, 2.0, 5.0, 1.6, 3.0, 1.6);
// Höhe 0..1 in der Textur entspricht so vielen m (nur für die Normalen beim Backen; Dateien bringen eigene Normalen)
const float kMatDepth[kMatCount] = float[kMatCount](0.03, 0.035, 0.025, 0.35, 0.1, 0.06, 0.015);

#endif
