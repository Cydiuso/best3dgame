#pragma once

#include <span>

#include "math/Math.h"
#include "renderer/MeshData.h"
#include "rules/PlayerMovement.h"

class World;

// Debug-Ansicht der Kollision (Debug-Leiste "Kollision zeigen", --collision): zeichnet die Formen, mit denen
// simulatePlayer rechnet, als leuchtende Drahtgitter in die Szene – Baumstämme (Zylinder, nur der Hauptstamm),
// liegende Stämme und Kronen (Kapseln), Bauteile (Kästen) und Figuren (Kreise mit ihrem Radius).
// Nur für die Umgebung der Kamera; kostet Geometrie in jedem Frame, daher nur zum Untersuchen gedacht.
struct CollisionFigure {
    Vec3  feet;
    float radius; // m
};
void appendCollisionDebug(MeshData& mesh, const World& world, const Vec3& around, const MoveObstacles& obstacles,
                          std::span<const CollisionFigure> figures);
