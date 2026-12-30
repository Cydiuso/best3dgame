// The picture of a map in 2D: built-in looks, sky and hills, blocks, figures, enemies, crates (see FlatView.h)
#include "game/FlatView.h"

#include <algorithm>
#include <span>
#include <atomic>
#include <cmath>
#include <format>
#include <future>
#include <optional>
#include <tuple>
#include <thread>
#include <sstream>
#include <string_view>

#include "game/ReliefPieces.h" // PieceMotion
#include "game/ScreenGraph.h" // ScreenSprites
#include "logic/Project.h"
#include "net/Content.h"       // contentHash
#include "world/PixelGround.h"
#include "renderer/overlay/Overlay.h"
#include "rules/Match.h"      // MonsterDef
#include "scene/Scene.h"
#include "world/Terrain.h"

namespace {
const unsigned char kLooks[] = {
#include "pixel-looks.txt.inc"
};

uint32_t rgba(uint32_t rgb, uint32_t alpha = 0xFF) { return rgb << 8 | alpha; }

// A color between two (0xRRGGBB), t 0..1
uint32_t mixRgb(uint32_t a, uint32_t b, float t) {
    auto channel = [&](int shift) {
        const float x = (float)(a >> shift & 0xFF), y = (float)(b >> shift & 0xFF);
        return (uint32_t)std::lround(x + (y - x) * std::clamp(t, 0.0f, 1.0f)) << shift;
    };
    return channel(16) | channel(8) | channel(0);
}

// The sky by the hour: top and bottom of the gradient (the palette of the 3D world: blue day, golden evening light,
// violet dusk, deep blue night)
struct SkyKey {
    float    hours;
    uint32_t top, bottom;
};
constexpr SkyKey kSky[] = {
    {0.0f, 0x0C1230, 0x24305A},  {5.0f, 0x141A40, 0x3A3A6A},  {6.5f, 0x4A4E8A, 0xE8A070},
    {8.5f, 0x5A8CCA, 0xB8D8EA},  {16.0f, 0x5A8CCA, 0xC0DCEA}, {18.0f, 0x6468A8, 0xF2B86E},
    {19.5f, 0x3A2E62, 0xB06A88}, {21.0f, 0x141A40, 0x34386A}, {24.0f, 0x0C1230, 0x24305A},
};
SkyKey skyAt(float hours) {
    hours = std::fmod(std::fmod(hours, 24.0f) + 24.0f, 24.0f);
    for (size_t i = 1; i < std::size(kSky); ++i)
        if (hours <= kSky[i].hours) {
            const SkyKey& a = kSky[i - 1];
            const SkyKey& b = kSky[i];
            const float t = (hours - a.hours) / (b.hours - a.hours);
            return {hours, mixRgb(a.top, b.top, t), mixRgb(a.bottom, b.bottom, t)};
        }
    return kSky[0];
}

// Height of a row of hills at x (m): a few waves, so it does not repeat soon
float hillHeight(float x, float seed) {
    return 3.0f * std::sin(x * 0.045f + seed) + 1.6f * std::sin(x * 0.13f + seed * 2.1f) +
           0.6f * std::sin(x * 0.41f + seed * 0.7f);
}

// The picture of a block of the scene by its look (AssetDef::sub)
const char* blockLook(uint8_t sub) { return sub == 1 ? "block.stone" : "block.grass"; }
const char* pickupLook(uint8_t kind) { return kind == 1 ? "pickup.box" : "pickup.spring"; }
// The color lines that turn the built-in picture "figure" into one of this shape: its hair (or what it wears on the
// head), its skin and its trousers, each lit and in shadow. Empty: the colors it was painted with (the neutral figure)
std::string figureColorLines(const FigureShape& shape) {
    const FigureShape& neutral = neutralFigure();
    std::string lines;
    auto mixed = [](uint32_t rgb, int toward, float share) { // (towards white or black)
        uint32_t out = 0;
        for (int shift = 0; shift < 24; shift += 8) {
            const float c = (float)((rgb >> shift) & 0xFF);
            out |= (uint32_t)std::lround(c + ((float)toward - c) * share) << shift;
        }
        return out;
    };
    auto pair = [&](char lit, char dark, uint32_t litColor, uint32_t darkColor) {
        lines += std::format("color {} #{:06X}\ncolor {} #{:06X}\n", lit, litColor, dark, darkColor);
    };
    const uint32_t skin = shape.skin.pick(0);
    const bool hat = shape.headgear != FigureHeadgear::None, bald = shape.hair == FigureHair::None;
    if (hat || bald || shape.hairColor.pick(0) != neutral.hairColor.pick(0)) {
        const uint32_t hair = hat ? shape.hatColor : bald ? skin : shape.hairColor.pick(0);
        pair('H', 'h', mixed(hair, 255, bald && !hat ? 0.0f : 0.25f), hair);
    }
    if (skin != neutral.skin.pick(0)) pair('k', 'K', skin, mixed(skin, 0, 0.2f));
    if (shape.trousers != neutral.trousers) pair('p', 'P', mixed(shape.trousers, 255, 0.1f), mixed(shape.trousers, 0, 0.25f));
    return lines;
}
// The name of the picture with these colors among the built-in looks
std::string figureLook(uint8_t figure, const std::string& colorLines) {
    if (figure == kFigureSprout) return "figure.sprout";
    return colorLines.empty() ? "figure" : std::format("figure+{:08x}", contentHash({(const uint8_t*)colorLines.data(), colorLines.size()}));
}
} // namespace

std::string flatFigureLook(uint8_t figure, const FigureShape& shape) {
    return "look:" + figureLook(figure, figureColorLines(shape));
}

std::vector<std::pair<std::string, ImageFile>> flatLooks(std::string_view templates) {
    // The file holds several pictures: "picture NAME" begins one, "picture NAME like OTHER" begins with the lines of
    // OTHER (its own color lines come after them and win)
    const std::string_view all(reinterpret_cast<const char*>(kLooks), sizeof(kLooks) - 1);
    std::vector<std::pair<std::string, std::string>> texts; // name, lines of the picture
    std::istringstream in{std::string(all)};
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.starts_with("picture ")) {
            std::istringstream words(line.substr(8));
            std::string name, like, other;
            words >> name >> like >> other;
            std::string start;
            if (like == "like")
                for (const auto& [key, text] : texts)
                    if (key == other) start = text;
            texts.emplace_back(name, start);
        } else if (!texts.empty()) {
            texts.back().second += line + "\n";
        }
    }
    // The figures and races of the project: the same picture in the colors of each
    std::vector<AssetTemplate> own;
    if (std::string error; !templates.empty() && Project::parseTemplates(templates, own, error)) {
        std::vector<const FigureShape*> shapes;
        const auto figures = Project::figureCatalogOf(own);
        const auto races = Project::raceCatalogOf(own);
        if (figures)
            for (const FigureDef& def : figures->figures) shapes.push_back(&def.shape);
        if (races)
            for (const RaceDef& def : races->races) shapes.push_back(&def.shape);
        const auto base = std::ranges::find(texts, "figure", &std::pair<std::string, std::string>::first);
        const std::string painted = base != texts.end() ? base->second : std::string();
        for (const FigureShape* shape : shapes) {
            const std::string colors = figureColorLines(*shape), name = figureLook(kFigurePerson, colors);
            if (std::ranges::find(texts, name, &std::pair<std::string, std::string>::first) == texts.end())
                texts.emplace_back(name, painted + colors);
        }
    }
    std::vector<std::pair<std::string, ImageFile>> out;
    for (const auto& [name, text] : texts) out.emplace_back("look:" + name, decodePixelPicture(text));
    return out;
}

float flatPixels(float cameraPixels, float viewHeight) {
    if (cameraPixels >= 1.0f) return std::round(cameraPixels);
    return std::max(1.0f, std::round(viewHeight / (22.0f * FlatView::kPixelsPerMeter)));
}

void FlatFollow::update(const Vec3& feet, bool onGround, float facing, float leadAhead, float height, float dt) {
    constexpr float kAbove = 4.0f, kBelow = 0.5f; // m the feet may be above / below the ground they stood on
    if (onGround) ground = feet.y;
    // (high up, or below where it stood: the view follows after all)
    const float stand = std::clamp(ground, feet.y - kAbove, feet.y + kBelow);
    if (!placed || std::abs(feet.x - x) > 30.0f || std::abs(feet.y - y) > 30.0f) { // first, or after a jump far away
        lead = leadAhead * facing;
        ground = feet.y;
        x = feet.x + lead;
        y = feet.y + height;
        placed = true;
        return;
    }
    auto ease = [dt](float rate) { return 1.0f - std::exp(-rate * dt); }; // (share of the way per frame, s^-1)
    lead += (leadAhead * facing - lead) * ease(1.5f);
    x += (feet.x + lead - x) * ease(6.0f);
    y += (stand + height - y) * ease(onGround ? 4.0f : 3.0f);
}

void FlatMotion::update(const Vec3& feet, bool ground, float vx, float vy, float time) {
    constexpr float kLandAfter = 0.12f; // s in the air before coming down counts as a landing (not every bump)
    // (far away at once: put somewhere else - a start, a revival - and no step or landing from that)
    if (!placed_ || std::abs(feet.x - lastX_) > 4.0f) {
        placed_ = true;
        airborne_ = 0;
    } else if (ground && onGround) {
        walked += std::abs(feet.x - lastX_);
    }
    if (ground && !onGround && airborne_ >= kLandAfter) landed = time;
    airborne_ = ground ? 0 : airborne_ + std::clamp(time - lastTime_, 0.0f, 0.25f);
    lastX_ = feet.x;
    lastTime_ = time;
    onGround = ground;
    speedX = vx;
    speedY = vy;
}

namespace {
// What a picture without states shows (a PNG, or a pixel picture of the time before states): a figure has four cells -
// standing, two steps of 0.6 m, in the air -, an enemy shows its cells a quarter of a second each as long as it lives
const PictureCells& classicFigure() {
    static const PictureCells cells{.states = {{.name = "stand", .cells = {0}, .seconds = {0.1f}},
                                               {.name = "run", .cells = {1, 2}, .seconds = {0.1f, 0.1f}, .way = 0.6f},
                                               {.name = "air", .cells = {3}, .seconds = {0.1f}}}};
    return cells;
}
PictureCells classicEnemy(int frames) {
    PictureState all{.name = "idle"};
    for (int i = 0; i < std::max(1, frames); ++i) all.cells.push_back(i), all.seconds.push_back(0.25f);
    PictureState moving = all;
    moving.name = "move";
    return {.states = {all, moving}};
}
// The first of these states the picture has
const PictureState* firstOf(const PictureCells& cells, std::initializer_list<const char*> names) {
    for (const char* name : names)
        if (const PictureState* s = cells.find(name)) return s;
    return nullptr;
}
// The cell of a state now: by the way it went, or by the time since it began (byClock: since it is shown - then with
// the phase of the motion; otherwise since what began it, a hit or a landing)
int cellOf(const PictureState& state, const FlatMotion& motion, float elapsed, bool byClock) {
    if (state.way > 0) return state.cellAtWay(motion.walked);
    return state.cellAt(byClock ? elapsed + motion.phase : elapsed);
}
// (shows this state from now on: it begins now, unless it is the one shown)
void show(FlatMotion& motion, const PictureState& state, float time) {
    if (motion.state != state.name) motion.state = state.name, motion.since = time;
}
// A phase of its own for a thing of the map, from its place (s): the same on every client
float phaseOf(const Vec3& at) {
    const float h = std::sin(at.x * 12.9898f + at.y * 78.233f) * 43758.547f;
    return (h - std::floor(h)) * 10.0f;
}
} // namespace

FlatView::FlatView(Overlay& overlay, const ScreenSprites& sprites, const FlatCamera& camera, float x, float y, float w,
                   float h)
    : overlay_(overlay), sprites_(sprites), camera_(camera), x_(x), y_(y), w_(w), h_(h) {
    camera_.pixels = std::max(1.0f, std::round(camera_.pixels));
    // The camera on whole pixels of the screen: the view glides (one picture pixel is camera_.pixels of them)
    originX_ = std::round(x + w * 0.5f - camera_.x * kPixelsPerMeter * camera_.pixels);
    originY_ = std::round(y + h * 0.5f + camera_.y * kPixelsPerMeter * camera_.pixels);
}

float FlatView::screenX(float x) const { return originX_ + std::round(x * kPixelsPerMeter * camera_.pixels); }
float FlatView::screenY(float y) const { return originY_ - std::round(y * kPixelsPerMeter * camera_.pixels); }
float FlatView::planeX(float sx) const { return (sx - originX_) / (camera_.pixels * kPixelsPerMeter); }
float FlatView::planeY(float sy) const { return (originY_ - sy) / (camera_.pixels * kPixelsPerMeter); }

bool FlatView::has(const std::string& picture) const { return !picture.empty() && sprites_.find(picture); }

namespace {
float smooth(float edge0, float edge1, float x) {
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Two colours multiplied (0xRRGGBB)
uint32_t mulRgb(uint32_t a, uint32_t b) {
    uint32_t out = 0;
    for (int shift : {16, 8, 0}) out |= ((a >> shift & 0xFF) * (b >> shift & 0xFF) / 255) << shift;
    return out;
}
} // namespace

FlatLighting FlatView::lighting(float hours) const {
    FlatLighting l;
    l.originX = originX_;
    l.originY = originY_;
    l.pixelsPerMeter = camera_.pixels * kPixelsPerMeter;
    const float way = (hours - 6.0f) / 12.0f * kPi; // radians along the sun's arc: 0 rising (left), pi setting (right)
    const float height = std::sin(way);              // of the sun: > 0 by day
    const float day = smooth(-0.12f, 0.25f, height);
    const float dusk = std::max(0.0f, 1.0f - std::abs(height) * 4.0f); // near the horizon
    // By day the sun, at night the moon (the same arc half a day later)
    const bool sunUp = height > -0.05f;
    const float arc = sunUp ? way : way - kPi;
    const Vec3 toward = normalize(Vec3{-std::cos(arc), std::max(std::sin(arc), 0.1f), 0.9f});
    const float warm = smooth(0.05f, 0.5f, height);
    const Vec3 sun = sunUp ? (Vec3{1.0f, 0.55f, 0.3f} * (1.0f - warm) + Vec3{1.0f, 0.93f, 0.82f} * warm) *
                                 (0.9f * smooth(-0.05f, 0.2f, height))
                           : Vec3{0.10f, 0.13f, 0.26f} * smooth(-0.05f, 0.2f, -height);
    const Vec3 ambient = Vec3{0.05f, 0.06f, 0.13f} * (1.0f - day) + Vec3{0.36f, 0.39f, 0.46f} * day +
                         Vec3{0.10f, 0.03f, 0.10f} * dusk;
    auto put = [](float out[3], const Vec3& v) {
        out[0] = v.x;
        out[1] = v.y;
        out[2] = v.z;
    };
    put(l.ambient, ambient * air_.sky);
    put(l.sun, sun * air_.sun);
    put(l.sunDirection, toward);
    // The air of the scene: where the depth begins and ends, its mist and what a pit fades into
    l.depthTop = air_.top;
    l.depthBottom = air_.bottom;
    l.haze = air_.haze;
    for (int c = 0; c < 3; ++c) {
        l.hazeTint[c] = (float)(air_.tint >> (16 - 8 * c) & 0xFF) / 255.0f;
        l.voidColor[c] = (float)(air_.voidColor >> (16 - 8 * c) & 0xFF) / 255.0f;
    }
    return l;
}

// What the sky and the backdrops are multiplied with at this hour (0xRRGGBB): the light on a flat picture
uint32_t FlatView::daylight(float hours) const {
    const FlatLighting l = lighting(hours);
    uint32_t out = 0;
    for (int c = 0; c < 3; ++c) {
        const float linear = std::min(1.0f, (l.ambient[c] + l.sun[c] * std::max(l.sunDirection[2], 0.0f)) * 1.15f);
        out |= (uint32_t)std::lround(std::pow(linear, 1.0f / 2.2f) * 255.0f) << (16 - 8 * c);
    }
    return out;
}

void FlatView::torch(const Vec3& hand, float facing, float radius, float time, float turn,
                     const std::string& hold) const {
    if (!layer_) return;
    layer_->lit = false; // (the flame glows)
    // (held in a hand it leans forward - the look "torch.held"; the upright torch of a map otherwise)
    const char* look = sprites_.find("look:torch.held") ? "look:torch.held" : "look:torch";
    const ScreenSprites::Sprite* s = sprites_.find(look);
    // Turned about the grip - the pixel above its foot - while the picture turns about its middle: the middle moves by
    // R*d - d, d = from the grip to the middle (half a pixel right, height/2 - 1 up; in picture pixels, y down)
    const float angle = turn * (kPi / 180.0f) * (facing < 0 ? -1.0f : 1.0f); // radians clockwise on the screen
    const float c = std::cos(angle), sn = std::sin(angle);
    Vec3 foot = hand;
    if (s && angle != 0) {
        const float dx = 0.5f, dy = 1.0f - (float)s->height * 0.5f;
        foot.x += (dx * c - dy * sn - dx) / kPixelsPerMeter;
        foot.y -= (dx * sn + dy * c - dy) / kPixelsPerMeter;
    }
    const PictureState* held = s && !hold.empty() ? s->cells.find(hold) : nullptr;
    picture(look, foot, held ? held->cellAt(time) : idleCell(look, time), facing < 0, 0xFFFFFFFF, angle);
    layer_->lit = true;
    // (it flickers: two waves of the strength, a little of the reach)
    const float flicker = 0.9f + 0.07f * std::sin(time * 11.3f) + 0.03f * std::sin(time * 27.1f);
    const float color[3] = {1.0f, 0.6f, 0.28f};
    const float scale = camera_.pixels * kPixelsPerMeter;
    // (from the flame: 2 picture pixels ahead of the hand, 7 above it - turned with the torch; y up, so clockwise on
    // the screen is x c + y s, -x s + y c)
    const float lx = 0.25f * facing, ly = 0.9f;
    layer_->addLight(screenX(hand.x + lx * c + ly * sn), screenY(hand.y - lx * sn + ly * c),
                     radius * scale * (0.97f + 0.03f * flicker), color, 1.5f * flicker);
}

void FlatView::begin(float hours) const {
    layer_ = &overlay_.beginFlat(x_, y_, w_, h_);
    layer_->light = lighting(hours);
    // The shadow mask: the view and as far around it as the sun's shadows reach into it (flat.frag kSunReach), in
    // picture pixels. What is drawn solid from now on goes into it - also what stands just outside the view
    constexpr int kMargin = 48;
    const float pp = camera_.pixels;
    layer_->maskArea((int)std::floor((x_ - originX_) / pp) - kMargin, (int)std::floor((y_ - originY_) / pp) - kMargin,
                     (int)std::ceil(w_ / pp) + 2 * kMargin + 1, (int)std::ceil(h_ / pp) + 2 * kMargin + 1);
}

void FlatView::finish() const {
    if (!layer_) return;
    // The lights of objects nearest to the middle of the view first: those the layer has no room for are the farthest
    const float mx = x_ + w_ * 0.5f, my = y_ + h_ * 0.5f;
    std::sort(mapLights_.begin(), mapLights_.end(), [&](const MapLight& a, const MapLight& b) {
        return (a.x - mx) * (a.x - mx) + (a.y - my) * (a.y - my) < (b.x - mx) * (b.x - mx) + (b.y - my) * (b.y - my);
    });
    for (const MapLight& l : mapLights_) layer_->addLight(l.x, l.y, l.radius, l.color, 1.0f);
    mapLights_.clear();
    layer_ = nullptr;
}

void FlatView::rect(float x, float y, float w, float h, uint32_t rgba) const {
    if (layer_) layer_->rect(x, y, w, h, rgba);
}

void FlatView::plain(float x, float y, float w, float h, uint32_t rgba) const {
    if (!layer_) return;
    const bool lit = layer_->lit;
    layer_->lit = false;
    layer_->rect(x, y, w, h, rgba);
    layer_->lit = lit;
}

void FlatView::screenBackdrop(const Scene& scene) const {
    if (!layer_) return;
    layer_->lit = false;
    rect(x_, y_, w_, h_, rgba(air_.voidColor));
    const PixelGround& g = scene.ground;
    for (const std::string& name : scene.backdrops)
        if (const auto* sprite = sprites_.find(name))
            layer_->picture(screenX(g.left), screenY(g.top()), screenX(g.right()) - screenX(g.left),
                            screenY(g.bottom) - screenY(g.top()), sprite->u0, sprite->v0, sprite->u1, sprite->v1,
                            0xFFFFFFFF, 0, false, 0, 0, false);
}

void FlatView::sky(float hours, const std::vector<std::string>& backdrops) const {
    if (!layer_) return;
    layer_->lit = false; // (the sky and backdrops take the colour of the hour themselves)
    const SkyKey sky = skyAt(hours);
    const uint32_t light = daylight(hours); // (backdrops and hills darken at night like the level)
    // The gradient in bands of four pixels of a picture (it is pixel art too)
    const float band = 4.0f * camera_.pixels;
    for (float top = y_; top < y_ + h_; top += band) {
        const float t = (top - y_) / std::max(h_ - band, 1.0f);
        rect(x_, top, w_, std::min(band, y_ + h_ - top), rgba(mixRgb(sky.top, sky.bottom, t)));
    }
    // Clouds far back (they move with a tenth of the camera), white in the light of the hour
    const uint32_t cloudTint = rgba(mixRgb(sky.top, 0xFFFFFF, 0.6f), 0xE0);
    const float cloudDepth = 0.1f;
    const float halfWidth = w_ * 0.5f / (kPixelsPerMeter * camera_.pixels);
    const float from = camera_.x * cloudDepth - halfWidth - 8.0f, to = camera_.x * cloudDepth + halfWidth + 8.0f;
    for (int n = (int)std::floor(from / 23.0f); n <= (int)std::ceil(to / 23.0f); ++n) {
        const uint32_t hash = (uint32_t)n * 2654435761u;
        if (hash >> 29 >= 5) continue; // (not every place has one)
        const float cx = (float)n * 23.0f + (float)(hash >> 8 & 15), cy = 5.0f + (float)(hash >> 4 & 7);
        // (in the coordinates of the layer: moved back by what the camera moved less)
        const Vec3 at{cx + camera_.x * (1.0f - cloudDepth), cy + camera_.y * (1.0f - cloudDepth), 0};
        picture("look:cloud", at, 0, (hash & 1) != 0, cloudTint);
    }
    // The images of the scene instead of the hills, far to near: the farthest slowest and most in the colour of the sky
    // (haze; it follows the time of day), the nearest nearly as it is
    std::vector<const std::string*> layers;
    for (const std::string& name : backdrops)
        if (has(name)) layers.push_back(&name);
    for (size_t i = 0; i < layers.size(); ++i) {
        const float t = layers.size() == 1 ? 0.5f : (float)i / (float)(layers.size() - 1); // 0 = the farthest
        const float depth = layers.size() == 1 ? 1.0f / 3.0f : 0.15f + 0.4f * t;
        const float haze = layers.size() == 1 ? 0.15f : 0.45f - 0.35f * t;
        backdrop(*layers[i], depth, rgba(mulRgb(mixRgb(0xFFFFFF, sky.bottom, haze), light)));
    }
    if (!layers.empty()) return;
    // Two rows of hills: far ones paler and slower, near ones darker (blue haze in the distance)
    struct Row {
        float    depth;  // share of the camera's motion they follow
        float    base;   // m above y = 0 where they stand
        float    seed;
        uint32_t color;
    };
    const Row rows[] = {
        {0.25f, 4.0f, 1.3f, mulRgb(mixRgb(sky.bottom, 0x5A78A8, 0.55f), light)},
        {0.5f, 1.0f, 4.1f, mulRgb(mixRgb(sky.bottom, 0x24403E, 0.7f), light)},
    };
    const float column = 2.0f * camera_.pixels; // two pixels of a picture wide
    const float scale = kPixelsPerMeter * camera_.pixels;
    for (const Row& row : rows) {
        const float centerX = x_ + w_ * 0.5f, centerY = y_ + h_ * 0.5f;
        for (float sx = x_; sx < x_ + w_; sx += column) {
            const float x = (sx - centerX) / scale + camera_.x * row.depth;
            const float height = row.base + hillHeight(std::floor(x * 4.0f) / 4.0f, row.seed);
            float top = centerY - (height - camera_.y * row.depth) * scale;
            top = y_ + std::round((top - y_) / camera_.pixels) * camera_.pixels;
            if (top < y_ + h_) rect(sx, std::max(top, y_), column, y_ + h_ - std::max(top, y_), rgba(row.color));
        }
    }
}

void FlatView::backdrop(const std::string& name, float depth, uint32_t tint) const {
    // One layer: its bottom edge stands on y = 0 of the layer, it repeats to both sides
    const float kDepth = depth;
    const ScreenSprites::Sprite* s = sprites_.find(name);
    const int frames = std::max(1, s->frames);
    const float w = (float)(s->width / frames) * camera_.pixels, h = (float)s->height * camera_.pixels;
    if (w < 1.0f) return;
    const float scale = kPixelsPerMeter * camera_.pixels;
    const float centerX = x_ + w_ * 0.5f, centerY = y_ + h_ * 0.5f;
    const float bottom = std::round(centerY + camera_.y * kDepth * scale);
    float left = std::round(centerX - camera_.x * kDepth * scale);
    left -= std::ceil((left - x_) / w) * w; // (the first copy that reaches into the view from the left)
    const float du = (s->u1 - s->u0) / (float)frames;
    for (float sx = left; sx < x_ + w_; sx += w)
        layer_->picture(sx, bottom - h, w, h, s->u0, s->v0, s->u0 + du, s->v1, tint, 0, false, 0, 0, false);
    // Below it one plain colour down to the edge of the view (no sky under the backdrop): the average of its bottom
    // row - stretching that row down would show its pixels as long vertical streaks. Its lowest kFade rows of pixels
    // fade into that colour, so its pattern does not end in an edge
    constexpr int kFade = 12;
    const uint32_t fill = bottomColor(sprites_.bottomRow(*s), s->width / frames, tint);
    if (fill == 0) return; // (a picture without a bottom row: nothing below it)
    const float row = camera_.pixels;
    for (int i = 0; i < kFade; ++i) {
        const float top = bottom - (float)(kFade - i) * row;
        if (top + row <= y_ || top >= y_ + h_) continue;
        rect(x_, top, w_, row, (fill & 0xFFFFFF00u) | (uint32_t)std::lround(255.0f * (float)(i + 1) / (kFade + 1)));
    }
    if (bottom < y_ + h_) rect(x_, bottom, w_, y_ + h_ - bottom, fill);
}

uint32_t FlatView::bottomColor(std::span<const uint32_t> row, int pixels, uint32_t tint) const {
    // (rows of R, G, B, A from the lowest byte up)
    if (row.empty()) return tint;
    const int count = std::max(1, pixels);
    float sum[3] = {0, 0, 0}, weight = 0;
    for (int x = 0; x < std::min((int)row.size(), count); ++x) {
        const uint32_t p = row[(size_t)x];
        const float a = (float)(p >> 24) / 255.0f;
        for (int c = 0; c < 3; ++c) sum[c] += (float)(p >> (8 * c) & 0xFF) * a;
        weight += a;
    }
    if (weight <= 0) return 0; // (a transparent bottom row: nothing below it)
    uint32_t color = 0;
    for (int c = 0; c < 3; ++c) { // times the tint, as the shader does with the picture
        const float tinted = sum[c] / weight * (float)(tint >> (24 - 8 * c) & 0xFF) / 255.0f;
        color |= (uint32_t)std::lround(std::clamp(tinted, 0.0f, 255.0f)) << (24 - 8 * c);
    }
    return color | 0xFF;
}

// A picture with the line "drape" standing on the ground of pixels (its rules stand it on the highest pixel near its
// middle): each column reaches down to the ground below it - its lowest kBase rows (the outline and shade of its
// bottom) move down by the pixels the ground lies deeper there (at most kMost; none over a gap), the row above them
// fills the gap, the rest stays (what is hit on top keeps its place). Up to three quads a column.
// feetX: the foot point on the screen; pp: screen pixels a picture pixel. False: not standing on it (drawn whole)
static bool drapeColumns(FlatLayer& layer, const PixelGround& g, const ScreenSprites::Sprite& s, const Vec3& feet,
                         float feetX, float pp, int columns, float left, float top, float h, float u0, float u1,
                         uint32_t tint, bool shaded) {
    constexpr float kSkin = 0.02f; // m: "at the feet" (standing positions are whole pixels)
    constexpr int   kMost = 4;     // picture pixels
    constexpr int   kBase = 3;     // rows of the bottom that move down
    const float     pixel = PixelGround::kPixel;
    const int       rows = (int)std::lround(h / pp);
    if (columns < 2 || rows <= kBase + 1 || g.empty() ||
        g.surfaceBelow(feet.x - 0.35f, feet.x + 0.35f, feet.y + kSkin, 2 * kSkin) == PixelGround::kNone)
        return false;
    const float rowV = (s.v1 - s.v0) / (float)rows;
    const int   fill = rows - kBase - 1; // the row that fills the gap
    const float vFill = s.v0 + rowV * (float)fill, vBase = vFill + rowV;
    const float yFill = top + (float)fill * pp, yBase = yFill + pp;
    for (int c = 0; c < columns; ++c) {
        const float x = left + (float)c * pp;
        const float planeX = feet.x + (x + pp * 0.5f - feetX) / pp * pixel; // (the middle of the column, m)
        const float below = g.surfaceBelow(planeX - pixel * 0.4f, planeX + pixel * 0.4f, feet.y + kSkin,
                                           (float)kMost * pixel + kSkin);
        const int deeper =
            below == PixelGround::kNone ? 0 : std::clamp((int)std::lround((feet.y - below) / pixel), 0, kMost);
        const float cu0 = u0 + (u1 - u0) * (float)c / (float)columns;
        const float cu1 = u0 + (u1 - u0) * (float)(c + 1) / (float)columns;
        if (deeper == 0) {
            layer.picture(x, top, pp, h, cu0, s.v0, cu1, s.v1, tint, 0, s.normals, s.normalDu, s.normalDv, shaded);
            continue;
        }
        layer.picture(x, top, pp, yBase - top, cu0, s.v0, cu1, vBase, tint, 0, s.normals, s.normalDu, s.normalDv,
                      shaded); // (down to the fill row)
        layer.picture(x, yBase, pp, (float)deeper * pp, cu0, vFill, cu1, vBase, tint, 0, s.normals, s.normalDu,
                      s.normalDv, shaded); // (the fill row again, as often as the ground is deeper)
        layer.picture(x, yBase + (float)deeper * pp, pp, top + h - yBase, cu0, vBase, cu1, s.v1, tint, 0, s.normals,
                      s.normalDu, s.normalDv, shaded); // (the bottom, moved down)
    }
    return true;
}

void FlatView::picture(const std::string& name, const Vec3& feet, int frame, bool mirror, uint32_t tint,
                       float angle, float heightScale, int sheet, FlatCast cast) const {
    const ScreenSprites::Sprite* s = sprites_.find(name);
    if (!layer_ || !s || s->width <= 0) return;
    const int frames = s->frames > 1 ? s->frames : std::max(1, sheet);
    const float frameWidth = (float)(s->width / frames);
    const float w = frameWidth * camera_.pixels;
    const float h = std::max(1.0f, std::round((float)s->height * heightScale)) * camera_.pixels; // (whole pixels)
    // (its bottom on the foot point, or its line "sink" lower: into the ground)
    const float left = screenX(feet.x) - std::floor(frameWidth * 0.5f) * camera_.pixels;
    const float top = screenY(feet.y) - h + (float)s->cells.sink * camera_.pixels;
    const float du = (s->u1 - s->u0) / (float)frames;
    float u0 = s->u0 + du * (float)std::clamp(frame, 0, frames - 1), u1 = u0 + du;
    // (the shadow of its first cell: one that changes with every cell would flicker on the ground)
    if ((cast == FlatCast::Solid || cast == FlatCast::Tall) && (tint & 0xFF) == 0xFF)
        castShadow(sprites_, s->u0, s->v0, (int)frameWidth, s->height, left, top, w, h, mirror, angle,
                   cast == FlatCast::Tall);
    if (left > x_ + w_ || left + w < x_ || top > y_ + h_ || top + h < y_) return; // (outside the view)
    if (mirror) std::swap(u0, u1);
    const bool shaded = cast == FlatCast::Solid || cast == FlatCast::Low;
    if (s->cells.drape && angle == 0 && ground_ &&
        drapeColumns(*layer_, *ground_, *s, feet, screenX(feet.x), camera_.pixels, (int)frameWidth, left, top, h, u0, u1,
                     tint, shaded))
        return;
    layer_->picture(left, top, w, h, u0, s->v0, u1, s->v1, tint, angle, s->normals, s->normalDu, s->normalDv, shaded);
}


void FlatView::boxed(const std::string& name, float minX, float minY, float maxX, float maxY, bool mirror) const {
    const ScreenSprites::Sprite* s = sprites_.find(name);
    if (!layer_ || !s || s->width <= 0) return;
    float u0 = s->u0, u1 = s->u0 + (s->u1 - s->u0) / (float)std::max(1, s->frames);
    if (mirror) std::swap(u0, u1);
    const float left = screenX(minX), top = screenY(maxY);
    const bool  lit = std::exchange(layer_->lit, false);
    layer_->picture(left, top, screenX(maxX) - left, screenY(minY) - top, u0, s->v0, u1, s->v1, 0xFFFFFFFF, 0, false, 0, 0, false);
    layer_->lit = lit;
}

int FlatView::idleCell(const std::string& name, float time) const {
    const ScreenSprites::Sprite* s = sprites_.find(name);
    if (!s) return 0;
    if (const PictureState* idle = s->cells.find("idle")) return idle->cellAt(time);
    return s->frames > 1 ? (int)std::floor(std::max(time, 0.0f) * 8.0f) % s->frames : 0;
}

bool FlatView::levelBounds(const Scene& scene, const Terrain& terrain, float& minX, float& maxX) {
    minX = 1e9f;
    maxX = -1e9f;
    for (const SceneEntity& e : scene.entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def || def->kind != AssetKind::Block || e.hidden) continue;
        const BoxCollider box = sceneBlock(scene.placement(e, terrain));
        minX = std::min(minX, box.minX);
        maxX = std::max(maxX, box.maxX);
    }
    if (!scene.ground.empty()) { // (and the ground of pixels)
        minX = std::min(minX, scene.ground.left);
        maxX = std::max(maxX, scene.ground.right());
    }
    return minX < maxX;
}

void FlatView::level(const Scene& scene, const Terrain& terrain, float time) const {
    // Below y = 0 lies the depth (the bottom of the abyss): dark, a pit shows as a hole into it, with drifting mist in it
    // (the haze behind the level); blocks that stand on y = 0 go on down into it as stone, so the ground looks solid to
    // the bottom of the view. The caller lays depthHaze over all of it at the end: darkness and mist in front
    if (!layer_) return;
    layer_->lit = true; // (from here on all is lit by the light of the hour and the lamps)
    const float depthTop = std::max(screenY(0.0f), y_);
    if (depthTop < y_ + h_) rect(x_, depthTop, w_, y_ + h_ - depthTop, rgba(air_.voidColor));
    haze(time, false);
    for (const SceneEntity& e : scene.entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def || e.hidden) continue;
        const bool own = has(e.picture); // (an image of the project instead of the built-in look)
        if (def->kind == AssetKind::Block) {
            const BoxCollider box = sceneBlock(scene.placement(e, terrain));
            const float middle = box.minX + kBlockSize * 0.5f;
            const std::string tile = own ? e.picture : std::string("look:") + blockLook(def->sub);
            picture(tile, {middle, box.bottom, 0}, idleCell(tile, time), false, 0xFFFFFFFF, 0, 1, 1, FlatCast::Solid);
            // (the tiles of a level in step: water or lava flows as one)
            glow(e, {middle, box.bottom, 0}, kBlockSize * 2.0f / 3.0f); // (from its middle)
            // (stone, or its own picture, as it is: the haze in front darkens it smoothly - a tint per tile would
            // show a step at every tile)
            if (std::abs(box.bottom) < 0.01f)
                for (int below = 1; screenY(-(float)(below - 1) * kBlockSize) < y_ + h_ && below < 64; ++below)
                    picture(own ? e.picture : std::string("look:block.stone"), {middle, -(float)below * kBlockSize, 0},
                            0, false, 0xFFFFFFFF, 0, 1, 1, FlatCast::Solid);
            continue;
        }
        if (def->kind == AssetKind::Loose && (!e.solid || e.fixed)) { // (one that does not move: here)
            const WorldPlacement p = scene.placement(e, terrain);
            // (a decoration a little darker: it stands behind, nobody touches it)
            if ((LooseKind)def->sub == LooseKind::Crate || own)
                crate(p.position, 0, e.picture, e.solid ? 0xFFFFFFFF : 0xB0B0C0FF, e.solid);
            glow(e, p.position, 0.8f);
            continue;
        }
        switch (def->kind) {
        case AssetKind::Pickup: case AssetKind::Enemy: case AssetKind::Loose: case AssetKind::Spawn:
        case AssetKind::Volume: case AssetKind::Group: case AssetKind::RoadPoint: case AssetKind::Marker:
            continue; // (they move or are not seen: the caller draws them)
        default: break;
        }
        const WorldPlacement p = scene.placement(e, terrain);
        if (def->kind == AssetKind::Light) { // a torch of the scene: its flame glows (not lit), and gives light
            layer_->lit = false;
            const std::string flame = own ? e.picture : std::string("look:torch");
            picture(flame, p.position, idleCell(flame, time + phaseOf(p.position)), own && std::sin(p.yaw) < 0);
            layer_->lit = true;
            const float flicker = 0.9f + 0.07f * std::sin(time * 11.3f + e.variant * 5.0f) + 0.03f * std::sin(time * 27.1f);
            if (e.glow > 0) addMapLight(p.position + Vec3{0, 1.0f, 0}, e.glow * (0.97f + 0.03f * flicker), e.glowColor, flicker);
            continue;
        }
        // (a decoration behind the play plane: one taller than 2 m - a tree, a pillar - shades the sun on the ground
        // and on the lower ones; one that glows takes no shade)
        const ScreenSprites::Sprite* s = own ? sprites_.find(e.picture) : nullptr;
        const FlatCast cast = !s || e.glow > 0 ? FlatCast::None
                              : (float)s->height > 2.0f * kPixelsPerMeter ? FlatCast::Tall : FlatCast::Low;
        if (own)
            picture(e.picture, p.position, idleCell(e.picture, time + phaseOf(p.position)), std::sin(p.yaw) < 0,
                    0xFFFFFFFF, 0, 1, 1, cast);
        else if (def->kind == AssetKind::Crystal) picture("look:crystal", p.position, 0, false);
        glow(e, p.position, s ? (float)s->height / kPixelsPerMeter : 1.0f);
    }
}

void FlatView::glow(const SceneEntity& e, const Vec3& feet, float height) const {
    if (e.glow > 0) addMapLight(feet + Vec3{0, height * 0.75f, 0}, e.glow, e.glowColor, 1.0f);
}

void FlatView::addMapLight(const Vec3& at, float reach, uint32_t rgb, float strength) const {
    const float scale = camera_.pixels * kPixelsPerMeter, radius = reach * scale;
    const float sx = screenX(at.x), sy = screenY(at.y);
    if (sx + radius < x_ || sx - radius > x_ + w_ || sy + radius < y_ || sy - radius > y_ + h_) return; // (no light in the view)
    MapLight light{sx, sy, radius, {}};
    for (int c = 0; c < 3; ++c) // (sRGB to linear: the shader lights in linear light)
        light.color[c] = std::pow((float)(rgb >> (16 - 8 * c) & 0xFF) / 255.0f, 2.2f) * 2.2f * strength;
    mapLights_.push_back(light);
}

void FlatView::castShadow(const ScreenSprites& sprites, float u0, float v0, int frameWidth, int height, float left,
                          float top, float w, float h, bool mirror, float angle, bool behind) const {
    if (!layer_ || frameWidth <= 0 || height <= 0) return;
    const float pp = camera_.pixels;
    const int cols = std::max(1, (int)std::lround(w / pp)), rows = std::max(1, (int)std::lround(h / pp));
    // (far outside the mask: nothing to do)
    const float firstX = originX_ + (float)layer_->col0 * pp, firstY = originY_ + (float)layer_->row0 * pp;
    const float reach = std::max(w, h); // (turned, it may reach this far from its corner)
    if (left + reach < firstX || left - reach > firstX + (float)layer_->cols * pp || top + reach < firstY ||
        top - reach > firstY + (float)layer_->rows * pp)
        return;
    const int atlasRows = sprites.height(), atlasWidth = sprites.width();
    if (atlasRows <= 0) return;
    const int x0 = (int)std::lround(u0 * (float)atlasWidth), y0 = (int)std::lround(v0 * (float)atlasRows);
    const float cx = left + w * 0.5f, cy = top + h * 0.5f, c = std::cos(angle), s = std::sin(angle);
    for (int r = 0; r < rows; ++r) {
        const int sy = y0 + r * height / rows;
        if (sy < 0 || sy >= atlasRows) continue;
        for (int col = 0; col < cols; ++col) {
            const int sxInFrame = col * frameWidth / cols;
            const int sx = x0 + (mirror ? frameWidth - 1 - sxInFrame : sxInFrame);
            if (!sprites.opaque(sx, sy)) continue;
            // (the middle of the pixel on the screen, turned as flat.vert turns the picture)
            float px = left + ((float)col + 0.5f) * pp, py = top + ((float)r + 0.5f) * pp;
            if (angle != 0) {
                const float dx = px - cx, dy = py - cy;
                px = cx + dx * c - dy * s;
                py = cy + dx * s + dy * c;
            }
            layer_->mask((int)std::floor((px - originX_) / pp), (int)std::floor((py - originY_) / pp), behind);
        }
    }
}

void FlatView::haze(float time, bool front) const {
    // From where the haze begins (FlatAir::top above y = 0, flat.frag) to the bottom of the view; above it the shader
    // would draw nothing, so the quad starts there
    const float top = std::max(screenY(air_.top), y_), bottom = y_ + h_;
    if (!layer_ || top >= bottom) return;
    layer_->haze(x_, top, w_, bottom - top, planeX(x_), planeY(top), camera_.pixels * kPixelsPerMeter, time, front);
}

void FlatView::depthHaze(float time) const { haze(time, true); }

void FlatView::pickup(const Vec3& feet, uint8_t kind, float time, const std::string& own) const {
    const float bob = std::round(std::sin(time * 3.0f)) / kPixelsPerMeter; // one pixel up and down
    const std::string name = has(own) ? own : std::string("look:") + pickupLook(kind);
    picture(name, feet + Vec3{0, bob, 0}, idleCell(name, time + phaseOf(feet)), false);
}

std::optional<Vec3> FlatView::figure(const Vec3& feet, const std::string& look, float facing, FlatMotion& motion, float time,
                                     uint32_t tint, const std::string& own) const {
    const std::string name = has(own) ? own : has(look) ? look : std::string("look:figure");
    const ScreenSprites::Sprite* s = sprites_.find(name);
    if (!s || s->width <= 0) return std::nullopt;
    const int frames = s->frames > 1 ? s->frames : 4; // (a PNG says nothing of its cells: four)
    const PictureCells& cells = s->cells.states.empty() ? classicFigure() : s->cells;
    // The state: defeated, hit, a blow, in the air, crouching, just landed, walking or running, standing - each falls
    // back to the next
    // the picture has
    const PictureState* state = nullptr;
    float elapsed = 0;    // s in it: since what began it (defeat, hurt, land)
    bool  byClock = true; // (or since it is shown)
    const float vx = std::abs(motion.speedX), vy = motion.speedY;
    if (!motion.defeated || !motion.burst) motion.burstSet = false;
    if (motion.defeated && motion.burst) { // (falls apart: pieces of the cell it had in the air or standing)
        if (!motion.burstSet) motion.burstAt = feet, motion.burstSet = true;
        const PictureState* pose = firstOf(cells, {"fall", "air", "stand"});
        const int cell = pose && !pose->cells.empty() ? std::clamp(pose->cells.front(), 0, frames - 1) : 0;
        burst(name, frames, cell, motion.burstAt, facing < 0, motion.defeatedFor);
        return std::nullopt;
    }
    if (motion.defeated) {
        state = cells.find("defeat");
        if (!state) return std::nullopt; // (a figure without health is not drawn)
        elapsed = motion.defeatedFor, byClock = false;
    } else if (const PictureState* hurt = cells.find("hurt"); hurt && motion.hurt >= 0 && motion.hurt < hurt->length()) {
        state = hurt, elapsed = motion.hurt, byClock = false;
    } else if (const PictureState* attack = cells.find("attack");
               attack && motion.swing >= 0 && motion.swing < attack->length()) { // (a blow: on the ground and in the air)
        state = attack, elapsed = motion.swing, byClock = false;
    } else if (!motion.onGround) {
        state = vy > kTopSpeed    ? firstOf(cells, {"rise", "air"})
                : vy < -kTopSpeed ? firstOf(cells, {"fall", "air"})
                                  : firstOf(cells, {"top", vy >= 0 ? "rise" : "fall", "air"});
    } else if (motion.crouched) { // (crawling: its cells follow the way like a step; without them it crouches still)
        state = vx >= 0.2f ? firstOf(cells, {"crawl", "crouch", "land"}) : firstOf(cells, {"crouch", "land"});
    } else if (const PictureState* land = cells.find("land"); land && time - motion.landed < land->length()) {
        state = land, elapsed = time - motion.landed, byClock = false;
    } else if (vx >= 0.4f) {
        const PictureState* walk = cells.find("walk");
        const PictureState* run = cells.find("run");
        state = walk && (!run || vx < (walk->below > 0 ? walk->below : kWalkBelow)) ? walk : run;
    }
    if (!state) state = firstOf(cells, {"stand"});
    int cell = 0;
    if (state) {
        show(motion, *state, time);
        cell = std::clamp(cellOf(*state, motion, byClock ? time - motion.since : elapsed, byClock), 0, frames - 1);
    }
    if (!motion.defeated) groundShadow(feet, 0.9f);
    const bool mirror = facing < 0;
    picture(name, feet, cell, mirror, tint, 0, 1, 4);
    // Where it holds a torch: the hand of its cell - the handle through the hand pixel, its foot a pixel below it -,
    // or (said for none) 0.4 m ahead and 0.55 m up
    const int cellWidth = s->width / frames;
    motion.handTurn = 0;
    motion.handHold.clear();
    if (const PictureHand* hand = s->cells.hand(cell)) {
        const int col = mirror ? cellWidth - 1 - hand->x : hand->x;
        motion.handTurn = hand->turn;
        motion.handHold = hand->hold;
        return Vec3{feet.x + (float)(col - cellWidth / 2) / kPixelsPerMeter,
                    feet.y + (float)(s->height - hand->y - 2 - s->cells.sink) / kPixelsPerMeter, 0};
    }
    return Vec3{feet.x + 0.4f * facing, feet.y + 0.55f, 0};
}

bool FlatView::solidPixel(float x, float y) const {
    const float pp = camera_.pixels;
    return layer_->solidAt((int)std::floor((screenX(x) - originX_) / pp), (int)std::floor((screenY(y) - originY_) / pp));
}

void FlatView::burst(const std::string& picture, int frames, int cell, const Vec3& at, bool mirror, float age) const {
    const ScreenSprites::Sprite* sprite = sprites_.find(picture);
    if (!layer_ || !sprite || age < 0) return;
    const ScreenSprites::Sprite& s = *sprite;
    constexpr float kGravity = 22.0f;  // m/s² (about that of a jump)
    constexpr float kStep = 1.0f / 60.0f;
    constexpr float kTumble = 0.08f;   // s per quarter turn of a piece in the air (90 degrees: its pixels stay square)
    constexpr float kDrip = 0.07f;     // s between two drops of blood a flying piece loses
    constexpr int   kSpray = 18;       // drops that spray out at once
    // Blood: dark, not bright - three reds of old blood (art design: rich, not garish)
    static constexpr uint32_t kBlood[] = {0x5C0A10FF, 0x841218FF, 0xA21C1CFF};
    const float pp = camera_.pixels;
    const float until = std::min(age, 3.0f); // (after 3 s everything lies)
    const int cw = s.width / frames, ch = s.height;
    // (a number 0..1 per thing and purpose from the place: the same burst on every client)
    const uint32_t seed = (uint32_t)std::lround(at.x * 8.0f) * 73856093u ^ (uint32_t)std::lround(at.y * 8.0f) * 19349663u;
    auto random = [&](uint32_t i, uint32_t salt) {
        uint32_t h = seed ^ (i * 2654435761u) ^ (salt * 40503u);
        h ^= h >> 15, h *= 2246822519u, h ^= h >> 13, h *= 3266489917u, h ^= h >> 16;
        return (float)(h & 0xFFFFFF) / (float)0x1000000;
    };
    // Something thrown at t0 from p with vx, vy (m/s): where it is now. It bounces off a wall at its side and stops on
    // the first solid pixel below its bottom (m below p). drip: every kDrip s in the air it calls drip(place, vx, vy, t)
    struct Flight { Vec3 p; float landed = -1; float vx = 0, vy = 0; };
    auto fly = [&](Vec3 p, float vx, float vy, float t0, float bottom, const auto& drip) {
        Flight f{p};
        float nextDrip = t0 + kDrip;
        for (float t = t0; t < until; t += kStep) {
            const float nx = f.p.x + vx * kStep;
            if (solidPixel(nx, f.p.y)) vx = -vx * 0.35f; // (a wall of the shaft)
            else f.p.x = nx;
            vy -= kGravity * kStep;
            const float ny = f.p.y + vy * kStep;
            if (vy < 0 && solidPixel(f.p.x, ny - bottom)) { // (lies on the top of that pixel)
                f.p.y = (std::floor((ny - bottom) * kPixelsPerMeter) + 1.0f) / kPixelsPerMeter + bottom;
                f.landed = t;
                break;
            }
            f.p.y = ny;
            if (t >= nextDrip) drip(f.p, vx, vy, t), nextDrip += kDrip;
        }
        f.vx = vx, f.vy = vy;
        return f;
    };
    auto noDrip = [](const Vec3&, float, float, float) {};
    // A drop of blood: a picture pixel in the air (two high when it falls fast), a stain of two where it lies
    auto drop = [&](Vec3 p, float vx, float vy, float t0, uint32_t shade) {
        const Flight f = fly(p, vx, vy, t0, 0, noDrip);
        const float x = std::floor((screenX(f.p.x) - originX_) / pp) * pp + originX_;
        const float y = std::floor((screenY(f.p.y) - originY_) / pp) * pp + originY_;
        if (f.landed >= 0) rect(x - (shade % 2 ? pp : 0), y - pp, 2 * pp, pp, kBlood[shade % 3]);
        else rect(x, y, pp, f.vy < -6.0f ? 2 * pp : pp, kBlood[shade % 3]);
    };
    const Vec3 middle{at.x, at.y + (float)ch * 0.5f / kPixelsPerMeter, 0};
    // --- The burst: a clot of blood for a moment, then the spray ---
    if (age < 0.12f) {
        const float r = (age < 0.06f ? 3.0f : 2.0f) * pp, x = screenX(middle.x), y = screenY(middle.y);
        rect(std::floor((x - originX_) / pp) * pp + originX_ - r, std::floor((y - originY_) / pp) * pp + originY_ - r,
             2 * r, 2 * r, kBlood[age < 0.06f ? 2 : 1]);
    }
    for (uint32_t i = 0; i < kSpray; ++i) {
        const float angle = 0.35f + 2.45f * random(i, 10); // (radians from the right: up and to both sides)
        const float speed = 3.0f + 5.0f * random(i, 11);
        drop(middle, std::cos(angle) * speed, std::sin(angle) * speed, 0, i);
    }
    // --- Five pieces of the cell: the head, the two halves of the body, the two legs ---
    struct Piece { float x, y, w, h; };
    static constexpr Piece kPieces[] = {{0, 0, 1, 0.35f}, {0, 0.35f, 0.5f, 0.3f}, {0.5f, 0.35f, 0.5f, 0.3f},
                                        {0, 0.65f, 0.5f, 0.35f}, {0.5f, 0.65f, 0.5f, 0.35f}};
    const float du = (s.u1 - s.u0) / (float)frames, cellU = s.u0 + du * (float)cell;
    for (uint32_t i = 0; i < std::size(kPieces); ++i) {
        const Piece& k = kPieces[i];
        const int px = (int)std::lround(k.x * (float)cw), py = (int)std::lround(k.y * (float)ch);
        const int pw = std::max(1, (int)std::lround((k.x + k.w) * (float)cw) - px);
        const int ph = std::max(1, (int)std::lround((k.y + k.h) * (float)ch) - py);
        const float side = ((float)px + (float)pw * 0.5f - (float)cw * 0.5f) * (mirror ? -1.0f : 1.0f); // picture px
        const Vec3 from{at.x + side / kPixelsPerMeter, at.y + ((float)ch - (float)py - (float)ph * 0.5f) / kPixelsPerMeter, 0};
        const float out = side > 0.5f ? 1.0f : side < -0.5f ? -1.0f : (random(i, 1) < 0.5f ? -1.0f : 1.0f);
        const float vx = out * (1.0f + 2.2f * random(i, 2)), vy = (i == 0 ? 6.0f : 3.5f) + 3.0f * random(i, 3);
        // (it loses blood while it flies: drops that fall from where it was)
        uint32_t drops = 0;
        const Flight f = fly(from, vx, vy, 0, (float)ph * 0.5f / kPixelsPerMeter,
                             [&](const Vec3& p, float pvx, float pvy, float t) {
                                 drop(p, pvx * 0.2f, std::min(pvy, 0.0f) * 0.2f, t, i * 7 + drops++);
                             });
        // (tumbles a quarter turn at a time while it flies, then lies as it landed)
        const float flown = f.landed >= 0 ? f.landed : until;
        const float angle = (random(i, 4) < 0.5f ? -1.0f : 1.0f) * 1.5707964f * std::floor(flown / kTumble);
        float u0 = cellU + du * (float)(mirror ? cw - px - pw : px) / (float)cw, u1 = u0 + du * (float)pw / (float)cw;
        if (mirror) std::swap(u0, u1);
        const float v0 = s.v0 + (s.v1 - s.v0) * (float)py / (float)ch, v1 = v0 + (s.v1 - s.v0) * (float)ph / (float)ch;
        const float left = std::floor((screenX(f.p.x) - originX_) / pp - (float)pw * 0.5f + 0.5f) * pp + originX_;
        const float top = std::floor((screenY(f.p.y) - originY_) / pp - (float)ph * 0.5f + 0.5f) * pp + originY_;
        layer_->picture(left, top, (float)pw * pp, (float)ph * pp, u0, v0, u1, v1, 0xFFFFFFFF, angle, s.normals,
                        s.normalDu, s.normalDv, false);
    }
}

void FlatView::debris(const Vec3& at, float towards, uint32_t color, bool stone, float age) const {
    if (!layer_ || age < 0 || age >= kDebrisSeconds) return;
    constexpr float kGravity = 22.0f; // m/s² (as the pieces of a burst)
    const float pp = camera_.pixels;
    const uint32_t seed = (uint32_t)std::lround(at.x * 8.0f) * 73856093u ^ (uint32_t)std::lround(at.y * 8.0f) * 19349663u;
    auto random = [&](uint32_t i, uint32_t salt) {
        uint32_t h = seed ^ (i * 2654435761u) ^ (salt * 40503u);
        h ^= h >> 15, h *= 2246822519u, h ^= h >> 13, h *= 3266489917u, h ^= h >> 16;
        return (float)(h & 0xFFFFFF) / (float)0x1000000;
    };
    auto darker = [](uint32_t rgba, float f) {
        auto ch = [&](int shift) { return (uint32_t)std::lround((float)(rgba >> shift & 0xFF) * f) << shift; };
        return ch(24) | ch(16) | ch(8) | 0xFFu;
    };
    // (where something thrown from at with vx, vy is after t s: on whole picture pixels of the screen)
    auto place = [&](float vx, float vy, float t, float& x, float& y) {
        const float px = at.x + vx * t, py = at.y + vy * t - 0.5f * kGravity * t * t;
        x = std::floor((screenX(px) - originX_) / pp) * pp + originX_;
        y = std::floor((screenY(py) - originY_) / pp) * pp + originY_;
    };
    auto side = [&](uint32_t i) { return towards != 0 ? towards : random(i, 9) < 0.5f ? -1.0f : 1.0f; };
    // Chips: a pixel or two of the material, some darker, each falling out of sight after its own time
    const int chips = stone ? 6 : 9;
    for (int i = 0; i < chips; ++i) {
        const uint32_t k = (uint32_t)i;
        if (age > 0.25f + 0.3f * random(k, 1)) continue;
        const float vx = side(k) * (1.2f + 3.0f * random(k, 2)), vy = 1.5f + 4.0f * random(k, 3);
        float x, y;
        place(vx, vy, age, x, y);
        rect(x, y, (random(k, 4) < 0.35f ? 2.0f : 1.0f) * pp, pp, random(k, 5) < 0.4f ? darker(color, 0.7f) : color);
    }
    if (!stone) return;
    // Sparks of stone: bright and fast, a streak of two pixels along their path, gone within 0.2 s
    static constexpr uint32_t kSpark[] = {0xFFF2C0FF, 0xFFD27AFF, 0xF4A646FF};
    const bool lit = layer_->lit;
    layer_->lit = false;
    for (uint32_t i = 0; i < 5; ++i) {
        if (age > 0.08f + 0.12f * random(i, 6)) continue;
        const float vx = side(i + 20) * (4.0f + 5.0f * random(i, 7)), vy = 1.0f + 6.0f * random(i, 8);
        float x, y, bx, by;
        place(vx, vy, age, x, y);
        place(vx, vy, std::max(age - 0.02f, 0.0f), bx, by);
        rect(bx, by, pp, pp, kSpark[2]);
        rect(x, y, pp, pp, kSpark[i % 2]);
    }
    // (the flash of the strike: one picture pixel and a cross around it, the first 50 ms)
    if (age < 0.05f) {
        float x, y;
        place(0, 0, 0, x, y);
        rect(x - pp, y, 3 * pp, pp, kSpark[1]);
        rect(x, y - pp, pp, 3 * pp, kSpark[1]);
        rect(x, y, pp, pp, kSpark[0]);
    }
    layer_->lit = lit;
}

void FlatView::groundShadow(const Vec3& feet, float width) const {
    if (!layer_) return;
    constexpr int kReach = 24; // picture pixels (3 m): higher up it has no shadow
    const float pp = camera_.pixels;
    const int col = (int)std::floor((screenX(feet.x) - originX_) / pp);
    const int row = (int)std::floor((screenY(feet.y) - originY_) / pp + 0.5f); // the first row below its feet
    int ground = -1;
    for (int d = 0; d <= kReach && ground < 0; ++d)
        if (layer_->solidAt(col, row + d)) ground = d;
    if (ground < 0) return;
    const float near = 1.0f - (float)ground / (float)(kReach + 1); // 1 standing, towards 0 high above
    const int half = std::max(1, (int)std::lround(width * kPixelsPerMeter * 0.5f * (0.55f + 0.45f * near)));
    const uint32_t color = 0x0C1C2400u | (uint32_t)std::lround(165.0f * near); // (blue-green, as shadows are here)
    for (int line = 0; line < 2; ++line) { // (the second row a pixel shorter at both ends: a flat oval)
        const int r = row + ground + line, reach = half - line;
        // (only where there is ground: runs of such pixels, one rectangle each)
        int from = 0;
        bool open = false;
        for (int c = col - reach; c <= col + reach + 1; ++c) {
            const bool on = c <= col + reach && layer_->solidAt(c, r);
            if (on && !open) from = c;
            if (!on && open)
                rect(originX_ + (float)from * pp, originY_ + (float)r * pp, (float)(c - from) * pp, pp, color);
            open = on;
        }
    }
}

Vec3 FlatView::settled(const PixelGround& g, const Vec3& feet) {
    constexpr float kBody = 0.35f;                        // m: half the width the rules stand it on (PlayerMovement)
    constexpr float kMiddle = 0.12f;                      // m: half the width under the boots that touches
    constexpr float kMost = 3 * PixelGround::kPixel;      // m: at most this far down
    constexpr float kSkin = 0.02f;                        // m: "at the feet" (standing positions are whole pixels)
    if (g.empty() || g.surfaceBelow(feet.x - kBody, feet.x + kBody, feet.y + kSkin, 2 * kSkin) == PixelGround::kNone)
        return feet; // (not standing on the ground of pixels: in the air, on a block or a crate)
    const float top = g.surfaceBelow(feet.x - kMiddle, feet.x + kMiddle, feet.y + kSkin, kMost + kSkin);
    if (top == PixelGround::kNone || top >= feet.y) return feet; // (over a gap: it stands on the edge)
    return {feet.x, top, feet.z};
}

uint32_t FlatView::hurtTint(float hurt) {
    // (blinks: red every other 0.075 s while it lasts)
    if (hurt < 0 || hurt >= kHurtSeconds || (int)(hurt / 0.075f) % 2 == 1) return 0xFFFFFFFF;
    return 0xFF6050FF;
}

void FlatView::enemy(const Vec3& feet, const MonsterDef& def, float facing, bool moving, FlatMotion& motion, float time,
                     float hurt, float death, float attack) const {
    if (death >= kDeathSeconds) return; // (gone; the server still keeps it a moment)
    const std::string name = has(def.style.picture) ? def.style.picture : std::string("look:enemy");
    const ScreenSprites::Sprite* s = sprites_.find(name);
    if (!s) return;
    const PictureCells fallback = s->cells.states.empty() ? classicEnemy(s->frames) : PictureCells{};
    const PictureCells& cells = s->cells.states.empty() ? fallback : s->cells;
    // The state: defeated, hit, its blow (the wind-up and the strike, from its start: the server's kMonsterStrikeAt
    // is the moment of the hit), walking, resting
    const PictureState* state = nullptr;
    float elapsed = 0;
    bool  byClock = true;
    // (a hit - or the blow that defeats it - first stops and shakes: kHitStop; its states begin after it)
    const float hitAge = death >= 0 ? death : hurt;
    const float held = std::max(0.0f, hitAge - kHitStop);
    Vec3 at = feet;
    if (hitAge >= 0 && hitAge < kHitStop) at.x += ((int)(hitAge / 0.025f) % 2 == 0 ? 1.0f : -1.0f) / kPixelsPerMeter;
    const PictureState* defeat = cells.find("defeat");
    if (death >= 0) state = defeat, elapsed = held, byClock = false;
    else if (const PictureState* h = cells.find("hurt"); h && hurt >= 0 && held < h->length())
        state = h, elapsed = held, byClock = false;
    else if (const PictureState* a = cells.find("attack"); a && attack >= 0 && attack < a->length())
        state = a, elapsed = attack, byClock = false;
    else if (moving) state = firstOf(cells, {"move", "idle"});
    if (!state && !(death >= 0)) state = cells.find("idle");
    int frame = 0;
    if (state) {
        show(motion, *state, time);
        // (a loop by the clock goes by the shared clock and the enemy's phase - the same cell for every player)
        frame = std::clamp(cellOf(*state, motion, byClock ? time : elapsed, byClock), 0, std::max(1, s->frames) - 1);
    }
    uint32_t tint = hurtTint(hitAge); // (red blinking - also when the hit defeated it)
    float squash = 1;
    if (death >= 0) { // (without a state of its own squashed flat at once), then it fades
        if (!defeat) squash = 0.35f;
        const float fade = std::clamp((kDeathSeconds - death) / (kDeathSeconds * 0.5f), 0.0f, 1.0f);
        tint = (tint & 0xFFFFFF00u) | (uint32_t)std::lround(255.0f * fade);
    }
    if (death < 0) groundShadow(feet, 2.0f * def.radius);
    if (has(def.style.picture)) { // the template's own picture
        picture(def.style.picture, at, frame, facing < 0, tint, 0, squash, 1);
        return;
    }
    const uint32_t body = rgba(def.style.body);
    auto times = [](uint32_t a, uint32_t b) { // (two colors 0xRRGGBBAA multiplied)
        uint32_t out = 0;
        for (int shift = 0; shift < 32; shift += 8)
            out |= ((a >> shift & 0xFF) * (b >> shift & 0xFF) / 255) << shift;
        return out;
    };
    picture("look:enemy", at, frame, facing < 0, times(body, tint), 0, squash, 1);
    picture("look:enemy.eyes", at, frame, facing < 0, tint, 0, squash);
}

void FlatView::hitSpark(const Vec3& at, float age) const {
    const ScreenSprites::Sprite* s = sprites_.find("look:hit.spark");
    const PictureState* burst = s ? s->cells.find("burst") : nullptr;
    if (!layer_ || !burst || age < 0 || age >= burst->length()) return;
    layer_->lit = false; // (it glows: the same at night)
    // (its middle on the point: the foot point half its height lower, on whole picture pixels)
    const Vec3 foot{at.x, at.y - std::floor((float)s->height * 0.5f) / kPixelsPerMeter, 0};
    picture("look:hit.spark", foot, burst->cellAt(age), false);
    layer_->lit = true;
}

void FlatView::crate(const Vec3& feet, float angle, const std::string& own, uint32_t tint, bool casts) const {
    // The crate turns about its middle, 0.4 m above its foot point when upright
    const Vec3 middle{feet.x - 0.4f * std::sin(angle), feet.y + 0.4f * std::cos(angle), 0};
    const ScreenSprites::Sprite* s = sprites_.find(has(own) ? own : std::string("look:crate"));
    if (!layer_ || !s) return;
    const float side = 0.8f * kPixelsPerMeter * camera_.pixels;
    const float cx = screenX(middle.x), cy = screenY(middle.y);
    const float u1 = s->u0 + (s->u1 - s->u0) / (float)std::max(1, s->frames); // (the first frame of a sheet)
    if (casts && (tint & 0xFF) == 0xFF)
        castShadow(sprites_, s->u0, s->v0, s->width / std::max(1, s->frames), s->height, cx - side * 0.5f,
                   cy - side * 0.5f, side, side, false, -angle);
    else if (!casts && tint == 0xFFFFFFFF) // (a loose one; a decoration is tinted and stands behind)
        groundShadow(feet, 0.8f);
    if (cx + side < x_ || cx - side > x_ + w_ || cy + side < y_ || cy - side > y_ + h_) return;
    // (one that stands still lies in the shade of trees: all but the loose one)
    layer_->picture(cx - side * 0.5f, cy - side * 0.5f, side, side, s->u0, s->v0, u1, s->v1, tint, -angle, s->normals,
                    s->normalDu, s->normalDv, casts || tint != 0xFFFFFFFF);
}

void FlatView::name(const Vec3& feet, const std::string& text, uint32_t color) const {
    const float scale = std::clamp(camera_.pixels / 4.0f, 0.6f, 1.2f);
    const float top = screenY(feet.y + 2.3f) - Overlay::lineHeight(scale);
    if (top < y_ || top > y_ + h_) return;
    overlay_.textCentered(screenX(feet.x), top, text, color, scale);
}

void FlatView::outline(float minX, float minY, float maxX, float maxY, uint32_t color, float thickness) const {
    const float left = screenX(minX), right = screenX(maxX), top = screenY(maxY), bottom = screenY(minY);
    overlay_.outline(left, top, right - left, bottom - top, thickness, color); // (interface: over the map, never lit)
}

// ---------------------------------------------------------------------------
// The ground of pixels: its look and its picture
// ---------------------------------------------------------------------------
namespace {
// The colour of a material without a picture of its own (sRGB 0xRRGGBB; material 1, 2, ...): earth, stone, clay
constexpr uint32_t kMaterialColors[] = {0x7A5236, 0x6E6A72, 0x9A6A3E, 0x56663A, 0x8C7A5C};
// How far round a change the look is composed anew (pixels): the edges and the picture over the surface reach so far
constexpr int kLookReach = 12;
constexpr int kLipRadius = 6; // smooth a mapped strip across small steps
constexpr int kDrapeDepth = 36; // collision rows below a mapped ledge
// Pixel classes in the alpha channel (flat.frag). With direct fill sampling 160..255
// encodes the transition from completely painted (top, stamps, cracks) to bare fill.
// The back wall of removed material is distinct from an opening in the original map.
constexpr uint32_t kGrownAlpha = 160, kWallAlpha = 96, kDugAlpha = 48;
std::atomic<uint64_t> gGroundVersions{0}; // (every image of a ground its own versions: another ground never "is" one)
} // namespace

// The pixels a burnt place can change
static PixelGround::Area areaOf(const PixelGround& g, const GroundScorch& s) {
    return {std::max(g.colOf(s.x - s.radius), 0), std::max(g.rowOf(s.y + s.radius), 0),
            std::min(g.colOf(s.x + s.radius) + 1, g.width()), std::min(g.rowOf(s.y - s.radius) + 1, g.height())};
}

static PixelGround::Area common(const PixelGround::Area& a, const PixelGround::Area& b) {
    return {std::max(a.x0, b.x0), std::max(a.y0, b.y0), std::min(a.x1, b.x1), std::min(a.y1, b.y1)};
}

static bool isEmpty(const PixelGround::Area& a) { return a.x0 >= a.x1 || a.y0 >= a.y1; }

// Overlapping areas become the one around them, so no pixel is worked on twice; empty ones go
static void joinOverlapping(std::vector<PixelGround::Area>& areas) {
    std::erase_if(areas, isEmpty);
    for (size_t i = 0; i < areas.size();) {
        const auto other = std::find_if(areas.begin() + (std::ptrdiff_t)i + 1, areas.end(),
                                        [&](const auto& b) { return !isEmpty(common(areas[i], b)); });
        if (other == areas.end()) {
            ++i;
            continue;
        }
        PixelGround::Area& a = areas[i];
        a = {std::min(a.x0, other->x0), std::min(a.y0, other->y0), std::max(a.x1, other->x1), std::max(a.y1, other->y1)};
        areas.erase(other);
        i = 0; // (it is larger now and may reach one that was clear before)
    }
}

// fn(from, to) for all of 0 .. count: in parts on several threads when many texels are touched, else here at once
template <class F> static void inParts(int count, int64_t texels, int most, F&& fn) {
    const int parts = texels < 1024 * 1024 ? 1 : std::clamp((int)std::thread::hardware_concurrency() - 2, 1, most);
    const auto at = [&](int i) { return (int)((int64_t)count * i / parts); };
    std::vector<std::future<void>> jobs;
    for (int i = 0; i + 1 < parts; ++i) jobs.push_back(std::async(std::launch::async, [&, i] { fn(at(i), at(i + 1)); }));
    fn(at(parts - 1), count);
    for (auto& job : jobs) job.get();
}

template <class F> void FlatGroundLook::overlap(Piece& p, F&& fn) {
    const int scale = image_.width / of_->width();
    const int left = (p.x + p.drawnX) * scale, top = (p.y + p.drawnY) * scale, wide = p.w * scale;
    auto* texels = (uint32_t*)rgba_.data();
    // (copying is all it does: more than a few threads only wait for the memory)
    inParts((int)p.runs.size(), (int64_t)p.w * p.h * scale * scale, 4, [&](int from, int to) {
        for (int i = from; i < to; ++i) {
            const Piece::Run& run = p.runs[(size_t)i];
            const int first = std::max(run.first, -left), end = std::min(run.end, image_.width - left), row = top + run.row;
            if (row < 0 || row >= image_.height || first >= end) continue;
            fn(texels + (size_t)row * (size_t)image_.width + (size_t)(left + first), (size_t)run.row * (size_t)wide + (size_t)first, (size_t)(end - first));
        }
    });
}

// A new HD map can cover millions of texels. Each column samples the immutable collision grid and writes only its own
// output pixels. Small edits such as impact craters stay on the calling thread.
void FlatGroundLook::composeWide(const PixelGround& ground, const ScreenSprites& sprites, int x0, int y0, int x1, int y1) {
    const int scale = image_.width / ground.width();
    inParts(x1 - x0, (int64_t)(x1 - x0) * (y1 - y0) * scale * scale, 12, [&](int from, int to) {
        compose(ground, sprites, whole(), x0 + from, y0, x0 + to, y1);
    });
}

// A piece is painted where it came loose, in a copy of the ground that has it back, and its pixels are kept: it takes its
// edges, its cracks, its pictures and what grows on it along
void FlatGroundLook::takePieces(const PixelGround& ground, const ScreenSprites& sprites) {
    std::optional<PixelGround> whole;
    const int scale = image_.width / ground.width();
    for (const GroundPiece& g : ground.pieces()) {
        if (g.layers.empty() || std::ranges::find(pieces_, g.number, &Piece::number) != pieces_.end()) continue;
        if (!whole) {
            whole = ground;
            whole->fillMaterial = std::max<int>(whole->fillMaterial, 1);
        }
        whole->placePiece(g.number, 0, 0);
        whole->endPiece(g.slot, true);
        const GroundMask& m = *g.mask;
        Piece p{.number = g.number, .layer = g.layers[0].number, .baseX = g.layers[0].dx, .baseY = g.layers[0].dy};
        p.x = std::max(m.x, 0), p.y = std::max(m.y - kLookReach, 0);
        p.w = std::min(m.x + m.width, ground.width()) - p.x, p.h = std::min(m.y + m.height, ground.height()) - p.y;
        if (p.w <= 0 || p.h <= 0) continue;
        composeWide(*whole, sprites, p.x, p.y, p.x + p.w, p.y + p.h);
        p.colors.assign((size_t)p.w * (size_t)p.h * (size_t)(scale * scale), 0);
        const auto* texels = (const uint32_t*)rgba_.data();
        const ScreenSprites::Sprite* material =
            mapped_ && image_.fillW > 0 && image_.fillH > 0 ? sprites.find(fillName_) : nullptr;
        const ScreenSprites::Texels paint = material ? sprites.texels(*material) : ScreenSprites::Texels{};
        inParts(p.h, (int64_t)p.colors.size(), 12, [&](int from, int to) {
            for (int r = from; r < to; ++r)
                for (int c = 0; c < p.w; ++c) {
                    // (what grows on it stands in the air above it)
                    const bool rock = m.at(p.x + c, p.y + r);
                    bool grown = false;
                    for (int d = 1; !rock && !grown && d <= kLookReach; ++d) grown = m.at(p.x + c, p.y + r + d);
                    if (!rock && (!grown || whole->solid(p.x + c, p.y + r))) continue;
                    for (int dy = 0; dy < scale; ++dy)
                        for (int dx = 0; dx < scale; ++dx) {
                            const int x = (p.x + c) * scale + dx, y = (p.y + r) * scale + dy;
                            uint32_t color = texels[(size_t)y * (size_t)image_.width + (size_t)x];
                            const uint32_t alpha = color >> 24;
                            if (alpha < kGrownAlpha) continue;
                            if (paint.data) {
                                // The picture of the material lies fixed in the plane (flat.frag): what moves carries it in its pixels
                                const auto wrap = [](int v, int n) { return (v % n + n) % n; };
                                const uint32_t fill = paint.data[(size_t)wrap(y + image_.originRow, image_.fillH) * (size_t)paint.stride +
                                                            (size_t)wrap(x + image_.originCol, image_.fillW)];
                                const float bare = (float)(alpha - kGrownAlpha) / (255 - kGrownAlpha);
                                uint32_t mixed = kGrownAlpha << 24;
                                for (int shift = 0; shift < 24; shift += 8)
                                    mixed |= (uint32_t)std::lround(std::lerp((float)(color >> shift & 255), (float)(fill >> shift & 255), bare)) << shift;
                                color = mixed;
                            }
                            p.colors[((size_t)(r * scale + dy) * (size_t)p.w * (size_t)scale) + (size_t)(c * scale + dx)] = color;
                        }
                }
        });
        for (int r = 0; r < p.h * scale; ++r) {
            const uint32_t* row = p.colors.data() + (size_t)r * (size_t)(p.w * scale);
            for (int c = 0; c < p.w * scale;) {
                while (c < p.w * scale && !(row[c] >> 24)) ++c;
                const int first = c;
                while (c < p.w * scale && row[c] >> 24) ++c;
                if (c > first) p.runs.push_back({r, first, c});
            }
        }
        p.under.resize(p.colors.size());
        pieces_.push_back(std::move(p));
    }
}

const FlatGroundImage& FlatGroundLook::update(const PixelGround& ground, const ScreenSprites& sprites, int material,
                                              bool mapped, bool coverBases, std::span<const GroundScorch> scorched,
                                              PieceMotion* motion) {
    const int w = ground.width(), h = ground.height();
    // Bound the composed texture independently of map size. Dirty areas stay in collision pixels.
    const int scale = ground.detail == 2 ? 2 : 1;
    if (material < 0 || material > (int)ground.materials.size()) material = 0;
    const auto* fill = mapped && material ? sprites.find(ground.materials[(size_t)material - 1].fill) : nullptr;
    mapped = fill && sprites.height() > 0 && fill->width >= std::max(fill->frames, 1);
    coverBases = mapped && coverBases;
    const bool all = mapped_ != mapped || coverBases_ != coverBases || material_ != material || of_ != &ground ||
                     image_.width != w * scale || image_.height != h * scale ||
                     atlas_ != sprites.key() || atlasRows_ != sprites.height() || rgba_.empty();
    if (all && released_) needed_ = true;
    // Rows of the image that change, in pixels of the ground
    int firstRow = h, endRow = 0;
    const auto touched = [&](const Piece& p) {
        firstRow = std::min(firstRow, std::max(p.y + p.drawnY, 0)), endRow = std::max(endRow, std::min(p.y + p.drawnY + p.h, h));
    };
    // Where each loose piece is now; one that has become ground is shown on its way until it has arrived, and until then the
    // image stays that of the ground without it
    if (all) pieces_.clear();
    bool moved = false, waits = false;
    std::vector<std::pair<int, int>> places;
    for (Piece& p : pieces_) {
        const auto now = std::ranges::find(ground.pieces(), p.number, &GroundPiece::number);
        const bool lies = now == ground.pieces().end() && motion && std::ranges::find(ground.layers(), p.layer, &GroundLayer::number) != ground.layers().end();
        p.over = now == ground.pieces().end() && !(lies && !motion->arrived(p.layer));
        waits |= lies && !p.over;
        std::pair<int, int> at{p.drawnX, p.drawnY};
        if (motion) {
            const PieceMotion::Place to = motion->draw(p.layer);
            at = {(int)std::lround(to.right) - p.baseX, (int)std::lround(to.down) - p.baseY};
        } else if (!p.over) at = {now->right >> 8, now->down >> 8};
        moved |= p.over || !p.drawn || at != std::pair{p.drawnX, p.drawnY};
        places.push_back(at);
    }
    const bool fresh = std::ranges::any_of(ground.pieces(), [&](const GroundPiece& g) {
        return std::ranges::find(pieces_, g.number, &Piece::number) == pieces_.end();
    });
    const bool dirty = !waits && (all || fresh || changes_ != ground.changes() || !std::ranges::equal(scorched_, scorched));
    if (moved || dirty)
        for (size_t i = pieces_.size(); i-- > 0;)
            if (Piece& p = pieces_[i]; p.drawn) {
                overlap(p, [&](uint32_t* texel, size_t k, size_t n) { std::copy_n(p.under.data() + k, n, texel); });
                touched(p), p.drawn = false;
            }
    const auto lay = [&] {
        for (Piece& p : pieces_) {
            overlap(p, [&](uint32_t* texel, size_t k, size_t n) { std::copy_n(texel, n, p.under.data() + k), std::copy_n(p.colors.data() + k, n, texel); });
            touched(p), p.drawn = true;
        }
    };
    const auto changed = [&](bool whole) {
        if (firstRow >= endRow) return;
        image_.previousVersion = whole ? 0 : image_.version;
        image_.firstRow = firstRow * scale;
        image_.endRow = endRow * scale;
        image_.version = ++gGroundVersions;
    };
    if (!dirty) {
        if (moved) {
            for (size_t i = 0; i < pieces_.size(); ++i) std::tie(pieces_[i].drawnX, pieces_[i].drawnY) = places[i];
            lay();
            changed(false);
        }
        return image_;
    }
    for (size_t i = 0; i < places.size(); ++i) std::tie(pieces_[i].drawnX, pieces_[i].drawnY) = places[i];
    std::erase_if(pieces_, [](const Piece& p) { return p.over; });
    PixelGround::Area area = all ? PixelGround::Area{0, 0, w, h} : ground.changedSince(changes_);
    mapped_ = mapped;
    fillName_ = mapped ? ground.materials[(size_t)material - 1].fill : std::string();
    coverBases_ = coverBases;
    material_ = material;
    image_.width = w * scale;
    image_.height = h * scale;
    if (all) {
        rgba_.assign((size_t)image_.width * (size_t)image_.height * 4, 0);
        image_.fillW = image_.fillH = 0;
        if (mapped) {
            image_.fillX = (int)std::lround(fill->u0 * (float)sprites.width());
            image_.fillY = (int)std::lround(fill->v0 * (float)sprites.height());
            image_.fillW = fill->width / std::max(fill->frames, 1);
            image_.fillH = fill->height;
            image_.originCol = (int)std::lround(ground.left * (float)ground.pixelsPerMeter()) * scale;
            image_.originRow = (int)std::lround(-ground.top() * (float)ground.pixelsPerMeter()) * scale;
        }
    }
    std::vector<PixelGround::Area> areas; // what to compose anew
    if (!isEmpty(area)) {
        // A mapped lip reads neighbouring columns either side of the root.
        areas.push_back({std::max(area.x0 - kLookReach, 0), std::max(area.y0 - kLookReach - (mapped ? kLipRadius : 0), 0),
                         std::min(area.x1 + kLookReach, w),
                         std::min(area.y1 + (mapped ? kDrapeDepth + kLipRadius : kLookReach), h)});
    }
    if (!std::ranges::equal(scorched_, scorched)) {
        for (const GroundScorch& s : scorched)
            if (std::ranges::find(scorched_, s) == scorched_.end()) areas.push_back(areaOf(ground, s));
        for (const GroundScorch& s : scorched_)
            if (std::ranges::find(scorched, s) == scorched.end()) areas.push_back(areaOf(ground, s));
        scorched_.assign(scorched.begin(), scorched.end());
    }
    of_ = &ground;
    if (fresh) {
        const size_t known = pieces_.size();
        takePieces(ground, sprites);
        for (size_t i = known; i < pieces_.size(); ++i) { // (what was painted for it goes again)
            Piece& p = pieces_[i];
            areas.push_back({p.x, p.y, p.x + p.w, p.y + p.h});
            const auto now = std::ranges::find(ground.pieces(), p.number, &GroundPiece::number);
            if (motion) {
                const PieceMotion::Place to = motion->draw(p.layer);
                p.drawnX = (int)std::lround(to.right) - p.baseX, p.drawnY = (int)std::lround(to.down) - p.baseY;
            } else p.drawnX = now->right >> 8, p.drawnY = now->down >> 8;
        }
    }
    joinOverlapping(areas);
    if (!areas.empty()) {
        for (const auto& [x0, y0, x1, y1] : areas) {
            composeWide(ground, sprites, x0, y0, x1, y1);
            scorch(ground, whole(), {x0, y0, x1, y1});
            firstRow = std::min(firstRow, y0), endRow = std::max(endRow, y1);
        }
    }
    lay();
    changed(all);
    changes_ = ground.changes();
    atlas_ = sprites.key();
    atlasRows_ = sprites.height();
    image_.rgba = &rgba_;
    return image_;
}

// How a cracked pixel of the ground is shaded (a factor; plane pixel pc, pr): the borders of cells of about 6 pixels
// around points scattered by a hash (a Voronoi pattern) are dark lines - the stone looks broken into pieces -, the
// pixel above and left of a line is the lit broken edge (a dark line alone sinks into a dark stone and its joints), and
// the rest is a little lighter: fresh stone and dust. A function of the place only: every player sees the same cracks
static bool crackLine(int pc, int pr) {
    constexpr int kCell = 6; // pixels
    auto hash = [](int x, int y) {
        uint32_t h = (uint32_t)x * 0x8DA6B343u ^ (uint32_t)y * 0xD8163841u;
        h ^= h >> 13, h *= 0x7FEB352Du, h ^= h >> 15;
        return h;
    };
    const int cx = (int)std::floor((float)pc / kCell), cy = (int)std::floor((float)pr / kCell);
    float d1 = 1e9f, d2 = 1e9f; // (squared distance to the nearest and the second nearest point)
    for (int j = -1; j <= 1; ++j)
        for (int i = -1; i <= 1; ++i) {
            const uint32_t h = hash(cx + i, cy + j);
            const float fx = (float)((cx + i) * kCell) + (float)(h & 0xFF) / 255.0f * kCell;
            const float fy = (float)((cy + j) * kCell) + (float)(h >> 8 & 0xFF) / 255.0f * kCell;
            const float dx = (float)pc + 0.5f - fx, dy = (float)pr + 0.5f - fy, d = dx * dx + dy * dy;
            if (d < d1) d2 = d1, d1 = d;
            else if (d < d2) d2 = d;
        }
    return std::sqrt(d2) - std::sqrt(d1) < 0.8f; // (0 on the line between two pieces)
}

static float crackShade(int pc, int pr) {
    if (crackLine(pc, pr)) return 0.3f;
    if (crackLine(pc + 1, pr + 1) || crackLine(pc, pr + 1)) return 1.45f; // (the edge the light from above catches)
    return 1.12f;
}

void FlatGroundLook::release() {
    if (needed_ || rgba_.empty()) return;
    std::vector<uint8_t>().swap(rgba_); // (image_.rgba still points at it: empty = there is a ground, not painted)
    std::vector<Piece>().swap(pieces_);
    released_ = true;
}

uint32_t FlatGroundLook::colorAt(const PixelGround& ground, const ScreenSprites& sprites, int col, int row) {
    if (of_ != &ground || col < 0 || row < 0 || col >= ground.width() || row >= ground.height()) return 0;
    const int scale = image_.width / ground.width();
    if (scale < 1 || image_.height != ground.height() * scale) return 0;
    const uint8_t* at = nullptr;
    if (!rgba_.empty()) at = whole().at(col * scale, row * scale);
    else {
        // Without the image: the square around the pixel, composed as it is now (one square is asked many times over)
        const int x0 = col / kColorTile * kColorTile, y0 = row / kColorTile * kColorTile;
        const int x1 = std::min(x0 + kColorTile, ground.width()), y1 = std::min(y0 + kColorTile, ground.height());
        const Canvas tile{nullptr, (x1 - x0) * scale, x0 * scale, y0 * scale};
        if (tileCol_ != x0 || tileRow_ != y0 || tileChanges_ != ground.changes() || tile_.empty()) {
            tile_.assign((size_t)tile.stride * (size_t)((y1 - y0) * scale) * 4, 0);
            compose(ground, sprites, {tile_.data(), tile.stride, tile.left, tile.top}, x0, y0, x1, y1);
            scorch(ground, {tile_.data(), tile.stride, tile.left, tile.top}, {x0, y0, x1, y1});
            tileCol_ = x0, tileRow_ = y0, tileChanges_ = ground.changes();
        }
        at = Canvas{tile_.data(), tile.stride, tile.left, tile.top}.at(col * scale, row * scale);
    }
    return (uint32_t)at[0] << 24 | (uint32_t)at[1] << 16 | (uint32_t)at[2] << 8 | 0xFFu;
}

// Smooth noise of a whole number grid (0..1), cell texels wide: the same on every computer
static float grain(int x, int y, int cell) {
    auto hash = [](int cx, int cy) {
        uint32_t h = (uint32_t)cx * 0x9E3779B1u ^ (uint32_t)cy * 0x85EBCA77u;
        h ^= h >> 15, h *= 0x2C1B3C6Du, h ^= h >> 13;
        return (float)(h & 0xFFFF) / 65535.0f;
    };
    const int cx = x / cell, cy = y / cell;
    float fx = (float)(x % cell) / (float)cell, fy = (float)(y % cell) / (float)cell;
    fx *= fx * (3 - 2 * fx), fy *= fy * (3 - 2 * fy);
    return std::lerp(std::lerp(hash(cx, cy), hash(cx + 1, cy), fx), std::lerp(hash(cx, cy + 1), hash(cx + 1, cy + 1), fx), fy);
}

// Burnt ground: soot that is deepest at the surface and frays out into the rock, a little ash, and what grew over the
// surface is gone where the fire was hottest
void FlatGroundLook::scorch(const PixelGround& g, const Canvas& to, const PixelGround::Area& area) {
    if (scorched_.empty()) return;
    std::vector<PixelGround::Area> burnt;
    for (const GroundScorch& s : scorched_) burnt.push_back(common(areaOf(g, s), area));
    joinOverlapping(burnt);
    const int scale = image_.width / g.width();
    const float texel = g.pixelSize() / (float)scale; // m
    for (const PixelGround::Area& part : burnt)
        for (int y = part.y0 * scale; y < part.y1 * scale; ++y)
            for (int x = part.x0 * scale; x < part.x1 * scale; ++x) {
                uint8_t* pixel = to.at(x, y);
                if (!pixel[3]) continue; // air
                const float wx = g.left + ((float)x + 0.5f) * texel, wy = g.top() - ((float)y + 0.5f) * texel;
                float cool = 1; // what no fire reached
                float fray = 0;
                for (const GroundScorch& s : scorched_) {
                    const float dx = (wx - s.x) / s.radius, dy = (wy - s.y) / s.radius * (wy < s.y ? 1.5f : 1.0f);
                    const float far = dx * dx + dy * dy;
                    if (far >= 1) continue;
                    if (fray == 0) fray = (grain(x, y, 13) - 0.5f) * 0.45f + (grain(x, y, 4) - 0.5f) * 0.25f;
                    const float t = std::clamp((1.0f - std::sqrt(far) + fray) / 0.42f, 0.0f, 1.0f) * std::min(1.0f, (1 - far) * 6);
                    cool *= 1 - std::clamp(s.strength, 0.0f, 1.0f) * t * t * (3 - 2 * t);
                }
                const float burn = 1 - cool;
                if (burn <= 0.004f) continue;
                const int c = x / scale, r = y / scale;
                // Grass over the surface burns off - over open sky; in a hole the wall behind it would be missing
                if (!g.solid(c, r) && pixel[3] >= kGrownAlpha && !g.material(c, r) && burn > 0.35f + 0.5f * grain(x, y, 3)) {
                    bool open = true;
                    for (int above = r - 1; open && above >= 0; --above) open = !g.material(c, above);
                    if (open) {
                        std::fill_n(pixel, 4, (uint8_t)0);
                        continue;
                    }
                }
                const float soot = grain(x, y, 5), ash = std::clamp((grain(x, y, 7) * 0.7f + grain(x, y, 2) * 0.3f - 0.62f) * 4, 0.0f, 1.0f) * burn * 0.22f;
                const float cover = burn * (0.84f + 0.12f * soot); // (a trace of the stone always shows)
                // Alpha encodes the share of the repeating rock below the painted colour (shaders/flat.frag): the soot
                // is painted over both of them
                const bool rock = mapped_ && pixel[3] >= kGrownAlpha;
                const float share = rock ? (float)(pixel[3] - kGrownAlpha) / (255 - kGrownAlpha) : 0.0f;
                const float left = share * (1 - cover);
                const float coal[3] = {10 + 24 * soot, 8 + 19 * soot, 8 + 17 * soot}, dust[3] = {126, 118, 110};
                for (int k = 0; k < 3; ++k) {
                    const float black = std::lerp(coal[k], dust[k], ash);
                    const float paint = (float)pixel[k] * (1 - share) * (1 - cover) + black * cover;
                    pixel[k] = (uint8_t)std::clamp(std::lround(paint / std::max(1 - left, 0.01f)), 0L, 255L);
                }
                if (rock) pixel[3] = (uint8_t)(kGrownAlpha + std::lround(left * (255 - kGrownAlpha)));
            }
}

void FlatGroundLook::compose(const PixelGround& g, const ScreenSprites& sprites, const Canvas& to, int x0, int y0,
                             int x1, int y1) {
    // A picture of the atlas as the pixels of one of its cells (the first): where it lies and how large
    struct Tile {
        const uint32_t* pixels = nullptr;
        int stride = 0, w = 0, h = 0;
        uint32_t at(int col, int row) const { // (repeated: col and row may be anything)
            const int c = ((col % w) + w) % w, r = ((row % h) + h) % h;
            return pixels[(size_t)r * (size_t)stride + (size_t)c];
        }
    };
    auto tileOf = [&](const std::string& name) {
        Tile t;
        const ScreenSprites::Sprite* s = name.empty() ? nullptr : sprites.find(name);
        if (!s) return t;
        const ScreenSprites::Texels texels = sprites.texels(*s);
        t.pixels = texels.data;
        t.stride = texels.stride;
        t.w = std::max(1, s->width / std::max(s->frames, 1));
        t.h = std::max(1, s->height);
        return t;
    };
    std::vector<Tile> fills(PixelGround::kMaxMaterials + 1), tops(PixelGround::kMaxMaterials + 1);
    for (size_t m = 0; m < g.materials.size(); ++m) {
        const auto& look = g.materials[material_ ? (size_t)material_ - 1 : m];
        fills[m + 1] = tileOf(look.fill);
        tops[m + 1] = tileOf(look.top);
    }
    // (plane-fixed: the pictures repeat from the origin of the plane, so neighbouring grounds and holes meet)
    const int originCol = (int)std::lround(g.left * (float)g.pixelsPerMeter());
    const int originRow = (int)std::lround(-g.top() * (float)g.pixelsPerMeter());
    const int scale = image_.width / g.width();
    // Decide coverage at the same cell centres as the server. Keep the
    // topmost stamp index so its colours can use the full composed resolution.
    const auto& brush = g.brush();
    const auto sheet = tileOf(brush.image);
    const int stride = brush.cols * brush.w;
    std::vector<uint8_t> ink;
    static_assert(kGroundStamps <= 255);
    const int inkBottom = std::min(g.height(), y1 + kLookReach);
    auto index = [&](int c, int r) { return (size_t)((r - y0) * (x1 - x0) + c - x0); };
    if (sheet.pixels && sheet.w == stride && sheet.h == brush.rows * brush.h) {
        for (size_t i = 0; i < g.prints().size(); ++i) {
            const auto& p = g.prints()[i];
            const int endX = std::min(x1, p.x + std::abs((int)p.width));
            const int endY = std::min(inkBottom, p.y + p.height);
            if (p.x >= x1 || p.y >= inkBottom || endX <= x0 || endY <= y0) continue;
            if (ink.empty()) ink.resize((size_t)(x1 - x0) * (size_t)(inkBottom - y0));
            for (int r = std::max(y0, (int)p.y); r < endY; ++r)
                for (int c = std::max(x0, (int)p.x); c < endX; ++c)
                    if (brush.mask[(size_t)brush.sample(p, c - p.x, r - p.y)])
                        ink[index(c, r)] = (uint8_t)(i + 1);
        }
    }
    auto put = [&](int c, int r, uint32_t rgb, uint32_t a, Vec3 shade) {
        uint8_t* p = to.at(c, r);
        p[0] = (uint8_t)std::clamp((float)(rgb & 0xFF) * shade.x, 0.0f, 255.0f);
        p[1] = (uint8_t)std::clamp((float)(rgb >> 8 & 0xFF) * shade.y, 0.0f, 255.0f);
        p[2] = (uint8_t)std::clamp((float)(rgb >> 16 & 0xFF) * shade.z, 0.0f, 255.0f);
        p[3] = (uint8_t)a;
    };
    auto fillOf = [&](int m, int pc, int pr) -> uint32_t { // (the colour of material m at a pixel of the plane)
        const Tile& fill = fills[(size_t)m];
        if (fill.pixels) return fill.at(pc, pr);
        const uint32_t c0 = kMaterialColors[(size_t)((material_ ? material_ : m) - 1) % std::size(kMaterialColors)];
        return (c0 >> 16 & 0xFF) | (c0 & 0xFF00) | (c0 & 0xFF) << 16; // (0xRRGGBB -> bytes R, G, B)
    };
    // The first solid row of every column (from the sky down): air below it is inside the ground - a cave - and shows
    // the wall behind it, not the sky (as the caves of the games of this kind do); so does every pixel dug away
    std::vector<int> firstSolid((size_t)(x1 - x0), g.height());
    // Keep the material overhead as we scan. A floating island can leave hundreds
    // of empty rows below it, each of which otherwise searches up the entire column.
    std::vector<int> above((size_t)(x1 - x0), 0);
    for (int c = x0; c < x1; ++c)
        for (int r = 0; r < y0; ++r) {
            if (const int m = g.material(c, r)) above[(size_t)(c - x0)] = m;
            if (g.solid(c, r)) firstSolid[(size_t)(c - x0)] = std::min(firstSolid[(size_t)(c - x0)], r);
        }
    // A tall top on a mapped material wraps over its lip. Count from the last
    // opening, including just above a partial update. Stamped pixels keep their ink.
    std::vector<int> depth((size_t)(x1 - x0), kDrapeDepth);
    std::vector<int> nextAir(depth.size(), y0);
    if (mapped_)
        for (int c = x0; c < x1; ++c)
            for (int d = 1; d <= kDrapeDepth; ++d)
                if (!g.solid(c, y0 - d)) {
                    depth[(size_t)(c - x0)] = d - 1;
                    break;
                }
    // Anchor the strip to a local mean surface. A single high pixel would
    // otherwise pull an entire blade or snow bank up into a vertical streak.
    // Fade down to bare rock as the shelf loses support at a vertical cliff.
    struct Lip { int root = -1, offset = 0, strength = 0; };
    std::vector<Lip> lips(depth.size());
    auto ledge = [&](int c, int root) -> Lip {
        auto& lip = lips[(size_t)(c - x0)];
        if (lip.root != root) {
            int sum = 0, support = 0;
            for (int x = c - kLipRadius; x <= c + kLipRadius; ++x) {
                int d = 0;
                while (d < kLipRadius && !g.solid(x, root + d)) ++d;
                if (d == 0)
                    while (d > -kLipRadius && g.solid(x, root + d - 1)) --d;
                sum += d;
                if (d < kLipRadius) ++support;
            }
            const float mean = (float)sum / (2 * kLipRadius + 1);
            lip = {root, (int)std::lround(mean * scale), std::clamp((support - kLipRadius - 1) * 51, 0, 255)};
        }
        return lip;
    };
    // What has become ground elsewhere than where it was in the map keeps the picture of its material: it moved along
    std::vector<uint8_t> layerOf; // per pixel: which layer + 1
    static_assert(PixelGround::kMaxLayers < 255);
    if (!mapped_)
        for (size_t i = 0; i < g.layers().size(); ++i) {
            const GroundLayer& l = g.layers()[i];
            const int left = l.mask->x + l.dx, up = l.mask->y + l.dy;
            for (int r = std::max(y0, up); r < std::min(y1, up + l.mask->height); ++r)
                for (int c = std::max(x0, left); c < std::min(x1, left + l.mask->width); ++c)
                    if (l.mask->at(c - l.dx, r - l.dy)) {
                        if (layerOf.empty()) layerOf.resize((size_t)(x1 - x0) * (size_t)(y1 - y0));
                        layerOf[index(c, r)] = (uint8_t)(i + 1);
                    }
        }
    const Vec3 kSame{1, 1, 1}, kWall{0.34f, 0.33f, 0.4f}; // (the wall: dark, leaning to the blue of shadows)
    for (int r = y0; r < y1; ++r)
        for (int c = x0; c < x1; ++c) {
            const int pc = c + originCol, pr = r + originRow;
            int movedX = 0, movedY = 0;
            if (const int i = layerOf.empty() ? 0 : layerOf[index(c, r)]) movedX = g.layers()[(size_t)i - 1].dx, movedY = g.layers()[(size_t)i - 1].dy;
            auto paint = [&](int m, uint32_t alpha, Vec3 shade, int floor = 0, int distance = 0) {
                const Tile& top = tops[(size_t)floor];
                const Lip edge = mapped_ && floor ? ledge(c, r + distance) : Lip{-1, 0, 255};
                for (int dy = 0; dy < scale; ++dy)
                    for (int dx = 0; dx < scale; ++dx) {
                        const int x = pc * scale + dx, y = pr * scale + dy;
                        const int tx = c * scale + dx, ty = r * scale + dy;
                        const int lip = mapped_ ? std::min(top.h, kLookReach * scale) : top.h;
                        const int row = lip - distance * scale + dy - edge.offset;
                        if (top.pixels && row >= 0 && row < top.h && edge.strength >= 128) {
                            const uint32_t grown = top.at(x, row);
                            if (grown >> 24 >= 128) {
                                put(tx, ty, grown, kGrownAlpha, kSame);
                                continue;
                            }
                        }
                        put(tx, ty, m ? fillOf(m, x - movedX * scale, y - movedY * scale) : 0, alpha, shade);
                    }
            };
            const int original = g.material(c, r);
            if (original) above[(size_t)(c - x0)] = original;
            int& below = depth[(size_t)(c - x0)];
            if (!g.solid(c, r)) {
                below = 0;
                int floor = 0, distance = 1;
                for (; distance <= kLookReach; ++distance)
                    if (g.solid(c, r + distance)) {
                        if (ink.empty() || !ink[index(c, r + distance)]) floor = g.material(c, r + distance);
                        break;
                    }
                if (original || r > firstSolid[(size_t)(c - x0)]) {
                    const int m = !original && floor ? floor : above[(size_t)(c - x0)];
                    paint(std::max(m, 1), original ? kDugAlpha : kWallAlpha, kWall, floor, distance);
                } else {
                    paint(0, 0, kSame, floor, distance);
                }
                continue;
            }
            firstSolid[(size_t)(c - x0)] = std::min(firstSolid[(size_t)(c - x0)], r);
            // Its edge: lit from above, an overhang and the sides darker - the next pixel in softer
            float shade = 1.0f;
            if (!g.solid(c, r - 1)) shade = 1.18f;
            else if (!g.solid(c, r + 1)) shade = 0.6f;
            else if (!g.solid(c - 1, r) || !g.solid(c + 1, r)) shade = 0.74f;
            else if (!g.solid(c, r - 2)) shade = 1.06f;
            else if (!g.solid(c, r + 2) || !g.solid(c - 2, r) || !g.solid(c + 2, r)) shade = 0.88f;
            const bool cracked = g.cracked(c, r);
            if (cracked) shade *= crackShade(pc, pr); // (a blow has cracked it: the next one digs it)
            const bool stamped = !ink.empty() && ink[index(c, r)];
            const auto& top = tops[(size_t)original];
            if (stamped) {
                const auto& stamp = g.prints()[ink[index(c, r)] - 1];
                const int x = c - stamp.x, y = r - stamp.y;
                const int center = brush.sample(stamp, x, y);
                auto detail = stamp;
                detail.width = (int16_t)(stamp.width * scale);
                detail.height = (uint16_t)(stamp.height * scale);
                for (int dy = 0; dy < scale; ++dy)
                    for (int dx = 0; dx < scale; ++dx) {
                        int cell = brush.sample(detail, x * scale + dx, y * scale + dy);
                        if (!brush.mask[(size_t)cell]) {
                            // Follow the fine outline on exposed edges. Keep at least
                            // the centre sample in a thin strand, and never hollow
                            // out a solid cell surrounded by other solid cells.
                            if (mapped_ && scale == 2 &&
                                (!g.solid(c + dx * 2 - 1, r) || !g.solid(c, r + dy * 2 - 1)) &&
                                brush.mask[(size_t)brush.sample(detail, x * 2 + 1 - dx, y * 2 + 1 - dy)]) {
                                put(c * scale + dx, r * scale + dy, 0, 0, kSame);
                                continue;
                            }
                            cell = center;
                        }
                        put(c * scale + dx, r * scale + dy, sheet.at(cell % stride, cell / stride),
                            mapped_ ? kGrownAlpha : 255, {shade, shade, shade});
                    }
            } else if (mapped_ && !cracked && below < kDrapeDepth && top.h > kLookReach * scale) {
                const Lip edge = ledge(c, r - below);
                for (int dy = 0; dy < scale; ++dy)
                    for (int dx = 0; dx < scale; ++dx) {
                        const int row = (kLookReach + below) * scale + dy - edge.offset;
                        const uint32_t cover = row < top.h ? top.at(pc * scale + dx, row) : 0;
                        const uint32_t alpha = 255 - (cover >> 24) * edge.strength * (255 - kGrownAlpha) / (255 * 255);
                        put(c * scale + dx, r * scale + dy, cover, alpha, kSame);
                    }
            } else if (mapped_ && !cracked) {
                // Wrap the underside in shadow. Advance a sliding window once per
                // column instead of searching all twelve rows at every pixel.
                int& gap = nextAir[(size_t)(c - x0)];
                gap = std::max(gap, r + 1);
                while (gap <= r + kLookReach && g.solid(c, gap)) ++gap;
                const float distance = (float)(gap - r - 1) / kLookReach;
                const float shadow = (1 - distance) * (1 - distance) * 0.58f;
                const float amount = std::max(shadow, 1.0f - shade);
                if (amount > 0) {
                    const uint32_t alpha = 255 - (uint32_t)(amount * (255 - kGrownAlpha));
                    for (int dy = 0; dy < scale; ++dy)
                        for (int dx = 0; dx < scale; ++dx)
                            put(c * scale + dx, r * scale + dy, 0x201408, alpha, kSame);
                } else paint(original, 255, kSame);
            } else paint(original, mapped_ ? kGrownAlpha : 255, {shade, shade, shade});
            ++below;
        }
    if (!coverBases_ || !sheet.pixels || sheet.w != stride || sheet.h != brush.rows * brush.h) return;
    // Carry the same strip over the foot of a picture and down the rock.
    // Read support directly from the mask, also when a dirty band begins
    // below the stamp. Never grow across air or an excavated cell.
    const auto& strip = tops[(size_t)material_];
    if (!strip.pixels || strip.h <= kLookReach * scale) return;
    for (const auto& stamp : g.prints()) {
        const int end = stamp.y + stamp.height;
        if (stamp.height < 2 * kLookReach || end + kDrapeDepth <= y0 || end - 2 * kLookReach >= y1) continue;
        const int right = std::min(x1, stamp.x + std::abs((int)stamp.width));
        for (int c = std::max(x0, (int)stamp.x); c < right; ++c) {
            int foot = end;
            while (foot > end - kLookReach && !brush.mask[(size_t)brush.sample(stamp, c - stamp.x, foot - stamp.y - 1)])
                --foot;
            if (foot == end - kLookReach || !g.solid(c, foot) || !g.solid(c, foot - 1)) continue;
            // Fade out along the actual contour, including at the edges of
            // this worker's band. A straight side would reveal the stamp.
            auto inside = [&](int x) {
                return x >= 0 && x < std::abs((int)stamp.width) &&
                       brush.mask[(size_t)brush.sample(stamp, x, stamp.height - kLookReach)];
            };
            const int x = c - stamp.x;
            int edge = 1;
            while (edge < kLipRadius && inside(x - edge) && inside(x + edge)) ++edge;
            const float taper = (float)std::min(edge, foot - end + kLookReach) / kLipRadius;
            const int start = foot - kLookReach + (kLipRadius - edge);
            int upper = foot, lower = foot;
            while (upper > start && g.solid(c, upper - 1)) --upper;
            while (lower < foot + kDrapeDepth && g.solid(c, lower)) ++lower;
            for (int r = std::max(upper, y0); r < std::min(lower, y1); ++r) {
                if (g.cracked(c, r)) continue;
                for (int dy = 0; dy < scale; ++dy)
                    for (int dx = 0; dx < scale; ++dx) {
                        const int row = (r - start) * scale + dy;
                        if (row >= strip.h) continue;
                        const uint32_t cover = strip.at((originCol + c) * scale + dx, row);
                        const float opacity = taper * (float)(cover >> 24) / 255;
                        if (opacity <= 0) continue;
                        // Alpha encodes the share of the underlying tile. Keep
                        // the two painted colours weighted by their coverage.
                        auto* pixel = to.at(c * scale + dx, r * scale + dy);
                        if (pixel[3] < kGrownAlpha) continue;
                        const float paint = (1 - opacity) * (255 - pixel[3]) / (255 - kGrownAlpha);
                        for (int k = 0; k < 3; ++k) {
                            const float surface = (float)((cover >> (8 * k)) & 255) * 0.81f;
                            pixel[k] = (uint8_t)std::lround((paint * pixel[k] + opacity * surface) / (paint + opacity));
                        }
                        pixel[3] = (uint8_t)std::lround(255 - (255 - kGrownAlpha) * (opacity + paint));
                    }
            }
        }
    }
}

void FlatView::ground(const PixelGround& g, const FlatGroundImage& image, bool screen) const {
    if (!layer_ || g.empty()) return;
    ground_ = &g; // (pictures with the line "drape" reach down to it)
    layer_->lit = !screen;
    layer_->ground = image;
    const float pp = camera_.pixels * kPixelsPerMeter * g.pixelSize();
    layer_->groundQuad(screenX(g.left), screenY(g.top()), (float)g.width() * pp, (float)g.height() * pp, screen);
    layer_->lit = true;
    // A shadow cell covers every fine pixel intersecting it, including
    // partial cells when the map origin lies between two shadow samples.
    const int step = g.pixelsPerMeter() / PixelGround::kPixelsPerMeter;
    const int col0 = (int)std::lround(g.left * g.pixelsPerMeter());
    const int row0 = (int)std::lround(-g.top() * g.pixelsPerMeter());
    const int r0 = std::max(layer_->row0, (int)std::floor(-g.top() * kPixelsPerMeter));
    const int r1 = std::min(layer_->row0 + layer_->rows, (int)std::ceil(-g.bottom * kPixelsPerMeter));
    const int c0 = std::max(layer_->col0, (int)std::floor(g.left * kPixelsPerMeter));
    const int c1 = std::min(layer_->col0 + layer_->cols, (int)std::ceil(g.right() * kPixelsPerMeter));
    for (int r = r0; r < r1; ++r)
        for (int c = c0; c < c1; ++c) {
            const int x = c * step - col0, y = r * step - row0;
            const auto loose = [&] {
                return std::ranges::any_of(g.pieces(), [&](const GroundPiece& p) { return p.mask->at(x - (p.right >> 8), y - (p.down >> 8)); });
            };
            if (g.solid(x, y) || (step == 2 && (g.solid(x + 1, y) || g.solid(x, y + 1) || g.solid(x + 1, y + 1))) || loose())
                layer_->mask(c, r, false);
        }
}
