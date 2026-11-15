#pragma once

#include <random>
#include <vector>

#include "math/Math.h"
#include "renderer/MeshData.h"
#include "renderer/ParticleData.h"

class World;

// Wie Treffer aussehen (nur auf dem Client, reine Optik): Blutstropfen fliegen in Schlagrichtung aus der
// getroffenen Figur und bleiben als Flecken auf dem Boden liegen, über dem Getroffenen steigen Schadenszahlen auf.
// Ausgelöst wird alles aus dem Leben im Snapshot (Game::onCombatSnapshot), das jeder Client für jeden Spieler
// kennt – so sehen alle Spieler dieselben Treffer.
//
// Leistung: Tropfen und Flecken sind kleine Quader, die jedes Frame neu ins dynamische Mesh kommen
// (je 24 Ecken, höchstens kMaxDrops + kMaxSplats, also unter 13 000 Ecken – vergleichbar mit einer Figur).
class CombatEffects {
public:
    // Woraus die Splitter sind: Blut (Figuren), Holz mit Moos (Waldwesen, Bäume), Stein (Felsen, Erz)
    enum class Material { Blood, Wood, Stone };

    struct Number {
        Vec3  pos;     // Startpunkt über dem Kopf (m)
        int   amount;  // Schaden
        float age = 0; // s
        bool  killing; // der tödliche Treffer (größer, golden)
        bool  mine;    // vom eigenen Spieler (die anderen zeigen keine Zahlen, nur Blut)
    };

    void reset(const World& world) { world_ = &world; clear(); }
    void clear();

    // Treffer an der Figur mit Fußpunkt feet. direction = waagrechte Schlagrichtung (vom Angreifer zum Ziel).
    // mine: der eigene Spieler hat getroffen (dann mit Schadenszahl)
    void hit(const Vec3& feet, const Vec3& direction, int damage, bool killed, bool mine,
             Material material = Material::Blood);
    // Aufprall an einer Stelle (Axt in Holz, Spitzhacke in Stein, eigener Treffer an einer Figur): ein kurzer heller
    // Blitz, Funken (Stein: viele) und count Splitter des Materials in Schlagrichtung
    void impact(const Vec3& at, const Vec3& direction, Material material, int count);
    // Nur die Schadenszahl (das Blut kam schon vorhergesagt beim Auftreffen der eigenen Axt)
    void number(const Vec3& feet, int damage, bool killed);

    void update(float dt);

    void appendBlood(MeshData& mesh) const;
    void appendParticles(std::vector<ParticleInstance>& out) const; // Blitze und Funken (additiv leuchtend)
    const std::vector<Number>& numbers() const { return numbers_; }

    static constexpr float kNumberSeconds = 1.1f; // so lange steigt eine Zahl auf

private:
    struct Drop {
        Vec3  pos, vel;
        Vec3  size;  // Halbachsen (m)
        float yaw;   // Drehung um die Hochachse (Flecken)
        float life;  // s bis zum Verschwinden
        bool  splat; // liegt als Fleck am Boden
        Vec3  color; // kodiert wie im Figuren-Mesh (Farbe + 2 * Material)
    };
    struct Spark {
        Vec3  pos, vel;
        float life, maxLife; // s
        float size;          // m (halbe Kante)
        Vec3  color;         // linear
    };

    const World*        world_ = nullptr;
    std::vector<Drop>   drops_;
    std::vector<Spark>  sparks_;
    std::vector<Number> numbers_;
    std::mt19937        rng_{4242};
};
