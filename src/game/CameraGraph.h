#pragma once

#include <string_view>
#include <vector>

#include "logic/LogicProgram.h"
#include "math/Random.h"
#include "renderer/Camera.h"
#include "rules/PlayStyle.h"

// The graphs of the camera runes (rules/PlayStyle.h CameraStyle::graph), executed on the client: before every picture
// the graph of the own camera runs (event "Every frame") and may set position, angles and view angle itself ("Set
// camera") – from the camera its view gives, from the figure, the time and its own variables. Signals of the rules of
// the match ("Signal to the camera" -> SignalMsg) arrive as the event "Signal arrives": that is how a project makes its
// own shake, a zoom when aiming, a camera on rails.
//
// Performance: one compiled program per camera rune (LogicProgram.h), the one of the own camera runs once per frame –
// a few dozen instructions without memory allocation (stats() counts; the game names the cost at the end of a test
// run). Nothing here touches the game state: the graph only reads what the client knows anyway.
class CameraGraphs : public LogicHost {
public:
    // What the graph can ask for in this frame
    struct Frame {
        Camera view;        // the camera the view of the rune gives (first person, third person, from the side)
        Vec3   feet, eyes;  // own figure (m)
        float  yaw = 0, pitch = 0; // where the player looks (radians)
        Vec3   velocity;    // m/s
        float  speed = 0;   // m/s on the ground plane
        bool   onGround = true;
        int    health = 0, maxHealth = 1;
        float  seconds = 0; // since the last frame
        double time = 0;    // s since the start
        // The actions of the own character and which of them are held (bit = index), as in PlayerCommand::actions
        std::span<const CharacterAction> actions;
        ActionBits actionsHeld = 0;
        uint8_t powers = 0; // of the own figure (PlayerState::powers)
    };

    // Compiles the graphs of all cameras of the match (index = PlayerState::camera); errors go into the log and leave
    // that camera without a graph
    void load(const PlayStyles& styles);
    void clear() { vms_.clear(); }
    void setTemplates(const std::shared_ptr<const TemplateTable>& templates); // LogicVm::setTemplates, of all of them
    // Runs the graph of this camera for the frame; true = it set the camera (camera then holds it)
    bool run(uint8_t index, const Frame& frame, Camera& camera);
    // A signal of the rules: to the graph of this camera (event "Signal arrives")
    void signal(uint8_t index, std::string_view name, float number);
    bool hasGraph(uint8_t index) const { return index < vms_.size() && !vms_[index].program().entries.empty(); }
    LogicVm::Stats stats() const; // of all graphs together

    void logicCall(LogicFn fn, const double* in, double* out, std::span<const std::string> texts) override;

private:
    std::vector<LogicVm> vms_;
    const Frame*         frame_ = nullptr; // while a graph runs
    Camera               result_;
    bool                 set_ = false;
    Random               rng_{0xCA3E7Au};
};
