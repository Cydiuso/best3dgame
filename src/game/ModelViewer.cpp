#include "game/ModelViewer.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <span>

#include "core/Text.h"
#include "models/SproutModel.h"
#include "models/TreeModels.h"
#include "platform/Input.h"
#include "platform/Keys.h"
#include "rules/Faction.h"
#include "rules/SideScroller.h" // figures of the project
#include "world/Felling.h" // kChopInterval
#include "net/Protocol.h" // kPlayerColors
#include "world/World.h"

namespace {

constexpr float kTurnSpeed = 0.25f;      // rad/s, camera circling by itself
constexpr float kKeyTurnSpeed = 1.6f;    // rad/s with A/D
constexpr float kDragTurn = 0.006f;      // rad per pixel of mouse travel
constexpr float kMinPitch = -1.2f, kMaxPitch = 0.35f;

// Comparing in lowercase is enough: the keys are ASCII (the names of templates count as they are written)
bool sameKey(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower((unsigned char)x) == std::tolower((unsigned char)y);
           });
}

const char* kAnimationKeys[ModelViewer::kAnimationCount] = {"idle", "walk", "run", "jump", "strike", "hit", "die"};

} // namespace

const char* ModelViewer::animationName(Animation a) {
    switch (a) {
    case Animation::Idle: return trKey("Idle");
    case Animation::Walk: return trKey("Walk##animation");
    case Animation::Run: return trKey("Run");
    case Animation::Jump: return trKey("Jump");
    case Animation::Chop: return trKey("Blow##animation");
    case Animation::Hurt: return trKey("Hit");
    case Animation::Death: return trKey("Die");
    }
    return "";
}

const char* ModelViewer::subjectName(Subject s) {
    switch (s) {
    case Subject::Figure: return trKey("Player figure");
    case Subject::Sprout: return trKey("Sprout (anime)");
    case Subject::Tree: return trKey("Plant");
    case Subject::Banner: return trKey("Camp banner");
    case Subject::Monster: return trKey("Enemy##viewer");
    case Subject::Crystal: return trKey("Crystal");
    case Subject::Bed: return trKey("Bed");
    }
    return "";
}

const char* ModelViewer::backgroundName(Background b) {
    switch (b) {
    case Background::Dark: return trKey("Dark");
    case Background::White: return trKey("White");
    case Background::Grey: return trKey("Gray");
    }
    return "";
}

Vec3 ModelViewer::studioBackground() const {
    switch (background) {
    case Background::White: return Vec3{1, 1, 1};
    case Background::Grey: return linearColorFromHex(0x9A9A9A);
    case Background::Dark: break;
    }
    return linearColorFromHex(0x20242C);
}

void ModelViewer::nextSubject(int step) {
    do {
        subject = (Subject)(((int)subject + step % kSubjectCount + kSubjectCount) % kSubjectCount);
    } while (subject == Subject::Tree && species_.empty());
}

void ModelViewer::open(const World& world) {
    world_ = &world;
    // In the middle of the world, high above it: no tree casts a shadow there (not even via ray tracing, which knows
    // all trees) and no terrain is in the picture
    stage_ = {0, world.terrain().heightAt(0, 0) + 400.0f, 0};
    species_.clear();
    for (const Tree& tree : world.trees()) {
        const std::string& name = world.plant(tree).name;
        if (std::find(species_.begin(), species_.end(), name) == species_.end()) species_.push_back(name);
    }
    std::sort(species_.begin(), species_.end());
    speciesIndex_ = std::clamp(speciesIndex_, 0, std::max(0, (int)species_.size() - 1));
    rankTrees();
    figures_.resize(1);
    for (int i = 0; i < raceCount(); ++i) figures_.push_back({raceDef((Race)i).name, raceDef((Race)i).shape});
    if (const FigureCatalog* catalog = figureCatalog())
        for (const FigureDef& def : catalog->figures)
            if (def.look == kFigurePerson || def.look == kFigureKart) figures_.push_back({def.name, def.shape});
    figureIndex_ = std::clamp(figureIndex_, 0, (int)figures_.size() - 1);
    if (equipment == EquipmentIds{}) equipment = starterInventory().equipment();
}

bool ModelViewer::select(std::string_view key) {
    for (size_t i = 0; i < figures_.size(); ++i)
        if (sameKey(key, figures_[i].name.empty() ? "figure" : figures_[i].name)) {
            subject = Subject::Figure;
            figureIndex_ = (int)i;
            return true;
        }
    if (sameKey(key, "sprout")) {
        subject = Subject::Sprout;
        return true;
    }
    if (sameKey(key, "banner")) {
        subject = Subject::Banner;
        return true;
    }
    if (sameKey(key, "enemy")) {
        subject = Subject::Monster;
        return true;
    }
    if (sameKey(key, "crystal")) {
        subject = Subject::Crystal;
        return true;
    }
    if (sameKey(key, "bed")) {
        subject = Subject::Bed;
        return true;
    }
    for (size_t i = 0; i < species_.size(); ++i) {
        if (sameKey(key, species_[i])) {
            subject = Subject::Tree;
            speciesIndex_ = (int)i;
            treeOrdinal_ = 0;
            rankTrees();
            return true;
        }
    }
    return false;
}

bool ModelViewer::setAnimation(std::string_view key) {
    for (int i = 0; i < kAnimationCount; ++i)
        if (sameKey(key, kAnimationKeys[i])) {
            animation = (Animation)i;
            return true;
        }
    return false;
}

void ModelViewer::nextFigure(int step) {
    const int count = (int)figures_.size();
    figureIndex_ = ((figureIndex_ + step) % count + count) % count;
}

void ModelViewer::nextSpecies() {
    if (species_.empty()) return;
    speciesIndex_ = (speciesIndex_ + 1) % (int)species_.size();
    treeOrdinal_ = 0;
    rankTrees();
}

void ModelViewer::nextTree() { ++treeOrdinal_; }

void ModelViewer::setView(float yaw, float pitch) {
    yaw_ = yaw;
    pitch_ = std::clamp(pitch, kMinPitch, kMaxPitch);
    autoTurn = false;
}

void ModelViewer::nextItem(int slot) {
    const ItemKind kind = slotKind(slot);
    ItemId& current = equipment[(size_t)slot];
    // IDs are sequential from 1 (Equipment.cpp); after the last matching one comes "nothing"
    for (ItemId id = (ItemId)(current + 1); findItem(id); ++id)
        if (findItem(id)->kind == kind) {
            current = id;
            return;
        }
    current = 0;
}

void ModelViewer::rankTrees() {
    rankedTrees_.clear();
    if (!world_ || species_.empty()) return;
    const std::span<const Tree> trees = world_->trees();
    const std::string& wanted = species_[(size_t)speciesIndex_];
    auto flatDistance = [&](const Tree& t) { return std::hypot(t.x - stage_.x, t.z - stage_.z); };
    // Only rate the nearest candidates in the valley (the world has tens of thousands of trees)
    constexpr float kSearch = 500.0f;     // m around the clearing
    constexpr size_t kCandidates = 80;
    std::vector<int> candidates, nearby;
    for (int i = 0; i < (int)trees.size(); ++i) {
        const float d = flatDistance(trees[(size_t)i]);
        if (d > kSearch) continue;
        nearby.push_back(i);
        if (wanted == world_->plant(trees[(size_t)i]).name) candidates.push_back(i);
    }
    const size_t count = std::min(kCandidates, candidates.size());
    std::partial_sort(candidates.begin(), candidates.begin() + (ptrdiff_t)count, candidates.end(),
                      [&](int a, int b) { return flatDistance(trees[(size_t)a]) < flatDistance(trees[(size_t)b]); });
    candidates.resize(count);
    // Crowding: neighbors within the camera distance (~1.2 tree heights); fewer is better, on a tie closer
    struct Scored {
        int   index;
        int   crowd;
        float distance;
    };
    std::vector<Scored> scored;
    for (int i : candidates) {
        const Tree& t = trees[(size_t)i];
        const float radius = t.height * 1.2f;
        int crowd = 0;
        for (int j : nearby)
            if (j != i && std::hypot(trees[(size_t)j].x - t.x, trees[(size_t)j].z - t.z) < radius) ++crowd;
        scored.push_back({i, crowd, flatDistance(t)});
    }
    std::sort(scored.begin(), scored.end(), [](const Scored& a, const Scored& b) {
        return a.crowd != b.crowd ? a.crowd < b.crowd : a.distance < b.distance;
    });
    for (const Scored& s : scored) rankedTrees_.push_back((uint32_t)s.index);
}

const Tree* ModelViewer::shownTree() const {
    if (!world_ || rankedTrees_.empty()) return nullptr;
    return &world_->trees()[(size_t)rankedTrees_[(size_t)treeOrdinal_ % rankedTrees_.size()]];
}

std::span<const uint32_t> ModelViewer::shownTrees() const {
    if (subject != Subject::Tree || !shownTree()) return {};
    return {&rankedTrees_[(size_t)treeOrdinal_ % rankedTrees_.size()], 1};
}

std::string ModelViewer::treeDescription() const {
    const Tree* tree = shownTree();
    if (!tree) return tr("none nearby");
    return trf("{:.1f} m tall, size {:.2f}, variant {:.2f}", tree->height, tree->scale, tree->variant);
}

ModelViewer::Orbit ModelViewer::orbit() const {
    switch (subject) {
    case Subject::Tree:
        if (const Tree* tree = shownTree()) {
            const float h = tree->height;
            return {{tree->x, tree->y + h * 0.5f, tree->z}, std::max(h * 1.25f, h + 2.5f)}; // (low ones are wide)
        }
        break;
    case Subject::Banner: return {stage_ + Vec3{0, 1.9f, 0}, 5.5f};
    case Subject::Monster: return {stage_ + Vec3{0, 1.1f, 0}, 5.2f};
    case Subject::Crystal: return {stage_ + Vec3{0, 1.4f, 0}, 7.0f};
    case Subject::Bed: return {stage_ + Vec3{0, 0.45f, 0}, 4.2f};
    case Subject::Sprout: {
        // When zooming in, the look-at point moves from the body center to the face
        const float face = 1.0f - smoothstep(0.3f, 0.9f, distanceScale);
        return {stage_ + Vec3{0, 0.8f + 0.58f * face, 0}, 2.2f};
    }
    case Subject::Figure: {
        // Center of the figure, distance by its size (eye height); when zooming in, the look-at point moves to the face
        const float eye = figure().shape.eyeHeight, face = 1.0f - smoothstep(0.3f, 0.7f, distanceScale);
        return {stage_ + Vec3{0, eye * (0.55f + 0.42f * face), 0}, 1.4f + eye * 0.9f};
    }
    }
    return {stage_ + Vec3{0, 1, 0}, 4};
}

void ModelViewer::update(float dt, const Input& input, bool pointerOverUi) {
    if (input.wasKeyPressed('H')) showUi = !showUi;
    // Dragging with the mouse rotates – not if it begins over a control panel (the buttons are there)
    const float mx = input.mouseX(), my = input.mouseY();
    const bool overUi = pointerOverUi;
    if (input.isMouseDown() && lastMouseX_ >= 0) {
        yaw_ += (mx - lastMouseX_) * kDragTurn;
        pitch_ -= (my - lastMouseY_) * kDragTurn;
        autoTurn = false;
    }
    const bool dragging = input.isMouseDown() && (lastMouseX_ >= 0 || (input.wasMouseClicked() && !overUi));
    lastMouseX_ = dragging ? mx : -1;
    lastMouseY_ = dragging ? my : -1;

    if (input.isKeyHeld('A')) yaw_ -= kKeyTurnSpeed * dt;
    if (input.isKeyHeld('D')) yaw_ += kKeyTurnSpeed * dt;
    if (input.isKeyHeld('W')) distanceScale = std::max(0.3f, distanceScale * (1.0f - dt));
    if (input.isKeyHeld('S')) distanceScale = std::min(3.0f, distanceScale * (1.0f + dt));
    if (autoTurn) yaw_ += kTurnSpeed * dt;
    yaw_ = std::remainder(yaw_, 2.0f * kPi);
    pitch_ = std::clamp(pitch_, kMinPitch, kMaxPitch);

    // Animation posed by hand (without movement through the world): like PlayerAnimation::update, only at a fixed speed
    PlayerAnimation& a = anim_;
    a.time = std::fmod(a.time + dt, 1000.0f);
    const bool walking = animation == Animation::Walk || animation == Animation::Run;
    a.move = walking ? 1.0f : 0.0f;
    a.run = animation == Animation::Run ? 1.0f : 0.0f;
    if (walking) {
        const float speed = animation == Animation::Run ? 9.0f : 5.0f; // m/s as sprint/walk (PlayerMovement)
        const float cycle = 2.3f + a.run;                              // m per two steps
        a.phase = std::remainder(a.phase + speed * dt / cycle * 2.0f * kPi, 2.0f * kPi);
    }
    // Jump: up and down again every 1.2 s (pose in the air faded in and out smoothly)
    a.air = animation == Animation::Jump ? std::max(0.0f, std::sin(a.time * kPi / 1.2f * 2.0f)) : 0.0f;
    // Blow and hit repeat with a short pause
    if (animation == Animation::Chop) {
        if (a.chop < 0 || (a.chop += dt) >= kChopInterval + 0.4f) a.startChop();
    } else {
        a.chop = -1;
    }
    if (animation == Animation::Hurt) {
        if (a.hurt < 0 || (a.hurt += dt) >= kHurtSeconds + 0.6f) a.startHurt();
    } else {
        a.hurt = -1;
    }
}

// A round floor under the model, its top at the height of the feet: something for it to stand and cast its shadow on
static void appendFloor(MeshData& mesh, const Vec3& center, float radius) {
    constexpr int kSides = 64;
    const Vec3 color = linearColorFromHex(0x3A3630), up{0, 1, 0};
    const uint32_t middle = (uint32_t)mesh.vertices.size();
    mesh.vertices.push_back({center, up, color});
    for (int i = 0; i < kSides; ++i) {
        const float a = (float)i / kSides * 2.0f * kPi;
        mesh.vertices.push_back({center + Vec3{std::cos(a) * radius, 0, std::sin(a) * radius}, up, color});
    }
    for (int i = 0; i < kSides; ++i) // (front face upwards)
        mesh.indices.insert(mesh.indices.end(), {middle, middle + 1 + (uint32_t)((i + 1) % kSides), middle + 1 + (uint32_t)i});
}

void ModelViewer::appendMeshes(MeshData& mesh, MeshData& toon, std::vector<ModelInstance>* models) {
    if (background == Background::Dark && subject != Subject::Tree)
        appendFloor(mesh, stage_, subject == Subject::Crystal ? 2.6f : 1.4f);
    switch (subject) {
    case Subject::Sprout:
        if (sproutMesh_.indices.empty() || length(sproutAt_ - stage_) > 1e-3f) {
            sproutMesh_.clear();
            appendSproutModel(sproutMesh_, stage_, 0.0f);
            sproutAt_ = stage_;
        }
        toon.vertices.insert(toon.vertices.end(), sproutMesh_.vertices.begin(), sproutMesh_.vertices.end());
        {
            const uint32_t base = (uint32_t)(toon.vertices.size() - sproutMesh_.vertices.size());
            for (uint32_t i : sproutMesh_.indices) toon.indices.push_back(base + i);
        }
        break;
    case Subject::Figure: {
        PlayerAnimation a = anim_;
        if (a.chop >= kChopInterval) a.chop = -1; // pause between two blows
        if (a.hurt >= kHurtSeconds) a.hurt = -1;
        appendPlayerModel(mesh, {
            .feet = stage_ + Vec3{0, a.air * 0.45f, 0},
            .yaw = 0, // looks along -z; the camera circles around it
            .pitch = 0,
            .animation = a,
            .shirtColor = kPlayerColors[look % kPlayerColorCount],
            .look = look,
            .equipment = equipment,
            .shape = &figure().shape,
        });
        break;
    }
    case Subject::Banner:
        appendCampBanner(mesh, stage_, 0, kBannerColors[look % std::size(kBannerColors)]);
        break;
    case Subject::Monster: {
        // Blow, hit and dying repeat with a pause
        const float t = anim_.time;
        MonsterPose pose{
            .feet = stage_,
            .yaw = 0,
            .walk = anim_.phase,
            .move = anim_.move,
            .time = t,
            .look = look,
        };
        if (animation == Animation::Chop) { // alternately hit and blow into empty air
            pose.attack = std::fmod(t, kMonsterAttackSeconds + 0.6f);
            pose.missed = (int)(t / (kMonsterAttackSeconds + 0.6f)) % 2 == 1;
        }
        if (animation == Animation::Hurt) pose.hurt = std::fmod(t, 1.0f);
        if (animation == Animation::Death) pose.death = std::fmod(t, 3.5f);
        for (int i = 0; i < kEnemyLooks; ++i) { // the built-in looks side by side
            pose.style.look = (EnemyLook)i;
            pose.feet = stage_ + Vec3{i == 0 ? -0.9f : 0.9f, 0, 0};
            appendMonsterModel(mesh, pose);
        }
        break;
    }
    case Subject::Crystal:
        appendCrystal(mesh, stage_, 1.0f - (float)(look % 4) / 4.0f, anim_.time); // color variant = damage
        break;
    case Subject::Bed: { // blanket in the player color, muted as in the game (MatchView)
        const uint32_t blanket = kPlayerColors[look % kPlayerColorCount];
        if (models) models->push_back({.model = ModelId::Bed, .position = stage_, .yaw = 0,
                                       .tint = linearColorFromHex(blanket) * 0.85f});
        else appendBed(mesh, stage_, 0, blanket);
        break;
    }
    case Subject::Tree: break; // drawn by the TreeRenderer, the camera flies there
    }
}

Camera ModelViewer::camera(float aspect, float screenX) const {
    const Orbit o = orbit();
    Camera cam;
    cam.yaw = yaw_;
    cam.pitch = pitch_;
    cam.fovYDegrees = 50.0f; // narrower than in the game: less distorted, like a photo lens
    const float distance = o.distance * distanceScale;
    cam.position = o.target - forwardFromYawPitch(yaw_, pitch_) * distance;
    // Shift sideways so the model stands at screenX instead of the center of the picture (like CharacterScreen::camera)
    const float f = 1.0f / std::tan(radians(cam.fovYDegrees) * 0.5f);
    const float lateral = (screenX * 2.0f - 1.0f) * distance * aspect / f;
    cam.position = cam.position - Vec3{std::cos(yaw_), 0, std::sin(yaw_)} * lateral;
    // not below the floor (of the studio) or the ground (at a tree)
    if (subject != Subject::Tree) cam.position.y = std::max(cam.position.y, stage_.y + 0.15f);
    else if (world_) cam.position.y = std::max(cam.position.y, world_->terrain().heightAt(cam.position.x, cam.position.z) + 0.3f);
    return cam;
}
