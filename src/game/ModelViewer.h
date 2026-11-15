#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "models/MonsterModel.h"
#include "models/PlayerModel.h"
#include "renderer/Camera.h"
#include "renderer/MeshData.h"
#include "renderer/ModelData.h"
#include "world/Trees.h"

class Input;
class World;

// Modellbetrachter (Hauptmenü "Modelle", Befehlszeile --viewer): zeigt die prozeduralen Modelle einzeln auf einer
// Lichtung der Menüwelt – mit dem echten Renderer, also mit demselben Licht, Schatten und Nebel wie im Spiel.
// Rein clientseitig und ohne Spielzustand (kein Netz, nichts wird gespeichert).
//
// - Figuren: jede Rasse, Animationen, Ausrüstung je Platz, Farbvariante (Spielerfarbe/look)
// - Bäume: die Kamera springt zu einem echten Baum der gewählten Art in der Welt (Bäume zeichnet der TreeRenderer
//   mit Wind und Detailstufen, so sieht man sie genau wie im Spiel)
// - Lagerbanner
// - Verteidigung: Waldwesen (Animationen wie die Figuren, dazu "Sterben"), Nexus und Bett (Modell aus Blender, Decke
//   in der Spielerfarbe)
// Kamera kreist um das Modell: Maus ziehen dreht, A/D drehen, W/S zoomen; auf Wunsch dreht sie sich von selbst.
class ModelViewer {
public:
    enum class Subject { Figure, Sprout, Tree, Banner, Monster, Nexus, Bed };
    static constexpr int kSubjectCount = 7;
    // Hintergrund: die Welt, oder leer in einer Farbe (Studio: nur das Modell, ohne Himmel, Boden, Bäume)
    enum class Background { World, White, Grey };
    static constexpr int kBackgroundCount = 3;
    enum class Animation { Idle, Walk, Run, Jump, Chop, Hurt, Death };
    static constexpr int kAnimationCount = 7;

    // Auf der Lichtung der Welt aufstellen (Bodenhöhe, Baumarten der Welt sammeln)
    void open(const World& world);
    // Kommandozeile: "mensch", "elf", "orc", "moosling", "sproessling", Baumart ("eiche", ...), "banner", "waldwesen",
    // "nexus" oder "bett"
    bool select(std::string_view key);
    bool setAnimation(std::string_view key); // "stehen", "gehen", "rennen", "springen", "hieb", "treffer", "sterben"

    // Kamera bewegen (Maus ziehen, Tasten) und Animation weiterlaufen lassen. pointerOverUi: die Maus steht über einer
    // Bedienleiste – ein dort begonnenes Ziehen (z. B. am Uhrzeit-Regler) dreht nicht die Kamera
    void update(float dt, const Input& input, bool pointerOverUi);
    // Spielfiguren und Banner nach mesh, die Anime-Figur nach toon (toon.frag, mit Culling), das Bett nach models
    // (nullptr: Modell nicht geladen, dann das Ersatzmodell nach mesh)
    void appendMeshes(MeshData& mesh, MeshData& toon, std::vector<ModelInstance>* models);
    // Hintergrundfarbe (linear) im Studio, sonst leer
    std::optional<Vec3> studioBackground() const;
    // screenX: wo das Modell waagerecht im Bild stehen soll (0..1, links neben der Bedienleiste); aspect = Breite/Höhe
    Camera camera(float aspect, float screenX) const;

    // Für die Oberfläche (GameUi.cpp)
    Subject     subject = Subject::Figure;
    Race        race = Race::Moosling;
    Animation   animation = Animation::Idle;
    EquipmentIds equipment{};
    uint8_t     look = 0;         // Farbvariante und Spielerfarbe
    bool        autoTurn = true;  // Kamera kreist von selbst
    float       distanceScale = 1; // Zoom: Faktor auf den Abstand, der zum Modell passt
    Background  background = Background::World;
    bool        showUi = true;    // H blendet die Bedienleisten aus (nur das Modell im Bild)

    // Baumarten in der Welt (Name wie treeSpeciesName) und welche gezeigt wird
    const std::vector<std::string>& treeSpecies() const { return species_; }
    int  speciesIndex() const { return speciesIndex_; }
    void nextSpecies();
    // Nächster Baum derselben Art (anderer Wuchs, andere Größe)
    void nextTree();
    // Blickrichtung der Kamera (Bogenmaß, wie Camera::yaw/pitch; yaw = π schaut die Figur von vorn an); hält das Drehen an
    void setView(float yaw, float pitch);
    std::string treeDescription() const;

    // Gegenstand auf einem Ausrüstungsplatz weiterschalten (alle passenden, dann "nichts")
    void nextItem(int slot);
    static const char* animationName(Animation a);
    static const char* subjectName(Subject s);
    static const char* backgroundName(Background b);

private:
    struct Orbit {
        Vec3  target;   // Blickpunkt (m)
        float distance; // m
    };
    Orbit orbit() const;
    const Tree* shownTree() const;
    void rankTrees(); // Bäume der gewählten Art: frei stehende zuerst (sonst steckt die Kamera im Nachbarbaum)

    const World*             world_ = nullptr;
    Vec3                     ground_{};       // Lichtung (Boden in der Mitte der Welt)
    Vec3                     stage_{};        // Fußpunkt der Figur bzw. des Banners (im Studio hoch über der Lichtung)
    MeshData                 sproutMesh_;     // Anime-Figur, einmal gebaut (hoch aufgelöst)
    Vec3                     sproutAt_{};     // dort gebaut
    std::vector<std::string> species_;
    int                      speciesIndex_ = 0;
    int                      treeOrdinal_ = 0; // der wievielte Baum dieser Art aus rankedTrees_
    std::vector<int>         rankedTrees_;     // Indizes in world.trees()
    // Kamera um das Modell (Bogenmaß); die Figur schaut nach -z, die Kamera also anfangs schräg von vorn (+z-Richtung)
    float                    yaw_ = kPi - 0.6f, pitch_ = -0.18f;
    float                    lastMouseX_ = -1, lastMouseY_ = -1;
    PlayerAnimation          anim_;
};
