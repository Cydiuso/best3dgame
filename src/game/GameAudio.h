#pragma once

#include <filesystem>
#include <map>
#include <random>
#include <vector>

#include "audio/Mixer.h"
#include "audio/SoundBank.h"
#include "rules/PlayerMovement.h"
#include "game/RemotePlayers.h"
#include "platform/AudioDevice.h"
#include "renderer/Camera.h"
#include "world/Wind.h"

class World;

// Ton im Spiel: übersetzt Ereignisse in Klänge, erzeugt Schritte und Atmosphäre (Wind, Vögel, Teich).
// Wind: drei Schleifen (Rauschen, Heulen bei Sturm, Laubrauschen bei Laubbäumen in der Nähe), laut nach Stärke und
// Böe am Hörer (Wind.h) – eine Böe, die man durchs Gras ziehen sieht, hört man, wenn sie ankommt.
// Reine Akustik auf dem Client: ausgelöst wird nur aus dem, was jeder Client ohnehin kennt (Snapshots,
// ForestMsg, eigene Eingaben) – alle Spieler hören also dieselben Ereignisse, ohne zusätzlichen Netzwerkverkehr.
//
// Eigene Klänge (Schritte, Schwung, eigene Treffer) klingen mittig, alles andere räumlich vom Ort des Ereignisses.
class GameAudio {
public:
    GameAudio() = default;
    GameAudio(const GameAudio&) = delete;
    GameAudio& operator=(const GameAudio&) = delete;
    ~GameAudio() { shutdown(); }

    // useDevice = false: kein Gerät öffnen (Testmodus). recordPath nicht leer: die Mischung stattdessen im
    // Spiel-Thread erzeugen und beim Beenden als WAV speichern (prüfen ohne Lautsprecher).
    void init(bool useDevice, std::filesystem::path recordPath, float volume);
    void shutdown();
    void setVolume(float volume); // 0..1

    // Jedes Frame: Hörer (Kamera), verzögerte Klänge, Atmosphäre. world = nullptr: keine Welt geladen
    // hours: Tageszeit (0..24) für die Atmosphäre – Vögel am Tag, Grillen, Eule und Frösche nachts
    void update(float dt, const Camera& listener, const World* world, const Wind& wind, float hours);
    // Schritte, Sprünge und Landungen der eigenen Figur bzw. der anderen (aus Bewegung und Bodenkontakt)
    void trackOwn(const PlayerState& state, bool alive, float dt);
    void trackOthers(const std::vector<RemotePlayers::Shown>& others, const World& world, float dt);
    void resetTracking(); // neue Sitzung: keine Sprünge aus alten Positionen ableiten

    // Ereignisse. at = Ort in der Welt (m); own = vom eigenen Spieler (mittig, etwas lauter)
    void swing(const Vec3& at, bool own, float swingSeconds, float delay = 0);
    void chopWood(const Vec3& at, float delay = 0);
    void treeCreak(const Vec3& at);
    void treeCrash(const Vec3& at, float treeHeight);
    void hit(const Vec3& at, bool own);
    void death(const Vec3& at, bool own);
    void uiClick();
    void uiHover();

private:
    struct Delayed {
        float          wait; // s
        Sound          sound;
        Mixer::Play    params;
    };
    // Schritt-Zähler einer Figur
    struct Walker {
        Vec3  feet;
        float distance = 0;   // m seit dem letzten Schritt
        bool  onGround = true;
        float fallSpeed = 0;  // größte Fallgeschwindigkeit in der Luft (m/s, positiv)
        float speed = 0;      // m/s waagrecht, geglättet
        float still = 0;      // s ohne Bewegung
        bool  valid = false;
    };

    void play(Sound sound, Mixer::Play params, float pitchSpread = 0.06f);
    Mixer::Play at(const Vec3& position, float gain, float minDistance, float maxDistance) const;
    Sound stepSound(const Vec3& feet) const;
    void walk(Walker& w, const Vec3& feet, bool onGround, float verticalSpeed, float dt, bool own);
    void updateAmbience(float dt, const World* world, float hours);
    void updateWind(float dt, const World* world, const Wind& wind);

    SoundBank            bank_;
    Mixer                mixer_;
    AudioDevice          device_;
    bool                 ready_ = false;
    std::mt19937         rng_{777};
    const World*         world_ = nullptr; // aus update (Untergrund der Schritte)
    std::vector<Delayed> delayed_;
    Vec3                 listener_;
    // Atmosphäre
    Mixer::VoiceId       windVoice_ = 0, stormVoice_ = 0, rustleVoice_ = 0, cricketVoice_ = 0;
    float                night_ = 0;               // 0 Tag .. 1 Nacht (aus der Tageszeit)
    float                nextOwl_ = 6, nextFrog_ = 1;
    float                windLevel_ = -1;  // geglättete Stärke am Hörer (< 0: noch keine)
    float                foliage_ = 0;     // Laubbäume ringsum 0..1
    float                nextFoliage_ = 0; // s bis zum nächsten Zählen
    float                nextBird_ = 3, nextWater_ = 0;
    // Schritte
    Walker               own_;
    std::map<uint8_t, Walker> others_;
    // Testaufnahme
    std::filesystem::path recordPath_;
    std::vector<float>    recorded_;
    float                 recordCarry_ = 0; // Bruchteil eines Frames, der noch fehlt
};
