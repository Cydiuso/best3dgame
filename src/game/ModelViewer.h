#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "models/PlayerModel.h"
#include "renderer/Camera.h"
#include "renderer/MeshData.h"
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
// Kamera kreist um das Modell: Maus ziehen dreht, A/D drehen, W/S zoomen; auf Wunsch dreht sie sich von selbst.
class ModelViewer {
public:
    enum class Subject { Figure, Tree, Banner };
    enum class Animation { Idle, Walk, Run, Jump, Chop, Hurt };
    static constexpr int kAnimationCount = 6;

    // Auf der Lichtung der Welt aufstellen (Bodenhöhe, Baumarten der Welt sammeln)
    void open(const World& world);
    // Kommandozeile: "mensch", "elf", "orc", "moosling", Baumart ("eiche", ...) oder "banner"; false = unbekannt
    bool select(std::string_view key);
    bool setAnimation(std::string_view key); // "stehen", "gehen", "rennen", "springen", "hieb", "treffer"

    // Kamera bewegen (Maus ziehen, Tasten) und Animation weiterlaufen lassen. pointerOverUi: die Maus steht über einer
    // Bedienleiste – ein dort begonnenes Ziehen (z. B. am Uhrzeit-Regler) dreht nicht die Kamera
    void update(float dt, const Input& input, bool pointerOverUi);
    void appendMeshes(MeshData& mesh) const;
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

    // Baumarten in der Welt (Name wie treeSpeciesName) und welche gezeigt wird
    const std::vector<std::string>& treeSpecies() const { return species_; }
    int  speciesIndex() const { return speciesIndex_; }
    void nextSpecies();
    // Nächster Baum derselben Art (anderer Wuchs, andere Größe)
    void nextTree();
    std::string treeDescription() const;

    // Gegenstand auf einem Ausrüstungsplatz weiterschalten (alle passenden, dann "nichts")
    void nextItem(int slot);
    static const char* animationName(Animation a);

private:
    struct Orbit {
        Vec3  target;   // Blickpunkt (m)
        float distance; // m
    };
    Orbit orbit() const;
    const Tree* shownTree() const;
    void rankTrees(); // Bäume der gewählten Art: frei stehende zuerst (sonst steckt die Kamera im Nachbarbaum)

    const World*             world_ = nullptr;
    Vec3                     stage_{};        // Fußpunkt der Figur bzw. des Banners
    std::vector<std::string> species_;
    int                      speciesIndex_ = 0;
    int                      treeOrdinal_ = 0; // der wievielte Baum dieser Art aus rankedTrees_
    std::vector<int>         rankedTrees_;     // Indizes in world.trees()
    // Kamera um das Modell (Bogenmaß); die Figur schaut nach -z, die Kamera also anfangs schräg von vorn (+z-Richtung)
    float                    yaw_ = kPi - 0.6f, pitch_ = -0.18f;
    float                    lastMouseX_ = -1, lastMouseY_ = -1;
    PlayerAnimation          anim_;
};
