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

namespace {

// The keys a script can name.
SDL_Keycode KeyNamed(std::string name) {
    std::transform(name.begin(), name.end(), name.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (name == "space") return SDLK_SPACE;
    if (name == "tab") return SDLK_TAB;
    if (name == "enter") return SDLK_RETURN;
    if (name == "escape") return SDLK_ESCAPE;
    if (name == "home") return SDLK_HOME;
    if (name == "end") return SDLK_END;
    if (name == "pageup") return SDLK_PAGEUP;
    if (name == "pagedown") return SDLK_PAGEDOWN;
    if (name == "left") return SDLK_LEFT;
    if (name == "right") return SDLK_RIGHT;
    if (name == "delete") return SDLK_DELETE;
    if (name == "backspace") return SDLK_BACKSPACE;
    if (name == "f1") return SDLK_F1;
    if (name == "f2") return SDLK_F2;
    if (name == "f3") return SDLK_F3;
    return name.size() == 1 ? static_cast<SDL_Keycode>(static_cast<unsigned char>(name[0])) : SDLK_UNKNOWN;
}

// An exact label, else one that contains the text; for hover, one that ends with it comes first.
std::optional<CGRect> FindControl(const std::vector<std::pair<std::string, CGRect>>& controls,
                                  const std::string& needle, bool suffix) {
    const auto lower = [](std::string text) {
        std::transform(text.begin(), text.end(), text.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    };
    const auto wanted = lower(needle);
    if (wanted.empty()) return std::nullopt;
    for (const auto& [label, rect] : controls)
        if (suffix ? lower(label).ends_with(wanted) : lower(label) == wanted) return rect;
    for (const auto& [label, rect] : controls)
        if (lower(label).find(wanted) != std::string::npos) return rect;
    return std::nullopt;
}

}  // namespace

InputScript::Result InputScript::Step(LiveController* live, LotRenderer& renderer, Base::Vector2 canvas) {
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
    if (conditionDeadline_ != 0) {
        const bool holds = live && (condition_ == "menu"              ? live->MenuOpen()
                                    : condition_ == "catalog"         ? live->ScriptCatalogReady()
                                    : condition_ == "placement"       ? live->ScriptPlacementChecked()
                                    : condition_ == "placement valid" ? live->ScriptPlacementValid()
                                    : condition_ == "popup"           ? live->ScriptCardOpen()
                                    : condition_ == "noheld"          ? !live->Selection().Target()
                                    : condition_ == "household"       ? live->ScriptHouseholdCreationShown()
                                    : condition_ == "outfits"         ? live->ScriptOutfitPickerShown()
                                    : condition_ == "built"
                                        ? live->ScriptSceneRevision() > revisionBefore_
                                                                      : live->ScriptBuildCursorShown());
        if (holds)
            conditionDeadline_ = 0;
        else if (frame_ >= conditionDeadline_)
            return fail("waitfor " + condition_ + " timed out");
        else
            return {};
    }
    if (sceneDeadline_ != 0) {
        if (live ? live->SceneReady() : renderer.Scene() != nullptr)
            sceneDeadline_ = 0;
        else if (frame_ >= sceneDeadline_ && SDL_GetTicks() >= sceneDeadlineTime_)
            return fail("waitfor scene timed out");
        else
            return {};
    }

    if (dragEnd_ && live) {
        live->RightUp(*dragEnd_);
        dragEnd_.reset();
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
        if (live && command == "waitfor" && (argument == "neighborhood" || argument == "dialog" || argument == "nodialog")) {
            const bool holds = argument == "neighborhood" ? live->OnNeighborhoodScreen()
                               : argument == "dialog"     ? live->DialogUp()
                                                          : !live->DialogUp();
            if (holds) {
                mapDeadline_ = 0;
                continue;
            }
            if (mapDeadline_ == 0) mapDeadline_ = frame_ + whole(2, 1800);
            if (frame_ >= mapDeadline_) return fail("waitfor " + argument + " timed out");
            index_--;  // asked again next frame
            return {};
        }
        if (command == "waitfor" &&
            (argument == "menu" || argument == "catalog" || argument == "placement" || argument == "cursor" ||
             argument == "popup" || argument == "noheld" || argument == "built" || argument == "household" || argument == "outfits")) {
            condition_ = argument;
            std::size_t at = 2;
            if (argument == "placement" && words.size() > 2 && words[2] == "valid") {
                condition_ += " valid";
                at = 3;
            }
            conditionDeadline_ = frame_ + whole(at, argument == "menu" ? 600 : 1800);
            return {};
        }
        if (live && (command == "catalogitem" || command == "clickobject")) {
            std::string needle = argument;
            for (std::size_t at = 2; at < words.size(); at++) needle += " " + words[at];
            revisionBefore_ = live->ScriptSceneRevision();
            if (command == "catalogitem") {
                const auto at = live->PointOnCatalogItem(needle);
                if (!at) return fail("line " + std::to_string(number) + ": no catalog item " + needle);
                live->Hover(*at);
                live->Press(*at);
                live->Release(*at);
                if (!live->ScriptHolding())
                    return fail("line " + std::to_string(number) + ": catalog item " + needle + " not held");
            } else {
                const auto at = live->PointOnObject(needle);
                if (!at) return fail("line " + std::to_string(number) + ": object " + needle + " is not on screen");
                std::fprintf(stderr, "script: object %s at %d,%d\n", needle.c_str(), static_cast<int>(at->X),
                             static_cast<int>(at->Y));
                live->Hover(*at);
                live->Press(*at);
                live->Release(*at);
            }
            waitFrames_ = 1;
            return {};
        }
        // hold ctrl|shift|alt ... | none: the keys that the build tools read.
        if (live && command == "hold") {
            bool ctrl = false, alt = false, shift = false;
            for (std::size_t at = 1; at < words.size(); at++) {
                if (words[at] == "ctrl") ctrl = true;
                else if (words[at] == "alt") alt = true;
                else if (words[at] == "shift") shift = true;
                else if (words[at] != "none") return fail("line " + std::to_string(number) + ": hold needs ctrl, shift, alt or none");
            }
            live->ScriptDeleteModifier = ctrl || alt;
            live->ScriptShiftModifier = shift;
            continue;
        }
        if (live && command == "buildcursor") {
            if (words.size() < 3) return fail("line " + std::to_string(number) + ": buildcursor needs x y");
            LiveController::BuildCursorKey key;
            key.Guid = 0x439;  // the wall tool
            key.X = whole(1, 0);
            key.Y = whole(2, 0);
            key.Graphic = whole(3, 0);
            live->ShowBuildCursor(key);
            continue;
        }
        if (live && command == "choose") {
            std::string label = argument;
            for (std::size_t at = 2; at < words.size(); at++) label += " " + words[at];
            const auto at = live->PointOnMenuEntry(label);
            if (!at) {
                std::string available;
                for (const auto& name : live->MenuLabels()) available += " [" + name + "]";
                return fail("line " + std::to_string(number) + ": no pie entry " + label + "; available:" + available);
            }
            live->Hover(*at);
            live->Press(*at);
            live->Release(*at);
            waitFrames_ = 1;
            return {};
        }
        // control and hover take the name of a button or a part of it.
        if (live && (command == "control" || command == "hover")) {
            std::string needle = argument;
            for (std::size_t at = 2; at < words.size(); at++) needle += " " + words[at];
            const auto found = FindControl(live->ScriptControls(), needle, command == "hover");
            if (!found) return fail("line " + std::to_string(number) + ": no control " + needle);
            const Base::Vector2 at{static_cast<float>(found->MidX()), static_cast<float>(found->MidY())};
            live->Hover(at);
            if (command == "control") {
                live->Press(at);
                live->Release(at);
            }
            waitFrames_ = 1;
            return {};
        }
        // type sends text as typed characters (the household creation fields).
        if (live && command == "type") {
            std::string text = argument;
            for (std::size_t at = 2; at < words.size(); at++) text += " " + words[at];
            live->TextInput(text);
            waitFrames_ = 1;
            return {};
        }
        if (live && command == "controls") {
            for (const auto& [label, rect] : live->ScriptControls())
                std::fprintf(stderr, "control: %s at %d,%d\n", label.c_str(), static_cast<int>(rect.MidX()),
                             static_cast<int>(rect.MidY()));
            continue;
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
        if (command == "ui") {
            std::transform(argument.begin(), argument.end(), argument.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            hideUi_ = argument == "off";
            continue;
        }

        const auto number_ = [&](std::size_t at) -> std::optional<float> {
            if (words.size() <= at) return std::nullopt;
            try {
                return std::stof(words[at]);
            } catch (const std::exception&) {
                return std::nullopt;
            }
        };
        const auto bad = [&](const char* why) {
            return fail("line " + std::to_string(number) + ": " + command + " " + why);
        };
        if (live && command == "key") {
            const auto key = KeyNamed(argument);
            if (key == SDLK_UNKNOWN) return bad("does not know that key");
            live->HandleKeyDown(key, false);
            waitFrames_ = 1;
            return {};
        }
        if (live && command == "rightclicksim") {
            const int index = whole(1, -1);
            const auto& ids = live->SimIDs();
            if (index < 0 || index >= static_cast<int>(ids.size())) return bad("has no such Sim");
            const auto at = live->PointOnSim(ids[static_cast<std::size_t>(index)]);
            if (!at) return bad("cannot see that Sim");
            live->Hover(*at);
            live->RightDown(*at);
            dragEnd_ = *at;
            waitFrames_ = 1;
            return {};
        }
        if (command == "pan" || command == "move" || command == "click" || command == "rightclick" || command == "moveground" ||
            command == "centerground" || command == "rightdrag" || command == "drag" ||
            command == "press" || command == "dragmove" || command == "release") {
            const auto x = number_(1), y = number_(2);
            if (!x || !y) return bad("needs two numbers");
            if (command == "pan") {
                renderer.SetPan(renderer.Pan() + Base::Vector2{*x, *y});
                return {};
            }
            if (!live) return bad("needs a house");
            Base::Vector2 at{*x, *y};
            if (command == "moveground" || command == "centerground") {
                const auto tileX = static_cast<int>(*x), tileY = static_cast<int>(*y);
                const auto point = command == "moveground" ? renderer.TileCentre(tileX, tileY, canvas)
                                                           : renderer.CentreGroundTile(tileX, tileY, canvas);
                if (!point) return bad("cannot see that tile");
                at = *point;
            }
            if (command == "dragmove") {  // with the left button still held after press
                live->Drag(at);
                return {};
            }
            if (command == "release") {
                live->Release(at);
                return {};
            }
            live->Hover(at);
            revisionBefore_ = live->ScriptSceneRevision();
            if (command == "press") {
                live->Press(at);
            } else if (command == "click") {
                live->Press(at);
                live->Release(at);
            } else if (command == "drag") {
                const auto toX = number_(3), toY = number_(4);
                if (!toX || !toY) return bad("needs x y x2 y2");
                live->Press(at);
                live->Drag({*toX, *toY});
                live->Release({*toX, *toY});
            } else if (command == "rightclick") {
                live->RightDown(at);
                dragEnd_ = at;
            } else if (command == "rightdrag") {
                const auto toX = number_(3), toY = number_(4);
                if (!toX || !toY) return bad("needs x y x2 y2");
                live->RightDown(at);
                live->RightMove({*toX, *toY});
                dragEnd_ = Base::Vector2{*toX, *toY};
                waitFrames_ = 5;
                return {};
            }
            waitFrames_ = 1;
            return {};
        }
        if (command == "shot") return {argument, false};
        if (command == "quit") return {std::nullopt, true};
        return fail("line " + std::to_string(number) + ": unknown command " + command);
    }
    return {};
}

}  // namespace SimsSDL
