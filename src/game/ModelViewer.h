#pragma once

#include <optional>
#include <span>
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

// Model viewer (main menu "Modelle", command line --viewer): shows the procedural models one by one in a studio - with
// the real renderer, so with the same light and shadows as in the game.
// Purely client-side and without game state (no network, nothing is saved).
//
// - Figures: the neutral one and those of the project (its races and figures: --project NAME --viewer), animations,
//   equipment per slot, color variant (player color/look)
// - Trees (only in a world that has some - the studio of the main menu has none, then they are not offered): the
// camera jumps to a real tree of the chosen species (the TreeRenderer draws trees with wind and detail levels, so you
// see them exactly as in the game)
// - Camp banner
// - A match: enemy in both built-in looks (animations like the figures, plus "Sterben"), crystal and bed (model from Blender, blanket
// in the player color)
// The camera circles around the model: dragging the mouse rotates, A/D rotate, W/S zoom; on request it rotates by
// itself.
class ModelViewer {
public:
    enum class Subject { Figure, Sprout, Tree, Banner, Monster, Crystal, Bed };
    static constexpr int kSubjectCount = 7;
    // Colors of the camp banner to look at (a project's factions have their own: rules/Faction.h)
    static constexpr uint32_t kBannerColors[] = {0x4E8A46, 0x4F6F9A, 0xB5532E, 0x8A6A3C};
    // Background of the studio, in one color: dark with a round floor under the model, or white or gray alone (for
    // pictures of a model)
    enum class Background { Dark, White, Grey };
    static constexpr int kBackgroundCount = 3;
    enum class Animation { Idle, Walk, Run, Jump, Chop, Hurt, Death };
    static constexpr int kAnimationCount = 7;

    // Set up in the middle of the world (ground height, collect the tree species it has)
    void open(const World& world);
    // Command line: "figure", "sprout", "banner", "enemy", "crystal", "bed" or the name of a race, a figure or a plant of
    // the project
    bool select(std::string_view key);
    bool setAnimation(std::string_view key); // "idle", "walk", "run", "jump", "strike", "hit", "die"

    // Move the camera (dragging the mouse, keys) and let the animation run on. pointerOverUi: the mouse is over a
    // control panel – a drag started there (e.g. at the time-of-day slider) does not rotate the camera
    void update(float dt, const Input& input, bool pointerOverUi);
    // Player figures and banner into mesh, the anime figure into toon (toon.frag, with culling), the bed into models
    // (nullptr: model not loaded, then the fallback model into mesh)
    void appendMeshes(MeshData& mesh, MeshData& toon, std::vector<ModelInstance>* models);
    Vec3 studioBackground() const; // linear
    std::span<const uint32_t> shownTrees() const; // the plant shown, as its number in the world (empty = none)
    // screenX: where the model should stand horizontally in the picture (0..1, left of the control panel); aspect =
    // width/height
    Camera camera(float aspect, float screenX) const;

    // For the UI (GameUi.cpp)
    Subject     subject = Subject::Figure;
    Animation   animation = Animation::Idle;
    EquipmentIds equipment{};
    uint8_t     look = 0;         // color variant and player color
    bool        autoTurn = true;  // camera circles by itself
    float       distanceScale = 1; // zoom: factor on the distance that fits the model
    Background  background = Background::Dark;
    bool        showUi = true;    // H hides the control panels (only the model in the picture)

    // The next (step +1) or previous thing to show that there is something of
    void nextSubject(int step);
    // The upright figures to look at: the neutral one, then the races and figures of the project (names of templates)
    struct Figure {
        std::string name; // empty: the neutral one
        FigureShape shape;
    };
    const Figure& figure() const { return figures_[(size_t)figureIndex_]; }
    void nextFigure(int step);
    // Species of the plants in the world (names of their templates) and which one is shown
    const std::vector<std::string>& treeSpecies() const { return species_; }
    int  speciesIndex() const { return speciesIndex_; }
    void nextSpecies();
    // Next tree of the same species (different growth, different size)
    void nextTree();
    // View direction of the camera (radians, like Camera::yaw/pitch; yaw = π looks at the figure from the front); stops
    // the rotation
    void setView(float yaw, float pitch);
    std::string treeDescription() const;

    // Switch the item on an equipment slot onwards (all matching ones, then "nothing")
    void nextItem(int slot);
    static const char* animationName(Animation a);
    static const char* subjectName(Subject s);
    static const char* backgroundName(Background b);

private:
    struct Orbit {
        Vec3  target;   // look-at point (m)
        float distance; // m
    };
    Orbit orbit() const;
    const Tree* shownTree() const;
    void rankTrees(); // trees of the chosen species: freestanding ones first (otherwise the camera sits inside the neighboring tree)

    const World*             world_ = nullptr;
    Vec3                     stage_{};        // foot point of the figure or banner (studio: high above the ground)
    MeshData                 sproutMesh_;     // anime figure, built once (high resolution)
    Vec3                     sproutAt_{};     // built there
    std::vector<Figure>      figures_{1};
    int                      figureIndex_ = 0;
    std::vector<std::string> species_;
    int                      speciesIndex_ = 0;
    int                      treeOrdinal_ = 0; // which tree of this species from rankedTrees_
    std::vector<uint32_t>    rankedTrees_;     // indices into world.trees()
    // Camera around the model (radians); the figure looks along -z, so the camera at first obliquely from the front (+z
    // direction)
    float                    yaw_ = kPi - 0.6f, pitch_ = -0.18f;
    float                    lastMouseX_ = -1, lastMouseY_ = -1;
    PlayerAnimation          anim_;
};
