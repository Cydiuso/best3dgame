#include "game/GameAudio.h"

#include <algorithm>
#include <cmath>

#include "audio/WavFile.h"
#include "core/Log.h"
#include "core/System.h"
#include "core/Text.h"
#include "world/GroundSurface.h"
#include "world/World.h"

namespace {

// Volumes of the sounds relative to each other (before the master volume)
constexpr float kOwnStepGain = 0.08f;
constexpr float kOtherStepGain = 0.16f;
constexpr float kWindGain = 0.22f;   // in a breeze (strength 0.3)
constexpr float kStormGain = 0.28f;  // howling in a storm
constexpr float kRustleGain = 0.16f; // rustling leaves under many broadleaf trees
constexpr float kCricketGain = 0.13f; // crickets on a still night
constexpr float kRainGain = 0.3f;     // rain at full strength

constexpr float kWalkStride = 1.45f;    // m between two steps when walking
constexpr float kSprintStride = 1.95f;  // m when sprinting (longer steps, not just faster ones)
constexpr float kSprintFrom = 5.5f;     // m/s, from here it counts as sprinting
constexpr float kOnGroundTolerance = 0.12f; // m above the terrain still counts as "on the ground" for others

} // namespace

void GameAudio::init(bool useDevice, std::filesystem::path recordPath, float volume) {
    shutdown();
    bank_.load(executableDir() / "sounds");
    mixer_.setMasterVolume(volume);
    recordPath_ = std::move(recordPath);
    if (!recordPath_.empty()) ready_ = true; // update() takes over the mixing in the game thread
    else if (useDevice)
        ready_ = device_.open([this](float* out, int frames) { mixer_.render(out, frames); });
    windVoice_ = stormVoice_ = rustleVoice_ = cricketVoice_ = rainVoice_ = 0;
    worldSoundsAsked_ = false;
    windLevel_ = -1;
    if (!ready_) return;
    // The interface clicks in every game; what a world sounds like is made when there is one (startAmbience)
    static constexpr Sound kUi[] = {Sound::UiClick, Sound::UiHover};
    bank_.want(kUi);
}

void GameAudio::startAmbience() {
    if (windVoice_) return;
    if (!worldSoundsAsked_) { // everything a world can play, so the first blow of an axe is heard
        bank_.wantAll();
        worldSoundsAsked_ = true;
    }
    // The loops of the ambience, silent at first, as soon as they are made
    if (!bank_.ready(Sound::Wind) || !bank_.ready(Sound::Storm) || !bank_.ready(Sound::Rustle) || !bank_.ready(Sound::Crickets) ||
        !bank_.ready(Sound::Rain))
        return;
    windVoice_ = mixer_.play(bank_.get(Sound::Wind), {.gain = 0, .loop = true});
    stormVoice_ = mixer_.play(bank_.get(Sound::Storm), {.gain = 0, .loop = true});
    rustleVoice_ = mixer_.play(bank_.get(Sound::Rustle), {.gain = 0, .loop = true});
    cricketVoice_ = mixer_.play(bank_.get(Sound::Crickets), {.gain = 0, .loop = true});
    rainVoice_ = mixer_.play(bank_.get(Sound::Rain), {.gain = 0, .loop = true});
}

void GameAudio::shutdown() {
    music({}, 0, false);
    device_.close();
    if (!recordPath_.empty() && !recorded_.empty()) {
        if (saveWavStereo(recordPath_, AudioDevice::kSampleRate, recorded_)) {
            float peak = 0;
            for (float v : recorded_) peak = std::max(peak, std::abs(v));
            logInfo("Sound recorded: {} ({:.1f} s, peak {:.2f})", recordPath_.string(),
                    (double)recorded_.size() / 2.0 / AudioDevice::kSampleRate, peak);
        } else {
            logInfo("Sound: could not save {}", recordPath_.string());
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
    // Do not even start sounds far away
    if (params.positional && length(params.position - listener_) > params.maxDistance) return;
    mixer_.play(bank_.get(sound, pick(rng_)), params);
}

void GameAudio::update(float dt, const Camera& listener, const World* world, const Wind& wind, float hours, float rain) {
    if (!ready_) return;
    device_.update();
    std::erase_if(retiredSounds_, [](const auto& sound) { return sound.use_count() == 1; });
    listener_ = listener.position;
    world_ = world;
    mixer_.setListener(listener.position, listener.yaw);

    for (Delayed& d : delayed_) {
        d.wait -= dt;
        if (d.wait <= 0) play(d.sound, d.params);
    }
    std::erase_if(delayed_, [](const Delayed& d) { return d.wait <= 0; });

    if (world) startAmbience();
    updateWind(dt, world, wind);
    updateAmbience(dt, world, hours);
    // Rain: louder than linear at first (a light drizzle is heard already); crickets fall silent in it
    mixer_.setGain(rainVoice_, world ? kRainGain * std::sqrt(std::clamp(rain, 0.0f, 1.0f)) : 0.0f);
    if (rain > 0.05f) mixer_.setGain(cricketVoice_, 0.0f);

    // Test recording: mix as much as time has passed since the last frame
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
    // Night: comes in within an hour after sunset, goes out again before sunrise (WorldClock::sunHours: 20 and 6)
    night_ = std::max(smoothstep(20.0f, 21.0f, hours), 1.0f - smoothstep(5.0f, 6.0f, hours));
    // Crickets: continuously at night, quieter in wind (drowned out or they fall silent)
    // (only what lives in the landscape is heard: crickets where there are insects, calls and an owl where there are birds)
    mixer_.setGain(cricketVoice_, world ? kCricketGain * std::min(life_.insects(), 1.0f) * night_ *
                                              (1.0f - 0.8f * smoothstep(0.3f, 0.9f, windLevel_)) : 0.0f);
    if (!world) return;
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);

    // At night: now and then an owl somewhere around, frogs at the water nearby. More of them: more often
    const float birds = std::max(life_.birds, 0.1f), frogs = std::max(life_.frogs, 0.1f);
    nextOwl_ -= dt;
    if (nextOwl_ <= 0) {
        nextOwl_ = (9.0f + 22.0f * unit(rng_)) / birds;
        if (life_.birds > 0 && unit(rng_) < night_) {
            const float angle = 2.0f * kPi * unit(rng_), distance = 20.0f + 35.0f * unit(rng_);
            const Vec3 p = listener_ + Vec3{std::cos(angle) * distance, 8.0f + 6.0f * unit(rng_), std::sin(angle) * distance};
            play(Sound::Owl, at(p, 0.5f, 8.0f, 110.0f), 0.04f);
        }
    }
    nextFrog_ -= dt;
    if (nextFrog_ <= 0) {
        nextFrog_ = (0.5f + 2.0f * unit(rng_)) / frogs;
        if (life_.frogs > 0 && unit(rng_) < night_) { // a spot around: if it lies in the water close to the shore, one croaks there
            const Terrain& terrain = world->terrain();
            const float angle = 2.0f * kPi * unit(rng_), distance = 6.0f + 30.0f * unit(rng_);
            const float x = listener_.x + std::cos(angle) * distance, z = listener_.z + std::sin(angle) * distance;
            if (terrain.isUnderWater(x, z) && terrain.shoreDistance(x, z) < 4.0f)
                play(Sound::Frog, at({x, terrain.waterLevelAt(x, z), z}, 0.4f, 3.0f, 45.0f), 0.1f);
        }
    }

    // Birds above and around, sometimes nearer, sometimes farther away – only during the day
    nextBird_ -= dt;
    if (nextBird_ <= 0) {
        nextBird_ = (2.5f + 6.0f * unit(rng_)) / birds;
        if (life_.birds > 0 && unit(rng_) >= night_) { // silent at night, rarer at dusk
            const float angle = 2.0f * kPi * unit(rng_), distance = 12.0f + 25.0f * unit(rng_);
            const Vec3 p = listener_ + Vec3{std::cos(angle) * distance, 6.0f + 6.0f * unit(rng_), std::sin(angle) * distance};
            play(Sound::Bird, at(p, 0.25f + 0.2f * unit(rng_), 5.0f, 70.0f), 0.12f);
        }
    }

    // Pond: nearby, again and again a soft splash somewhere at the shore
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
    // Count the plants with leaves that rustle around (near counts more), only now and then – going through all trees costs something
    nextFoliage_ -= dt;
    if (nextFoliage_ <= 0) {
        nextFoliage_ = 0.5f;
        float sum = 0;
        if (world)
            for (const Tree& t : world->trees()) {
                if (!world->plant(t).hasLeavesOfTrees()) continue;
                const float d = std::hypot(t.x - listener_.x, t.z - listener_.z);
                if (d < 30.0f) sum += 1.0f - d / 30.0f;
            }
        foliage_ = std::min(sum / 6.0f, 1.0f);
    }
    // Strength including gust at the listener, smoothly followed (gusts swell and fade in about a second)
    const float local = windLocal(wind, listener_.x, listener_.z);
    windLevel_ = windLevel_ < 0 ? local : windLevel_ + (local - windLevel_) * std::min(dt * 1.5f, 1.0f);
    const float w = windLevel_;
    // Noise: quiet in calm, as before in a breeze, louder in a storm (flattens at the top)
    // (no wind without a world: a game of screens is silent)
    mixer_.setGain(windVoice_, world ? kWindGain * std::max(0.35f + 2.2f * w - 0.6f * w * w, 0.0f) : 0.0f);
    mixer_.setGain(stormVoice_, world ? kStormGain * smoothstep(0.55f, 1.3f, w) : 0.0f);
    mixer_.setGain(rustleVoice_, world ? kRustleGain * foliage_ * smoothstep(0.1f, 0.9f, w) : 0.0f);
}

// ---------------------------------------------------------------------------
// Footsteps
// ---------------------------------------------------------------------------
void GameAudio::walk(Walker& w, const Vec3& feet, bool onGround, float verticalSpeed, float dt, bool own,
                     std::optional<bool> footfall) {
    if (!w.valid || length(feet - w.feet) > 5.0f) { // first look or moved (revival): only remember
        w = {.feet = feet, .onGround = onGround, .valid = true};
        return;
    }
    const float moved = std::sqrt((feet.x - w.feet.x) * (feet.x - w.feet.x) + (feet.z - w.feet.z) * (feet.z - w.feet.z));
    // Speed smoothed: the figure only advances in simulation steps (60 Hz) – at more frames per second it seems to
    // stand still in between. Only a real pause counts as standing
    if (dt > 0) w.speed += (moved / dt - w.speed) * (1.0f - std::exp(-dt / 0.1f));
    w.still = moved > 1e-4f ? 0.0f : w.still + dt;
    const float speed = w.speed;
    const Mixer::Play params = own ? Mixer::Play{.gain = kOwnStepGain} : at(feet, kOtherStepGain, 1.5f, 20.0f);

    if (w.onGround && !onGround && verticalSpeed > 0.5f) { // jump-off: push off the ground and clothing
        Mixer::Play p = params;
        p.gain *= 1.3f;
        play(stepSound(feet), p, 0.08f);
        p.gain *= 0.7f;
        play(Sound::Jump, p);
    }
    if (!onGround) w.fallSpeed = std::max(w.fallSpeed, -verticalSpeed);
    if (!w.onGround && onGround) {
        // the deeper the fall, the louder (clearly from ~3 m/s on)
        Mixer::Play p = params;
        p.gain *= std::clamp(w.fallSpeed / 6.0f, 0.35f, 1.6f) * 2.0f;
        play(Sound::Land, p);
        p.gain *= 0.8f; // plus the ground (both feet: a bit louder than a step)
        play(stepSound(feet), p, 0.05f);
        w.distance = 0;
        w.fallSpeed = 0;
    }
    if (onGround && (footfall.has_value() || speed > 0.6f)) {
        // A rig supplies the contact event directly, including on stairs. Keep
        // the distance clock for figures without articulated feet.
        if (!footfall.has_value()) w.distance += moved;
        const float stride = speed > kSprintFrom ? kSprintStride : kWalkStride;
        if (footfall.value_or(w.distance >= stride)) {
            if (!footfall.has_value()) w.distance -= stride;
            Mixer::Play p = params;
            p.gain *= speed > kSprintFrom ? 1.25f : 1.0f;
            play(stepSound(feet), p, 0.1f);
        }
    } else if (onGround && w.still > 0.2f) {
        w.distance = std::min(w.distance, kWalkStride * 0.6f); // after standing the first step comes soon
    }
    w.feet = feet;
    w.onGround = onGround;
}

// Footstep sound by the ground (world/GroundSurface)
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

void GameAudio::trackOwn(const PlayerState& state, bool alive, float dt, std::optional<bool> footfall) {
    if (!alive) {
        own_.valid = false;
        return;
    }
    walk(own_, state.feet, state.onGround, state.velY, dt, true, footfall);
}

void GameAudio::trackOthers(const std::vector<RemotePlayers::Shown>& others, const World& world, float dt) {
    for (auto it = others_.begin(); it != others_.end();) { // forget vanished ones
        const bool present = std::ranges::any_of(others, [&](const RemotePlayers::Shown& s) { return s.id == it->first; });
        it = present ? std::next(it) : others_.erase(it);
    }
    for (const RemotePlayers::Shown& s : others) {
        Walker& w = others_[s.id];
        if (s.health <= 0 || s.vehicle) { // (a vehicle does not step)
            w.valid = false;
            continue;
        }
        const bool onGround = s.footfall.has_value() ? s.onGround :
            s.feet.y - world.terrain().heightAt(s.feet.x, s.feet.z) < kOnGroundTolerance;
        const float vertical = w.valid && dt > 0 ? (s.feet.y - w.feet.y) / dt : 0;
        walk(w, s.feet, onGround, vertical, dt, false, s.footfall);
    }
}

void GameAudio::resetTracking() {
    own_ = {};
    others_.clear();
    delayed_.clear();
    for (auto& [id, v] : vehicles_) {
        mixer_.stop(v.engine);
        mixer_.stop(v.skid);
    }
    vehicles_.clear();
}

void GameAudio::trackVehicles(const std::vector<Vehicle>& vehicles, float dt) {
    if (!ready_) return;
    constexpr float kEngineOwn = 0.11f, kEngineOther = 0.5f; // volume standing; it grows with the speed
    constexpr float kHearUpTo = 110.0f;                      // m: further away an engine is silent
    for (auto& [id, v] : vehicles_) v.heard = false;
    const float blend = 1.0f - std::exp(-8.0f * dt);
    for (const Vehicle& car : vehicles) {
        if (!car.own && length(car.position - listener_) > kHearUpTo) continue;
        VehicleVoices& v = vehicles_[car.id];
        v.heard = true;
        if (!v.engine && bank_.get(Sound::Engine) && bank_.get(Sound::Skid)) { // new: its two loops, silent at first
            Mixer::Play loop{.gain = 0, .loop = true};
            if (!car.own) loop = {.gain = 0, .loop = true, .positional = true, .position = car.position, .minDistance = 6.0f,
                                  .maxDistance = kHearUpTo};
            // (every engine starts at another spot of its loop and a touch higher or lower: six cars are no choir)
            loop.pitch = 0.6f;
            v.engine = mixer_.play(bank_.get(Sound::Engine), loop);
            v.skid = mixer_.play(bank_.get(Sound::Skid), loop);
        }
        v.rev += (std::clamp(car.rev, 0.0f, 1.6f) - v.rev) * blend;
        v.slide += (std::clamp(car.slide, 0.0f, 1.0f) - v.slide) * blend;
        const float voice = 1.0f + 0.05f * (float)((car.id * 7u) % 5u) - 0.1f; // 0.9 .. 1.1 per vehicle
        mixer_.setPitch(v.engine, (0.55f + 1.2f * v.rev) * voice);
        mixer_.setGain(v.engine, (car.own ? kEngineOwn : kEngineOther) * (0.55f + 0.75f * std::min(v.rev, 1.3f)));
        mixer_.setPitch(v.skid, 0.85f + 0.3f * v.rev);
        mixer_.setGain(v.skid, (car.own ? 0.2f : 0.55f) * v.slide);
        if (!car.own) {
            mixer_.setPosition(v.engine, car.position);
            mixer_.setPosition(v.skid, car.position);
        }
    }
    for (auto it = vehicles_.begin(); it != vehicles_.end();) { // gone or out of earshot: its loops end
        if (it->second.heard) {
            ++it;
            continue;
        }
        mixer_.stop(it->second.engine);
        mixer_.stop(it->second.skid);
        it = vehicles_.erase(it);
    }
}

// ---------------------------------------------------------------------------
// Events
// ---------------------------------------------------------------------------
void GameAudio::swing(const Vec3& position, bool own, float swingSeconds, float delay) {
    // Faster weapons whistle a bit higher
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
    // Large trees hit the ground deeper and louder
    Mixer::Play p = at(position, std::clamp(treeHeight / 14.0f, 0.5f, 1.2f), 6.0f, 90.0f);
    p.pitch = std::clamp(14.0f / std::max(treeHeight, 4.0f), 0.8f, 1.25f);
    play(Sound::TreeCrash, p);
}

void GameAudio::hit(const Vec3& position, bool own) {
    play(Sound::Hit, own ? Mixer::Play{.gain = 0.85f} : at(position, 0.85f, 2.5f, 26.0f));
}

void GameAudio::strikeGround(const Vec3& position, bool own, bool stone) {
    const Sound sound = stone ? Sound::StrikeStone : Sound::DigEarth;
    play(sound, own ? Mixer::Play{.gain = stone ? 0.7f : 0.8f} : at(position, 0.8f, 2.5f, 26.0f));
}

void GameAudio::death(const Vec3& position, bool own) {
    play(Sound::Death, own ? Mixer::Play{.gain = 0.8f} : at(position, 0.85f, 3.0f, 30.0f));
}

static std::shared_ptr<const SoundBuffer> projectSound(const std::string& file, std::span<const uint8_t> bytes) {
    auto sound = std::make_shared<SoundBuffer>();
    if (std::vector<float> values; decodeWavMono(bytes, AudioDevice::kSampleRate, values)) {
        sound->set(values);
        return sound;
    }
    logInfo("Sound of the project \"{}\" not readable (PCM/float WAV expected)", file);
    return {};
}

void GameAudio::addTitleSound(const std::string& file, std::span<const uint8_t> bytes) {
    if (auto sound = projectSound(file, bytes)) titleSounds_[file.substr(0, file.size() - 4)] = std::move(sound);
}

GameAudio::Sounds GameAudio::decodeSounds(const std::vector<std::pair<std::string, std::span<const uint8_t>>>& files) {
    Sounds sounds;
    for (const auto& [file, bytes] : files)
        if (auto sound = projectSound(file, bytes)) sounds[file.substr(0, file.size() - 4)] = std::move(sound);
    return sounds;
}

void GameAudio::useProjectSounds(Sounds sounds) {
    music({}, 0, false);
    speech({}, 0, false, 1, 0);
    for (auto& [name, sound] : projectSounds_)
        if (sound.use_count() > 1) retiredSounds_.push_back(std::move(sound));
    projectSounds_ = std::move(sounds);
    if (!projectSounds_.empty()) logInfo("Sounds of the project: {}", projectSounds_.size());
}

GameAudio::Sounds::const_iterator GameAudio::find(const Sounds& sounds, std::string_view name) {
    if (const auto exact = sounds.find(name); exact != sounds.end() || name.empty()) return exact;
    return std::ranges::find_if(sounds, [&](const auto& s) { return s.first.starts_with('@') && shownName(s.first) == name; });
}

void GameAudio::music(std::string_view sound, float gain, bool title, float speed, float seconds) {
    const Sounds& sounds = title ? titleSounds_ : projectSounds_;
    const auto found = sound.empty() || !ready_ ? sounds.end() : find(sounds, sound);
    const SoundBuffer* next = found == sounds.end() ? nullptr : found->second.get();
    if (next != musicBuffer_) {
        mixer_.stop(musicVoice_);
        musicBuffer_ = next;
        musicVoice_ = next ? mixer_.play(found->second, {.gain = gain, .pitch = speed, .loop = true}) : 0;
        musicSpeed_ = speed;
    } else if (musicVoice_ && gain != musicGain_) {
        mixer_.setGain(musicVoice_, gain);
    }
    if (musicVoice_ && speed != musicSpeed_) {
        const float step = 0.15f * seconds; // (12 % faster takes 0.8 s: heard as the band speeding up, not as a jump)
        musicSpeed_ = std::clamp(speed, musicSpeed_ - step, musicSpeed_ + step);
        mixer_.setPitch(musicVoice_, musicSpeed_);
    }
    musicGain_ = gain;
}

void GameAudio::beginLoops() {
    for (Loop& l : loops_) l.wanted = 0;
}

void GameAudio::loop(std::string_view sound, float gain, bool title, float speed) {
    if (sound.empty() || !ready_) return;
    const Sounds& sounds = title ? titleSounds_ : projectSounds_;
    const auto found = find(sounds, sound);
    if (found == sounds.end()) return;
    auto l = std::ranges::find(loops_, found->second, &Loop::sound);
    if (l == loops_.end()) {
        if (gain <= 0) return;
        const auto voice = mixer_.play(found->second, {.gain = 0, .pitch = speed, .loop = true});
        l = loops_.insert(loops_.end(), {.sound = found->second, .voice = voice, .speed = speed});
    }
    l->wanted = gain, l->wantedSpeed = speed;
}

void GameAudio::endLoops(float seconds) {
    for (Loop& l : loops_) {
        const float step = std::clamp(seconds, 0.0f, 0.1f);
        if (const float to = std::clamp(l.wanted, l.gain - step, l.gain + step); to != l.gain) mixer_.setGain(l.voice, l.gain = to);
        if (const float to = std::clamp(l.wantedSpeed, l.speed - step, l.speed + step); to != l.speed) mixer_.setPitch(l.voice, l.speed = to);
    }
    std::erase_if(loops_, [&](const Loop& l) {
        if (l.wanted > 0 || l.gain > 0) return false;
        mixer_.stop(l.voice);
        if (l.sound.use_count() > 1) retiredSounds_.push_back(l.sound); // (the mixer lets go of it later, in its thread)
        return true;
    });
}

float GameAudio::speechLoudness(float at) const {
    constexpr int kWindow = AudioDevice::kSampleRate / 25; // 40 ms: about a syllable's flank
    const size_t count = speechSound_->samples.size();
    const size_t from = std::min((size_t)(std::max(at, 0.0f) * AudioDevice::kSampleRate), count);
    const size_t to = std::min(from + kWindow, count);
    float sum = 0;
    for (size_t i = from; i < to; ++i) sum += speechSound_->at(i) * speechSound_->at(i);
    return std::sqrt(sum / kWindow);
}

void GameAudio::speech(std::string_view sound, float gain, bool title, float speed, float seconds) {
    if (sound != speech_.name) {
        if (speechVoice_) mixer_.stop(speechVoice_), speechVoice_ = 0;
        if (speechSound_) retiredSounds_.push_back(std::move(speechSound_)); // (the mixer lets go of it later, in its thread)
        speechSound_ = nullptr;
        speech_ = {.name = std::string(sound)};
        const Sounds& sounds = title ? titleSounds_ : projectSounds_;
        auto found = find(sounds, sound);
        if (found == sounds.end()) return;
        if (const auto own = sounds.find(found->first + "." + currentLanguage()); own != sounds.end()) found = own;
        speechSound_ = found->second;
        speechAt_ = speechLoudest_ = 0;
        const float length = (float)speechSound_->samples.size() / AudioDevice::kSampleRate;
        for (float at = 0; at < length; at += 0.04f) speechLoudest_ = std::max(speechLoudest_, speechLoudness(at));
        speech_.playing = true;
        if (ready_) speechVoice_ = mixer_.play(speechSound_, {.gain = gain, .pitch = speed});
    } else if (speech_.playing) {
        speechAt_ += seconds * speed;
        if (speechVoice_) mixer_.setGain(speechVoice_, gain), mixer_.setPitch(speechVoice_, speed);
    }
    if (!speechSound_) return;
    const float length = (float)speechSound_->samples.size() / AudioDevice::kSampleRate;
    speech_.seconds = length / speed;
    speech_.playing = speechAt_ < length;
    speech_.level = speech_.playing && speechLoudest_ > 0 ? speechLoudness(speechAt_) / speechLoudest_ : 0.0f;
}

bool GameAudio::named(std::string_view file, float gain, const Vec3* position, float speed, float side) {
    // The server sends a single cue. Each client chooses its own recording at playback time.
    auto own = find(projectSounds_, file);
    if (own != projectSounds_.end()) {
        const auto variant = projectSounds_.find(own->first + "." + currentLanguage());
        if (variant != projectSounds_.end()) own = variant;
        if (!ready_) return true;
        const Mixer::Play params = position ? at(*position, gain, 3.0f, 45.0f) : Mixer::Play{.gain = gain, .pitch = speed, .side = side};
        if (params.positional && length(params.position - listener_) > params.maxDistance) return true;
        mixer_.play(own->second, params);
        return true;
    }
    for (int i = 0; i < (int)Sound::Count; ++i) {
        const Sound sound = (Sound)i;
        if (file != soundDef(sound).file) continue;
        if (sound == Sound::Wind || sound == Sound::Storm || sound == Sound::Rustle || sound == Sound::Crickets ||
            sound == Sound::Engine || sound == Sound::Skid)
            return false; // loops
        play(sound, position ? at(*position, gain, 3.0f, 45.0f) : Mixer::Play{.gain = gain, .pitch = speed, .side = side});
        return true;
    }
    return false;
}

void GameAudio::uiClick() { play(Sound::UiClick, {.gain = 0.8f}, 0.03f); }
void GameAudio::uiHover() { play(Sound::UiHover, {.gain = 0.6f}, 0.03f); }
