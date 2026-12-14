#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "math/Math.h"
#include "renderer/image/ImageFile.h"

class Overlay;
class ScreenSprites;
struct OverlayLighting;
class Scene;
struct SceneEntity;
class Terrain;
struct MonsterDef;

// The picture of a map in 2D (scene/Scene.h Scene::flat): a level drawn flat from the side, of pixel pictures instead of
// a world in 3D - the renderer draws no world for it (FrameData::screenOnly), all of it goes into the overlay before the
// HUD, every pixel of a picture a sharp square (Overlay::pixelSprite). The game draws the match with it (players,
// enemies, crates where the server has them), the editor the scene it edits.
//
// Scale: a picture has kPixelsPerMeter pixels per m (a block of 2 m is 16 x 16); FlatCamera::pixels says how many pixels
// of the screen one of them takes. Positions are rounded to whole pixels of the screen (not of the pictures: the view
// glides smoothly instead of jumping a picture pixel - 4 screen pixels - at a time); the tiles still meet exactly, as a
// picture pixel is a whole number of screen pixels.
//
// What it draws of a scene: blocks (their tile), the crystal (model.nexus), pickups, enemies, crates, figures - each
// with a built-in look of the engine (assets/pixel/looks.txt, "look:NAME" in the sprite atlas) or the image of the
// project it names: an object of the map its SceneEntity::picture, an enemy the one of its template
// (MonsterStyle::picture), a figure the one of its character (CharacterStyle::picture). Any other object of the map
// (a model, a shape, a tree, a structure ...) shows only with a picture of its own. Behind them a sky after the time
// of day with clouds and two rows of hills, or the backdrops of the scene (Scene::backdrops) in front of the clouds.
struct FlatCamera {
    float x = 0, y = 0;  // m: the point of the play plane in the middle of the view
    float pixels = 4;    // pixels of the screen per pixel of a picture
};

// How the camera of a map in 2D follows a figure, as in good platformers: ahead in the running direction (the lead
// swings over slowly when it turns, so a short turn does not throw the view about), and up and down only to where the
// figure stands - a jump does not move the view, unless the figure leaves its middle part (high up, or falling below
// the ground it stood on). Eased without depending on the frame rate
struct FlatFollow {
    float x = 0, y = 0;   // m: the point the view is centred on
    float lead = 0;       // m: ahead of the figure now (towards lead * facing)
    float ground = 0;     // m: height of the feet when the figure last stood
    bool  placed = false; // (the first time it is put there at once)
    // feet: of the figure; facing: +1 right, -1 left; lead and height: of the camera of the character (m)
    void update(const Vec3& feet, bool onGround, float facing, float leadAhead, float height, float dt);
};

// What a picture of a map in 2D does with shadows (FlatView::picture)
enum class FlatCast : uint8_t {
    None,  // it moves or glows: it neither holds light back nor takes the shade of what stands behind
    Solid, // solid in the play plane and standing still (a block, a fixed crate): it holds all light back
    Tall,  // a decoration behind the play plane, taller than 2 m (a tree, a pillar): it shades the sun, nothing else
    Low,   // a lower decoration (a bush, grass): it holds no light back and lies in the shade of the tall ones
};

// What holds light back on a map in 2D in one frame (Overlay::shadowMask): a bit per picture pixel of the map, around
// the view. FlatView fills it while it draws. bits: what stands still and is solid (blocks, fixed crates) - not what
// moves (figures, enemies, loose crates: all of it lies in one plane, a shadow thrown sideways from a figure onto the
// ground beside it is no shadow anybody knows, and it jumps about with every step; they get a shadow on the ground
// below them instead, FlatView::groundShadow). shade: tall decorations behind the play plane (trees) - they shade the
// sun on the ground and on low decorations, softer than a block does, and leave lamps alone (a torch carried past a
// trunk would swing a wedge of shadow about). Kept by the caller so its memory is reused
struct FlatShadows {
    int col0 = 0, row0 = 0, cols = 0, rows = 0; // picture pixels from the plane's origin, x right, y down
    std::vector<uint32_t> bits, shade;
    void set(int col, int row, bool behind = false) {
        const int c = col - col0, r = row - row0;
        if (c < 0 || r < 0 || c >= cols || r >= rows) return;
        const size_t i = (size_t)r * (size_t)cols + (size_t)c;
        (behind ? shade : bits)[i / 32] |= 1u << (i % 32);
    }
    bool get(int col, int row) const {
        const int c = col - col0, r = row - row0;
        if (c < 0 || r < 0 || c >= cols || r >= rows) return false;
        const size_t i = (size_t)r * (size_t)cols + (size_t)c;
        return (bits[i / 32] >> (i % 32) & 1u) != 0;
    }
};

// The built-in looks (assets/pixel/looks.txt) as images named "look:NAME" - ScreenSprites::build packs them
std::vector<std::pair<std::string, ImageFile>> flatLooks();
// Pixels of the screen per pixel of a picture: the camera's value, or (0) as many as show about 22 m of height
float flatPixels(float cameraPixels, float viewHeight);

class FlatView {
public:
    static constexpr float kPixelsPerMeter = 8;

    // Frames of a figure (picture "figure.*"): standing, two steps of running, in the air
    enum class Pose : uint8_t { Stand, Run1, Run2, Air };
    // The pose of a figure by its motion: in the air (or rising/falling), running (the step after the way it went:
    // `walked` m), standing
    static Pose pose(bool onGround, float speedX, float speedY, float walked);

    // A picture into the rectangle x, y, w, h of the screen (pixels)
    FlatView(Overlay& overlay, const ScreenSprites& sprites, const FlatCamera& camera, float x, float y, float w, float h);

    // The sky by the time of day (hours 0..24) with clouds and two rows of hills behind the level (they move slower:
    // depth) - or, where backdrops name images of the atlas (far to near), those images repeated to the sides
    void sky(float hours, const std::vector<std::string>& backdrops = {}) const;
    // What of the scene stands still: blocks, the crystal, fixed crates and decorations, and every other object with a
    // picture of its own (not pickups, enemies, crates of the physics, starts and volumes: the caller draws those where
    // they are now). Hidden ones are left out
    // The width of the level: from the left edge of its leftmost block to the right edge of its rightmost (m); false
    // without blocks. The camera of the game stays inside it, so the world never ends in empty space at the sides
    static bool levelBounds(const Scene& scene, const Terrain& terrain, float& minX, float& maxX);
    // time: s (the mist of the depth drifts with it; the game's clock, so test runs with screenshots stay the same).
    // Objects that give light (SceneEntity::glow; a torch of the scene) are kept for finishLight
    void level(const Scene& scene, const Terrain& terrain, float time) const;
    // Shadows: from now on what is drawn and solid is put into shadows (and so are those just outside the view whose
    // shadow may fall into it); finishLight hands it to the light block
    void beginShadows(FlatShadows& shadows) const;
    // After everything lit of the map: the lights of its objects (as many as the block still takes, the nearest to
    // the middle of the view first - the torches of figures were added before) and the shadow mask into the block
    void finishLight(int block) const;
    // The haze of the depth in front of everything of the map (after the figures, before frames and names): the deeper,
    // the darker, with drifting mist - a figure that falls into a pit sinks into it. time: as for level
    void depthHaze(float time) const;
    // The light of the hour (0..24) on this view, for Overlay::lighting: the sun rises at 6 on the left and sets at 18
    // on the right (golden low, white high), the moon the other way at night (weak, blue), an ambient light from deep
    // blue at night to bright by day, violet at dusk; the light of the sky fades out below the ground (the depth)
    OverlayLighting lighting(float hours) const;
    // A torch held by a figure (CharacterStyle::light): its picture at the hand - its flame glows, so it is not lit -
    // and a flickering warm light of radius m into the light block (Overlay::lighting); time: s
    void torch(int block, const Vec3& feet, float facing, float radius, float time) const;
    // Whether the atlas has an image of this name (a picture to draw instead of a built-in look)
    bool has(const std::string& picture) const;
    // A pickup (AssetDef::sub of "pickup.*") with its foot point; it bobs a little with the time (s). picture: an image
    // of the atlas instead of the built-in look (empty or missing: the look)
    void pickup(const Vec3& feet, uint8_t kind, float time, const std::string& picture = {}) const;
    // A figure of the side view (PlayerState::figure: 0..4) looking to the right (facing > 0) or left; tint multiplies.
    // picture: an image of four frames (Pose) instead of the built-in figure
    void figure(const Vec3& feet, uint8_t figure, float facing, Pose pose, uint32_t tint = 0xFFFFFFFF,
                const std::string& picture = {}) const;
    // An enemy of this template: its picture or the slime of the engine in its body color; moving: it squeezes as it
    // goes. hurt: s since a hit (it blinks red for kHurtSeconds), death: s since it was defeated (squashed flat, then it
    // fades away within kDeathSeconds); -1 = not
    static constexpr float kHurtSeconds = 0.3f, kDeathSeconds = 0.8f;
    void enemy(const Vec3& feet, const MonsterDef& def, float facing, bool moving, float time, float hurt = -1,
               float death = -1) const;
    // The tint of a figure hit hurt s ago: red blinking for kHurtSeconds, otherwise white (no change)
    static uint32_t hurtTint(float hurt);
    // A crate (0.8 m) turned by angle (radians, counterclockwise in the plane: its turn about z); picture: an image
    // instead of the built-in crate (drawn 0.8 m wide, turned with it)
    // casts: it stands still and is solid - it holds light back (a loose one does not: it gets the shadow on the ground
    // below it; a decoration neither - it lies in the shade of trees as the fixed one does)
    void crate(const Vec3& feet, float angle, const std::string& picture = {}, uint32_t tint = 0xFFFFFFFF,
               bool casts = true) const;
    // The shadow of something that moves on the ground below it (within 3 m): two rows of pixels, narrower and paler
    // the higher it is above the ground - it says where a figure in the air will land. width: of the thing (m). Only
    // between beginShadows and finishLight (it looks the ground up in what was drawn solid: call it after level)
    void groundShadow(const Vec3& feet, float width) const;
    // A name over a figure (other players)
    void name(const Vec3& feet, const std::string& text, uint32_t rgba) const;
    // A frame around a box of the plane (editor: selection, volumes, the start), thickness in screen pixels
    void outline(float minX, float minY, float maxX, float maxY, uint32_t rgba, float thickness = 2) const;

    // Screen <-> plane
    float screenX(float x) const;
    float screenY(float y) const;
    float planeX(float sx) const;
    float planeY(float sy) const;

private:
    // (the haze of the depth, Overlay::haze: front 0 behind the level, 1 in front of it)
    void haze(float time, int front) const;
    // (sky: an image of the scene behind the level; depth = share of the camera's motion it follows, tint its colour)
    void backdrop(const std::string& name, float depth, uint32_t tint) const;
    // (sky: what the backdrops and hills are multiplied with at this hour - darker and bluer at night, 0xRRGGBB)
    uint32_t daylight(float hours) const;
    // (level: the light an object gives - SceneEntity::glow - from three quarters of its height m above its feet)
    void glow(const SceneEntity& e, const Vec3& feet, float height) const;
    // (a light of the map for finishLight: at a point of the plane, reach m, colour 0xRRGGBB times strength)
    void addMapLight(const Vec3& at, float reach, uint32_t rgb, float strength) const;
    // (picture, crate: puts the solid pixels of a picture drawn at left, top, w x h into the shadow mask - frame
    // frameWidth pixels wide from u0 of the atlas, mirrored, turned by angle about its middle)
    // (behind: into the mask of what only shades the sun - FlatShadows::shade)
    void castShadow(const ScreenSprites& sprites, float u0, float v0, int frameWidth, int height, float left, float top,
                    float w, float h, bool mirror, float angle, bool behind = false) const;
    // (backdrop: the colour below a layer - the average of the bottom row of its picture, pixels wide from u0 at the
    // row ending at v1 in the atlas, times tint; 0xRRGGBBAA)
    uint32_t bottomColor(float u0, float v1, int pixels, uint32_t tint) const;
    // A picture of the atlas (frame of frames) with its bottom middle at the foot point, size in pixels of the picture
    // heightScale: squashed to this share of its height (it keeps standing on its foot point); sheet: frames side by
    // side an image without its own count has (a PNG: 1 unless said here; a pixel picture says it in its line "pixels")
    // cast: what it does with shadows (it casts none while it is see-through: tint alpha below 255)
    void picture(const std::string& name, const Vec3& feet, int frame, bool mirror, uint32_t tint = 0xFFFFFFFF,
                 float angle = 0, float heightScale = 1, int sheet = 1, FlatCast cast = FlatCast::None) const;

    Overlay&             overlay_;
    const ScreenSprites& sprites_;
    FlatCamera           camera_;
    float                x_, y_, w_, h_;
    float                originX_, originY_; // screen position of the point 0, 0 of the plane (whole pixels)
    // A light of an object of the map (level), added by finishLight: screen position, radius (pixels), colour
    struct MapLight {
        float x, y, radius;
        float color[3];
    };
    mutable std::vector<MapLight> mapLights_;
    mutable FlatShadows*          shadows_ = nullptr;
};
