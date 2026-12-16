#pragma once

// LiveController.cs: ties the simulation to the renderer. So far it loads a house and passes on the scenes and
// animation frames the server sends. Input, the interface and dialogs are not here yet.
#include <string>
#include <unordered_set>

#include "Base/Json.hpp"
#include "SimsSDL/Client/SimulationBridge.hpp"
#include "SimsSDL/LotRenderer.hpp"

namespace SimsSDL {

struct LiveOptions {
    std::string Game, Workspace, DataRoot, Profile = "player";
    int Neighborhood = 1;
    int House = 0;
    std::optional<int> Speed;
    bool AnswerDialogs = false;  // press the first button of every dialog
};

class LiveController {
public:
    LiveController(LotRenderer& renderer, const LiveOptions& options);

    // Handles what the simulation has sent. Call once a frame.
    void Tick();
    bool SceneReady() const { return sceneRevision_ > 0; }
    // Set when the simulation cannot go on.
    const std::optional<std::string>& Failed() const { return failed_; }

private:
    void SimulationEvent(const Base::Json& message);
    void AnswerDialog(const Base::Json& state);

    LotRenderer& renderer_;
    LiveOptions options_;
    SimulationBridge bridge_;
    long long sceneRevision_ = 0;
    std::unordered_set<std::string> answeredDialogs_;
    std::optional<std::string> failed_;
};

}  // namespace SimsSDL
