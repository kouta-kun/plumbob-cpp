#pragma once

// InputScript.cs: one command a line, run a frame at a time. So far wait, waitfor scene, zoom, key, pan, move, moveground,
// centerground, click, rightclick, rightclicksim, rightdrag, choose, waitfor menu, neighborhood, dialog and nodialog,
// control, controls, hover, ui, shot and quit.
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
    // live is null when showing a still scene.
    Result Step(LiveController* live, LotRenderer& renderer, Base::Vector2 canvas);
    const std::optional<std::string>& Failed() const { return failed_; }
    // After "ui off" the interface is not drawn; it still takes input.
    bool HideUi() const { return hideUi_; }

private:
    struct Line {
        int Number;
        std::vector<std::string> Words;
    };

    std::vector<Line> lines_;
    std::size_t index_ = 0;
    int waitFrames_ = 0;
    int frame_ = 0;
    bool hideUi_ = false;
    int sceneDeadline_ = 0;  // non-zero while waiting for a scene
    Uint64 sceneDeadlineTime_ = 0;
    int menuDeadline_ = 0;  // non-zero while waiting for a menu
    int conditionDeadline_ = 0;  // non-zero while waiting for the map or a dialog
    std::optional<std::string> failed_;
    std::optional<Base::Vector2> dragEnd_;  // where a right drag is to be let go
};

}  // namespace SimsSDL
