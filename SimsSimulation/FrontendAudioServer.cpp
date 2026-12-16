#include "SimsSimulation/FrontendAudioServer.hpp"

#include <chrono>
#include <cmath>
#include <iostream>

#include "Base/Exceptions.hpp"
#include "Base/Path.hpp"
#include "SimsSimulation/ServerRequest.hpp"

namespace SimsSimulation {

using Base::Json;

void FrontendAudioServer::Run(std::shared_ptr<LineChannel> input) {
    audio_ = std::make_unique<HitAudioRuntime>(Base::Path::Combine(session_, "audio"), profile_,
                                               [this](const Json& value) { Write(value); }, game_);
    Write(Json::Object({{"type", "hello"},
                        {"protocolVersion", 1},
                        {"mode", "frontendAudio"},
                        {"architecture", Request::Architecture()},
                        {"languageCode", static_cast<int>(languageCode_)},
                        {"commands", Json::Array({"audio", "audioEvent", "audioStopOwner", "audioEnded", "audioState",
                                                  "audioVolume", "quit"})}}));
    if (!input) input = LineChannel::FromStandardInput();
    const auto start = std::chrono::steady_clock::now();
    const auto elapsed = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(); };
    auto nextTick = elapsed();
    while (running_) {
        while (auto line = input->TryRead()) Handle(*line);
        if (input->Completed()) break;
        const auto now = elapsed();
        if (now >= nextTick) {
            audio_->Tick();
            nextTick += 1.0 / 60;
            if (now - nextTick > 0.25) nextTick = now;
        }
        const auto waitMs = static_cast<int>(std::ceil((nextTick - elapsed()) * 1000.0));
        if (waitMs > 0 && !input->HasLine()) input->Wait(waitMs);
    }
    audio_->Dispose();
    Write(Json::Object({{"type", "stopped"}}));
}

void FrontendAudioServer::Handle(const std::string& line) {
    Json id;
    Json operation;
    try {
        const auto request = Json::Parse(line);
        if (const auto* requestId = request.Find("id")) id = Request::ToText(*requestId);
        const auto op = Request::Required(request, "op").TryString();
        if (op) operation = *op;
        Json result;
        const auto name = op.value_or("");
        if (name == "audio") {
            audio_->Enable(Request::Required(request, "enabled").GetBoolean());
            result = Json::Object({{"enabled", audio_->Enabled()}});
        } else if (name == "audioEvent") {
            std::optional<int> owner;
            if (const auto* value = request.Find("ownerID")) owner = Request::Int16(*value);
            if (owner && *owner != UnownedAudioOwnerId && *owner != HitAudioRuntime::NeighborhoodOwnerID)
                throw Base::ArgumentException("Invalid audio owner");
            result = Json::Object(
                {{"played", audio_->Play(Request::Required(request, "name").GetString(), owner)}});
        } else if (name == "audioStopOwner") {
            const auto stopOwner = Request::Int16(Request::Required(request, "ownerID"));
            if (stopOwner != UnownedAudioOwnerId && stopOwner != HitAudioRuntime::NeighborhoodOwnerID)
                throw Base::ArgumentException("Invalid external audio owner");
            audio_->RemoveOwner(stopOwner);
            result = Json::Object({{"removed", true}});
        } else if (name == "audioVolume") {
            audio_->SetVolume(Request::Required(request, "group").GetString(),
                              Request::Single(Request::Required(request, "volume")));
            result = audio_->State();
        } else if (name == "audioState") {
            result = audio_->State();
        } else if (name == "audioEnded") {
            audio_->End(Request::Int64(Request::Required(request, "voice")));
            result = Json::Object({{"accepted", true}});
        } else if (name == "quit") {
            running_ = false;
            result = Json::Object({{"stopping", true}});
        } else {
            throw Base::ArgumentException("Unsupported frontend audio request");
        }
        Write(Json::Object({{"type", "response"}, {"id", id}, {"operation", operation}, {"ok", true}, {"result", result}}));
    } catch (const Base::Exception& error) {
        std::cerr << error.what() << "\n";
        Write(Json::Object(
            {{"type", "response"}, {"id", id}, {"operation", operation}, {"ok", false}, {"error", error.what()}}));
    }
}

void FrontendAudioServer::Write(const Json& value) {
    output_ << value.ToString() << "\n";
    output_.flush();
}

}  // namespace SimsSimulation
