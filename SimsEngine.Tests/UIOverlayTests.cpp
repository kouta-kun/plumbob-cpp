#include <doctest.h>

#include <string>
#include <vector>

#include "SimsSDL/UI/UIOverlay.hpp"

using namespace SimsSDL;

namespace {

struct Box : UIOverlay {
    Box(std::string name, CGRect rect, std::vector<std::string>& log) : Name(std::move(name)), Rect(rect), Log(log) {}
    std::string Name;
    CGRect Rect;
    std::vector<std::string>& Log;
    bool Blocks = false, Keeps = false;
    UILayers* DetachFrom = nullptr;

    void Draw(const UIFrame&, std::vector<UIDraw>&) override { Log.push_back("draw " + Name); }
    bool Covers(const UIFrame& frame, CGPoint point) const override { return Rect.Contains(frame.Local(point)); }
    bool Modal() const override { return Blocks; }
    bool Press(const UIFrame&, CGPoint) override {
        Log.push_back("press " + Name);
        if (DetachFrom) DetachFrom->Detach(*this);
        return Keeps;
    }
    void Release(const UIFrame&, CGPoint) override { Log.push_back("release " + Name); }
};

}  // namespace

TEST_SUITE("UILayers") {
    TEST_CASE("layers draw upwards and take input from the top") {
        std::vector<std::string> log;
        UILayers layers;
        layers.Frame = {{200, 200}, 2, 0};
        Box dialog("dialog", {0, 0, 10, 10}, log), panel("panel", {0, 0, 50, 50}, log);
        layers.Attach(UILayer::Dialog, dialog);
        layers.Attach(UILayer::Panel, panel);
        std::vector<UIDraw> draws;
        layers.Draw(draws);
        CHECK(log == std::vector<std::string>{"draw panel", "draw dialog"});

        log.clear();
        CHECK(layers.Press({5, 5}));  // logical 2.5
        CHECK(layers.Press({40, 40}));
        CHECK_FALSE(layers.Press({150, 150}));
        CHECK(log == std::vector<std::string>{"press dialog", "press panel"});

        dialog.Blocks = true;
        log.clear();
        CHECK(layers.Press({150, 150}));
        CHECK(log == std::vector<std::string>{"press dialog"});
    }

    TEST_CASE("a kept press gets the release, unless the overlay has gone") {
        std::vector<std::string> log;
        UILayers layers;
        layers.Frame = {{200, 200}, 1, 0};
        Box box("box", {0, 0, 10, 10}, log);
        box.Keeps = true;
        layers.Attach(UILayer::Panel, box);
        CHECK(layers.Press({1, 1}));
        CHECK(layers.Captured());
        CHECK(layers.Release({100, 100}));
        CHECK_FALSE(layers.Release({1, 1}));
        CHECK(log == std::vector<std::string>{"press box", "release box"});

        box.DetachFrom = &layers;
        CHECK(layers.Press({1, 1}));
        CHECK_FALSE(layers.Captured());
        CHECK_FALSE(layers.Press({1, 1}));
    }
}
