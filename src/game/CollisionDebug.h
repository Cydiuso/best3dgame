#pragma once

#include <span>

#include "math/Math.h"
#include "renderer/MeshData.h"
#include "rules/PlayerMovement.h"

class World;

// Debug view of the collision (debug panel "Kollision zeigen", --collision): draws the shapes simulatePlayer computes
// with as glowing wireframes into the scene – tree trunks (cylinders, only the main trunk), lying trunks and crowns
// (capsules), building pieces (boxes) and figures (circles with their radius).
// Only for the surroundings of the camera; costs geometry every frame, hence only meant for investigating.
struct CollisionFigure {
    Vec3  feet;
    float radius; // m
};
void appendCollisionDebug(MeshData& mesh, const World& world, const Vec3& around, const MoveObstacles& obstacles,
                          std::span<const CollisionFigure> figures);
