#pragma once

#include <span>

#include "renderer/MeshData.h"
#include "rules/Building.h"

class Terrain;

// Building pieces of the defense (rules/Building.h) as models for character.frag: wooden floor made of planks, wooden
// wall of vertical logs with crossbeams, stone wall of offset blocks, door in a frame, palisade of pointed stakes,
// workbench. Walls reach down to the lowest point on sloped ground. Damaged pieces get darker.
void appendPiece(MeshData& mesh, const Piece& piece, const Terrain& terrain);
// All building pieces into one mesh (uploaded once, rebuilt on every change)
MeshData buildPiecesMesh(std::span<const Piece> pieces, const Terrain& terrain);
// Preview while building: the same model, glowing green (works) or red (does not work)
void appendPieceGhost(MeshData& mesh, const Piece& piece, const Terrain& terrain, bool ok);
