#include "SimsSDL/LiveController.hpp"

#include <cstdio>

namespace SimsSDL {

namespace {

std::string Text(const Base::Json& message, const char* name) {
    const auto* value = message.Find(name);
    return value && value->IsString() ? value->GetString() : std::string();
}

}  // namespace

LiveController::LiveController(LotRenderer& renderer, const LiveOptions& options)
    : renderer_(renderer),
      options_(options),
      bridge_(options.Workspace, options.DataRoot, options.Profile, options.Neighborhood) {
    renderer_.LiveMode = true;
    bridge_.Start(options_.Game, options_.House);
}

void LiveController::Tick() {
    for (const auto& message : bridge_.Poll()) SimulationEvent(message);
}

void LiveController::SimulationEvent(const Base::Json& message) {
    const auto type = Text(message, "type");
    if (type == "error") {
        failed_ = Text(message, "error");
        std::fprintf(stderr, "host error: %s\n", failed_->c_str());
        return;
    }
    if (type == "hello") {
        bridge_.Send("audio", Base::Json::Object({{"enabled", false}}));
        bridge_.Send("stream", Base::Json::Object({{"enabled", true}}));
        if (options_.Speed) bridge_.Send("speed", Base::Json::Object({{"value", *options_.Speed}}));
    }
    if (const auto* ok = message.Find("ok"); ok && ok->kind() == Base::Json::Kind::False)
        std::fprintf(stderr, "%s failed: %s\n", Text(message, "operation").c_str(), Text(message, "error").c_str());

    const auto scene = Text(message, "scene");
    if (scene.empty()) return;
    const auto* number = message.Find("revision");
    const long long revision = number ? number->TryInt64().value_or(0) : 0;
    if (revision < sceneRevision_) return;
    if (message.Find("cutawayBase")) {
        // TryApplyCutawayDelta comes with the camera controls.
        std::fprintf(stderr, "scene %lld: cutaway changes are not applied yet\n", revision);
        return;
    }
    try {
        renderer_.LoadScene(scene);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "scene %lld: %s\n", revision, error.what());
        return;
    }
    sceneRevision_ = revision;
    if (revision > 0) bridge_.Send("sceneAck", Base::Json::Object({{"revision", revision}}));
}

}  // namespace SimsSDL
