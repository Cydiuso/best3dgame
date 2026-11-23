// Ground materials: layers of the baked textures (terrainbake.frag, src/renderer/passes/TerrainTextures.h) and how
// large a tile is in the world. Must match TerrainTextures::kLayers.
#ifndef TERRAINMATERIALS_GLSL
#define TERRAINMATERIALS_GLSL

const int kMatMeadow = 0;  // meadow (under the grass, alpine meadows)
const int kMatDirt = 1;    // earth with pebbles (steep slopes, paths)
const int kMatForest = 2;  // forest floor: leaves, needles, twigs (under the crowns)
const int kMatRock = 3;    // rock: slabs, cracks, lichen
const int kMatScree = 4;   // scree
const int kMatSnow = 5;    // snow
const int kMatMud = 6;     // shore mud
const int kMatCount = 7;

// Edge length of a tile in m (1024 pixels): as large as the ambientCG originals (assets/terrain/QUELLEN.txt) where
// stated; rock a bit larger so the layering fits the mountains
const float kMatTile[kMatCount] = float[kMatCount](1.6, 2.5, 2.0, 5.0, 1.6, 3.0, 1.6);
// Height 0..1 in the texture corresponds to this many m (only for the normals when baking; files bring their own
// normals)
const float kMatDepth[kMatCount] = float[kMatCount](0.03, 0.035, 0.025, 0.35, 0.1, 0.06, 0.015);

#endif
