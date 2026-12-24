// Places of the ground: the layers of the ground textures (src/renderer/passes/TerrainTextures.h), named by where they
// lie. What lies there - picture, color, tile size, gloss - is the landscape's (GroundLook in common.glsl). The order must
// match GroundZone in src/renderer/GroundLook.h.
#ifndef TERRAINMATERIALS_GLSL
#define TERRAINMATERIALS_GLSL

const int kFlatGround = 0;  // flat open ground (where the grass grows, also above the tree line)
const int kBareGround = 1;  // bare soil (open spots in the grass, slopes near the valley)
const int kPlantGround = 2; // under plants
const int kSteepGround = 3; // steep rock
const int kLooseGround = 4; // loose slopes at the foot of the rock and in gullies
const int kHighGround = 5;  // high ground (from a height the landscape names)
const int kShoreGround = 6; // shore
const int kPlaceCount = 7;

// For terrainbake.frag, which bakes a standard picture whose file is missing.
// Edge length of a tile in m (1024 pixels): as large as the ambientCG originals (assets/terrain/SOURCES.txt) where
// stated; rock a bit larger so the layering fits the mountains. Must match kStandardPlaces in GroundLook.h
const float kBakeTile[kPlaceCount] = float[kPlaceCount](1.6, 2.5, 2.0, 5.0, 1.6, 3.0, 1.6);
// Height 0..1 in the texture corresponds to this many m (only for the normals when baking; files bring their own
// normals)
const float kBakeDepth[kPlaceCount] = float[kPlaceCount](0.03, 0.035, 0.025, 0.35, 0.1, 0.06, 0.015);

#endif
