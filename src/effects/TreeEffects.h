#pragma once

#include <cstdint>
#include <functional>
#include <random>
#include <utility>
#include <vector>

#include "math/Math.h"
#include "renderer/MeshData.h"
#include "renderer/TreeData.h"

class Forest;
class World;

// Wie das Fällen aussieht (nur auf dem Client): ein Treffer lässt den Baum kurz wackeln und Späne fliegen,
// ein gefällter Baum kippt um die Schnittfläche (Fallkurve aus Forest.h, also genau dort, wo auch seine Kollision
// ist), bleibt kLogSeconds liegen und verschwindet dann – zurück bleibt der Stumpf. Wächst ein Baum nach, wächst er
// sichtbar aus dem Boden.
// Was gefällt ist, bestimmt Forest; sync() gleicht die Darstellung daran an.
class TreeEffects {
public:
    // Für den Ton: Baum beginnt zu fallen (knarzt) bzw. schlägt auf
    struct SoundEvent {
        enum class Kind : uint8_t { Creak, Crash } kind;
        Vec3  position; // Stammfuß bzw. Stelle, an der die Krone aufschlägt (m)
        float height;   // Baumhöhe (m)
    };

    // Nach dem Laden einer Welt; heights = Höhe jedes Baums in m (gleiche Reihenfolge wie World::trees)
    void reset(const World& world, std::vector<float> heights);
    // Neue Sitzung: alle Bäume stehen, keine Animationen
    void clear();

    // Axthieb trifft (fromYaw = Blickrichtung des Spielers)
    void hit(int tree, float fromYaw);
    // Baum fällt in Richtung fallYaw und schlägt bei landing auf (Forest::fallOf). elapsed = Sekunden seit dem
    // Fällen; negativ: erst so viel später (damit er erst fällt, wenn die eigene Axt trifft)
    void fell(int tree, float fallYaw, float landing, float elapsed);
    // Axthieb auf den liegenden Stamm an der Stelle at (Späne zum Spieler hin, Blickrichtung fromYaw)
    void hitLog(const Vec3& at, float fromYaw);
    // Liegender Stamm wurde zerhackt: er verschwindet sofort, Holzscheite fliegen heraus und bleiben kurz liegen
    void clearLog(int tree, const Forest& forest);
    // Darstellung an den Zustand anpassen: gefällte ohne Animation (z. B. nach dem Beitritt) sofort als Stumpf,
    // nachgewachsene wachsen
    void sync(const Forest& forest);

    void update(float dt);

    // Bäume, die gerade anders aussehen (für FrameData::treeMotions)
    const std::vector<TreeMotion>& motions() const { return motions_; }
    // Nach update: wo der Stamm frei liegt (Physik bzw. Server), ihn dort zeichnen – Äste und Laub bleiben gekippt
    void attachTrunks(const Forest& forest);
    // Holzspäne als kleine Klötzchen
    void appendChips(MeshData& mesh) const;
    // Liegende Holzscheite (Forest: welche noch da sind) bis 60 m um around; hidden: schon aufgehoben (Vorhersage)
    void appendBillets(MeshData& mesh, const Forest& forest, double now, const Vec3& around,
                       const std::function<bool(int, int)>& hidden) const;
    // Gerade fallende Bäume (für Tests)
    int fallingCount() const;
    // Seit dem letzten Aufruf entstandene Ton-Ereignisse (leert die Liste)
    std::vector<SoundEvent> takeSoundEvents() { return std::exchange(soundEvents_, {}); }

private:
    enum class Phase : uint8_t { Standing, Shaking, Waiting, Falling, Lying, Felled, Growing };
    struct Anim {
        Phase phase = Phase::Standing;
        float tilt = 0, speed = 0; // Neigung und Winkelgeschwindigkeit
        float yaw = 0;             // Richtung
        float target = 0;          // Neigung, bei der er den Boden berührt
        float timer = 0;
        int   bounces = 0;
        bool  crownGone = false;   // beim Aufschlag zerfallen (nur noch der Stamm)
        bool  audible = false; // Fall wurde von Anfang an miterlebt (nicht erst beim Beitritt) -> Aufprall hören
    };
    struct Chip {
        Vec3  pos, vel, axis;
        float angle, spin, life;
        Vec3  color;
        bool  resting;
        Vec3  half{0.0175f, 0.006f, 0.011f}; // halbe Kantenlängen (m): Span 3,5 x 1,2 x 2,2 cm, Scheit größer
        Vec3  endColor{-1, 0, 0};            // Stirnseiten (x), < 0: wie color (Scheite: helles Holz, Rinde außen)
        float until = -1;                    // > 0: nach so vielen s nicht mehr zeichnen (fliegender Scheit landet)
        float age = 0;
    };
    void spawnChips(const Vec3& at, const Vec3& toward, int count);
    void breakCrown(int tree); // Laub und Rinde stieben auf, wo die Krone aufschlägt

    void  rebuildMotions();
    void  emitSound(SoundEvent::Kind kind, int tree);

    const World*       world_ = nullptr;
    std::vector<float> heights_;
    std::vector<Anim>  anims_;
    std::vector<int>   active_; // Bäume mit Phase != Standing
    std::vector<TreeMotion> motions_;
    std::vector<Chip>  chips_;
    std::vector<SoundEvent> soundEvents_;
    std::mt19937       rng_{12345};
};
