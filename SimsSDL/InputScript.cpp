#include "SimsSDL/InputScript.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <sstream>

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"

namespace SimsSDL {

InputScript::InputScript(const std::string& path) {
    const auto bytes = Base::ReadAllBytes(path);
    std::istringstream text(std::string(bytes.begin(), bytes.end()));
    std::string line;
    for (int number = 1; std::getline(text, line); number++) {
        std::istringstream code(line.substr(0, line.find('#')));
        Line parsed{number, {}};
        for (std::string word; code >> word;) parsed.Words.push_back(std::move(word));
        if (!parsed.Words.empty()) lines_.push_back(std::move(parsed));
    }
}

InputScript::Result InputScript::Step(const LiveController& live, LotRenderer& renderer) {
    frame_++;
    if (waitFrames_ > 0) {
        waitFrames_--;
        return {};
    }
    const auto fail = [&](const std::string& message) {
        failed_ = message;
        std::fprintf(stderr, "script: %s\n", message.c_str());
        return Result{std::nullopt, true};
    };
    if (sceneDeadline_ != 0) {
        if (live.SceneReady())
            sceneDeadline_ = 0;
        else if (frame_ >= sceneDeadline_ && SDL_GetTicks() >= sceneDeadlineTime_)
            return fail("waitfor scene timed out");
        else
            return {};
    }

    while (index_ < lines_.size()) {
        const auto& [number, words] = lines_[index_++];
        const auto& command = words[0];
        auto argument = words.size() > 1 ? words[1] : std::string();
        const auto whole = [&](std::size_t at, int fallback) {
            if (words.size() <= at) return fallback;
            try {
                return std::stoi(words[at]);
            } catch (const std::exception&) {
                return fallback;
            }
        };

        if (command == "wait") {
            waitFrames_ = whole(1, 1);
            return {};
        }
        if (command == "waitfor" && argument == "scene") {
            const int frames = whole(2, 1800);
            sceneDeadline_ = frame_ + frames;
            sceneDeadlineTime_ = SDL_GetTicks() + static_cast<Uint64>(std::max(1, frames)) * 1000 / 60;
            return {};
        }
        if (command == "zoom") {
            std::transform(argument.begin(), argument.end(), argument.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            auto zoom = renderer.Zoom();
            if (argument == "farthest") zoom = LotZoom::Farthest;
            else if (argument == "far") zoom = LotZoom::Far;
            else if (argument == "medium") zoom = LotZoom::Medium;
            else if (argument == "near") zoom = LotZoom::Near;
            else if (argument == "closer" || argument == "3x") zoom = LotZoom::Closer;
            else if (argument == "closest" || argument == "4x") zoom = LotZoom::Closest;
            renderer.SetZoom(zoom);
            waitFrames_ = 5;
            return {};
        }
        if (command == "ui") continue;  // there is no interface to hide yet
        if (command == "shot") return {argument, false};
        if (command == "quit") return {std::nullopt, true};
        return fail("line " + std::to_string(number) + ": unknown command " + command);
    }
    return {};
}

}  // namespace SimsSDL
