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
    if (auto frame = bridge_.TakeAnimation()) renderer_.QueueAnimation(std::move(*frame));
}

void LiveController::AnswerDialog(const Base::Json& state) {
    const auto* dialogs = state.Find("dialogs");
    if (!options_.AnswerDialogs || !dialogs || !dialogs->IsArray() || dialogs->Items().empty()) return;
    const auto& first = dialogs->Items().front();
    const auto token = Text(first, "token");
    if (token.empty() || !answeredDialogs_.insert(token).second) return;
    // The first button answers 0 in every kind of dialog. Kind 10 is the phone book, which wants a choice.
    const auto* kind = first.Find("kind");
    const bool phoneBook = kind && kind->TryInt32() == 10;
    bridge_.Send("dialogResponse", Base::Json::Object(
                                       {{"token", token}, {"code", 0}, {"text", phoneBook ? "-1" : ""}}));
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

    const auto* accepted = message.Find("ok");
    if (options_.Speed && Text(message, "operation") == "dialogResponse" && accepted &&
        accepted->kind() == Base::Json::Kind::True)
        bridge_.Send("speed", Base::Json::Object({{"value", *options_.Speed}}));

    for (const char* name : {"state", "result"})
        if (const auto* state = message.Find(name); state && state->IsObject()) AnswerDialog(*state);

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
    renderer_.SetSceneRevision(revision);
    if (revision > 0) bridge_.Send("sceneAck", Base::Json::Object({{"revision", revision}}));
}

}  // namespace SimsSDL
