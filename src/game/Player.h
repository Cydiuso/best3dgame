#pragma once

#include <cstdint>
#include <deque>
#include <span>
#include <vector>

#include "rules/PlayStyle.h"
#include "rules/PlayerMovement.h"
#include "renderer/Camera.h"

class Bindings;
class Input;
class World;
struct SideRules;

// The own player figure on the client.
// Simulates at a fixed rate (kTickRate) and interpolates for the picture in between. Online the commands are kept until
// the server acknowledges them: when a snapshot arrives, it recomputes from the server state with the commands still
// open (client-side prediction). Small deviations are smoothed out.
class Player {
public:
    // Sets state and view direction (spawn, connecting)
    void reset(const PlayerState& state, bool online);

    // Evaluate the mouse (every frame, immediately noticeable) and run the due simulation steps.
    // Returns the number of new commands.
    int update(const Input& input, const Bindings& keys, const World& world, float frameTime);

    // Reconcile with the server state after command ackSequence. teleported: the server has moved the figure (revival
    // in the camp) – then jump instead of gliding, and it does not count as a prediction error.
    void reconcile(const PlayerState& serverState, uint32_t ackSequence, const World& world, bool teleported = false);

    // Commands not yet acknowledged by the server (oldest first)
    const std::deque<PlayerCommand>& pendingCommands() const { return pending_; }

    const PlayerState& state() const { return current_; }
    // Where the figure is drawn: between the last two steps by the time since, plus what is left of a correction
    // (it glides away) - as the camera has it
    Vec3               shownFeet() const;
    // Eyes of the figure, view by the mouse. In bed the eyes lie at the head end on the pillow
    Camera             camera() const;
    // Largest deviation between prediction and server (m) – should practically be 0
    float              maxCorrection() const { return maxCorrection_; }

    // Developer option: walks in a circle by itself and jumps now and then (network tests)
    void setBot(bool bot) { bot_ = bot; }
    // How fast the mouse turns the view, horizontally and vertically (factors on kMouseSens; options "Mouse
    // horizontal/vertical")
    void setMouseSpeed(float horizontal, float vertical) { mouseX_ = horizontal, mouseY_ = vertical; }
    // Developer option --walk: walks stubbornly straight ahead (collision tests)
    void setWalk(bool walk) { walk_ = walk; }
    // Debug F4: fly (noclip) – the figure itself flies, online like normal walking (kButtonFly)
    void setFlying(bool flying) { flying_ = flying; }
    bool flying() const { return flying_; }
    // Dead: no more movement (the server ignores the keys then too)
    void setFrozen(bool frozen) { frozen_ = frozen; }
    // Obstacles for the next simulation steps (other figures, lying trunks); also apply when reconciling
    // furniture: structures that stand free; felled: Felling::felledFlags (applies until the next call – set anew every frame)
    void setObstacles(std::vector<Vec3> players, std::vector<LogCollider> logs, std::vector<BoxCollider> boxes = {},
                      std::vector<TurnedBox> furniture = {}, std::span<const uint8_t> felled = {},
                      std::span<const ShapeCollider> shapes = {}, std::span<const RoadSegment> roads = {}) {
        obstacleShapes_ = shapes;                  // shapes of the scene (fixed while it is loaded)
        obstacleRoads_ = roads;                    // roads of the scene (driving off them is slower)
        obstacleFelled_ = felled;
        obstaclePlayers_ = std::move(players);
        obstacleLogs_ = std::move(logs);
        obstacleBoxes_ = std::move(boxes);         // structures in the grid, blocks
        obstacleFurniture_ = std::move(furniture); // structures that stand free
    }
    // Other vehicles (movement Drive) where they are on the server now – like setObstacles, anew every frame
    void setVehicles(std::vector<VehicleBody> vehicles) { obstacleVehicles_ = std::move(vehicles); }
    // Tops of the crates of a map in 2D (MoveObstacles::platforms) – anew every frame
    void setPlatforms(std::vector<BoxCollider> platforms) { obstaclePlatforms_ = std::move(platforms); }
    // The ground of pixels of a map in 2D (nullptr = none); it must stay valid while it is set (Game::ground_)
    void setGround(const PixelGround* ground) { obstacleGround_ = ground; }
    // Developer option --attack: turn the view to a target (instead of by mouse)
    void setYaw(float yaw) { yaw_ = yaw; }

    // Play style side view (rules/SideScroller.h; nullptr = free in 3D): A/D or arrow keys run, Space/W jumps, the
    // mouse does not rotate. The pointer must stay valid while it is set
    // Movement of the own character (rules/PlayStyle.h): jump and run or free with factors on speed and jump
    // The style must stay valid while it is set (Game::playStyles_)
    void setStyle(const CharacterStyle& style) {
        side_ = style.sideRules();
        drive_ = style.driveRules();
        speedFactor_ = style.speed;
        jumpFactor_ = style.jump;
        staminaFactor_ = style.stamina;
        vitals_ = &style.vitals;
        walkRules_ = style.walkRules();
        if (style.actions.data() != actionLayout_) pendingTaps_ = 0;
        actionLayout_ = style.actions.data();
        actionCount_ = style.actions.size(); // its own keys (PlayerCommand::actions; Bindings::actionHeld)
    }
    // Graph of the own character (rules/CharacterGraph.h): runs in every predicted step, as on the server
    void setScript(MoveScript* script) { script_ = script; }
    // Developer option --act N: presses action N of the character once per second (tests)
    void setTestAction(int index) { testAction_ = index; }
    // Tests (--ready): press this action of the character once, as a short tap of its key
    void tapTestAction(int index) { tapAction_ = index, tapTicks_ = 3; }
    // Figure choice: predict the chosen figure (its look and its place among the figures of the project) right away
    // until the server confirms it (PlayerState::figure, ::pick)
    void setFigure(uint8_t look, uint8_t pick) {
        pendingFigure_ = look;
        pendingPick_ = pick;
        current_.figure = previous_.figure = look;
        current_.pick = previous_.pick = pick;
    }

    // Race of the figure (speed, jump power) – online the one the server names in the welcome
    void setRace(Race race) { race_ = race; }
    Race race() const { return race_; }

private:
    PlayerState               previous_, current_; // last two simulation steps
    float                     accumulator_ = 0;    // time not yet simulated
    float                     yaw_ = 0, pitch_ = 0;
    float                     mouseX_ = 1, mouseY_ = 1; // setMouseSpeed
    uint32_t                  nextSequence_ = 1;
    uint32_t                  lastAck_ = 0;
    bool                      online_ = false;
    std::deque<PlayerCommand> pending_;
    Vec3                      correction_;         // smoothly decaying offset after a correction
    float                     maxCorrection_ = 0;
    bool                      bot_ = false;
    bool                      frozen_ = false;
    bool                      walk_ = false;
    bool                      flying_ = false;
    std::vector<Vec3>         obstaclePlayers_;
    std::vector<VehicleBody>  obstacleVehicles_;
    std::vector<BoxCollider>  obstaclePlatforms_;
    const PixelGround*        obstacleGround_ = nullptr;
    std::vector<LogCollider>  obstacleLogs_;
    std::vector<BoxCollider>  obstacleBoxes_;
    std::span<const uint8_t>  obstacleFelled_;
    std::vector<TurnedBox>    obstacleFurniture_;
    std::span<const ShapeCollider> obstacleShapes_;
    std::span<const RoadSegment>   obstacleRoads_;
    const SideRules*          side_ = nullptr;
    const DriveRules*         drive_ = nullptr; // movement Drive: a vehicle
    float                     speedFactor_ = 1.0f, jumpFactor_ = 1.0f, staminaFactor_ = 1.0f;
    const VitalRules*         vitals_ = nullptr;
    const WalkRules*          walkRules_ = nullptr;
    size_t                    actionCount_ = 0;
    const CharacterAction*    actionLayout_ = nullptr;
    uint16_t                  pendingTaps_ = 0;
    MoveScript*               script_ = nullptr;
    int                       testAction_ = -1;
    int                       tapAction_ = -1, tapTicks_ = 0; // tapTestAction: commands it is still held in
    uint8_t                   pendingFigure_ = 255, pendingPick_ = 255; // chosen, not yet confirmed by the server
    uint8_t sideBotButtons() const; // --bot in the side view: runs to the right and jumps over gaps and steps
public:
    MoveObstacles             obstacles() const { // collision for the prediction (also debug view)
        return {.players = obstaclePlayers_, .vehicles = obstacleVehicles_, .logs = obstacleLogs_, .boxes = obstacleBoxes_, .felled = obstacleFelled_,
                .furniture = obstacleFurniture_, .shapes = obstacleShapes_, .platforms = obstaclePlatforms_, .ground = obstacleGround_, .speedFactor = speedFactor_,
                .jumpFactor = jumpFactor_, .staminaFactor = staminaFactor_, .vitals = vitals_, .walk = walkRules_, .side = side_, .drive = drive_, .roads = obstacleRoads_,
                .script = script_};
    }
private:
    Race                      race_ = Race::First;
};
