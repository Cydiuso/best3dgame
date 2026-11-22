#pragma once

#include <span>
#include <vector>

#include "renderer/LightData.h"
#include "renderer/MeshData.h"
#include "renderer/ModelData.h"
#include "renderer/ParticleData.h"
#include "rules/Defense.h"
#include "scene/Scene.h"

class Renderer;
class Terrain;

// Objekte einer Szene, die kein eigener Renderer zeichnet (Bäume stehen in der World) – gemeinsam für Editor und Spiel
// (best3dgame --szene), damit beide dasselbe zeigen.
//
// Aufgeteilt nach Kosten: das Unbewegte (Lagerbanner, Sammelstellen, Bauteile, Ersatzbett) einmal bauen und fest
// hochladen; das Bewegte (Nexus mit Kristall, Fackeln mit Flamme und Licht, Modelle aus Dateien) jedes Frame.

// Unbewegtes in mesh anhängen. match: die Szene ist die Karte einer Partie auf dem Server – Sammelstellen, Bauteile,
// Nexus und Gegnerdorf kommen dann von dort (veränderlicher Zustand) und werden hier ausgelassen
void appendSceneStatic(const Scene& scene, const Terrain& terrain, const Renderer& renderer, MeshData& mesh,
                       bool match = false);

// Bewegtes dieses Frames: time = Spielzeit (s, Flackern und Kristall), wind = Richtung * Stärke (Flammen)
void appendSceneDynamic(const Scene& scene, const Terrain& terrain, const Renderer& renderer, double time,
                        const Vec3& wind, MeshData& mesh, std::vector<ModelInstance>& models,
                        std::vector<PointLight>& lights, std::vector<ParticleInstance>& particles, bool match = false);

// Aufsammelbares (AssetKind::Pickup, kind = AssetDef::sub; 0 = Sprungfeder): schwebt, dreht sich und leuchtet. In der
// Partie zeichnet das Spiel nur, was gerade daliegt (DefenseState::pickupsTaken)
void appendPickup(MeshData& mesh, const Vec3& position, int kind, float time);

// Gesetzte Gegner (AssetKind::Enemy) als stehende Figuren – nur zum Ansehen (Editor, Szene allein): in einer Partie
// stellt sie der Server als Wachen auf, dann kommen sie wie alle Gegner von dort. defs: Gegnerarten des Projekts
// (MonsterDef::name = Vorlage; leer = das Waldwesen). eye: Kamera – jede Figur ist ein eigenes Mesh je Frame, weiter
// als kFigureRange entfernte werden ausgelassen
constexpr float kFigureRange = 250.0f; // m, wie die Modelle aus Dateien (ModelRenderer)
void appendSceneEnemies(const Scene& scene, const Terrain& terrain, std::span<const MonsterDef> defs, float time,
                        const Vec3& eye, MeshData& mesh, std::vector<ModelInstance>& models);
// Gegnerart eines gesetzten Gegners: die Vorlage mit seinem Namen, sonst die erste (ohne defs: das Waldwesen)
const MonsterDef& sceneEnemyDef(const SceneEntity& entity, std::span<const MonsterDef> defs);

// Startpunkt der Szene: erster Spawnpunkt (Lage und Blickrichtung in Bogenmaß); false = keiner gesetzt
bool sceneSpawn(const Scene& scene, const Terrain& terrain, Vec3& feet, float& yaw);
