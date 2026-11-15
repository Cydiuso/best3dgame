#pragma once

#include <span>

#include "renderer/MeshData.h"
#include "rules/Building.h"

class Terrain;

// Bauteile der Verteidigung (rules/Building.h) als Modelle für character.frag: Holzboden aus Bohlen, Holzwand aus
// senkrechten Stämmen mit Querbalken, Steinwand aus versetzten Quadern, Tür im Rahmen, Palisade aus angespitzten
// Pfählen, Werkbank. Wände reichen auf schrägem Boden bis zum tiefsten Punkt hinunter. Beschädigte Teile werden dunkler.
void appendPiece(MeshData& mesh, const Piece& piece, const Terrain& terrain);
// Alle Bauteile in ein Mesh (fest hochgeladen, neu bei jeder Änderung)
MeshData buildPiecesMesh(std::span<const Piece> pieces, const Terrain& terrain);
// Vorschau beim Bauen: dasselbe Modell, leuchtend grün (geht) bzw. rot (geht nicht)
void appendPieceGhost(MeshData& mesh, const Piece& piece, const Terrain& terrain, bool ok);
