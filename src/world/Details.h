#pragma once

#include <cstdint>
#include <string>

// What a landscape has besides its ground and its plants: small things lying and growing on the ground (details) and what
// lives in its air. All of it is only to look at and to hear - no collision, nothing the rules know, not a byte in the
// snapshots: every client makes the same from the seed, the shared time and the templates of the project.
//
// A detail is a template of the base type "detail" (Project::detailsOf): how it looks, how large it is, how many there are and
// where. A landscape names those that lie in it (its field "details"); one without any has a bare ground and pays
// nothing for it. models/PropModels.cpp builds them into one fixed mesh, effects/Ambience moves the life.

// The built-in shapes; every one takes its colors from the template
enum class DetailLook : uint8_t {
    Stone = 0,   // angular, partly sunk into the ground
    Boulder = 1, // finer, jagged, with ledges like layered rock
    Fern = 2,    // a rosette of feathered fronds
    Branch = 3,  // lies on the ground, with one or two twigs
    Reed = 4,    // a tuft of narrow stalks, some with a spike
};
constexpr int kDetailLooks = 5;

struct DetailDef {
    std::string name; // of the template
    DetailLook  look = DetailLook::Stone;
    std::string model; // a .glb of the project instead of the built-in shape (its longest side gets the size below)
    // Colors, sRGB 0xRRGGBB: from the first into the second (along a leaf, from face to face of a stone); the third lies on
    // top of a share of the stones (moss, snow) or is that of the spikes of a reed
    uint32_t    color = 0x77736A, secondColor = 0x5E5A52, topColor = 0x4C5A26;
    float       topShare = 0.5f; // 0..1
    float       sizeMin = 0.15f, sizeMax = 0.5f; // m: radius of a stone, length of a frond or a branch, height of a reed
    float       sway = 1;  // bends in the wind (fern, reed, model): 1 = as usual, 0 = stiff
    // How many: pieces per 100 m2 of ground. At most one lies in a cell of 3 m, so all details of a landscape together come
    // to 11 at most
    float       scattered = 0;   // anywhere
    float       underPlants = 0; // below crowns
    float       slopes = 0;      // where it is steep
    float       shore = 0;       // pieces per 10 m of the shore of the pond (at most 14)
    bool        groups = false;  // not evenly spread but in patches
    bool        sources = false; // stones and boulders: also the rocks around the sources of rivers

    bool operator==(const DetailDef&) const = default;
};

// What moves in the air and on the ground of a landscape (fields of its template; 0 = none, 1 = as usual, up to 3)
struct LandscapeLife {
    float    fogBanks = 0;    // drift in the morning and at night, mostly in hollows and at the pond
    float    birds = 0;       // flocks by day, and what is heard of them: calls by day, an owl at night
    float    butterflies = 0; // by day
    float    beetles = 0;     // crawl over the ground by day
    float    midges = 0;      // swarms at the water by day
    float    fireflies = 0;   // glow at night
    float    frogs = 0;       // only heard, at night at the water
    uint32_t birdColor = kBirdColor, butterflyColor = kButterflyMix, fireflyColor = kFireflyColor; // sRGB
    static constexpr uint32_t kBirdColor = 0x343334, kFireflyColor = 0xC3F376;
    static constexpr uint32_t kButterflyMix = 0xFFFFFF; // white: a mix of white, yellow and brown ones

    float insects() const { return butterflies > beetles ? (butterflies > midges ? butterflies : midges)
                                                         : (beetles > midges ? beetles : midges); } // (they chirp at night)
    bool operator==(const LandscapeLife&) const = default;
};
