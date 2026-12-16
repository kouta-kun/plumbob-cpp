#include "SimsSDL/Client/SimulationBridge.hpp"

#include <filesystem>
#include <ostream>
#include <streambuf>
#include <utility>

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "SimsSimulation/InMemorySessionAssets.hpp"
#include "SimsSimulation/Neighborhoods.hpp"
#include "SimsSimulation/ProfileBootstrap.hpp"
#include "SimsSimulation/SimulationServer.hpp"

namespace SimsSDL {

// Collects what the server writes, one message a line.
class SimulationBridge::LineSink : public std::streambuf {
public:
    std::vector<std::string> Take() {
        std::lock_guard lock(sync_);
        return std::exchange(lines_, {});
    }
    void Add(std::string line) {
        std::lock_guard lock(sync_);
        lines_.push_back(std::move(line));
    }

protected:
    int_type overflow(int_type value) override {
        if (value != traits_type::eof()) Append(std::string_view(reinterpret_cast<const char*>(&value), 1));
        return traits_type::not_eof(value);
    }
    std::streamsize xsputn(const char* text, std::streamsize count) override {
        Append(std::string_view(text, static_cast<std::size_t>(count)));
        return count;
    }

private:
    void Append(std::string_view text) {
        for (std::size_t end = text.find('\n'); end != std::string_view::npos; end = text.find('\n')) {
            partial_.append(text.substr(0, end));
            Add(std::exchange(partial_, {}));
            text.remove_prefix(end + 1);
        }
        partial_.append(text);
    }

    std::string partial_;  // touched by the server thread only
    std::mutex sync_;
    std::vector<std::string> lines_;
};

SimulationBridge::SimulationBridge(std::string workspace, std::string dataRoot, std::string profileId,
                                   int neighborhood)
    : workspace_(std::move(workspace)),
      dataRoot_(std::move(dataRoot)),
      profileId_(std::move(profileId)),
      neighborhood_(neighborhood) {
    SimsSimulation::ProfileBootstrap::ValidateProfileId(profileId_);
    session_ = dataRoot_ + "/runtime/sessions/" + Base::NewGuidN();
}

SimulationBridge::~SimulationBridge() { Close(); }

void SimulationBridge::Start(const std::string& game, int house) {
    Close();
    std::filesystem::create_directories(session_);
    SimsSimulation::InMemorySessionAssets::EnableRoot(session_);
    input_ = std::make_shared<SimsSimulation::LineChannel>();
    sink_ = std::make_unique<LineSink>();
    thread_ = std::thread([this, game, house, input = input_] {
        try {
            const auto profile = dataRoot_ + "/runtime/profiles/" + profileId_;
            SimsSimulation::Neighborhoods::SetCurrent(neighborhood_);
            SimsSimulation::ProfileBootstrap::EnsureNeighborhoodImported(game, profile, neighborhood_);
            if (!Base::FileExists(SimsSimulation::Neighborhoods::UserData(profile) + "/Neighborhood.iff"))
                throw Base::InvalidOperationException("Neighborhood " + std::to_string(neighborhood_) +
                                                      " is not installed in this profile");

            std::ostream output(sink_.get());
            auto server = SimsSimulation::SimulationServer::Load(game, session_, profile,
                                                                 static_cast<std::int16_t>(house), output, 1, game);
            // Animation frames are not drawn yet, so none are asked for. The sink also keeps them out of the
            // message stream.
            server->DirectAnimationSink = [](const auto&) {};
            server->DirectAnimationReady = [] { return false; };
            server->Run(input);
        } catch (const std::exception& error) {
            sink_->Add(Base::Json::Object({{"type", "error"}, {"error", std::string(error.what())}}).ToString());
        }
        input->Complete();
    });
}

std::string SimulationBridge::Send(const std::string& operation, Base::Json parameters) {
    auto id = std::to_string(++sequence_);
    parameters.Set("op", operation);
    parameters.Set("id", id);
    unsent_.push_back(parameters.ToString());
    Flush();
    return id;
}

void SimulationBridge::Flush() {
    while (input_ && !unsent_.empty() && input_->TryWrite(unsent_.front())) unsent_.pop_front();
}

std::vector<Base::Json> SimulationBridge::Poll() {
    Flush();
    std::vector<Base::Json> messages;
    if (sink_)
        for (const auto& line : sink_->Take()) messages.push_back(Base::Json::Parse(line));
    return messages;
}

void SimulationBridge::Close() {
    if (!thread_.joinable()) return;
    Send("quit");
    Flush();
    input_->Complete();
    thread_.join();
    unsent_.clear();
    input_.reset();
    SimsSimulation::InMemorySessionAssets::DisableAndClearRoot(session_);
    std::error_code ignored;
    std::filesystem::remove_all(session_, ignored);
}

}  // namespace SimsSDL
