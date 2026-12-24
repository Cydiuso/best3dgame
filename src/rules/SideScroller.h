#pragma once

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "math/Math.h"
#include "rules/Race.h"

class Terrain;
class PixelGround;
struct BoxCollider;

// Play style "side view" (jump-and-run as in old 2D games): the figures only move in a vertical plane (x to the right,
// y up, z fixed = laneZ), the camera looks from the side. A character rune chooses it (rules/PlayStyle.h
// CharacterStyle); server and clients compute with the same rules (simulatePlayer gets them via MoveObstacles::side),
// the clients download them with the content from the server (net/Content.h).
//
// The movement follows what has proven itself in good 2D platformers (among others Maddy Thorson, "Celeste &
// Forgiveness"; GMTK "Platformer Toolkit"):
// - Speed: very short acceleration on the ground (almost immediately full speed, fast braking and turning), somewhat
// more sluggish in the air – you steer during the jump too.
// - Jump from height and duration to the apex (gravity and initial velocity follow from them), not the other way round:
// so you set what the level needs.
// - Variable jump height: releasing the key cuts the rise (short tap = small hop).
// - Half gravity at the apex while the key is held (more time to aim), afterwards you fall faster than you rose
// (fallGravity) – the jump feels snappy instead of floaty. Fall limit against tunneling.
// - Leniency: "coyote time" (shortly after the edge you may still jump), jump buffer (pressed shortly before landing =
// jump on landing), corner correction (whoever grazes a corner with the head is pushed past it; whoever just misses an
// edge is lifted up).
struct SideRules {
    float laneZ = 0.0f;           // m: plane in which the game is played
    float runSpeed = 7.5f;        // m/s
    float groundAccel = 70.0f;    // m/s² on the ground (full speed after ~0.1 s)
    float groundBrake = 90.0f;    // m/s² when releasing or turning
    float airControl = 0.65f;     // share of it in the air
    float jumpHeight = 3.1f;      // m with the key held (one 2 m block with room to spare, two not)
    float jumpSeconds = 0.36f;    // s to the apex
    float fallGravity = 1.6f;     // factor on gravity when falling
    float jumpCut = 0.45f;        // remaining rising speed when releasing the key
    float maxFall = 24.0f;        // m/s
    float coyoteSeconds = 0.1f;   // the jump still works this long after the edge
    float bufferSeconds = 0.12f;  // the key press counts this long before landing
    float abyss = 1.5f;           // m: whoever falls deeper has fallen off (logic event)
    float crouchHeight = 1.25f;   // m: the body while crouching (key down, on the ground); 0 = it cannot crouch
    float crawlSpeed = 2.0f;      // m/s: top speed while crouching
    float attackDamage = 0;       // health points a blow ahead takes from an enemy (key "attack"); 0 = no blow
    float attackReach = 1.4f;     // m ahead of the middle of the body that a blow reaches (plus the enemy's radius)
    float attackSeconds = 0.4f;   // s at least between two blows
    float attackPush = 0.5f;      // m an enemy a blow hits slides back (it stops patrolling meanwhile); 0 = none
    float attackDig = 0;          // m a blow digs into a ground of pixels: ahead a passage as tall as the figure from
                                  // its front this far, crouching a shaft this deep below the feet; 0 = it digs nothing
    // Touching an enemy (Server::updateSideGame decides, the prediction follows its state)
    float stomp = 1;              // 1 = a touch from above defeats it and the figure bounces off; 0 = it hurts like any other
    float stompBounce = 0.8f;     // share of the take-off speed of a jump after that (key held: as high as it carries)
    float touchProtect = 1.2f;    // s no hit counts after an enemy has hurt the figure

    // Whether the key "attack" strikes: a blow that hurts or digs - crouching only one that digs into a ground
    bool canStrike(bool crouched, bool ground) const {
        return crouched ? attackDig > 0 && ground : attackDamage > 0 || (attackDig > 0 && ground);
    }
    // Where a blow digs (server: PixelGround::dig; client: what it shows of the blow): a line and a radius in m. Standing
    // a passage ahead, its bottom on the feet (the pixels the figure stands on stay) and a pixel higher than the body
    // (tall, m), so it walks through at once; crouching a shaft below the feet a little wider than the body
    struct DigStroke {
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0, radius = 0;
    };
    DigStroke digStroke(const Vec3& feet, float facing, float tall, bool crouched) const;
    float gravity() const { return 2.0f * jumpHeight / (jumpSeconds * jumpSeconds); } // m/s² while rising
    float jumpSpeed() const { return 2.0f * jumpHeight / jumpSeconds; }               // m/s at take-off
};

// Adjustable rules (editor: number fields; file: "rule KEY VALUE")
struct SideField {
    const char*       key;  // in the file, e.g. "jump_height"
    const char*       name; // displayed
    float SideRules::* member;
    float             min, max;
    const char*       unit;
    const char*       help;
    bool              flag = false; // on or off (1 or 0; the editor shows a check box)
};
std::span<const SideField> sideFields();

// Play style of older projects (project.txt "play side|standard", "rule KEY VALUE"): loading makes it runes of the
// kinds Character and Camera (rules/PlayStyle.h, logic/Project.cpp migratePlayStyle)
struct PlayRules {
    bool      sideView = false;
    SideRules side;
};
// Take over one line (already split into words); false = does not belong to the rules
bool      parsePlayRulesLine(const std::vector<std::string>& words, PlayRules& rules);

// What a player's figure is (PlayerState::figure): an upright figure put together from building blocks (its FigureShape:
// rules/Race.h, models/PlayerModel) or the sprout (models/SproutModel, cel shading). What an upright one looks like and
// what a figure can do is the data of a project (FigureDef below). This value is part of the player state, so every
// client draws the same one
constexpr int     kSideFigures = 2;
constexpr uint8_t kFigurePerson = 0;
constexpr uint8_t kFigureSprout = 1;
// Vehicles (the look for the movement Drive, rules/PlayStyle.h; models/PlayerModel appendVehicleModel): a closed car,
// and an open kart with one of the figures above at the wheel - kFigureKart + that figure. A kart is smaller and
// nimbler than the car (vehicleRules)
constexpr uint8_t kFigureCar = 5;
constexpr uint8_t kFigureKart = 16; // 16, 17: kart with the driver 0..kSideFigures-1
constexpr uint8_t kNoFigure = 255; // none chosen yet: like the race
constexpr bool    isKart(uint8_t figure) { return figure >= kFigureKart && figure < kFigureKart + kSideFigures; }
constexpr uint8_t kartDriver(uint8_t figure) { return (uint8_t)(figure - kFigureKart); } // (only for a kart)
constexpr bool    isVehicleFigure(uint8_t figure) { return figure == kFigureCar || isKart(figure); }
// A figure of its own (not that of the race)
constexpr bool isFixedFigure(uint8_t figure) { return figure < kSideFigures || isVehicleFigure(figure); }

// A figure players may choose (a character with "figure choice": rules/PlayStyle.h figureChoices): a template of the
// base type "figure" of the project (logic/Project.cpp figureCatalogOf) - a name, a few words, what it is and what it
// looks like (or a picture in 2D). The engine has no figures of its own: a project without such templates offers no choice.
// A figure is only a look: every figure plays by the rules of its character. The place of the template among the
// figures of the project is part of the player state (PlayerState::pick), so every client shows the same; how the
// choice is shown is the project's (a screen rune: nodes "Figure to choose", "Choose a figure")
struct FigureDef {
    std::string name, description; // data of the project (not translated)
    std::string picture;           // a map in 2D: an image of the project instead of the built-in look (four frames)
    uint8_t     look = kFigurePerson; // what it is: an upright figure, the sprout, kFigureCar or kFigureKart + driver
    FigureShape shape;             // what the upright figure (or the driver of a kart) looks like
};
constexpr int     kMaxFigures = 32;  // (more templates of the base type "figure" are left out)
constexpr uint8_t kNoPick = 255;     // PlayerState::pick: no figure chosen (the neutral values)
struct FigureCatalog {
    std::vector<FigureDef> figures;          // in the order of the templates
    std::vector<uint8_t>   walking, driving; // places of the figures with a look of a figure / of a vehicle
};
// The catalog the current thread computes with (the server thread: its project; the game: the content of its server),
// set like useRaces (rules/Race.h). Empty (nullptr): the project has no figures
void                 useFigures(std::shared_ptr<const FigureCatalog> catalog);
const FigureCatalog* figureCatalog();
// The figure at this place of the current catalog; the neutral values for kNoPick or a place it does not have
const FigureDef&     figureDef(uint8_t pick);
// Figure someone plays with (PlayerState::figure): the chosen one, otherwise the upright one of their race
constexpr uint8_t figureOf(uint8_t figure) { return isFixedFigure(figure) ? figure : kFigurePerson; }
// ... and what it looks like as an upright figure (or as the driver of a kart): the shape of the figure chosen
// (PlayerState::pick), otherwise that of the race; kFigurePerson without a choice is the neutral figure
const FigureShape& figureShape(uint8_t figure, uint8_t pick, Race race);

// Powers of a figure (PlayerState::powers, granted by the logic – e.g. when picking something up – for a time or
// until it takes them). They are part of the state, so the prediction moves by them like the server and every client
// sees them at every figure. In the nodes "Give power" and "Player has the power" they are numbered from 1
enum SidePower : uint8_t {
    kPowerDoubleJump = 1 << 0, // 1: side view – a second jump in the air
    kPowerBoost      = 1 << 1, // 2: a vehicle is faster and pushes harder (DriveRules::boostSpeed, boostPush)
    kPowerSpin       = 1 << 2, // 3: a vehicle spins out – it turns on the spot, does not steer and loses its speed
    kPowerHold       = 1 << 3, // 4: the figure does not move by its keys (the countdown before a start)
    kPowerShield     = 1 << 4, // 5: no effect on the movement – a sign the rules ask for (and others see: a ring of light)
};
constexpr int kPowerCount = 5;

// Height a figure stands on at x: top edge of the highest box under (x, z) that is not higher than maxY, otherwise the
// terrain (and the ground of pixels, if the map has one). For start points, enemies and goal of a map in 2D
float standHeight(std::span<const BoxCollider> boxes, const Terrain& terrain, float x, float z, float maxY,
                  const PixelGround* ground = nullptr);
