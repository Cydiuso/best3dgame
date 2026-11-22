#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <span>
#include <vector>

#include "models/MonsterModel.h"
#include "net/Protocol.h"
#include "renderer/MeshData.h"
#include "renderer/ModelData.h"

class World;

// Verteidigungsmodus auf dem Client: was der Server über die Partie (DefenseMsg) und die Gegner (MonstersMsg)
// schickt, fürs Bild aufbereitet. Gegner werden wie die anderen Spieler leicht in der Vergangenheit gezeigt und
// zwischen zwei bekannten Zuständen interpoliert; Hieb, Treffer und Tod erkennt der Client an Zählern und Leben.
class DefenseView {
public:
    struct Shown {
        uint16_t    id;
        MonsterKind kind;
        Vec3        feet;
        float       yaw;
        int         health, maxHealth;
        bool        alive() const { return health > 0; }
    };
    // Ereignisse für Ton und Effekte seit dem letzten takeEvents
    struct Event {
        enum class Kind { Hurt, Died, Swing } kind;
        uint16_t id;
        Vec3     at;
        int      damage = 0;
    };

    void clear();
    bool active() const { return hasState_; } // eine Verteidigungspartie läuft (DefenseMsg bekommen)

    // Liefert Meldungen (Phasenwechsel) für die Oberfläche
    void onDefense(const DefenseMsg& msg, std::vector<std::string>& notices);
    void onMonsters(const MonstersMsg& msg);
    // renderTick: Server-Tick, der gerade gezeigt wird (geschätzte Serverzeit minus Verzögerung)
    void update(float dt, std::optional<double> serverSeconds);

    const DefenseState&       state() const { return state_; }
    const std::vector<BedView>& beds() const { return beds_; }
    const BedView*            bedOf(uint8_t owner) const; // Bett dieses Spielers, nullptr ohne
    float                     secondsLeft() const { return secondsLeft_; } // läuft zwischen den Nachrichten weiter
    const std::vector<Shown>& shown() const { return shown_; }
    const Shown*              find(uint16_t id) const;
    // Eigene Axt trifft dieses Wesen (vorhergesagt, im Moment des Auftreffens): aufleuchten und zucken. Die Antwort
    // des Servers kurz danach löst beides nicht noch einmal aus
    void                      predictHit(uint16_t id);
    std::vector<Event>        takeEvents() { return std::exchange(events_, {}); }
    Vec3                      nexus(const World& world) const;
    // Seitenansicht: der Nexus (das Ziel) steht auf den Blöcken statt auf dem Gelände (Höhe in m; ohne: Gelände)
    void                      setNexusHeight(std::optional<float> y) { nexusY_ = y; }

    // Nexus, Gegner und (im Angriff) das Gegnerdorf an mesh. Betten (Decke in der Farbe des Besitzers, roster) als
    // Modell aus der Datei an models – ist das Modell nicht geladen (models = nullptr), als Ersatzmodell an mesh
    // defs: Gegnerarten des Projekts (Index = MonsterKind) – daraus das Aussehen je Gegner. models: Betten aus der
    // Datei (leer = Ersatzmodell), figures: Gegner mit eigenem Modell. eye: Kamera – Gegner weiter weg als
    // kFigureRange (game/SceneObjects.h) werden nicht gebaut (Wachen stehen über die ganze Karte verteilt)
    void appendMeshes(MeshData& mesh, std::vector<ModelInstance>* models, const World& world, uint32_t seed, float time,
                      const std::vector<PlayerInfo>& roster, std::span<const MonsterDef> defs,
                      std::vector<ModelInstance>& figures, const Vec3& eye);

private:
    struct Sample {
        uint32_t tick;
        Vec3     feet;
        float    yaw;
    };
    struct Monster {
        std::deque<Sample> samples;
        MonsterKind        kind = MonsterKind::Treant;
        MonsterPose        pose;
        int                health = 0, maxHealth = 1;
        uint8_t            swings = 0;
        bool               moving = false;
        bool               seen = true; // in der letzten MonstersMsg enthalten
        float              flash = 0;   // s: leuchtet nach einem Treffer noch so lange auf
        float              predicted = 0; // s: so lange gilt ein vorhergesagter Treffer (Server-Treffer ohne Optik)
        Vec3               lastFeet;
    };

    DefenseState                state_;
    std::vector<BedView>        beds_;
    bool                        hasState_ = false;
    std::optional<float>        nexusY_;           // Seitenansicht: Höhe des Nexus (setNexusHeight)
    float                       secondsLeft_ = -1;
    std::map<uint16_t, Monster> monsters_;
    uint32_t                    latestTick_ = 0;
    double                      renderTick_ = 0;
    std::vector<Shown>          shown_;
    std::vector<Event>          events_;
    float                       time_ = 0;
    // Dorf: einmal gebaut, solange es an derselben Stelle steht
    MeshData                    village_;
    float                       villageX_ = 1e9f, villageZ_ = 1e9f;
};
