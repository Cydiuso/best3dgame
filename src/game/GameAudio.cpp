#include "game/GameAudio.h"

#include <algorithm>
#include <cmath>

#include "audio/WavFile.h"
#include "core/Log.h"
#include "core/System.h"
#include "world/GroundSurface.h"
#include "world/World.h"

namespace {

// Lautstärken der Klänge zueinander (vor der Gesamtlautstärke)
constexpr float kOwnStepGain = 0.16f;
constexpr float kOtherStepGain = 0.32f;
constexpr float kWindGain = 0.22f;   // bei einer Brise (Stärke 0,3)
constexpr float kStormGain = 0.28f;  // Heulen im Sturm
constexpr float kRustleGain = 0.16f; // Laubrauschen unter vielen Laubbäumen
constexpr float kCricketGain = 0.13f; // Grillen in einer stillen Nacht

constexpr float kWalkStride = 1.45f;    // m zwischen zwei Schritten beim Gehen
constexpr float kSprintStride = 1.95f;  // m beim Sprinten (längere Schritte, nicht nur schnellere)
constexpr float kSprintFrom = 5.5f;     // m/s, ab hier gilt es als Sprinten
constexpr float kOnGroundTolerance = 0.12f; // m über dem Gelände zählt bei anderen noch als "am Boden"

} // namespace

void GameAudio::init(bool useDevice, std::filesystem::path recordPath, float volume) {
    shutdown();
    bank_.load(executableDir() / "sounds");
    mixer_.setMasterVolume(volume);
    recordPath_ = std::move(recordPath);
    if (!recordPath_.empty()) ready_ = true; // Mischen übernimmt update() im Spiel-Thread
    else if (useDevice)
        ready_ = device_.open([this](float* out, int frames) { mixer_.render(out, frames); });
    if (!ready_) return;
    windVoice_ = mixer_.play(bank_.get(Sound::Wind), {.gain = 0, .loop = true});
    stormVoice_ = mixer_.play(bank_.get(Sound::Storm), {.gain = 0, .loop = true});
    rustleVoice_ = mixer_.play(bank_.get(Sound::Rustle), {.gain = 0, .loop = true});
    cricketVoice_ = mixer_.play(bank_.get(Sound::Crickets), {.gain = 0, .loop = true});
    windLevel_ = -1;
}

void GameAudio::shutdown() {
    device_.close();
    if (!recordPath_.empty() && !recorded_.empty()) {
        if (saveWavStereo(recordPath_, AudioDevice::kSampleRate, recorded_)) {
            float peak = 0;
            for (float v : recorded_) peak = std::max(peak, std::abs(v));
            logInfo("Ton aufgenommen: {} ({:.1f} s, Spitze {:.2f})", recordPath_.string(),
                    (double)recorded_.size() / 2.0 / AudioDevice::kSampleRate, peak);
        } else {
            logInfo("Ton: {} konnte nicht gespeichert werden", recordPath_.string());
        }
        recorded_.clear();
    }
    ready_ = false;
}

void GameAudio::setVolume(float volume) { mixer_.setMasterVolume(volume); }

Mixer::Play GameAudio::at(const Vec3& position, float gain, float minDistance, float maxDistance) const {
    return {.gain = gain, .positional = true, .position = position, .minDistance = minDistance, .maxDistance = maxDistance};
}

void GameAudio::play(Sound sound, Mixer::Play params, float pitchSpread) {
    if (!ready_) return;
    std::uniform_int_distribution<int> pick(0, bank_.variants(sound) - 1);
    std::uniform_real_distribution<float> spread(1.0f - pitchSpread, 1.0f + pitchSpread);
    params.pitch *= spread(rng_);
    // Weit entfernte Klänge gar nicht erst starten
    if (params.positional && length(params.position - listener_) > params.maxDistance) return;
    mixer_.play(bank_.get(sound, pick(rng_)), params);
}

void GameAudio::update(float dt, const Camera& listener, const World* world, const Wind& wind, float hours) {
    if (!ready_) return;
    listener_ = listener.position;
    world_ = world;
    mixer_.setListener(listener.position, listener.yaw);

    for (Delayed& d : delayed_) {
        d.wait -= dt;
        if (d.wait <= 0) play(d.sound, d.params);
    }
    std::erase_if(delayed_, [](const Delayed& d) { return d.wait <= 0; });

    updateWind(dt, world, wind);
    updateAmbience(dt, world, hours);

    // Testaufnahme: so viel mischen, wie seit dem letzten Frame an Zeit vergangen ist
    if (!recordPath_.empty()) {
        const float exact = dt * AudioDevice::kSampleRate + recordCarry_;
        const int frames = (int)exact;
        recordCarry_ = exact - (float)frames;
        const size_t start = recorded_.size();
        recorded_.resize(start + (size_t)frames * 2);
        mixer_.render(recorded_.data() + start, frames);
    }
}

void GameAudio::updateAmbience(float dt, const World* world, float hours) {
    // Nacht: nach Sonnenuntergang (20 Uhr) in einer Stunde herein, vor Sonnenaufgang (6 Uhr) wieder hinaus
    night_ = std::max(smoothstep(20.0f, 21.0f, hours), 1.0f - smoothstep(5.0f, 6.0f, hours));
    // Grillen: nachts durchgehend, bei Wind leiser (übertönt bzw. sie verstummen)
    mixer_.setGain(cricketVoice_, world ? kCricketGain * night_ * (1.0f - 0.8f * smoothstep(0.3f, 0.9f, windLevel_)) : 0.0f);
    if (!world) return;
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);

    // Nachts: hin und wieder eine Eule in den Bäumen ringsum, Frösche am Wasser in der Nähe
    nextOwl_ -= dt;
    if (nextOwl_ <= 0) {
        nextOwl_ = 9.0f + 22.0f * unit(rng_);
        if (unit(rng_) < night_) {
            const float angle = 2.0f * kPi * unit(rng_), distance = 20.0f + 35.0f * unit(rng_);
            const Vec3 p = listener_ + Vec3{std::cos(angle) * distance, 8.0f + 6.0f * unit(rng_), std::sin(angle) * distance};
            play(Sound::Owl, at(p, 0.5f, 8.0f, 110.0f), 0.04f);
        }
    }
    nextFrog_ -= dt;
    if (nextFrog_ <= 0) {
        nextFrog_ = 0.5f + 2.0f * unit(rng_);
        if (unit(rng_) < night_) { // eine Stelle ringsum: liegt sie im Wasser nah am Ufer, quakt dort einer
            const Terrain& terrain = world->terrain();
            const float angle = 2.0f * kPi * unit(rng_), distance = 6.0f + 30.0f * unit(rng_);
            const float x = listener_.x + std::cos(angle) * distance, z = listener_.z + std::sin(angle) * distance;
            if (terrain.isUnderWater(x, z) && terrain.shoreDistance(x, z) < 4.0f)
                play(Sound::Frog, at({x, terrain.waterLevelAt(x, z), z}, 0.4f, 3.0f, 45.0f), 0.1f);
        }
    }

    // Vögel in den Baumkronen ringsum, mal näher, mal weiter weg – nur am Tag
    nextBird_ -= dt;
    if (nextBird_ <= 0) {
        nextBird_ = 2.5f + 6.0f * unit(rng_);
        if (unit(rng_) >= night_) { // nachts still, in der Dämmerung seltener
            const float angle = 2.0f * kPi * unit(rng_), distance = 12.0f + 25.0f * unit(rng_);
            const Vec3 p = listener_ + Vec3{std::cos(angle) * distance, 6.0f + 6.0f * unit(rng_), std::sin(angle) * distance};
            play(Sound::Bird, at(p, 0.25f + 0.2f * unit(rng_), 5.0f, 70.0f), 0.12f);
        }
    }

    // Teich: in der Nähe immer wieder leises Plätschern irgendwo am Ufer
    const Pond& pond = world->terrain().pond();
    const Vec3 center{pond.centerX, pond.waterLevel, pond.centerZ};
    nextWater_ -= dt;
    if (nextWater_ <= 0 && length(center - listener_) < pond.maxRadius() + 30.0f) {
        nextWater_ = 0.25f + 0.7f * unit(rng_);
        const float angle = 2.0f * kPi * unit(rng_);
        const float r = pond.radiusAt(angle) * (0.75f + 0.2f * unit(rng_));
        const Vec3 p = center + Vec3{std::cos(angle) * r, 0.0f, std::sin(angle) * r};
        play(Sound::WaterLap, at(p, 0.35f, 2.0f, 28.0f), 0.15f);
    }
}

void GameAudio::updateWind(float dt, const World* world, const Wind& wind) {
    // Laubbäume ringsum zählen (nah zählt mehr), nur ab und zu – alle Bäume durchgehen kostet etwas
    nextFoliage_ -= dt;
    if (nextFoliage_ <= 0) {
        nextFoliage_ = 0.5f;
        float sum = 0;
        if (world)
            for (const Tree& t : world->trees()) {
                if (t.type != TreeType::Broadleaf) continue;
                const float d = std::hypot(t.x - listener_.x, t.z - listener_.z);
                if (d < 30.0f) sum += 1.0f - d / 30.0f;
            }
        foliage_ = std::min(sum / 6.0f, 1.0f);
    }
    // Stärke samt Böe am Hörer, weich nachgeführt (Böen schwellen in etwa einer Sekunde an und ab)
    const float local = windLocal(wind, listener_.x, listener_.z);
    windLevel_ = windLevel_ < 0 ? local : windLevel_ + (local - windLevel_) * std::min(dt * 1.5f, 1.0f);
    const float w = windLevel_;
    // Rauschen: bei Flaute leise, bei Brise wie früher, im Sturm lauter (flacht nach oben ab)
    mixer_.setGain(windVoice_, kWindGain * std::max(0.35f + 2.2f * w - 0.6f * w * w, 0.0f));
    mixer_.setGain(stormVoice_, kStormGain * smoothstep(0.55f, 1.3f, w));
    mixer_.setGain(rustleVoice_, kRustleGain * foliage_ * smoothstep(0.1f, 0.9f, w));
}

// ---------------------------------------------------------------------------
// Schritte
// ---------------------------------------------------------------------------
void GameAudio::walk(Walker& w, const Vec3& feet, bool onGround, float verticalSpeed, float dt, bool own) {
    if (!w.valid || length(feet - w.feet) > 5.0f) { // erster Blick oder versetzt (Wiederbelebung): nur merken
        w = {.feet = feet, .onGround = onGround, .valid = true};
        return;
    }
    const float moved = std::sqrt((feet.x - w.feet.x) * (feet.x - w.feet.x) + (feet.z - w.feet.z) * (feet.z - w.feet.z));
    // Tempo geglättet: die Figur rückt nur in Simulationsschritten (60 Hz) vor – bei mehr Bildern pro Sekunde steht
    // sie zwischendurch scheinbar still. Als Stehen gilt erst eine echte Pause
    if (dt > 0) w.speed += (moved / dt - w.speed) * (1.0f - std::exp(-dt / 0.1f));
    w.still = moved > 1e-4f ? 0.0f : w.still + dt;
    const float speed = w.speed;
    const Mixer::Play params = own ? Mixer::Play{.gain = kOwnStepGain} : at(feet, kOtherStepGain, 1.5f, 20.0f);

    if (w.onGround && !onGround && verticalSpeed > 0.5f) { // Absprung: Abdruck vom Untergrund und Kleidung
        Mixer::Play p = params;
        p.gain *= 1.3f;
        play(stepSound(feet), p, 0.08f);
        p.gain *= 0.7f;
        play(Sound::Jump, p);
    }
    if (!onGround) w.fallSpeed = std::max(w.fallSpeed, -verticalSpeed);
    if (!w.onGround && onGround) {
        // je tiefer der Sturz, desto lauter (ab ~3 m/s deutlich)
        Mixer::Play p = params;
        p.gain *= std::clamp(w.fallSpeed / 6.0f, 0.35f, 1.6f) * 2.0f;
        play(Sound::Land, p);
        p.gain *= 0.8f; // dazu der Untergrund (beide Füße: etwas lauter als ein Schritt)
        play(stepSound(feet), p, 0.05f);
        w.distance = 0;
        w.fallSpeed = 0;
    }
    if (onGround && speed > 0.6f) {
        w.distance += moved;
        const float stride = speed > kSprintFrom ? kSprintStride : kWalkStride;
        if (w.distance >= stride) {
            w.distance -= stride;
            Mixer::Play p = params;
            p.gain *= speed > kSprintFrom ? 1.25f : 1.0f;
            play(stepSound(feet), p, 0.1f);
        }
    } else if (onGround && w.still > 0.2f) {
        w.distance = std::min(w.distance, kWalkStride * 0.6f); // nach dem Stehen kommt der erste Schritt bald
    }
    w.feet = feet;
    w.onGround = onGround;
}

// Schrittklang nach dem Untergrund (world/GroundSurface)
Sound GameAudio::stepSound(const Vec3& feet) const {
    if (!world_) return Sound::Step;
    switch (surfaceAt(*world_, feet)) {
    case Surface::Grass: return Sound::Step;
    case Surface::Leaves: return Sound::StepLeaves;
    case Surface::Dirt: return Sound::StepDirt;
    case Surface::Gravel: return Sound::StepGravel;
    case Surface::Rock: return Sound::StepRock;
    case Surface::Snow: return Sound::StepSnow;
    case Surface::Mud: return Sound::StepMud;
    case Surface::Water: return Sound::StepWater;
    case Surface::Wood: return Sound::StepWood;
    }
    return Sound::Step;
}

void GameAudio::trackOwn(const PlayerState& state, bool alive, float dt) {
    if (!alive) {
        own_.valid = false;
        return;
    }
    walk(own_, state.feet, state.onGround, state.velY, dt, true);
}

void GameAudio::trackOthers(const std::vector<RemotePlayers::Shown>& others, const World& world, float dt) {
    for (auto it = others_.begin(); it != others_.end();) { // verschwundene vergessen
        const bool present = std::ranges::any_of(others, [&](const RemotePlayers::Shown& s) { return s.id == it->first; });
        it = present ? std::next(it) : others_.erase(it);
    }
    for (const RemotePlayers::Shown& s : others) {
        Walker& w = others_[s.id];
        if (s.health <= 0) {
            w.valid = false;
            continue;
        }
        // Andere kennt der Client nur als Position: Bodenkontakt und Steiggeschwindigkeit daraus schätzen
        const bool onGround = s.feet.y - world.terrain().heightAt(s.feet.x, s.feet.z) < kOnGroundTolerance;
        const float vertical = w.valid && dt > 0 ? (s.feet.y - w.feet.y) / dt : 0;
        walk(w, s.feet, onGround, vertical, dt, false);
    }
}

void GameAudio::resetTracking() {
    own_ = {};
    others_.clear();
    delayed_.clear();
}

// ---------------------------------------------------------------------------
// Ereignisse
// ---------------------------------------------------------------------------
void GameAudio::swing(const Vec3& position, bool own, float swingSeconds, float delay) {
    // Schnellere Waffen pfeifen etwas höher
    Mixer::Play p = own ? Mixer::Play{.gain = 0.55f} : at(position, 0.6f, 2.0f, 16.0f);
    p.pitch = std::clamp(0.7f / std::max(swingSeconds, 0.2f), 0.8f, 1.3f);
    if (delay > 0) delayed_.push_back({.wait = delay, .sound = Sound::Swing, .params = p});
    else play(Sound::Swing, p);
}

void GameAudio::chopWood(const Vec3& position, float delay) {
    const Mixer::Play p = at(position, 0.9f, 3.0f, 55.0f);
    if (delay > 0) delayed_.push_back({.wait = delay, .sound = Sound::AxeWood, .params = p});
    else play(Sound::AxeWood, p);
}

void GameAudio::treeCreak(const Vec3& position) { play(Sound::TreeCreak, at(position, 0.8f, 4.0f, 60.0f)); }

void GameAudio::treeCrash(const Vec3& position, float treeHeight) {
    // Große Bäume schlagen tiefer und lauter auf
    Mixer::Play p = at(position, std::clamp(treeHeight / 14.0f, 0.5f, 1.2f), 6.0f, 90.0f);
    p.pitch = std::clamp(14.0f / std::max(treeHeight, 4.0f), 0.8f, 1.25f);
    play(Sound::TreeCrash, p);
}

void GameAudio::hit(const Vec3& position, bool own) {
    play(Sound::Hit, own ? Mixer::Play{.gain = 0.85f} : at(position, 0.85f, 2.5f, 26.0f));
}

void GameAudio::death(const Vec3& position, bool own) {
    play(Sound::Death, own ? Mixer::Play{.gain = 0.8f} : at(position, 0.85f, 3.0f, 30.0f));
}

void GameAudio::uiClick() { play(Sound::UiClick, {.gain = 0.8f}, 0.03f); }
void GameAudio::uiHover() { play(Sound::UiHover, {.gain = 0.6f}, 0.03f); }
