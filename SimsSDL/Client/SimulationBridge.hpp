#pragma once

// SimulationBridge.cs: runs the simulation server on its own thread and passes protocol messages both ways. The
// C# posts to the main thread; here the main thread polls. Content mounting, packs, the external server, frontend
// audio and the appearance and neighborhood exports are not ported.
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "Base/Json.hpp"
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
    void Close();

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
};

}  // namespace SimsSDL
