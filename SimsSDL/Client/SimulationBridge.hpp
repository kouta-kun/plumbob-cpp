#pragma once

// SimulationBridge.cs: runs the simulation server on its own thread and passes protocol messages both ways. The
// C# posts to the main thread; here the main thread polls. Content mounting, packs, the external server, frontend
// audio and the appearance and neighborhood exports are not ported.
#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "Base/Json.hpp"
#include "SimsSDL/Core/SceneAnimation.hpp"
#include "SimsSimulation/InputWaiter.hpp"

namespace SimsSDL {

class SimulationBridge {
public:
    SimulationBridge(std::string workspace, std::string dataRoot, std::string profileId = "player",
                     int neighborhood = 1);
    ~SimulationBridge();
    SimulationBridge(const SimulationBridge&) = delete;
    SimulationBridge& operator=(const SimulationBridge&) = delete;

    // Returns at once; the lot loads on the server thread and announces itself with a "hello" message. A failure
    // arrives as an "error" message.
    void Start(const std::string& game, int house);
    // Queues a request and returns its id. `parameters` is an object or null.
    std::string Send(const std::string& operation, Base::Json parameters = Base::Json::Object());
    // The messages received since the last call. Also hands over requests that did not fit the server's queue.
    std::vector<Base::Json> Poll();
    // The newest animation frame not yet taken. The server sends the next one once this one is taken, or after a
    // quarter of a second.
    std::optional<SceneAnimation> TakeAnimation();
    void Close();
    // The directory the server writes its files to (the C# Session): scene, images, cas-preview/preview.json.
    const std::string& Session() const { return session_; }

private:
    class LineSink;

    void Flush();

    std::string workspace_, dataRoot_, profileId_, session_;
    int neighborhood_;
    long long sequence_ = 0;
    std::shared_ptr<SimsSimulation::LineChannel> input_;
    std::deque<std::string> unsent_;
    std::unique_ptr<LineSink> sink_;
    std::thread thread_;
    std::mutex animationSync_;
    std::optional<SceneAnimation> animation_;
    std::chrono::steady_clock::time_point animationSent_{};
    bool animationWaiting_ = false;
};

}  // namespace SimsSDL
