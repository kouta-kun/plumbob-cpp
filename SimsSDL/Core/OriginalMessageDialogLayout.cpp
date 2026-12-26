// OriginalMessageDialogLayout.cs
#include "SimsSDL/Core/OriginalMessageDialogLayout.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "Base/Text.hpp"

namespace SimsSDL::OriginalMessageDialogLayout {

int NearestExclusionLines(int pixels, int lineHeight) {
    if (pixels <= 0 || lineHeight <= 0) return 0;
    int lines = pixels / lineHeight;
    if ((lines + 1) * lineHeight - pixels < pixels - lines * lineHeight) lines++;
    return lines;
}

std::vector<WrappedLine> FlowWrappedLines(std::string_view text, const SimsBitmapFont& font, int sideWidth,
                                          int fullWidth, int sideLineLimit) {
    const int clampedFull = std::max(1, fullWidth);
    const int clampedSide = std::max(1, sideWidth);
    std::vector<WrappedLine> lines;
    if (sideLineLimit <= 0 || clampedSide >= clampedFull) {
        const bool side = sideLineLimit > 0;
        for (auto& line : font.WrappedLines(text, clampedFull)) lines.push_back({std::move(line), side});
        return lines;
    }

    if (sideLineLimit < std::numeric_limits<int>::max()) {
        try {
            auto sideOnly = font.WrappedLines(text, clampedSide);
            if (sideOnly.size() <= static_cast<std::size_t>(sideLineLimit)) {
                for (auto& line : sideOnly) lines.push_back({std::move(line), true});
                return lines;
            }
        } catch (const ContentError&) {
        }
    }

    if (Base::Utf16Length(text) > 8192) throw ContentError("Invalid bitmap font paragraph");

    std::string line;
    bool currentSide = false;
    int currentWidth = 0;
    const auto nextWidth = [&] {
        currentSide = lines.size() < static_cast<std::size_t>(sideLineLimit);
        currentWidth = currentSide ? clampedSide : clampedFull;
    };
    const auto flush = [&] {
        lines.push_back({std::move(line), currentSide});
        line.clear();
        nextWidth();
    };

    std::size_t at = 0;
    while (true) {
        // One paragraph: up to \r\n, \r or \n.
        const std::size_t end = std::min(text.find_first_of("\r\n", at), text.size());
        const std::string_view paragraph = text.substr(at, end - at);
        line.clear();
        nextWidth();

        for (std::size_t start = paragraph.find_first_not_of(" \t"); start != std::string_view::npos;) {
            const std::size_t stop = paragraph.find_first_of(" \t", start);
            const std::string_view word = paragraph.substr(start, stop - start);
            start = stop == std::string_view::npos ? stop : paragraph.find_first_not_of(" \t", stop);

            std::string candidate = line;
            if (!candidate.empty()) candidate += ' ';
            candidate += word;
            if (font.TextWidth(candidate) <= currentWidth && Base::Utf16Length(candidate) <= 512) {
                line = std::move(candidate);
                continue;
            }

            if (!line.empty()) flush();

            for (std::size_t next = 0; next < word.size();) {
                const std::size_t from = next;
                Base::NextCodePoint(word, next);
                const std::string_view character = word.substr(from, next - from);
                std::string longer = line;
                longer += character;
                if (!line.empty() &&
                    (font.TextWidth(longer) > currentWidth || Base::Utf16Length(longer) > 512))
                    flush();
                line += character;
            }
        }

        lines.push_back({line, currentSide});
        if (end == text.size()) break;
        at = end + (text.substr(end, 2) == "\r\n" ? 2 : 1);
    }

    if (lines.size() > 512) throw ContentError("Bitmap font paragraph has too many lines");
    return lines;
}

Result Solve(const Input& input) {
    if (input.BodyFont == nullptr) throw Base::ArgumentNullException("BodyFont");
    const SimsBitmapFont& bodyFont = *input.BodyFont;

    const double maxIconW = std::max(0.0, std::floor((input.Viewport.Width - 112) / 3.0));
    const double imageWidth = input.ImageFrame.Width > 0 ? std::min(input.ImageFrame.Width, maxIconW) : 0;
    const double imageHeight = input.ImageFrame.Width > 0 && imageWidth > 0
                                   ? input.ImageFrame.Height * imageWidth / input.ImageFrame.Width
                                   : 0;
    const bool hasImage = imageWidth > 0 && imageHeight > 0;
    const double imageColumn = hasImage ? imageWidth + ImageGap : 0;

    const bool hasTitle = !input.TitleText.empty();
    const double titleHeight = hasTitle ? std::max(1, input.TitleLineHeight) : 0;
    const double rawBodyTop = hasTitle ? Pad + titleHeight + TitleGap : Pad;
    const int bodyLineHeight = std::max(1, bodyFont.LineHeight());

    const double iconOverlapBelowTitle = hasImage ? (Pad + imageHeight) - rawBodyTop : 0;
    int sideLineLimit;
    double bodyTopInset;
    if (!hasImage) {
        sideLineLimit = 0;
        bodyTopInset = rawBodyTop;
    } else if (iconOverlapBelowTitle < bodyLineHeight) {
        sideLineLimit = 0;
        bodyTopInset = std::max(rawBodyTop, Pad + imageHeight + Margin);
    } else {
        // Matches Sims.exe cTSPictureDialog (00526547 / 005353fa): vertical exclusion height is exact
        // icon overlap below rawBodyTop (ImageGap is horizontal only).
        const int exclusionPixels = static_cast<int>(std::ceil(iconOverlapBelowTitle));
        sideLineLimit = std::max(1, NearestExclusionLines(exclusionPixels, bodyLineHeight));
        bodyTopInset = rawBodyTop;
    }

    std::vector<double> buttonWidths;
    double sumOfButtonWidths = 0;
    for (const double labelWidth : input.ButtonLabelWidths) {
        const double w = std::max(MinButtonWidth, std::ceil(labelWidth) + ButtonLabelPadding);
        buttonWidths.push_back(w);
        sumOfButtonWidths += w;
    }
    const bool hasButtons = !buttonWidths.empty();
    const auto buttonCount = static_cast<double>(buttonWidths.size());
    double bottomExtent;
    if (input.HasTextInput)
        bottomExtent = hasButtons ? (12 + InputHeight + 18 + ButtonHeight + Pad) : (12 + InputHeight + Pad);
    else if (input.HasProgressBar && !hasButtons)
        bottomExtent = 18 + ProgressBarHeight + Pad;
    else
        bottomExtent = hasButtons ? (18 + ButtonHeight + Pad) : (18 + Border);

    const double minButtonSpan = hasButtons ? sumOfButtonWidths + buttonCount * ButtonReserveSpacing : 0;
    const double closeReserve =
        input.HasTutorialCloseBox ? std::ceil(input.TutorialCloseBoxSize.Width) + 10 : 0;
    double minHeaderSpan;
    if (hasTitle && hasImage)
        minHeaderSpan = imageColumn + std::ceil(input.TitleSize.Width) + closeReserve;
    else if (hasTitle)
        minHeaderSpan = std::ceil(input.TitleSize.Width) + ImageGap + closeReserve * 2;
    else if (hasImage)
        minHeaderSpan = std::max(100.0, imageColumn + 60) + closeReserve;
    else
        minHeaderSpan = 100 + closeReserve;

    if (input.HasProgressBar && hasImage) minHeaderSpan = std::max(minHeaderSpan, imageColumn + 245);

    const double maxBodySpan = std::max(100.0, std::floor(input.Viewport.Width - 32) - Pad * 2);
    const double minBodySpan = std::min(maxBodySpan, std::ceil(std::max(minHeaderSpan, minButtonSpan)));
    const double maxSolverSpan = std::min(maxBodySpan, std::max(minBodySpan, 718.0));

    const double maxWindowHeight =
        std::max(bodyTopInset + bodyLineHeight + bottomExtent, std::floor(input.Viewport.Height - 32));
    const double maxBodyHeight =
        std::max(static_cast<double>(bodyLineHeight), maxWindowHeight - bodyTopInset - bottomExtent);
    const int maxViewportLines = std::max(1, static_cast<int>(std::floor(maxBodyHeight)) / bodyLineHeight);
    const int sideColumnPixels = static_cast<int>(std::ceil(imageColumn));

    struct Shape {
        double Height, Aspect;
        SIMS_BY_REFERENCE(Shape)
    };
    const auto evaluate = [&](int span) {
        const int fullW = std::max(40, span);
        const int sideW = std::max(40, span - sideColumnPixels);
        int count;
        try {
            count = std::max(1, static_cast<int>(FlowWrappedLines(input.MessageText, bodyFont, sideW, fullW,
                                                                  sideLineLimit).size()));
        } catch (const ContentError&) {
            count = 1;
        }
        const int visible = std::min(maxViewportLines, count);
        const double textEnd = bodyTopInset + visible * bodyLineHeight;
        const double contentEnd = std::max(hasImage ? Pad + imageHeight : 0, textEnd);
        const double h = std::min(maxWindowHeight, contentEnd + bottomExtent);
        const double w = span + Pad * 2;
        return Shape{h, w / std::max(1.0, h)};
    };

    const int lowSpan = static_cast<int>(minBodySpan);
    const int highSpan = static_cast<int>(maxSolverSpan);
    int chosenIntSpan;
    if (lowSpan >= highSpan) {
        chosenIntSpan = lowSpan;
    } else {
        const Shape lowEval = evaluate(lowSpan);
        const Shape highEval = evaluate(highSpan);
        if (lowEval.Aspect >= TargetAspect) {
            chosenIntSpan = lowSpan;
        } else if (highEval.Aspect <= TargetAspect) {
            chosenIntSpan = highSpan;
        } else {
            int lo = lowSpan;
            int hi = highSpan;
            while (hi - lo > 1) {
                const int mid = (lo + hi) / 2;
                if (evaluate(mid).Aspect < TargetAspect)
                    lo = mid;
                else
                    hi = mid;
            }
            const int scanStart = std::max(lowSpan, lo - 4);
            const int scanEnd = std::min(highSpan, hi + 4);
            int bestSpan = lo;
            double bestErr = std::numeric_limits<double>::max();
            for (int candidate = scanStart; candidate <= scanEnd; candidate++) {
                const double err = std::abs(evaluate(candidate).Aspect - TargetAspect);
                if (err < bestErr - 1e-6) {
                    bestErr = err;
                    bestSpan = candidate;
                }
            }
            chosenIntSpan = bestSpan;
        }
    }

    const double bodySpan = chosenIntSpan;
    const double width = bodySpan + Pad * 2;
    const int baseFullWrap = std::max(40, chosenIntSpan);
    const int baseSideWrap = std::max(40, chosenIntSpan - sideColumnPixels);
    auto lines = FlowWrappedLines(input.MessageText, bodyFont, baseSideWrap, baseFullWrap, sideLineLimit);
    const bool needsScrollbar = lines.size() > static_cast<std::size_t>(maxViewportLines);

    int effectiveFullWrap = baseFullWrap;
    int effectiveSideWrap = baseSideWrap;
    int effectiveSideLimit = sideLineLimit;
    if (needsScrollbar) {
        if (sideLineLimit > 0) {
            effectiveSideWrap = std::max(40, baseSideWrap - ScrollbarReservedWidth);
            effectiveFullWrap = effectiveSideWrap;
            effectiveSideLimit = std::numeric_limits<int>::max();
        } else {
            effectiveFullWrap = std::max(40, baseFullWrap - ScrollbarReservedWidth);
            effectiveSideWrap = std::max(40, baseSideWrap - ScrollbarReservedWidth);
            effectiveSideLimit = 0;
        }
        lines = FlowWrappedLines(input.MessageText, bodyFont, effectiveSideWrap, effectiveFullWrap,
                                 effectiveSideLimit);
    }

    const int visibleLineCount =
        std::min(maxViewportLines, std::max(1, static_cast<int>(lines.size())));
    const double textBottom = bodyTopInset + visibleLineCount * bodyLineHeight;
    const double contentBottom = std::max(hasImage ? Pad + imageHeight : 0, textBottom);
    const double height = std::min(maxWindowHeight, contentBottom + bottomExtent);
    const CGRect rect{std::floor((input.Viewport.Width - width) / 2.0),
                      std::floor((input.Viewport.Height - height) / 2.0), width, height};

    CGPoint titleOrigin;
    if (hasTitle) {
        if (hasImage) {
            const double rightColX = rect.MinX() + Pad + imageColumn;
            const double rightColW = std::max(0.0, bodySpan - imageColumn);
            const double titleX =
                std::max(rightColX, rightColX + std::floor((rightColW - input.TitleSize.Width) / 2.0));
            const double titleY = sideLineLimit == 0 && imageHeight > titleHeight
                                      ? rect.MinY() + Pad + std::floor((imageHeight - titleHeight) / 2.0)
                                      : rect.MinY() + Pad;
            titleOrigin = {titleX, titleY};
        } else {
            titleOrigin = {std::floor(rect.MidX() - input.TitleSize.Width / 2.0), rect.MinY() + Pad};
        }
    }

    const double availBodyHeight =
        std::max(static_cast<double>(bodyLineHeight), height - bodyTopInset - bottomExtent);
    const CGRect bodyRect{sideLineLimit > 0 ? rect.MinX() + Pad + imageColumn : rect.MinX() + Pad,
                          rect.MinY() + bodyTopInset,
                          sideLineLimit > 0 ? std::max(1.0, bodySpan - imageColumn) : std::max(1.0, bodySpan),
                          availBodyHeight};

    const double maxImgHeight = std::max(1.0, height - Pad - bottomExtent);
    const double fit = hasImage ? std::min(1.0, maxImgHeight / std::max(1.0, imageHeight)) : 1;
    const CGRect imageRect =
        hasImage ? CGRect{rect.MinX() + Pad, rect.MinY() + Pad, imageWidth * fit, imageHeight * fit} : CGRect{};

    double spacing = std::floor((bodySpan - sumOfButtonWidths) / (buttonCount + 1));
    if (spacing < 0) spacing = 9;
    double currentX = rect.MinX() + Pad + spacing;
    const double buttonY = rect.MaxY() - Pad - ButtonHeight;
    std::vector<CGRect> buttonRects;
    for (const double buttonWidth : buttonWidths) {
        buttonRects.push_back({currentX, buttonY, buttonWidth, ButtonHeight});
        currentX += buttonWidth + spacing;
    }

    CGRect inputRect;
    if (input.HasTextInput) {
        const double bottomOffset = hasButtons ? (Pad + ButtonHeight + 18 + InputHeight) : (Pad + InputHeight);
        inputRect = {rect.MinX() + Pad, rect.MaxY() - bottomOffset, std::max(40.0, bodySpan), InputHeight};
    }

    const CGRect tutorialCloseBoxRect =
        input.HasTutorialCloseBox
            ? CGRect{rect.MaxX() - input.TutorialCloseBoxSize.Width - 5, rect.MinY() + 5,
                     input.TutorialCloseBoxSize.Width, input.TutorialCloseBoxSize.Height}
            : CGRect{};

    return Result{rect,          bodySpan,          minBodySpan,       maxBodySpan,        hasImage,
                  imageColumn,   imageRect,         titleOrigin,       bodyTopInset,       bodyRect,
                  sideLineLimit, needsScrollbar,    effectiveFullWrap, effectiveSideWrap,  effectiveSideLimit,
                  std::move(lines), inputRect,      std::move(buttonRects), tutorialCloseBoxRect};
}

}  // namespace SimsSDL::OriginalMessageDialogLayout
