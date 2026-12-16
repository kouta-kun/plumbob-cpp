#pragma once

// InputScript.cs: one command a line, run a frame at a time. So far wait, waitfor scene, zoom, ui, shot and quit.
#include <optional>
#include <string>
#include <vector>

#include "SimsSDL/LiveController.hpp"
#include "SimsSDL/LotRenderer.hpp"

namespace SimsSDL {

class InputScript {
public:
    explicit InputScript(const std::string& path);

    struct Result {
        std::optional<std::string> Shot;  // a picture to take of this frame
        bool Quit = false;
    };
    Result Step(const LiveController& live, LotRenderer& renderer);
    const std::optional<std::string>& Failed() const { return failed_; }

private:
    struct Line {
        int Number;
        std::vector<std::string> Words;
    };

    std::vector<Line> lines_;
    std::size_t index_ = 0;
    int waitFrames_ = 0;
    int frame_ = 0;
    int sceneDeadline_ = 0;  // non-zero while waiting for a scene
    Uint64 sceneDeadlineTime_ = 0;
    std::optional<std::string> failed_;
};

}  // namespace SimsSDL
