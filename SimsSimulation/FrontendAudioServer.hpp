#pragma once

// FrontendAudioServer.cs: the audio-only server the front end uses before a lot is running.
#include <memory>
#include <optional>
#include <ostream>
#include <string>

#include "Base/Json.hpp"
#include "SimsSimulation/InputWaiter.hpp"
#include "SimsSimulation/RuntimeAdapters.hpp"

namespace SimsSimulation {

class FrontendAudioServer {
public:
    FrontendAudioServer(std::ostream& output, std::string session, std::string profile,
                        std::optional<std::string> game = std::nullopt, std::uint8_t languageCode = 1)
        : output_(output), session_(std::move(session)), profile_(std::move(profile)), game_(std::move(game)),
          languageCode_(languageCode) {}

    void Run(std::shared_ptr<LineChannel> input = nullptr);

private:
    static constexpr int UnownedAudioOwnerId = -25;

    void Handle(const std::string& line);
    void Write(const Base::Json& value);

    std::ostream& output_;
    std::string session_;
    std::string profile_;
    std::optional<std::string> game_;
    std::uint8_t languageCode_;
    std::unique_ptr<HitAudioRuntime> audio_;
    bool running_ = true;
};

}  // namespace SimsSimulation
