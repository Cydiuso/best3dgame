#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "rules/PlayerMovement.h" // LogCollider
#include "rules/Race.h"
#include "world/Trees.h"
#include "math/Math.h"

class World;

// Bäumefällen: Regeln und Zustand der Bäume – gemeinsam für Server und Spiel.
//
// Jeder Baum steht oder ist gefällt (dann bleibt ein Stumpf, und nach kRegrowSeconds wächst er nach).
// Jeder Axthieb zieht dem Baum Hiebpunkte ab (je nach Rasse, siehe RaceDef::chopPower); er fällt, sobald
// treeToughness() erreicht ist – für Menschen und Elfen nach hitsToFell() Hieben. Wer den letzten Hieb führt,
// bekommt woodFromTree() Holz.
// Online führt nur der Server die Hiebe aus (chop) und verteilt den Zustand (ForestMsg); die Clients halten
// eine Kopie (applyRemote). Im lokalen Spiel ist das Spiel selbst die Autorität.
// Stümpfe behalten die Kollision des Stamms (World::resolveCollision).
//
// Physik eines gefällten Baums: er kippt als starrer Stab um die Schnittfläche, bis Stamm oder Krone auf das Gelände
// treffen (der Landewinkel hängt vom Hang ab). Diese Fallkurve ist eine Funktion der Zeit seit dem Fällen (fallTilt) –
// Server, Vorhersage und Darstellung rechnen gleich, Krone und Stamm fallen zusammen. Beim ersten Aufschlag
// (impactSeconds) trennen sie sich: Äste und Laub federn entlang der Kurve aus und bleiben ohne Kollision liegen; der
// Stamm allein wird ein starrer Körper (world/LogPhysics.h, Jolt) – prallt auf, rollt den Hang hinab, stößt an Bäume,
// Stümpfe, Felsen und Bauteile. Diese Physik rechnet nur die Autorität (Server bzw. lokales Spiel) und trägt die Lage
// ein (setLogPose); Clients bekommen sie über LogsMsg und gleiten hin (approachLogPoses). Der liegende Stamm ist ein
// Hindernis für die Bewegung (logs() -> MoveObstacles) und bleibt kLogSeconds.

constexpr float  kChopReach = 2.0f;       // m von der Körpermitte bis zur Stammoberfläche (so weit reicht die Axt im Bild)
constexpr float  kChopAim = 0.6f;         // Bogenmaß: so weit darf der Stamm neben der Blickrichtung liegen
constexpr float  kChopInterval = 0.7f;    // s pro Axthieb (Dauer der Animation)
constexpr float  kChopImpact = 0.34f;     // s nach Beginn des Hiebs trifft die Axt
constexpr double kRegrowSeconds = 15 * 60; // s, bis an einem Stumpf wieder ein Baum steht
constexpr double kHitMemorySeconds = 60;  // s ohne Hieb, dann ist der Baum wieder "heil"
constexpr float  kStumpHeight = 0.45f;    // m bei Baumgröße 1, Höhe der Schnittfläche über dem Fußpunkt
constexpr double kLogSeconds = 60;        // s, so lange liegt ein gefällter Stamm (Hindernis), dann verschwindet er
constexpr int    kLogChops = 3;           // Hiebe, bis ein liegender Stamm zerhackt ist (verschwindet sofort, Scheite fallen)
// Holzscheite: beim Zerhacken fallen billetCount() Scheite neben den Stamm und bleiben kBilletSeconds liegen. Man hebt
// sie einzeln auf (E) – sie geben das meiste Holz des Baums, das Fällen selbst nur wenig. Wo ein Scheit liegt, folgt
// aus Baum, Fallrichtung und Nummer (billetSpot): übers Netz geht je Stamm nur, welche noch da sind (8 Bits)
constexpr int    kMaxChopBillets = 8;        // Scheite 0..7: vom Zerhacken des Stamms
constexpr int    kCrownBilletFirst = 8;      // Scheite 8..9: aus der Krone, die beim Aufschlag zerfällt
constexpr int    kMaxBillets = 10;
constexpr int    kWoodPerBillet = 1;
constexpr double kBilletSeconds = 5 * 60;  // s, dann verschwinden liegen gebliebene Scheite
constexpr float  kBilletFlight = 0.9f;     // s fliegen die Scheite aus dem Stamm, bevor sie liegen
constexpr float  kBilletReach = 2.4f;      // m von den Füßen zum Scheit (wie Sammeln mit der Hand)
// Bäume treffen Bäume: ein fallender Stamm (Fallkurve) oder ein rollender (Physik) gibt einem stehenden Baum Hiebpunkte
// nach der Wucht des Stoßes (Bewegungsenergie in J). Reicht das, fällt er in Stoßrichtung mit (Domino); sonst bleibt der
// fallende Stamm an ihm hängen
constexpr float  kTrunkColliderHeight = 8.0f; // m: so hoch hat ein stehender Stamm Kollision (darüber trifft kein Stamm)
constexpr float  kJoulesPerChopPoint = 350.0f; // J Stoßenergie je Hiebpunkt (ein Axthieb = kChopPowerNormal Punkte)
constexpr float  kMinHitSpeed = 1.5f;        // m/s: langsamer rollende Stämme schaden nicht
constexpr float  kKnockHeadStart = 0.6f;     // s: ein umgestoßener Baum beginnt so weit in seiner Fallkurve (Schwung)
constexpr int    kMaxFallHits = 4;           // so viele Bäume trifft ein fallender Stamm höchstens
constexpr float  kHangStep = 1.7f / 255.0f;  // Bogenmaß: Auflösung des Hängewinkels im Netz (Fall::hang)

// Winkel (Bogenmaß, 0 = steht), bei dem ein Baum in Richtung fallYaw auf dem Gelände aufschlägt
float landingTilt(const World& world, const Tree& tree, float fallYaw);
// Neigung seconds nach dem Fällen; landed = liegt schon (nach Aufschlag und Zurückfedern); speed = Winkelgeschwindigkeit
// (Bogenmaß/s); impact = hat den Boden schon einmal berührt
float fallTilt(const Tree& tree, float landing, float seconds, bool* landed = nullptr, float* speed = nullptr,
               bool* impact = nullptr);

// Lage eines gefällten Stamms: Mitte der Schnittfläche (sein unteres Ende, m) und Drehung gegenüber dem stehenden Baum
// (Identität = steht; die Längsachse ist dann die Hochachse)
struct LogPose {
    Vec3 base{};
    Quat turn{};
};
// Feste Maße des Stamms (Physik und Kollision): Länge ab der Schnittfläche und Radien unten und oben (m)
struct LogShape {
    float length, bottomRadius, topRadius;
};
LogShape logShape(const Tree& tree);
// Mitte der Schnittfläche des stehenden Baums
Vec3 logPivot(const Tree& tree);
// Fester Teil des Stamms über der Schnittfläche als Punktkette (krumm wie im Modell), gegenüber logPivot und in der
// Lage des stehenden Baums – mit LogPose gedreht und verschoben ergibt sich der liegende Stamm
void logLocalPath(const World& world, const Tree& tree, std::vector<TrunkPoint>& out);
// Drehung für das Kippen um tilt (Bogenmaß) in Richtung yaw (wie ein Blickwinkel)
Quat tiltTurn(float tilt, float yaw);

int hitsToFell(const Tree& tree);    // 4..9 normale Hiebe, nach Größe und Art
int treeToughness(const Tree& tree); // Hiebpunkte bis zum Fallen (hitsToFell * kChopPowerNormal)
// Hiebe, die ein Spieler dieser Rasse noch braucht, wenn der Baum schon damage Hiebpunkte abbekommen hat
int hitsLeft(const Tree& tree, int damage, Race race);
int woodFromTree(const Tree& tree, Race race); // fürs Fällen: 1, Menschen eins mehr (das meiste geben die Scheite)
int billetCount(const Tree& tree);             // 4..8 Scheite je zerhacktem Stamm, nach Größe
int crownBilletCount(const Tree& tree);        // 1..2 Scheite aus der Krone, nach Größe
Vec3 billetHalf(const Tree& tree);             // halbe Kantenlängen eines Scheits (m; x = Länge)
// Wo ein Scheit entsteht (Physik übernimmt ab da): Lage seiner Mitte, Geschwindigkeit (m/s), Drehung
struct BilletStart {
    Vec3 pos, velocity;
    Quat turn;
};
// Ruheplatz von Scheit index eines Stamms, der beim Zerhacken mit dem unteren Ende bei (originX, originZ) in Richtung
// yaw lag (Boden, Drehung um die Hochachse)
struct BilletSpot {
    Vec3  pos;
    float yaw;
};
BilletSpot billetSpot(const World& world, int tree, float yaw, float originX, float originZ, int index);

// Abstand von der Körpermitte bis zur Stammoberfläche (waagrecht)
float chopDistance(const Tree& tree, const Vec3& feet);

class Forest {
public:
    void   reset(size_t treeCount);
    size_t size() const { return trees_.size(); }

    // Je Baum 1 = gefällt (für MoveObstacles::felled: vom gefällten bleibt nur der Stumpf als Hindernis)
    std::span<const uint8_t> felledFlags() const { return felledFlags_; }
    bool  standing(int tree) const { return valid(tree) && !trees_[(size_t)tree].felled; }
    int   damage(int tree) const { return valid(tree) ? trees_[(size_t)tree].damage : 0; } // Hiebpunkte
    // Zähler, der sich bei jeder Änderung erhöht
    uint32_t revision() const { return revision_; }

    // Stehender Baum vor dem Spieler in Reichweite (der, auf den der Blick am genauesten zeigt); -1 wenn keiner
    int findTarget(const World& world, const Vec3& feet, float yaw) const;
    // Liegender Stamm vor dem Spieler in Reichweite (Index des Baums); -1 wenn keiner
    int findLog(const World& world, const Vec3& feet, float yaw, double now) const;
    // Abstand von der Körpermitte bis zur Oberfläche des liegenden Stamms (waagrecht); sehr groß, wenn keiner liegt
    float logDistance(const World& world, int tree, const Vec3& feet, double now) const;
    // Liegt der Stamm dieses Baums gerade am Boden (aufgeschlagen, noch nicht verschwunden oder zerhackt)?
    bool hasLog(int tree, double now) const;
    // Fester Teil des liegenden Stamms (ohne Krone) als eine gerade Kapsel von unten bis oben; false, wenn keiner liegt
    bool logCapsule(const World& world, int tree, double now, LogCollider& out) const;
    // Derselbe Stamm als Kette von Kapseln entlang der krummen Mittellinie (angehängt an out); false, wenn keiner liegt
    bool logSegments(const World& world, int tree, double now, std::vector<LogCollider>& out) const;

    // --- Autorität (Server bzw. lokales Spiel) ---
    // Ein Axthieb eines Spielers dieser Rasse auf einen stehenden Baum. Liefert true, wenn er damit fällt;
    // fallYaw = Fallrichtung (wie die Blickrichtung des Spielers, also vom Spieler weg).
    bool chop(const World& world, int tree, double now, float fallYaw, Race race);
    // Ein Stoß (fallender oder rollender Stamm) auf einen stehenden Baum: damage Hiebpunkte; fällt er davon, kippt er
    // in Richtung pushYaw (mit Schwung, kKnockHeadStart). Liefert true, wenn er damit fällt
    bool hitTree(const World& world, int tree, int damage, float pushYaw, double now);
    // Geplante Treffer fallender Stämme ausführen, deren Zeit gekommen ist (je Tick); true, wenn sich etwas geändert hat
    bool applyFallHits(const World& world, double now);
    // Hat der fallende Baum faller diesen Baum schon getroffen (bzw. wird ihn treffen)? Die Physik zählt ihn dann
    // nicht noch einmal
    bool fallHits(int faller, int tree) const;
    // Seit dem letzten Aufruf durch Stöße gefällte Bäume (lokales Spiel: Fallanimation starten)
    void takeKnocked(std::vector<uint16_t>& out) { out.swap(knocked_); knocked_.clear(); }
    // Ein Hieb auf den liegenden Stamm; liefert true, wenn er damit zerhackt ist (dann verschwindet er sofort und
    // billetCount() Scheite liegen daneben)
    bool chopLog(const World& world, int tree, double now);

    // --- Holzscheite ---
    struct BilletPile {
        uint16_t tree;
        uint8_t  direction;    // Richtung des Stamms beim Zerhacken wie Fall::direction (daraus folgen die Plätze)
        uint16_t mask;         // Bit i: Scheit i liegt noch (0..7 vom Zerhacken, 8..9 aus der Krone)
        int16_t  dx = 0, dz = 0; // unteres Ende des Stamms gegenüber dem Fußpunkt des Baums (kBilletOriginStep m)
    };
    static constexpr float kBilletOriginStep = 0.05f; // m
    uint16_t billets(int tree) const { return valid(tree) ? trees_[(size_t)tree].billets : 0; }
    // Wo Scheit index entsteht (aus Baum, Fall bzw. Lage des Stamms beim Zerhacken – überall gleich)
    BilletStart billetStart(const World& world, int tree, int index) const;
    // Lage eines Scheits (Physik bzw. Server); false, solange keine bekannt ist
    bool billetPose(int tree, int index, LogPose& out) const;
    void setBilletPose(int tree, int index, const LogPose& pose);            // Autorität
    void setBilletPoseTarget(int tree, int index, const LogPose& pose);      // Client (LogsMsg)
    // Autorität beim Aufschlag: die Krone zerfällt in crownBilletCount Scheite
    void spawnCrownBillets(const World& world, int tree, double now);
    // Platz von Scheit index dieses Baums (wo sein Stamm beim Zerhacken lag)
    BilletSpot billetSpotOf(const World& world, int tree, int index) const;
    float      billetYawOf(int tree) const { return valid(tree) ? trees_[(size_t)tree].billetYaw : 0.0f; }
    Vec3       billetOrigin(const World& world, int tree) const; // unteres Ende des Stamms beim Zerhacken (Boden)
    // Seit wann die Scheite dieses Baums da sind (s; zum Zeichnen erst nach dem Flug)
    double  billetsSince(int tree) const { return valid(tree) ? trees_[(size_t)tree].billetsSince : 0.0; }
    void    piles(std::vector<BilletPile>& out) const; // alle Stämme mit Scheiten
    // Nächstes Scheit vor dem Spieler in Reichweite: Baum (oder -1) und Nummer
    int     findBillet(const World& world, const Vec3& feet, float yaw, int& index) const;
    // Autorität: Scheit aufheben; false, wenn es nicht (mehr) da ist
    bool    takeBillet(int tree, int index);
    // Nachwachsen, alte Hiebe vergessen; liefert true, wenn sich etwas geändert hat
    bool update(double now);
    // Gefällte Bäume mit verbleibender Zeit bis zum Nachwachsen (zum Speichern)
    struct FelledTree {
        int    tree;
        double regrowIn; // s
    };
    std::vector<FelledTree> felledTrees(double now) const;
    void                    restoreFelled(int tree, double regrowIn, double now);

    // --- Abgleich übers Netz ---
    struct Damage {
        uint16_t tree;
        uint8_t  damage; // Hiebpunkte
    };
    struct Fall {
        uint16_t tree;
        uint8_t  direction; // 0..255 = 0..2π
        uint8_t  age;       // Viertelsekunden seit dem Fällen (höchstens kLogSeconds)
        uint8_t  hang = 0;  // > 0: hängt an einem Baum, Landewinkel = hang * kHangStep (sonst aus dem Gelände)
    };
    // Gefällte Bäume (aufsteigend), angeschlagene Bäume, in den letzten Sekunden gefällte (mit Richtung)
    void exportState(double now, std::vector<uint16_t>& felled, std::vector<Damage>& damaged, std::vector<Fall>& falls,
                     std::vector<BilletPile>& billets) const;
    // Übernimmt den Serverstand für die Bäume first..end-1 (Client); falls = Fallrichtung und Alter der liegenden
    // Stämme
    void applyRemote(const World& world, double now, size_t first, size_t end, std::span<const uint16_t> felled,
                     std::span<const Damage> damaged, std::span<const Fall> falls, std::span<const BilletPile> billets);

    // --- Physik gefällter Bäume ---
    // Fallrichtung (gerundet wie im Netz) und Zeit seit dem Fällen; false, wenn der Fall unbekannt ist (z. B. vor
    // langer Zeit gefällt)
    bool fallOf(int tree, double now, float& yaw, float& landing, double& seconds) const;
    // Liegende Stämme als Hindernisse für die Bewegung (ab dem Aufschlag bis kLogSeconds)
    void logs(const World& world, double now, std::vector<LogCollider>& out) const;
    // Zeit vom Fällen bis zum ersten Aufschlag (ab da ist der Stamm frei); 0, wenn kein Fall bekannt
    float impactSeconds(int tree) const { return valid(tree) ? trees_[(size_t)tree].impactSeconds : 0.0f; }
    // Lage des Stamms nach der Fallkurve (Krone und Stamm bis zum Aufschlag)
    LogPose curvePose(const World& world, int tree, double now) const;
    // Lage des freien Stamms (nach dem Aufschlag, von der Physik bzw. vom Server); false, solange keine bekannt ist
    bool logPose(int tree, LogPose& out) const;
    // Autorität (Physik): Lage setzen. Client: Ziel aus LogsMsg, approachLogPoses gleitet hin (Pakete kommen 20/s)
    void setLogPose(int tree, const LogPose& pose);
    void setLogPoseTarget(const World& world, int tree, const LogPose& pose, double now);
    void approachLogPoses(float dt);
    // Stämme, die liegen (für LogsMsg und die Physik): Bäume mit Fall, nach dem Aufschlag, vor kLogSeconds
    void lyingLogs(double now, std::vector<uint16_t>& out) const;
    // Fallrichtung eines gerade gefällten Baums (aus exportState/ForestMsg)
    static float fallYawFromByte(uint8_t direction) { return (float)direction * (2.0f * kPi / 256.0f); }
    static uint8_t fallYawToByte(float yaw);

private:
    struct Life {
        bool   felled = false;
        int    damage = 0;  // Hiebpunkte seit dem letzten Fällen
        double since = 0;   // Zeit des letzten Hiebs bzw. des Fällens
        float  fallYaw = 0;
        float  landing = 0; // Landewinkel (Bogenmaß)
        float  fallSeconds = 0; // Dauer des Falls bis zum Liegen
        bool   hasFall = false; // Fallrichtung und -zeit bekannt (sonst kein liegender Stamm)
        float  impactSeconds = 0; // Dauer bis zum ersten Aufschlag (ab da ist der Stamm frei)
        int    logChops = 0;    // Hiebe auf den liegenden Stamm (Autorität)
        uint16_t billets = 0;   // Bit i: Scheit i liegt noch
        double billetsSince = 0; // Zeit des Zerhackens
        float  billetYaw = 0;   // Richtung des Stamms beim Zerhacken
        float  billetDX = 0, billetDZ = 0; // sein unteres Ende gegenüber dem Fußpunkt des Baums (m)
        bool   hasPose = false; // Lage des freien Stamms bekannt
        LogPose pose;           // gezeigt und für die Kollision
        LogPose target;         // Client: zuletzt vom Server
        uint16_t billetPosed = 0; // Bit i: Lage von Scheit i bekannt
        LogPose billetPose[kMaxBillets];
        LogPose billetTarget[kMaxBillets];
        // Autorität: Bäume, die dieser fallende Stamm trifft (Zeit seit dem Fällen, Hiebpunkte, Stoßrichtung)
        struct FallHit {
            uint16_t tree;
            float    at;
            int      damage;
            float    yaw;
        };
        FallHit hits[kMaxFallHits];
        uint8_t hitCount = 0, hitsApplied = 0;
        uint8_t hang = 0; // wie Fall::hang
    };
    LogPose poseOrCurve(const World& world, int tree) const; // Lage des Stamms, sonst am Landewinkel
    void startFall(const World& world, int tree, float fallYaw, double since, uint8_t hang = 0);
    void fallTimes(const World& world, int tree); // Aufschlag und Liegen aus der Fallkurve
    void planFallHits(const World& world, int tree);
    void fell(const World& world, int tree, float fallYaw, double since); // Autorität: fällt jetzt
    bool valid(int tree) const { return tree >= 0 && tree < (int)trees_.size(); }

    std::vector<Life> trees_;
    std::vector<uint8_t> felledFlags_;
    void syncFlags() {
        felledFlags_.resize(trees_.size());
        for (size_t i = 0; i < trees_.size(); ++i) felledFlags_[i] = trees_[i].felled ? 1 : 0;
    }
    uint32_t          revision_ = 0;
    std::vector<uint16_t> falling_; // Autorität: Bäume mit noch nicht ausgeführten Treffern
    std::vector<uint16_t> knocked_;
};
