#pragma once

#include "effects/TorchFire.h"

#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "models/PlayerModel.h"
#include "net/Protocol.h"
#include "renderer/MeshData.h"

// Die anderen Spieler auf dem Server, wie dieser Client sie sieht.
// Snapshots kommen mit ~30 Hz und unregelmäßig an. Gezeichnet wird daher leicht in der Vergangenheit
// (kInterpolationDelay) und zwischen zwei bekannten Zuständen interpoliert – das sieht flüssig aus,
// auch wenn einzelne Pakete fehlen.
class RemotePlayers {
public:
    struct Shown {
        uint8_t     id;
        std::string name;
        uint32_t    color; // sRGB 0xRRGGBB
        Vec3        feet;  // interpolierte Position
        Faction     faction;
        Race        race;
        int         health, maxHealth; // Lebenspunkte (vom Server), 0 = tot
        bool        lying = false;     // liegt im Bett (Kopf in Richtung yaw)
        float       yaw = 0;
    };

    // Ein anderer Spieler hat zum Hieb ausgeholt (für den Ton)
    struct Swing {
        uint8_t id;
        float   seconds; // Dauer des Hiebs (Tempo der Ausrüstung)
    };

    void clear();
    void setLocalId(uint8_t id) { localId_ = id; }

    void onSnapshot(const SnapshotMsg& snapshot);
    // Geschätzte Serverzeit in s (aus dem Server-Tick); gleich bei allen Clients. nullopt vor dem ersten Snapshot
    std::optional<double> serverSeconds() const {
        return timeSynced_ ? std::optional<double>(serverTime_ / kTickRate) : std::nullopt;
    }
    // Getroffen: Figur zuckt kurz zurück (reine Optik)
    void startHurt(uint8_t id);
    // Angezeigte (interpolierte) Position eines Spielers; nullptr, wenn er gerade nicht zu sehen ist
    const Shown* find(uint8_t id) const;
    // Liefert Beitritte/Abgänge als Meldungstexte
    void onPlayerList(const PlayerListMsg& list, std::vector<std::string>& events);

    // Zeit voranschreiben, Zustände interpolieren, Animation
    void update(float frameTime);

    // Figuren der lebenden Spieler (Tote verschwinden bis zur Wiederbelebung)
    // Figuren an mesh; wer eine Fackel trägt, landet mit der Lage der Flamme in torches (falls angegeben)
    // toon: Seitenansicht – dort zeigt jeder die gewählte Figur (PlayerState::figure); der Sprößling kommt in dieses
    // Mesh (Cel-Shading). nullptr = Rasse wie gespeichert
    void appendMeshes(MeshData& mesh, std::vector<TorchFlame>* torches = nullptr, MeshData* toon = nullptr) const;

    const std::vector<Shown>&      shown() const { return shown_; }
    // Seit dem letzten Aufruf begonnene Hiebe (leert die Liste)
    std::vector<Swing>             takeSwings() { return std::exchange(swings_, {}); }
    const std::vector<PlayerInfo>& roster() const { return roster_; } // alle inkl. eigenem Spieler

private:
    struct Sample {
        uint32_t    tick;
        PlayerState state;
    };
    struct Remote {
        std::deque<Sample> samples;
        PlayerState        current;
        PlayerAnimation    animation;
        bool               valid = false;
        uint8_t            chops = 0; // zuletzt gesehener Hiebzähler (neuer Wert -> Hieb abspielen)
        uint8_t            lives = 0; // Wiederbelebungen: neuer Wert -> ins Lager springen statt gleiten
        int                health = 0;
        float              flash = 0; // s: leuchtet nach einem Treffer noch so lange auf
    };

    uint8_t                   localId_ = 255;
    std::map<uint8_t, Remote> remotes_;
    std::vector<PlayerInfo>   roster_;
    bool                      hasRoster_ = false;
    double                    serverTime_ = 0; // geschätzter aktueller Server-Tick
    bool                      timeSynced_ = false;
    uint32_t                  latestTick_ = 0;
    std::vector<Shown>        shown_;
    std::vector<Swing>        swings_;
};
