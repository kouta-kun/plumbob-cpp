#pragma once

// OriginalMessageDialogLayout.cs: where everything goes in a message dialog. No drawing.
#include <string>
#include <string_view>
#include <vector>

#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"
#include "SimsSDL/Core/GeometryAndJsonPrimitives.hpp"

namespace SimsSDL::OriginalMessageDialogLayout {

inline constexpr double Border = 12;
inline constexpr double Margin = 9;
inline constexpr double Pad = Border + Margin;
inline constexpr double ImageGap = 18;
inline constexpr double TitleGap = 18;
inline constexpr double ButtonHeight = 33;
inline constexpr double MinButtonWidth = 100;
inline constexpr double ButtonLabelPadding = 44;
inline constexpr double ButtonReserveSpacing = 30;
inline constexpr double InputHeight = 28;
inline constexpr double ProgressBarHeight = 20;
inline constexpr int ScrollbarReservedWidth = 20;
inline constexpr double TargetAspect = 2.0;

struct WrappedLine {
    std::string Text;
    bool Side = false;
    friend bool operator==(const WrappedLine&, const WrappedLine&) = default;
};

struct Input {
    CGSize Viewport;
    std::string TitleText;
    CGSize TitleSize;
    int TitleLineHeight = 0;
    std::string MessageText;
    const SimsBitmapFont* BodyFont = nullptr;  // required
    CGSize ImageFrame{};
    std::vector<double> ButtonLabelWidths{};
    bool HasTextInput = false;
    bool HasTutorialCloseBox = false;
    CGSize TutorialCloseBoxSize{12, 11};
    bool HasProgressBar = false;
};

// Rects are in viewport coordinates, except that a centred dialog may stick out of a small viewport.
struct Result {
    CGRect Rect;
    double BodySpan = 0, MinBodySpan = 0, MaxBodySpan = 0;
    bool HasImage = false;
    double ImageColumn = 0;
    CGRect ImageRect;
    CGPoint TitleOrigin;
    double BodyTopInset = 0;
    CGRect BodyRect;
    int SideLineLimit = 0;
    bool NeedsScrollbar = false;
    int EffectiveFullWrap = 0, EffectiveSideWrap = 0, EffectiveSideLimit = 0;
    std::vector<WrappedLine> Lines;
    CGRect InputRect;
    std::vector<CGRect> ButtonRects;
    CGRect TutorialCloseBoxRect;
    friend bool operator==(const Result&, const Result&) = default;
};

int NearestExclusionLines(int pixels, int lineHeight);
std::vector<WrappedLine> FlowWrappedLines(std::string_view text, const SimsBitmapFont& font, int sideWidth,
                                          int fullWidth, int sideLineLimit);
Result Solve(const Input& input);

}  // namespace SimsSDL::OriginalMessageDialogLayout
