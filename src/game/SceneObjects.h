#pragma once

#include <vector>

#include "renderer/LightData.h"
#include "renderer/MeshData.h"
#include "renderer/ModelData.h"
#include "renderer/ParticleData.h"
#include "scene/Scene.h"

class Renderer;
class Terrain;

// Objekte einer Szene, die kein eigener Renderer zeichnet (Bäume stehen in der World) – gemeinsam für Editor und Spiel
// (best3dgame --szene), damit beide dasselbe zeigen.
//
// Aufgeteilt nach Kosten: das Unbewegte (Lagerbanner, Sammelstellen, Bauteile, Ersatzbett) einmal bauen und fest
// hochladen; das Bewegte (Nexus mit Kristall, Fackeln mit Flamme und Licht, Modelle aus Dateien) jedes Frame.

// Unbewegtes in mesh anhängen
void appendSceneStatic(const Scene& scene, const Terrain& terrain, const Renderer& renderer, MeshData& mesh);

// Bewegtes dieses Frames: time = Spielzeit (s, Flackern und Kristall), wind = Richtung * Stärke (Flammen)
void appendSceneDynamic(const Scene& scene, const Terrain& terrain, const Renderer& renderer, double time,
                        const Vec3& wind, MeshData& mesh, std::vector<ModelInstance>& models,
                        std::vector<PointLight>& lights, std::vector<ParticleInstance>& particles);

// Bauteil an einer Objektlage: rastet im 2-m-Raster ein wie beim Bauen im Spiel (Kanten nach der Drehung)
struct Piece;
enum class PieceKind : uint8_t;
Piece scenePiece(PieceKind kind, const WorldPlacement& placement);

// Startpunkt der Szene: erster Spawnpunkt (Lage und Blickrichtung in Bogenmaß); false = keiner gesetzt
bool sceneSpawn(const Scene& scene, const Terrain& terrain, Vec3& feet, float& yaw);
