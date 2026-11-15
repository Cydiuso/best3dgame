#include "game/ModelViewer.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <span>

#include "models/SproutModel.h"
#include "models/TreeModels.h"
#include "platform/Input.h"
#include "platform/Keys.h"
#include "rules/Faction.h"
#include "world/Forest.h" // kChopInterval
#include "net/Protocol.h" // kPlayerColors
#include "world/World.h"

namespace {

constexpr float kTurnSpeed = 0.25f;      // rad/s, selbst kreisende Kamera
constexpr float kKeyTurnSpeed = 1.6f;    // rad/s mit A/D
constexpr float kDragTurn = 0.006f;      // rad je Pixel Mausweg
constexpr float kMinPitch = -1.2f, kMaxPitch = 0.35f;

// Klein und ohne Umlaute vergleichen genügt: die Schlüssel sind ASCII ("eiche", "moosling")
bool sameKey(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower((unsigned char)x) == std::tolower((unsigned char)y);
           });
}

const char* kAnimationKeys[ModelViewer::kAnimationCount] = {"stehen", "gehen",  "rennen", "springen",
                                                            "hieb",   "treffer", "sterben"};

} // namespace

const char* ModelViewer::animationName(Animation a) {
    switch (a) {
    case Animation::Idle: return "Stehen";
    case Animation::Walk: return "Gehen";
    case Animation::Run: return "Rennen";
    case Animation::Jump: return "Springen";
    case Animation::Chop: return "Axthieb";
    case Animation::Hurt: return "Treffer";
    case Animation::Death: return "Sterben";
    }
    return "";
}

const char* ModelViewer::subjectName(Subject s) {
    switch (s) {
    case Subject::Figure: return "Spielfigur";
    case Subject::Sprout: return "Sprössling (Anime)";
    case Subject::Tree: return "Baum";
    case Subject::Banner: return "Lagerbanner";
    case Subject::Monster: return "Waldwesen";
    case Subject::Nexus: return "Nexus";
    case Subject::Bed: return "Bett";
    }
    return "";
}

const char* ModelViewer::backgroundName(Background b) {
    switch (b) {
    case Background::World: return "Welt";
    case Background::White: return "Weiß";
    case Background::Grey: return "Grau";
    }
    return "";
}

std::optional<Vec3> ModelViewer::studioBackground() const {
    switch (background) {
    case Background::White: return Vec3{1, 1, 1};
    case Background::Grey: return linearColorFromHex(0x9A9A9A);
    case Background::World: break;
    }
    return std::nullopt;
}

void ModelViewer::open(const World& world) {
    world_ = &world;
    // Lichtung in der Mitte (dort steht auch die Kamera des Hauptmenüs)
    ground_ = {0, world.terrain().heightAt(0, 0), 0};
    stage_ = ground_;
    species_.clear();
    for (const Tree& tree : world.trees()) {
        const std::string name = treeSpeciesName(tree);
        if (std::find(species_.begin(), species_.end(), name) == species_.end()) species_.push_back(name);
    }
    std::sort(species_.begin(), species_.end());
    speciesIndex_ = std::clamp(speciesIndex_, 0, std::max(0, (int)species_.size() - 1));
    rankTrees();
    if (equipment == EquipmentIds{}) equipment = starterInventory().equipment();
}

bool ModelViewer::select(std::string_view key) {
    if (auto r = raceFromKey(key)) {
        subject = Subject::Figure;
        race = *r;
        return true;
    }
    if (sameKey(key, "sproessling") || sameKey(key, "sprout")) {
        subject = Subject::Sprout;
        return true;
    }
    if (sameKey(key, "banner")) {
        subject = Subject::Banner;
        return true;
    }
    if (sameKey(key, "waldwesen")) {
        subject = Subject::Monster;
        return true;
    }
    if (sameKey(key, "nexus")) {
        subject = Subject::Nexus;
        return true;
    }
    if (sameKey(key, "bett")) {
        subject = Subject::Bed;
        return true;
    }
    for (size_t i = 0; i < species_.size(); ++i) {
        // "eiche" passt zu "Eiche"; die Namen der Baumarten haben keine Umlaute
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
    // IDs sind fortlaufend ab 1 (Equipment.cpp); nach dem letzten passenden kommt "nichts"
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
    // Bewerten nur die nächsten Kandidaten im Tal (die Welt hat zehntausende Bäume)
    constexpr float kSearch = 500.0f;     // m um die Lichtung
    constexpr size_t kCandidates = 80;
    std::vector<int> candidates, nearby;
    for (int i = 0; i < (int)trees.size(); ++i) {
        const float d = flatDistance(trees[(size_t)i]);
        if (d > kSearch) continue;
        nearby.push_back(i);
        if (wanted == treeSpeciesName(trees[(size_t)i])) candidates.push_back(i);
    }
    const size_t count = std::min(kCandidates, candidates.size());
    std::partial_sort(candidates.begin(), candidates.begin() + (ptrdiff_t)count, candidates.end(),
                      [&](int a, int b) { return flatDistance(trees[(size_t)a]) < flatDistance(trees[(size_t)b]); });
    candidates.resize(count);
    // Gedränge: Nachbarn im Umkreis der Kameraentfernung (~1,2 Baumhöhen); weniger ist besser, bei Gleichstand näher
    struct Scored {
        int   index;
        int   crowd;
        float distance;
    };
    std::vector<Scored> scored;
    for (int i : candidates) {
        const Tree& t = trees[(size_t)i];
        const float radius = treeHeight(t) * 1.2f;
        int crowd = 0;
        for (int j : nearby)
            if (j != i && std::hypot(trees[(size_t)j].x - t.x, trees[(size_t)j].z - t.z) < radius) ++crowd;
        scored.push_back({i, crowd, flatDistance(t)});
    }
    std::sort(scored.begin(), scored.end(), [](const Scored& a, const Scored& b) {
        return a.crowd != b.crowd ? a.crowd < b.crowd : a.distance < b.distance;
    });
    for (const Scored& s : scored) rankedTrees_.push_back(s.index);
}

const Tree* ModelViewer::shownTree() const {
    if (!world_ || rankedTrees_.empty()) return nullptr;
    return &world_->trees()[(size_t)rankedTrees_[(size_t)treeOrdinal_ % rankedTrees_.size()]];
}

std::string ModelViewer::treeDescription() const {
    const Tree* tree = shownTree();
    if (!tree) return "keiner in der Nähe";
    return std::format("{:.1f} m hoch, Größe {:.2f}, Variante {:.2f}", treeHeight(*tree), tree->scale, tree->variant);
}

ModelViewer::Orbit ModelViewer::orbit() const {
    switch (subject) {
    case Subject::Tree:
        if (const Tree* tree = shownTree()) {
            const float h = treeHeight(*tree);
            return {{tree->x, tree->y + h * 0.45f, tree->z}, h * 1.25f};
        }
        break;
    case Subject::Banner: return {stage_ + Vec3{0, 1.9f, 0}, 5.5f};
    case Subject::Monster: return {stage_ + Vec3{0, 1.15f, 0}, 4.2f};
    case Subject::Nexus: return {stage_ + Vec3{0, 1.4f, 0}, 7.0f};
    case Subject::Bed: return {stage_ + Vec3{0, 0.45f, 0}, 4.2f};
    case Subject::Sprout: {
        // Beim Heranzoomen wandert der Blickpunkt von der Körpermitte zum Gesicht
        const float face = 1.0f - smoothstep(0.3f, 0.9f, distanceScale);
        return {stage_ + Vec3{0, 0.8f + 0.58f * face, 0}, 2.2f};
    }
    case Subject::Figure: {
        // Mitte der Figur, Abstand nach ihrer Größe (Augenhöhe)
        const float eye = raceDef(race).eyeHeight;
        return {stage_ + Vec3{0, eye * 0.55f, 0}, 1.4f + eye * 0.9f};
    }
    }
    return {stage_ + Vec3{0, 1, 0}, 4};
}

void ModelViewer::update(float dt, const Input& input, bool pointerOverUi) {
    // Im Studio steht das Modell hoch über der Lichtung: dort wirft kein Baum Schatten darauf (auch nicht per
    // Raytracing, das alle Bäume kennt) und kein Gelände ist im Bild
    stage_ = background == Background::World ? ground_ : ground_ + Vec3{0, 400.0f, 0};
    if (input.wasKeyPressed('H')) showUi = !showUi;
    // Ziehen mit der Maus dreht – nicht, wenn es über einer Bedienleiste beginnt (dort sind die Knöpfe)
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

    // Animation von Hand gestellt (ohne Bewegung durch die Welt): wie PlayerAnimation::update, nur mit festem Tempo
    PlayerAnimation& a = anim_;
    a.time = std::fmod(a.time + dt, 1000.0f);
    const bool walking = animation == Animation::Walk || animation == Animation::Run;
    a.move = walking ? 1.0f : 0.0f;
    a.run = animation == Animation::Run ? 1.0f : 0.0f;
    if (walking) {
        const float speed = animation == Animation::Run ? 9.0f : 5.0f; // m/s wie Sprint/Laufen (PlayerMovement)
        const float cycle = 2.3f + a.run;                              // m je zwei Schritte
        a.phase = std::remainder(a.phase + speed * dt / cycle * 2.0f * kPi, 2.0f * kPi);
    }
    // Sprung: alle 1,2 s hoch und wieder runter (Haltung in der Luft weich ein- und ausgeblendet)
    a.air = animation == Animation::Jump ? std::max(0.0f, std::sin(a.time * kPi / 1.2f * 2.0f)) : 0.0f;
    // Hieb und Treffer wiederholen sich mit kurzer Pause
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

void ModelViewer::appendMeshes(MeshData& mesh, MeshData& toon, std::vector<ModelInstance>* models) {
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
        if (a.chop >= kChopInterval) a.chop = -1; // Pause zwischen zwei Hieben
        if (a.hurt >= kHurtSeconds) a.hurt = -1;
        appendPlayerModel(mesh, {
            .feet = stage_ + Vec3{0, a.air * 0.45f, 0},
            .yaw = 0, // schaut nach -z; die Kamera kreist darum
            .pitch = 0,
            .animation = a,
            .shirtColor = kPlayerColors[look % kPlayerColorCount],
            .look = look,
            .equipment = equipment,
            .race = race,
        });
        break;
    }
    case Subject::Banner:
        appendCampBanner(mesh, stage_, 0, factionDef(factionFromIndex(look % kFactionCount)).color);
        break;
    case Subject::Monster: {
        // Hieb, Treffer und Sterben wiederholen sich mit Pause
        const float t = anim_.time;
        MonsterPose pose{
            .feet = stage_,
            .yaw = 0,
            .walk = anim_.phase,
            .move = anim_.move,
            .time = t,
            .look = look,
        };
        if (animation == Animation::Chop) { // abwechselnd Treffer und Hieb ins Leere
            pose.attack = std::fmod(t, kMonsterAttackSeconds + 0.6f);
            pose.missed = (int)(t / (kMonsterAttackSeconds + 0.6f)) % 2 == 1;
        }
        if (animation == Animation::Hurt) pose.hurt = std::fmod(t, 1.0f);
        if (animation == Animation::Death) pose.death = std::fmod(t, 3.5f);
        appendMonsterModel(mesh, pose);
        break;
    }
    case Subject::Nexus:
        appendNexus(mesh, stage_, 1.0f - (float)(look % 4) / 4.0f, anim_.time); // Farbvariante = Schaden
        break;
    case Subject::Bed: { // Decke in der Spielerfarbe, gedämpft wie im Spiel (DefenseView)
        const uint32_t blanket = kPlayerColors[look % kPlayerColorCount];
        if (models) models->push_back({.model = ModelId::Bed, .position = stage_, .yaw = 0,
                                       .tint = linearColorFromHex(blanket) * 0.85f});
        else appendBed(mesh, stage_, 0, blanket);
        break;
    }
    case Subject::Tree: break; // zeichnet der TreeRenderer, die Kamera fliegt hin
    }
}

Camera ModelViewer::camera(float aspect, float screenX) const {
    const Orbit o = orbit();
    Camera cam;
    cam.yaw = yaw_;
    cam.pitch = pitch_;
    cam.fovYDegrees = 50.0f; // enger als im Spiel: weniger verzerrt, wie ein Fotoobjektiv
    const float distance = o.distance * distanceScale;
    cam.position = o.target - forwardFromYawPitch(yaw_, pitch_) * distance;
    // Seitlich verschieben, damit das Modell bei screenX steht statt in der Bildmitte (wie CharacterScreen::camera)
    const float f = 1.0f / std::tan(radians(cam.fovYDegrees) * 0.5f);
    const float lateral = (screenX * 2.0f - 1.0f) * distance * aspect / f;
    cam.position = cam.position - Vec3{std::cos(yaw_), 0, std::sin(yaw_)} * lateral;
    // nicht unter den Boden
    if (world_) cam.position.y = std::max(cam.position.y, world_->terrain().heightAt(cam.position.x, cam.position.z) + 0.3f);
    return cam;
}
