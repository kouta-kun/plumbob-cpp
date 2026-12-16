#pragma once

// LiveController.cs: ties the simulation to the renderer. So far it loads a house and installs the scenes the
// server sends. Animation, input, the interface and dialogs are not here yet.
#include <string>

#include "Base/Json.hpp"
#include "SimsSDL/Client/SimulationBridge.hpp"
#include "SimsSDL/LotRenderer.hpp"

namespace SimsSDL {

struct LiveOptions {
    std::string Game, Workspace, DataRoot, Profile = "player";
    int Neighborhood = 1;
    int House = 0;
    std::optional<int> Speed;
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

    LotRenderer& renderer_;
    LiveOptions options_;
    SimulationBridge bridge_;
    long long sceneRevision_ = 0;
    std::optional<std::string> failed_;
};

}  // namespace SimsSDL
