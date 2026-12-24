#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// Plants: what grows in a world. The engine knows no species – a species is a template of the project with the base
// type "plant" (logic/Project.cpp Project::plantCatalogOf); it says how the plant grows, what its leaves and its bark
// look like, and what felling it takes and gives. The engine only has the generic ways to grow (models/TreeModels),
// the patterns of leaves and bark (shaders/leafpattern.glsl, bark.frag) and what happens to a felled trunk (Felling.h).
//
// Where they stand: placed on a map (scene asset "plant") or by themselves in a landscape from the seed
// (WorldSettings::plants, PlantMix). Server and game build the same catalog from the same templates and grow the same
// skeletons from it, so trunk, height and collision agree (World).

// How a plant grows
enum class PlantGrowth : uint8_t {
    Forking = 0, // the trunk forks into branches, these into side branches, these into twigs; leaves at the ends
    Tiers = 1,   // a straight trunk up to the tip with tiers of branches around it (a conifer)
};
// What is drawn on the cards of the leaves (the order is that of the layers of the leaf atlas, leafpattern.glsl).
// Fronds: long arching feather leaves in a rosette instead of clusters of cards. None: a bare plant, no leaves at all
enum class LeafShape : uint8_t { Broad = 0, Small = 1, Twigs = 2, Tufts = 3, Fronds = 4, None = 5 };
// Pattern of the bark (the order is that in bark.frag). Ribs: a fleshy stem with lengthwise ribs. Cut: a cut face
enum class BarkPattern : uint8_t { Furrows = 0, Bands = 1, Plates = 2, Scales = 3, Ribs = 4, Cut = 5 };

constexpr int kMaxPlantKinds = 32;  // species of a project (a tree keeps its species in a byte, the models take memory)
constexpr int kMaxPlantShapes = 4;  // different models per species
constexpr int kMaxPlantPieces = 8;  // pieces a chopped trunk falls into (Felling: one bit each in the network)

// One species. Lengths in m at size 1, angles in degrees, shares 0..1
struct PlantDef {
    std::string name; // of the template: data of the project, shown as written

    // --- How it grows ---
    PlantGrowth growth = PlantGrowth::Forking;
    int   shapes = 3;     // different models; which one a plant has follows from its variant
    int   shapeSeed = 0;  // other number = other models
    float trunkMin = 4, trunkMax = 5;  // length of the trunk (Tiers: up to the tip)
    float trunkRadius = 0.32f;         // at the foot
    float trunkTip = 0.35f;            // radius at its end as a share of the foot
    float lean = 2.3f;                 // degrees at most
    float crooked = 0.06f;             // 0 = straight as a pole
    int   stems = 1;                   // so many out of the ground; the one in the middle is the trunk of the plant ...
    float stemSpread = 25;             // ... the others lean outwards by up to this much
    float roots = 1;                   // how much the foot widens into roots; 0 = it goes straight into the ground
    float crownStart = 0.5f;           // share of the (mean) trunk below the first branches
    float crownSpread = 0;             // Tiers: by how much more it may be, from plant to plant
    int   branches = 5;                // out of the trunk (Tiers: per tier)
    float branchAngle = 49, branchAngleTop = 49; // from the trunk: 0 = along it, 90 = level, more = hanging
    float branchLength = 0.75f;        // the lowest, share of the (mean) trunk
    float taper = 0.4f;                // how much shorter towards the tip
    float crownCurve = 1;              // Tiers: 1 = a straight cone, less = a rounder crown
    float branchThickness = 0.65f;     // share of what they grow from (Tiers: of the foot of the trunk)
    float branchTip = 0.25f;           // radius at their end as a share of that at their start
    float tierSpacing = 0.5f;          // Tiers: m from tier to tier
    bool  evenTiers = true;            // Tiers: the branches of a tier stand evenly around the trunk
    float gnarl = 0.2f;                // how crooked branches are
    float rise = 0.06f, droop = 0.25f; // branches bend upwards; the farther out or lower down, the more they sag
    float turnUp = 0;                  // they turn upwards soon after they leave the trunk (1 = a candelabra)
    float tipsUp = 0;                  // Tiers: the ends of the branches turn up again
    bool  roundTips = false;           // trunk and branches end round instead of in a point
    int   sideBranches = 4;            // out of a branch
    float sideAngle = 43, sideLength = 0.6f, sideStart = 0.3f;
    int   twigs = 3;                   // Forking: out of a side branch
    float twigAngle = 40, twigLength = 0.55f, twigStart = 0.35f;
    int   stubs = 0;                   // Tiers: dead stubs of branches below the crown

    // --- Leaves and bark (colors sRGB 0xRRGGBB) ---
    LeafShape   leaf = LeafShape::Broad;
    float       leafSize = 1.15f;      // m, a cluster of leaves (Twigs: factor on the width of a twig, Fronds: length)
    int         leafCards = 7;         // cards per cluster (Fronds: pairs of them in a rosette)
    bool        leafTop = false;       // leaves at the end of the trunk as well
    uint32_t    leafColor = 0x426C2D, throughColor = 0x739538; // throughColor: light that shines through a leaf
    BarkPattern bark = BarkPattern::Furrows;
    uint32_t    barkColor = 0x695B4D, furrowColor = 0x3C332B;
    uint32_t    barkTopColor = 0xA2693F; // farther up ...
    float       barkTopFrom = 0;         // ... from this height on (0 = nowhere)
    bool        moss = true;             // on one side of the foot
    bool        spines = false;          // Ribs: small light spines along the ribs
    uint32_t    woodColor = 0xCEAD81;    // inside: cut faces, chips, pieces

    // --- In the world ---
    float sizeMin = 0.8f, sizeMax = 1.35f; // where it grows by itself
    float shade = 3.8f;                    // m around the trunk the ground lies in the shade of its crown
    bool  dropsLeaves = true;              // lets a leaf fall now and then
    bool  blocks = true;                   // one bumps into its trunk; otherwise one walks and drives through it

    // --- Felling (Felling.h) ---
    bool        fellable = true;
    int         work = 12;        // points at size 1 until it falls (an item says how many a blow of it does)
    std::string item;             // what it gives (name of an item of the project) ...
    int         itemId = 0;       // ... its number (ItemId, 0 = nothing)
    int         yield = 1;        // for felling it
    int         pieces = 6;       // the chopped trunk falls into this many pieces (at size 1); 0 = into none
    int         pieceYield = 1;   // for picking up one of them
    float       regrow = 900;     // s until it stands again; 0 = never

    // (they rustle)
    bool hasLeavesOfTrees() const { return leaf == LeafShape::Broad || leaf == LeafShape::Small || leaf == LeafShape::Fronds; }
    bool operator==(const PlantDef&) const = default;
};

// The species of a project. Immutable once built; the number of a species (Tree::species) is its place in the list
struct PlantCatalog {
    std::vector<PlantDef> plants;
    std::vector<uint16_t> firstModel; // per species: its first model (they lie one after the other)
    int                   models = 0; // of all species together

    void finish(); // after filling `plants`: the models
    bool empty() const { return plants.empty(); }
    int  named(std::string_view name) const; // -1 = none (case does not matter)
    // The species a map means by this name: an empty or unknown one is the first; -1 if there is none at all
    int  meant(std::string_view name) const;
    int  modelOf(int species, float variant) const; // variant 0..1 within the species
    bool operator==(const PlantCatalog&) const = default;
};
const PlantCatalog& noPlants(); // the empty one

// Which plants grow by themselves in a landscape (WorldSettings::plants): "Oak 7, Birch 3 | Spruce 65, Pine 35" –
// groups divided by "|" form groves of their own, each as frequent as the others; within a group the plants stand
// mixed by their shares (a name without a number: 1). Names no template has are left out
struct PlantMix {
    struct Share {
        int   species = 0;
        float from = 0, to = 1; // its part of 0..1 within the group
    };
    std::vector<std::vector<Share>> groups;

    static PlantMix parse(std::string_view text, const PlantCatalog& plants);
    bool empty() const { return groups.empty(); }
    // grove 0..1 (a smooth noise over the landscape) picks the group, variant 0..1 the plant in it; returns the
    // species and leaves in variant where in its part it lies (0..1: which model)
    int pick(float grove, float& variant) const;
};
