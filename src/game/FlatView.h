#pragma once

#include <cstdint>
#include <span>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "math/Math.h"
#include "renderer/image/ImageFile.h"
#include "renderer/overlay/FlatLayer.h"
#include "rules/Race.h"
#include "scene/Scene.h"

class Overlay;
class PieceMotion;
class PixelGround;
class ScreenSprites;
struct FlatLayer;
struct FlatLighting;
class Scene;
struct SceneEntity;
class Terrain;
struct MonsterDef;

// The picture of a map in 2D (scene/Scene.h Scene::flat): a level drawn flat from the side, of pixel pictures instead of
// a world in 3D - the renderer draws no world for it (FrameData::screenOnly), all of it goes into the overlay before the
// HUD, every pixel of a picture a sharp square (FlatLayer::picture, drawn by the FlatRenderer). The game draws the match with it (players,
// enemies, crates where the server has them), the editor the scene it edits.
//
// Scale: a picture has kPixelsPerMeter pixels per m (a block of 2 m is 16 x 16); FlatCamera::pixels says how many pixels
// of the screen one of them takes. Positions are rounded to whole pixels of the screen (not of the pictures: the view
// glides smoothly instead of jumping a picture pixel - 4 screen pixels - at a time); the tiles still meet exactly, as a
// picture pixel is a whole number of screen pixels.
//
// What it draws of a scene: blocks (their tile), the crystal (model.crystal), pickups, enemies, crates, figures - each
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

// How a figure or an enemy of a map in 2D moves, as far as its picture shows it: which of its states (PictureState,
// lines "anim" of a pixel picture) is shown and since when, how far it went on the ground (the steps follow the way, not
// the time). The caller keeps one per figure and per enemy from picture to picture and feeds it only with what every
// client knows of it - its place, its motion, whether it stands, its hits and health -, so all players see the same
struct FlatMotion {
    // Set by the caller before drawing
    float hurt = -1;          // s since the last hit (-1 = none)
    bool  defeated = false;   // no health left: the state "defeat", or nothing
    float defeatedFor = 0;    // s since then
    float phase = 0;          // s ahead on its clock in the states that loop by the time: enemies not all in step
    bool  crouched = false;   // a figure crouches: the states "crouch" and "crawl"
    bool  burst = false;      // defeated by falling apart (kSideBurst): pieces and blood instead of "defeat"
    float swing = -1;         // s since a figure began a blow (-1 = none): the state "attack"
    // Kept by update and FlatView
    bool        onGround = true;
    float       speedX = 0, speedY = 0; // m/s
    float       walked = 0;      // m on the ground, from the start (the cells of a step follow it)
    float       landed = -1e9f;  // the clock (s) when it came down on the ground after being in the air
    float       since = 0;       // the clock (s) when the state it shows began
    std::string state;           // the state it shows
    float       handTurn = 0;    // degrees its cell turns what the hand holds (line "hand ... turn"; set by figure)
    std::string handHold;        // the state of the held picture in its cell (line "hand ... hold"; set by figure)
    Vec3        burstAt{};       // where it burst (its feet then; the figure stays there: sideStep)
    bool        burstSet = false;
    // Every picture: where its feet are, whether it stands, its motion (m/s), the clock (s)
    void update(const Vec3& feet, bool onGround, float speedX, float speedY, float time);

private:
    float lastX_ = 0, lastTime_ = 0, airborne_ = 0; // m, s; s in the air until now
    bool  placed_ = false;
};

// What a picture of a map in 2D does with shadows (FlatView::picture)
enum class FlatCast : uint8_t {
    None,  // it moves or glows: it neither holds light back nor takes the shade of what stands behind
    Solid, // solid in the play plane and standing still (a block, a fixed crate): it holds all light back
    Tall,  // a decoration behind the play plane, taller than 2 m (a tree, a pillar): it shades the sun, nothing else
    Low,   // a lower decoration (a bush, grass): it holds no light back and lies in the shade of the tall ones
};
// What holds light back is kept as a bit per picture pixel of the map, around the view (FlatLayer::solid and ::shade;
// FlatView fills them while it draws). solid: what stands still and is solid (blocks, fixed crates) - not what moves
// (figures, enemies, loose crates: all of it lies in one plane, a shadow thrown sideways from a figure onto the ground
// beside it is no shadow anybody knows, and it jumps about with every step; they get a shadow on the ground below
// them instead, FlatView::groundShadow). shade: tall decorations behind the play plane (trees) - they shade the sun on
// the ground and on low decorations, softer than a block does, and leave lamps alone (a torch carried past a trunk
// would swing a wedge of shadow about)

// The colours of a ground of pixels (world/PixelGround.h) for the FlatRenderer, one or more texels per cell. A solid cell uses the
// picture of its material, repeated over the plane (a hole carved into it shows what lay there all along - the earth
// does not move with the hole); where it meets the air an edge as in hand-painted ground lit from above - a lighter
// pixel at its top, a darker one below an overhang and at the sides, a softer second one inside -; and over the air
// above a surface the picture that grows out of its material (grass, moss: Material::top). The caller keeps one per
// ground it shows; it composes anew only what changed (the area of the ground's changes, and around it)
class FlatGroundLook {
public:
    // Up to date with the ground and the pictures; the image to give the layer (FlatView::ground)
    // scorched: the burnt places; a new or a missing one composes anew only what lies around it
    // motion: where the loose pieces of the ground are shown; their pixels lie in the image too (null: where they are)
    const FlatGroundImage& update(const PixelGround& ground, const ScreenSprites& sprites, int material = 0,
                                 bool mapped = false, bool coverBases = false, std::span<const GroundScorch> scorched = {},
                                 PieceMotion* motion = nullptr);
    // The image as update made it last (rgba null: never): enough where a ground in depth hides it
    const FlatGroundImage& last() const { return image_; }
    // The colour composed at a pixel of the ground (sRGB 0xRRGGBBAA; 0 outside or never composed)
    uint32_t colorAt(const PixelGround& ground, const ScreenSprites& sprites, int col, int row);
    // Lets go of the image where a ground in depth hides it (as large as the level: 64 MB here and twice that on the
    // GPU, FlatRenderer). The next update composes all of it anew - and from then on it stays, so that a screen that
    // needs it now and then does not pay that each time
    void release();

private:
    // Where composed texels go: `stride` of them a row, the first the texel (left, top) of the image
    struct Canvas {
        uint8_t* rgba;
        int      stride, left, top;
        uint8_t* at(int x, int y) const { return rgba + ((size_t)(y - top) * (size_t)stride + (size_t)(x - left)) * 4; }
    };
    Canvas whole() { return {rgba_.data(), image_.width, 0, 0}; }
    void compose(const PixelGround& ground, const ScreenSprites& sprites, const Canvas& to, int x0, int y0, int x1, int y1);
    void scorch(const PixelGround& ground, const Canvas& to, const PixelGround::Area& area); // chars what was composed there

    // A loose piece: its colours as it came loose, laid over the image wherever it is on its way
    struct Piece {
        uint32_t number = 0, layer = 0; // GroundPiece::number; the layer it moves with
        int      baseX = 0, baseY = 0;  // of that layer
        int      x = 0, y = 0, w = 0, h = 0;     // box in pixels of the ground, where it came loose
        std::vector<uint32_t> colors, under;     // texels of the box
        struct Run { int row, first, end; };
        std::vector<Run> runs;                   // ... that are the piece's
        bool drawn = false;
        int  drawnX = 0, drawnY = 0;    // pixels it lies from there in the image
        bool over = false;              // it is ground again: only until it has arrived there
    };
    void takePieces(const PixelGround& ground, const ScreenSprites& sprites); // the colours of new ones
    template <class F> void overlap(Piece& piece, F&& fn); // fn(texels of the image, index of the first in the box, how many)
    void composeWide(const PixelGround& ground, const ScreenSprites& sprites, int x0, int y0, int x1, int y1); // on several threads if it is much

    std::vector<uint8_t> rgba_;
    bool                 released_ = false, needed_ = false; // release() has run / the image was wanted again after it
    // colorAt without the image: the square of the ground composed last for it
    static constexpr int kColorTile = 64; // pixels of the ground
    std::vector<uint8_t> tile_;
    int                  tileCol_ = -1, tileRow_ = -1;
    uint64_t             tileChanges_ = 0;
    std::vector<Piece>   pieces_;
    std::vector<GroundScorch> scorched_; // the burnt places in the image
    FlatGroundImage      image_;
    const PixelGround*   of_ = nullptr;    // the ground it was composed of, as it was then
    uint64_t             changes_ = 0;
    uint64_t             atlas_ = 0; // ScreenSprites::key then (another project, new pictures: all anew)
    std::string          fillName_;  // the picture of the repeating material (mapped_)
    bool                 mapped_ = false; // top may extend into the fill (screen.ground)
    bool                 coverBases_ = false; // grow the upper strip across rooted pictures
    int                  material_ = 0; // 0 uses each cell's own material
    int                  atlasRows_ = 0;
};

// The built-in looks (assets/pixel/looks.txt) as images named "look:NAME" - ScreenSprites::build packs them; with the
// templates of a project (text) also its figures and races: the built-in figure in their colors
std::vector<std::pair<std::string, ImageFile>> flatLooks(std::string_view templates = {});
// The built-in picture of a figure (rules/SideScroller.h kFigurePerson, kFigureSprout) in the colors of this shape
// among them: "look:figure"
std::string flatFigureLook(uint8_t figure, const FigureShape& shape = neutralFigure());
// Pixels of the screen per pixel of a picture: the camera's value, or (0) as many as show about 22 m of height
float flatPixels(float cameraPixels, float viewHeight);

class FlatView {
public:
    static constexpr float kPixelsPerMeter = 8;

    // The states a map in 2D shows of a picture (lines "anim" of a pixel picture, renderer/image/ImageFile.h):
    //   a figure:  stand, walk (moving slower than its "below", default kWalkBelow), run, rise, top (near the top of a
    //              jump: slower up or down than kTopSpeed), fall, land (once, after coming down), hurt (once, after a
    //              hit), defeat (no health left; without it a defeated figure is not drawn). In the air: top, else rise
    //              or fall, else "air"; a picture without states has four cells: stand, two steps of 0.6 m, air
    //   an enemy:  idle, move (while it walks), hurt, defeat (without it the engine squashes the cell of rest); a
    //              picture without states shows all its cells a quarter of a second each, as it lives
    //   anything else of the map (a block, a decoration, a torch, a pickup): idle, looped by the clock - the tiles
    //              of blocks in step, other things each at a phase of their own (by their place); a pixel picture of
    //              several cells without states shows them 8 a second
    static constexpr float kWalkBelow = 3.0f, kTopSpeed = 1.5f; // m/s

    // A picture into the rectangle x, y, w, h of the screen (pixels). Nothing is drawn before begin: such a view only
    // converts between the screen and the plane
    FlatView(Overlay& overlay, const ScreenSprites& sprites, const FlatCamera& camera, float x, float y, float w, float h);

    // Drawing: begin opens the picture of the map in the overlay (Overlay::beginFlat - it lies over all the overlay
    // holds so far and under what follows; clipped to the view) with the light of the hour (0..24); then the sky, the
    // level, what moves, the haze; finish closes it. Names and frames (name, outline) are interface: they go into
    // the overlay itself and so lie over the whole picture
    void begin(float hours) const;
    // After everything of the map: its lamps (the nearest to the middle of the view first, after the torches of
    // figures - a layer takes FlatLayer::kMaxLights)
    void finish() const;
    // A rectangle of the screen in the picture, not lit (the editor's grid, under the level)
    void plain(float x, float y, float w, float h, uint32_t rgba) const;

    // The sky by the time of day (hours 0..24 by the sun, WorldClock::sunHours) with clouds and two rows of hills behind the level (they move slower:
    // depth) - or, where backdrops name images of the atlas (far to near), those images repeated to the sides
    void sky(float hours, const std::vector<std::string>& backdrops = {}) const;
    // Editor preview of a map composed by a screen rune: the scene's backdrops cover its ground rectangle.
    void screenBackdrop(const Scene& scene) const;
    // What of the scene stands still: blocks, the crystal, fixed crates and decorations, and every other object with a
    // picture of its own (not pickups, enemies, crates of the physics, starts and volumes: the caller draws those where
    // they are now). Hidden ones are left out
    // The width of the level: from the left edge of its leftmost block (or its ground of pixels) to the right edge of
    // its rightmost (m); false without either. The camera of the game stays inside it, so the world never ends in empty space at the sides
    static bool levelBounds(const Scene& scene, const Terrain& terrain, float& minX, float& maxX);
    // time: s (the mist of the depth drifts with it; the game's clock, so test runs with screenshots stay the same).
    // Objects that give light (SceneEntity::glow; a torch of the scene) are kept for finish
    void level(const Scene& scene, const Terrain& terrain, float time) const;
    // The ground of pixels (after level: it lies in front of the decorations, which stand on it), its colours composed
    // by a FlatGroundLook; its solid pixels go into the shadow mask
    void ground(const PixelGround& ground, const FlatGroundImage& image, bool screen = false) const;
    // The haze of the depth in front of everything of the map (after the figures, before frames and names): the deeper,
    // the darker, with drifting mist - a figure that falls into a pit sinks into it. time: as for level
    void depthHaze(float time) const;
    // The light of the hour (0..24) on this view: the sun rises at 6 on the left and sets at 18
    // on the right (golden low, white high), the moon the other way at night (weak, blue), an ambient light from deep
    // blue at night to bright by day, violet at dusk; the light of the sky fades out below the ground (the depth)
    FlatLighting lighting(float hours) const;
    // The haze and light of the scene shown (Scene::air; before begin - without it those of the engine)
    void setAir(const FlatAir& air) { air_ = air; }
    // A torch held by a figure (CharacterStyle::light): its picture with its foot at hand (what figure returns) - its
    // flame glows, so it is not lit - and a flickering warm light of radius m; time: s. turn: degrees the cell turns
    // it about the hand (FlatMotion::handTurn: clockwise facing right, mirrored facing left), the light goes along
    // hold: the state of the torch's picture to show (FlatMotion::handHold: "swing" its smear; empty or missing: idle)
    void torch(const Vec3& hand, float facing, float radius, float time, float turn = 0,
               const std::string& hold = {}) const;
    // Whether the atlas has an image of this name (a picture to draw instead of a built-in look)
    bool has(const std::string& picture) const;
    // A picture stretched into a box of the plane (m), as bright as it is: what only the editor shows (markers)
    void boxed(const std::string& name, float minX, float minY, float maxX, float maxY, bool mirror) const;
    // A pickup (AssetDef::sub of "pickup.*") with its foot point; it bobs a little with the time (s). picture: an image
    // of the atlas instead of the built-in look (empty or missing: the look)
    void pickup(const Vec3& feet, uint8_t kind, float time, const std::string& picture = {}) const;
    // A figure of the side view (figureOf) looking to the right (facing > 0) or left, in the state its
    // motion picks (FlatMotion, updated before; time: the clock, s); tint multiplies. picture: an image of the project
    // instead of the built-in figure. Returns where a torch it carries has its foot (the hand of its cell: line "hand"
    // of the picture), nullopt when nothing is drawn (defeated without a state "defeat")
    std::optional<Vec3> figure(const Vec3& feet, const std::string& look, float facing, FlatMotion& motion, float time,
                               uint32_t tint = 0xFFFFFFFF, const std::string& picture = {}) const;
    // An enemy of this template: its picture or the slime of the engine in its body color, in its state (moving: it
    // walks; motion: kept per enemy as for a figure). hurt: s since a hit (it blinks red for kHurtSeconds), death: s
    // since it was defeated (it fades away within kDeathSeconds); -1 = not
    static constexpr float kHurtSeconds = 0.3f, kDeathSeconds = 0.8f;
    // The hit stop (skill pixel-attacks: 60-120 ms): an enemy just hit - also the blow that defeats it - holds its first
    // cell this long and shakes a pixel from side to side; the own figure holds its blow as long (Game). Only the
    // pictures stop: the server's game goes on
    static constexpr float kHitStop = 0.08f;
    // The spark where a hit lands (the look "hit.spark", state "burst", unlit), at, its middle; age: s since the hit
    void hitSpark(const Vec3& at, float age) const;
    void enemy(const Vec3& feet, const MonsterDef& def, float facing, bool moving, FlatMotion& motion, float time,
               float hurt = -1, float death = -1, float attack = -1) const; // (attack: s since its blow began)
    // The tint of a figure hit hurt s ago: red blinking for kHurtSeconds, otherwise white (no change)
    static uint32_t hurtTint(float hurt);
    // Where a figure standing on the ground of pixels is drawn. Its rules stand it on the highest pixel under its whole
    // body (0.35 m to each side, so the steps up and down a slope stay smooth), which on a slope or beside a step leaves
    // the boots in the air: the picture goes down onto the ground under its middle, at most 3 pixels. Only the picture
    // moves, and every client has the same ground and positions, so all see it the same
    static Vec3 settled(const PixelGround& ground, const Vec3& feet);
    // A crate (0.8 m) turned by angle (radians, counterclockwise in the plane: its turn about z); picture: an image
    // instead of the built-in crate (drawn 0.8 m wide, turned with it)
    // casts: it stands still and is solid - it holds light back (a loose one does not: it gets the shadow on the ground
    // below it; a decoration neither - it lies in the shade of trees as the fixed one does)
    void crate(const Vec3& feet, float angle, const std::string& picture = {}, uint32_t tint = 0xFFFFFFFF,
               bool casts = true) const;
    // The shadow of something that moves on the ground below it (within 3 m): two rows of pixels, narrower and paler
    // the higher it is above the ground - it says where a figure in the air will land. width: of the thing (m). Only
    // after level (it looks the ground up in what was drawn solid)
    void groundShadow(const Vec3& feet, float width) const;
    // A figure that falls apart (FlatMotion::burst): five pieces of its cell fly up, tumble and fall, blood sprays and
    // stains the ground where it lands; age: s since. The same for every client: only the place and the age count
    void burst(const std::string& picture, int frames, int cell, const Vec3& at, bool mirror, float age) const;
    // A blow into the ground at (the face it struck): chips of its colour (sRGB 0xRRGGBBAA) fly back towards the one who
    // struck (towards = -1 left, 1 right, 0 up to both sides) and fall; stone (a material of 2 hits or a hard one) gives
    // bright sparks too (unlit: also at night). age: s since; over after kDebrisSeconds. Only place and age count
    static constexpr float kDebrisSeconds = 0.55f;
    void debris(const Vec3& at, float towards, uint32_t color, bool stone, float age) const;
    // (whether the picture pixel at x, y of the map is solid ground - the mask of what is drawn so far)
    bool solidPixel(float x, float y) const;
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
    // (the haze of the depth, FlatLayer::haze: behind the level or in front of it)
    void haze(float time, bool front) const;
    // (a rectangle of the picture, lit as the layer says now)
    void rect(float x, float y, float w, float h, uint32_t rgba) const;
    // (sky: an image of the scene behind the level; depth = share of the camera's motion it follows, tint its colour)
    void backdrop(const std::string& name, float depth, uint32_t tint) const;
    // (sky: what the backdrops and hills are multiplied with at this hour - darker and bluer at night, 0xRRGGBB)
    uint32_t daylight(float hours) const;
    // (level: the light an object gives - SceneEntity::glow - from three quarters of its height m above its feet)
    void glow(const SceneEntity& e, const Vec3& feet, float height) const;
    // (a light of the map for finish: at a point of the plane, reach m, colour 0xRRGGBB times strength)
    void addMapLight(const Vec3& at, float reach, uint32_t rgb, float strength) const;
    // (picture, crate: puts the solid pixels of a picture drawn at left, top, w x h into the shadow mask - frame
    // frameWidth pixels wide from u0 of the atlas, mirrored, turned by angle about its middle)
    // (behind: into the mask of what only shades the sun - FlatLayer::shade)
    void castShadow(const ScreenSprites& sprites, float u0, float v0, int frameWidth, int height, float left, float top,
                    float w, float h, bool mirror, float angle, bool behind = false) const;
    // (backdrop: the colour below a layer - the average of the bottom row of its picture, pixels wide from u0 at the
    // row ending at v1 in the atlas, times tint; 0xRRGGBBAA)
    uint32_t bottomColor(std::span<const uint32_t> row, int pixels, uint32_t tint) const;
    // A picture of the atlas (frame of frames) with its bottom middle at the foot point, size in pixels of the picture
    // heightScale: squashed to this share of its height (it keeps standing on its foot point); sheet: frames side by
    // side an image without its own count has (a PNG: 1 unless said here; a pixel picture says it in its line "pixels")
    // cast: what it does with shadows (it casts none while it is see-through: tint alpha below 255)
    void picture(const std::string& name, const Vec3& feet, int frame, bool mirror, uint32_t tint = 0xFFFFFFFF,
                 float angle = 0, float heightScale = 1, int sheet = 1, FlatCast cast = FlatCast::None) const;
    // (the cell of a thing of the map that loops by the clock: its state "idle", time s with its phase)
    int idleCell(const std::string& name, float time) const;

    Overlay&             overlay_;
    const ScreenSprites& sprites_;
    FlatCamera           camera_;
    float                x_, y_, w_, h_;
    float                originX_, originY_; // screen position of the point 0, 0 of the plane (whole pixels)
    // A light of an object of the map (level), added by finish: screen position, radius (pixels), colour
    struct MapLight {
        float x, y, radius;
        float color[3];
    };
    mutable std::vector<MapLight> mapLights_;
    FlatAir                       air_;
    mutable FlatLayer*            layer_ = nullptr; // the picture being drawn (between begin and finish)
    mutable const PixelGround*    ground_ = nullptr; // the ground of pixels of the map (set by ground; "drape")
};
