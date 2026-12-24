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

// Model viewer (main menu "Modelle", command line --viewer): shows the procedural models one by one on a clearing of
// the menu world – with the real renderer, so with the same light, shadows and fog as in the game.
// Purely client-side and without game state (no network, nothing is saved).
//
// - Figures: every race, animations, equipment per slot, color variant (player color/look)
// - Trees: the camera jumps to a real tree of the chosen species in the world (the TreeRenderer draws trees with wind
// and detail levels, so you see them exactly as in the game)
// - Camp banner
// - A match: enemy in both built-in looks (animations like the figures, plus "Sterben"), nexus and bed (model from Blender, blanket
// in the player color)
// The camera circles around the model: dragging the mouse rotates, A/D rotate, W/S zoom; on request it rotates by
// itself.
class ModelViewer {
public:
    enum class Subject { Figure, Sprout, Tree, Banner, Monster, Nexus, Bed };
    static constexpr int kSubjectCount = 7;
    // Colors of the camp banner to look at (a project's factions have their own: rules/Faction.h)
    static constexpr uint32_t kBannerColors[] = {0x4E8A46, 0x4F6F9A, 0xB5532E, 0x8A6A3C};
    // Background: the world, or empty in one color (studio: only the model, without sky, ground, trees)
    enum class Background { World, White, Grey };
    static constexpr int kBackgroundCount = 3;
    enum class Animation { Idle, Walk, Run, Jump, Chop, Hurt, Death };
    static constexpr int kAnimationCount = 7;

    // Set up on the clearing of the world (ground height, collect the tree species of the world)
    void open(const World& world);
    // Command line: "human", "elf", "orc", "mossling", "sprout", tree species ("oak", "birch", "spruce", "pine"),
    // "banner", "enemy", "nexus" or "bed"
    bool select(std::string_view key);
    bool setAnimation(std::string_view key); // "idle", "walk", "run", "jump", "strike", "hit", "die"

    // Move the camera (dragging the mouse, keys) and let the animation run on. pointerOverUi: the mouse is over a
    // control panel – a drag started there (e.g. at the time-of-day slider) does not rotate the camera
    void update(float dt, const Input& input, bool pointerOverUi);
    // Player figures and banner into mesh, the anime figure into toon (toon.frag, with culling), the bed into models
    // (nullptr: model not loaded, then the fallback model into mesh)
    void appendMeshes(MeshData& mesh, MeshData& toon, std::vector<ModelInstance>* models);
    // Background color (linear) in the studio, otherwise empty
    std::optional<Vec3> studioBackground() const;
    // screenX: where the model should stand horizontally in the picture (0..1, left of the control panel); aspect =
    // width/height
    Camera camera(float aspect, float screenX) const;

    // For the UI (GameUi.cpp)
    Subject     subject = Subject::Figure;
    Race        race = Race::Moosling;
    Animation   animation = Animation::Idle;
    EquipmentIds equipment{};
    uint8_t     look = 0;         // color variant and player color
    bool        autoTurn = true;  // camera circles by itself
    float       distanceScale = 1; // zoom: factor on the distance that fits the model
    Background  background = Background::World;
    bool        showUi = true;    // H hides the control panels (only the model in the picture)

    // Tree species in the world (name as treeSpeciesName) and which one is shown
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
    Vec3                     ground_{};       // clearing (ground in the middle of the world)
    Vec3                     stage_{};        // foot point of the figure or banner (in the studio high above the clearing)
    MeshData                 sproutMesh_;     // anime figure, built once (high resolution)
    Vec3                     sproutAt_{};     // built there
    std::vector<std::string> species_;
    int                      speciesIndex_ = 0;
    int                      treeOrdinal_ = 0; // which tree of this species from rankedTrees_
    std::vector<int>         rankedTrees_;     // indices into world.trees()
    // Camera around the model (radians); the figure looks along -z, so the camera at first obliquely from the front (+z
    // direction)
    float                    yaw_ = kPi - 0.6f, pitch_ = -0.18f;
    float                    lastMouseX_ = -1, lastMouseY_ = -1;
    PlayerAnimation          anim_;
};
