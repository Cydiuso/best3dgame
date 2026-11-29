#pragma once

#include "renderer/MeshData.h"
#include "rules/Structure.h"

// The built-in looks of structures that are building pieces (rules/Structure.h StructureLook), as models for
// character.frag: wooden floor made of planks, wooden wall of vertical logs with crossbeams, stone wall of offset
// blocks, door in a frame, palisade of pointed stakes, workbench. They do not move, so the game keeps them in one
// fixed mesh. Walls reach down to the lowest point on sloped ground. Damaged ones get darker.
// (The crystal on its base and the bed are in models/MonsterModel.h and the model files.)
bool structureLookIsPiece(StructureLook look);

// Where such a model stands: the center of its cell or edge, quarter turns (an edge: 0 = along x, 1 = along z), the
// lowest and highest point of the ground below it (m)
struct PieceSpot {
    Vec3  center;
    int   dir = 0;
    float low = 0, high = 0;
};
// wear 0..1: its health as a share (1 = undamaged). ghost: the preview while building – the same model, glowing
// green (ok) or red
void appendStructurePiece(MeshData& mesh, StructureLook look, const PieceSpot& spot, float wear, bool ghost = false,
                          bool ok = true);
