// OriginalGameplayLayout.cs
#include "SimsSDL/Core/OriginalGameplayLayout.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace SimsSDL::OriginalGameplayLayout {

CGPoint MotiveArrowOrigin(CGRect needRect, bool rising, int index) {
    const int clamped = std::min(4, std::max(0, index));
    const double offsetX = rising ? (81 + clamped * 4) : (16 - clamped * 4);
    return {needRect.MinX() + offsetX, needRect.MinY() + 12};
}

CGRect MotiveArrowRect(CGRect needRect, bool rising, int index) {
    const auto origin = MotiveArrowOrigin(needRect, rising, index);
    return {origin.X, origin.Y, MotiveArrowSize.Width, MotiveArrowSize.Height};
}

CGRect MotiveArrowStripRect(CGRect needRect, bool rising) {
    return {rising ? needRect.MinX() + 81 : needRect.MinX(), needRect.MinY() + 12, MotiveArrowStripSize.Width,
            MotiveArrowStripSize.Height};
}

std::array<std::array<bool, 3>, 5> MotiveArrowMask(bool rising) {
    if (rising)
        return {{{true, false, false},
                 {true, true, false},
                 {true, true, true},
                 {true, true, false},
                 {true, false, false}}};
    return {{{false, false, true}, {false, true, true}, {true, true, true}, {false, true, true}, {false, false, true}}};
}

bool MotiveArrowMaskPixel(bool rising, int x, int y) {
    if (x < 0 || x >= 3 || y < 0 || y >= 5) return false;
    const int distanceFromMid = std::abs(y - 2);
    return rising ? (x <= 2 - distanceFromMid) : (x >= distanceFromMid);
}

MotiveRateTracker::MotiveRateTracker(int capacity, int maxRate)
    : capacity_(std::max(1, capacity)), maxRate_(std::max(1, maxRate)) {}

int MotiveRateTracker::RoundHalfAwayFromZero(float value) {
    return value < 0 ? static_cast<int>(value - 0.5f) : static_cast<int>(value + 0.5f);
}

int MotiveRateTracker::CurrentAverage() const {
    if (samples_.empty()) return 0;
    return RoundHalfAwayFromZero(static_cast<float>(runningSum_) / static_cast<float>(samples_.size()));
}

void MotiveRateTracker::Record(int sample) {
    if (static_cast<int>(samples_.size()) >= capacity_) {
        runningSum_ -= samples_.front();
        samples_.erase(samples_.begin());
        if (!averages_.empty()) averages_.erase(averages_.begin());
    }
    samples_.push_back(sample);
    runningSum_ += sample;
    averages_.push_back(CurrentAverage());
}

int MotiveRateTracker::Rate() const {
    if (averages_.empty()) return 0;
    const int delta = averages_.back() - averages_.front();
    return std::min(maxRate_, std::max(-maxRate_, delta));
}

void MotiveRateTracker::Reset() {
    samples_.clear();
    averages_.clear();
    runningSum_ = 0;
}

MotiveColorRamp::MotiveColorRamp(std::uint32_t rgb)
    : StartR(static_cast<float>((rgb >> 16) & 0xff)), StartG(static_cast<float>((rgb >> 8) & 0xff)),
      StartB(static_cast<float>(rgb & 0xff)) {}

std::uint32_t MotiveColorRamp::PackRgb(Rgb color) {
    return (static_cast<std::uint32_t>(color.X) << 16) | (static_cast<std::uint32_t>(color.Y) << 8) | color.Z;
}

Rgb MotiveColorRamp::UnpackRgb(std::uint32_t rgb) {
    return {static_cast<std::uint8_t>((rgb >> 16) & 0xff), static_cast<std::uint8_t>((rgb >> 8) & 0xff),
            static_cast<std::uint8_t>(rgb & 0xff)};
}

void MotiveColorRamp::Set(std::uint32_t from, std::uint32_t to, std::uint32_t durationMs, std::uint64_t nowMs) {
    const MotiveColorRamp start(from), end(to);
    StartR = start.StartR;
    StartG = start.StartG;
    StartB = start.StartB;
    DeltaR = end.StartR - start.StartR;
    DeltaG = end.StartG - start.StartG;
    DeltaB = end.StartB - start.StartB;
    StartTimeMs = nowMs;
    DurationMs = durationMs;
    EndTimeMs = nowMs + durationMs;
}

float MotiveColorRamp::Progress(std::uint64_t nowMs) const {
    if (DurationMs == 0 || nowMs >= EndTimeMs) return 1.0f;
    if (nowMs <= StartTimeMs) return 0.0f;
    return std::min(1.0f, std::max(0.0f, static_cast<float>(nowMs - StartTimeMs) / static_cast<float>(DurationMs)));
}

std::uint32_t MotiveColorRamp::Color(std::uint64_t nowMs) const {
    const float t = Progress(nowMs);
    const auto channel = [&](float start, float delta) {
        return static_cast<std::uint32_t>(
            std::clamp(static_cast<int>(static_cast<double>(start + delta * t) + 0.5), 0, 255));
    };
    const auto r = channel(StartR, DeltaR);
    const auto g = channel(StartG, DeltaG);
    const auto b = channel(StartB, DeltaB);
    return (r << 16) | (g << 8) | b;
}

MotiveArrowsState::MotiveArrowsState() { ramps_.fill(MotiveColorRamp(MotiveArrowBackgroundRgb)); }

void MotiveArrowsState::Reset(bool hasTracker, std::uint64_t nowMs) {
    visible_ = false;
    stopping_ = !hasTracker;
    lastRate_ = 0;
    for (auto& ramp : ramps_) ramp.Set(MotiveArrowBackgroundRgb, MotiveArrowBackgroundRgb, 0, nowMs);
}

void MotiveArrowsState::Update(int rate, std::uint64_t nowMs, bool effectsEnabled) {
    if (stopping_) {
        const bool allFinished = std::all_of(ramps_.begin(), ramps_.end(),
                                             [&](const MotiveColorRamp& ramp) { return ramp.IsFinished(nowMs); });
        if (allFinished) {
            visible_ = false;
            lastRate_ = 0;
            stopping_ = false;
        }
    }

    const int newRate = std::min(5, std::max(-5, rate));
    const int oldRate = lastRate_;
    if (newRate == 0) {
        stopping_ = true;
    } else {
        visible_ = true;
        stopping_ = false;
        lastRate_ = newRate;
    }

    const int oldAbs = std::abs(oldRate);
    const int newAbs = std::abs(newRate);
    const bool signChanged = newRate == 0 || oldRate == 0 || oldRate * newRate < 0;
    if (newAbs == oldAbs && !signChanged) return;

    if (!effectsEnabled) {
        if (newRate == 0) {
            Reset(true, nowMs);
        } else {
            const auto steady = lastRate_ >= 0 ? MotiveArrowRisingSteadyRgb : MotiveArrowFallingSteadyRgb;
            for (int index = 0; index < 5; index++) {
                const auto color = index < newAbs ? steady : MotiveArrowBackgroundRgb;
                ramps_[static_cast<std::size_t>(index)].Set(color, color, 0, nowMs);
            }
        }
        return;
    }

    const auto flash = lastRate_ >= 0 ? MotiveArrowRisingFlashRgb : MotiveArrowFallingFlashRgb;
    constexpr auto fadeMs = MotiveArrowFadeDurationMs;
    const auto ramp = [&](int index) -> MotiveColorRamp& { return ramps_[static_cast<std::size_t>(index)]; };

    if (signChanged) {
        for (int index = 0; index < newAbs; index++) ramp(index).Set(MotiveArrowBackgroundRgb, flash, fadeMs, nowMs);
        for (int index = newAbs; index < 5; index++)
            ramp(index).Set(MotiveArrowBackgroundRgb, MotiveArrowBackgroundRgb, 0, nowMs);
    } else if (newAbs < oldAbs) {
        for (int index = newAbs; index < oldAbs; index++) {
            const auto current = ramp(index).Color(nowMs);
            ramp(index).Set(current, MotiveArrowBackgroundRgb, fadeMs, nowMs);
        }
    } else {
        for (int index = std::max(0, oldAbs - 1); index < newAbs; index++) {
            const auto current = ramp(index).Color(nowMs);
            ramp(index).Set(current, flash, fadeMs, nowMs);
        }
    }
}

MotiveArrowsState::Evaluation MotiveArrowsState::Evaluate(std::uint64_t nowMs) {
    if (!visible_) {
        Evaluation hidden{false, IsRising(), {}, false};
        hidden.Colors.fill(MotiveArrowBackgroundRgb);
        return hidden;
    }

    const bool rising = IsRising();
    constexpr auto fadeMs = MotiveArrowFadeDurationMs;
    std::array<std::uint32_t, 5> colors{};
    int finishedCount = 0;

    for (std::size_t index = 0; index < 5; index++) {
        auto& ramp = ramps_[index];
        const auto current = ramp.Color(nowMs);
        if (current == MotiveArrowFallingFlashRgb)
            ramp.Set(MotiveArrowFallingFlashRgb, MotiveArrowFallingSteadyRgb, fadeMs, nowMs);
        else if (current == MotiveArrowRisingFlashRgb)
            ramp.Set(MotiveArrowRisingFlashRgb, MotiveArrowRisingSteadyRgb, fadeMs, nowMs);
        colors[index] = current;
        if (ramp.IsFinished(nowMs)) finishedCount++;
    }

    if (finishedCount == 5 && stopping_) {
        visible_ = false;
        lastRate_ = 0;
        stopping_ = false;
    }

    return {visible_, rising, colors, visible_ && finishedCount < 5};
}

MotiveBarState::MotiveBarState(int value) : value_(std::min(100, std::max(-100, value))) {
    const auto steady = BarColors(value_);
    greenRamp_ = MotiveColorRamp(MotiveColorRamp::PackRgb(steady.Green));
    redRamp_ = MotiveColorRamp(MotiveColorRamp::PackRgb(steady.Red));
}

void MotiveBarState::Reset(int value, std::uint64_t nowMs, bool effectsEnabled) {
    const int clamped = std::min(100, std::max(-100, value));
    value_ = clamped;
    effectsDisabled_ = !effectsEnabled;
    const auto steady = BarColors(clamped);
    const auto greenRgb = MotiveColorRamp::PackRgb(steady.Green);
    const auto redRgb = MotiveColorRamp::PackRgb(steady.Red);
    if (clamped <= CriticalMotiveThreshold && effectsEnabled)
        redRamp_.Set(redRgb, MotiveArrowFallingFlashRgb, MotiveArrowFadeDurationMs, nowMs);
    else
        redRamp_.Set(redRgb, redRgb, 0, nowMs);
    greenRamp_.Set(greenRgb, greenRgb, 0, nowMs);
}

void MotiveBarState::SetValue(int value, std::uint64_t nowMs, bool effectsEnabled) {
    const int clamped = std::min(100, std::max(-100, value));
    if (clamped == value_ && effectsDisabled_ == !effectsEnabled) return;
    Reset(clamped, nowMs, effectsEnabled);
}

MotiveBarState::Evaluation MotiveBarState::Evaluate(std::uint64_t nowMs) {
    const auto steady = BarColors(value_);
    const auto steadyGreen = MotiveColorRamp::PackRgb(steady.Green);
    const auto steadyRed = MotiveColorRamp::PackRgb(steady.Red);

    const auto currentRed = redRamp_.Color(nowMs);
    if (value_ <= CriticalMotiveThreshold && !effectsDisabled_) {
        if (redRamp_.IsFinished(nowMs)) {
            const auto nextTarget = currentRed == MotiveArrowFallingFlashRgb ? steadyRed : MotiveArrowFallingFlashRgb;
            redRamp_.Set(currentRed, nextTarget, MotiveArrowFadeDurationMs, nowMs);
        }
    } else if (redRamp_.IsFinished(nowMs) && currentRed == MotiveArrowFallingFlashRgb) {
        redRamp_.Set(steadyRed, steadyRed, 0, nowMs);
    }

    const auto currentGreen = greenRamp_.Color(nowMs);
    if (greenRamp_.IsFinished(nowMs) && currentGreen == MotiveArrowRisingFlashRgb)
        greenRamp_.Set(MotiveArrowRisingFlashRgb, steadyGreen, MotiveArrowFadeDurationMs, nowMs);

    const bool animating = !redRamp_.IsFinished(nowMs) || !greenRamp_.IsFinished(nowMs);
    return {currentGreen, currentRed, animating};
}

double HorizontalSpan::Width() const { return std::max(0.0, MaxX - MinX); }

CGRect SkillGridSlot::HitRect() const {
    const double minX = std::min(Label.MinX(), Bar.MinX());
    const double minY = std::min(Label.MinY(), Bar.MinY());
    const double maxX = std::max(Label.MaxX(), Bar.MaxX());
    const double maxY = std::max(Label.MaxY(), Bar.MaxY());
    return {minX, minY, maxX - minX, maxY - minY};
}

CenteredSubpanelBay CenteredBay(double) { return {{520, 800}, std::nullopt, std::nullopt}; }

double ClassicStripOffsetX(double) { return 0; }

CGRect NeedRect(int index, double canvasWidth) {
    const auto framed = CenteredBay(canvasWidth);
    if (!framed.IsFramed()) return Need(index);
    constexpr double colGap = 12;
    constexpr double totalW = 200 + colGap;
    const double startX = framed.Bay.MinX + std::floor((framed.Bay.Width() - totalW) / 2.0);
    return {startX + (index % 2) * (100 + colGap), static_cast<double>(71 + (index / 2) * 19), 100, 20};
}

CGPoint NeedsHeaderOrigin(double canvasWidth, bool asian) {
    const auto framed = CenteredBay(canvasWidth);
    if (!framed.IsFramed()) return InventoryTitle(asian);
    const auto first = NeedRect(0, canvasWidth);
    return {first.MinX() + 5, asian ? 5.0 : 50.0};
}

TraitGridLayout PersonalitySubpanelLayout(double canvasWidth, int labelWidth, bool asian) {
    const auto framed = CenteredBay(canvasWidth);
    TraitGridLayout layout;
    layout.UsesBottomAlignedZodiac = true;
    if (!framed.IsFramed()) {
        layout.HeaderX = InventoryTitle(asian).X;
        for (int i = 0; i < 5; i++) layout.TraitRects.push_back(Personality(i, labelWidth));
        layout.ZodiacOrigin = {525, 145};
        return layout;
    }

    constexpr double contentW = 208;
    const double leftX = framed.Bay.MinX + std::floor((framed.Bay.Width() - contentW) / 2.0);
    const double rightBarMaxX = leftX + contentW;
    const double traitWidth = labelWidth + 49;
    layout.HeaderX = leftX;
    for (int i = 0; i < 5; i++)
        layout.TraitRects.push_back({rightBarMaxX - traitWidth, static_cast<double>(58 + i * 18), traitWidth, 14});
    layout.ZodiacOrigin = {leftX, 145};
    return layout;
}

CareerSubpanelLayout GetCareerSubpanelLayout(double canvasWidth, bool asian) {
    const auto framed = CenteredBay(canvasWidth);
    if (!framed.IsFramed()) {
        CareerSubpanelLayout layout{asian ? CGPoint{533, 58} : CGPoint{555, 53},
                                    {523, 54},
                                    {523, 54, 95, 41},
                                    {523, 95, 95, 15},
                                    {523, 115, 95, 15},
                                    {523, 135, 95, 15},
                                    {523, 134, 100, 16},
                                    std::nullopt,
                                    {}};
        for (int i = 0; i < 6; i++) layout.Skills.push_back({SkillLabel(i), SkillBar(i)});
        return layout;
    }

    constexpr double contentW = 216;
    const double sx = framed.Bay.MinX + std::floor((framed.Bay.Width() - contentW) / 2.0);
    constexpr double summaryW = 104;
    CareerSubpanelLayout layout{asian ? CGPoint{sx + 10, 58} : CGPoint{sx + 32, 53},
                                {sx, 54},
                                {sx, 54, summaryW, 41},
                                {sx, 95, summaryW, 15},
                                {sx, 115, summaryW, 15},
                                {sx, 135, summaryW, 15},
                                {sx, 134, summaryW, 16},
                                std::nullopt,
                                {}};
    for (int i = 0; i < 6; i++)
        layout.Skills.push_back({{sx + 112, static_cast<double>(56 + i * 15), 62, 16},
                                 {sx + 176, static_cast<double>(57 + i * 15), 40, 11}});
    return layout;
}

FameSubpanelLayout GetFameSubpanelLayout(double canvasWidth, bool asian) {
    const auto framed = CenteredBay(canvasWidth);
    if (!framed.IsFramed()) {
        FameSubpanelLayout layout{asian ? CGPoint{533, 58} : CGPoint{525, 50}, FameStarBar, FameTitleLabel,
                                  FameFriendsButton, std::nullopt, {}};
        for (int i = 0; i < 6; i++) layout.Skills.push_back({FameSkillLabel(i), FameSkillBar(i)});
        return layout;
    }

    constexpr double contentW = 247;
    const double dx = framed.Bay.MinX + std::floor((framed.Bay.Width() - contentW) / 2.0) - 523;
    FameSubpanelLayout layout{asian ? CGPoint{533 + dx, 58} : CGPoint{525 + dx, 50},
                              FameStarBar.OffsetBy(dx, 0),
                              FameTitleLabel.OffsetBy(dx, 0),
                              FameFriendsButton.OffsetBy(dx, 0),
                              std::nullopt,
                              {}};
    for (int i = 0; i < 6; i++)
        layout.Skills.push_back({FameSkillLabel(i).OffsetBy(dx, 0), FameSkillBar(i).OffsetBy(dx, 0)});
    return layout;
}

PetSkillsLayout PetSkillsSubpanelLayout(double canvasWidth) {
    const auto framed = CenteredBay(canvasWidth);
    PetSkillsLayout layout;
    double dx = 0;
    if (framed.IsFramed()) {
        constexpr double contentW = 234;
        dx = framed.Bay.MinX + std::floor((framed.Bay.Width() - contentW) / 2.0) - 533;
    }
    layout.HeaderOrigin = {533 + dx, 58};
    for (int i = 0; i < 3; i++)
        layout.Skills.push_back({PetSkillLabel(i).OffsetBy(dx, 0), PetSkillBar(i).OffsetBy(dx, 0)});
    return layout;
}

HouseSubpanelLayout GetHouseSubpanelLayout(double canvasWidth, bool asian) {
    const auto framed = CenteredBay(canvasWidth);
    HouseSubpanelLayout layout;
    for (int i = 0; i < 5; i++) layout.ScoreLabelYs.push_back(HouseScoreLabelY(i));
    if (!framed.IsFramed()) {
        layout.HeaderOrigin = asian ? CGPoint{533, 58} : CGPoint{525, 50};
        for (int i = 0; i < 4; i++) layout.InfoRects.push_back({520, HouseInfoLabelY(i), 100, 15});
        for (int i = 0; i < 5; i++) layout.ScoreBars.push_back(HouseBar(i));
        layout.ScoreLabelRightXs.assign(5, 674);
        return layout;
    }

    constexpr double contentW = 208;
    const double ix = framed.Bay.MinX + std::floor((framed.Bay.Width() - contentW) / 2.0);
    const double barX = ix + contentW - 40;
    layout.HeaderOrigin = asian ? CGPoint{ix + 13, 58} : CGPoint{ix + 5, 50};
    for (int i = 0; i < 4; i++) layout.InfoRects.push_back({ix, HouseInfoLabelY(i), 108, 15});
    for (int i = 0; i < 5; i++) layout.ScoreBars.push_back({barX, HouseBar(i).MinY(), 40, 16});
    layout.ScoreLabelRightXs.assign(5, barX - 3);
    return layout;
}

}  // namespace SimsSDL::OriginalGameplayLayout
