#pragma once

// OriginalGameplayLayout.cs: motive arrows and bars, and the Live subpanel layouts.
#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "SimsSDL/Core/GameplayPanel.hpp"

namespace SimsSDL::OriginalGameplayLayout {

inline constexpr int MaxHouseholdPortraits = 8;

inline constexpr std::uint32_t MotiveArrowBackgroundRgb = 0x000052u;
inline constexpr std::uint32_t MotiveArrowRisingFlashRgb = 0x00ff00u;
inline constexpr std::uint32_t MotiveArrowRisingSteadyRgb = 0x00ca39u;
inline constexpr std::uint32_t MotiveArrowFallingFlashRgb = 0xff0000u;
inline constexpr std::uint32_t MotiveArrowFallingSteadyRgb = 0xd10000u;
inline constexpr std::uint32_t MotiveArrowFadeDurationMs = 500u;

inline constexpr CGSize MotiveArrowSize{3, 5};
inline constexpr CGSize MotiveArrowStripSize{19, 5};

CGPoint MotiveArrowOrigin(CGRect needRect, bool rising, int index);
CGRect MotiveArrowRect(CGRect needRect, bool rising, int index);
CGRect MotiveArrowStripRect(CGRect needRect, bool rising);
// Five rows of three.
std::array<std::array<bool, 3>, 5> MotiveArrowMask(bool rising);
bool MotiveArrowMaskPixel(bool rising, int x, int y);

class MotiveRateTracker {
public:
    explicit MotiveRateTracker(int capacity = 10, int maxRate = 5);
    int Capacity() const { return capacity_; }
    int MaxRate() const { return maxRate_; }
    const std::vector<int>& Samples() const { return samples_; }
    const std::vector<int>& Averages() const { return averages_; }
    int RunningSum() const { return runningSum_; }
    static int RoundHalfAwayFromZero(float value);
    int CurrentAverage() const;
    void Record(int sample);
    int Rate() const;
    void Reset();
    friend bool operator==(const MotiveRateTracker&, const MotiveRateTracker&) = default;

private:
    int capacity_, maxRate_;
    std::vector<int> samples_, averages_;
    int runningSum_ = 0;
};

struct MotiveColorRamp {
    float StartR = 0, StartG = 0, StartB = 0, DeltaR = 0, DeltaG = 0, DeltaB = 0;
    std::uint64_t StartTimeMs = 0, EndTimeMs = 0;
    std::uint32_t DurationMs = 0;

    MotiveColorRamp() = default;
    explicit MotiveColorRamp(std::uint32_t rgb);
    static std::uint32_t PackRgb(Rgb color);
    static Rgb UnpackRgb(std::uint32_t rgb);
    void Set(std::uint32_t from, std::uint32_t to, std::uint32_t durationMs, std::uint64_t nowMs);
    float Progress(std::uint64_t nowMs) const;
    std::uint32_t Color(std::uint64_t nowMs) const;
    bool IsFinished(std::uint64_t nowMs) const { return nowMs >= EndTimeMs; }
    friend bool operator==(const MotiveColorRamp&, const MotiveColorRamp&) = default;
};

class MotiveArrowsState {
public:
    struct Evaluation {
        bool Visible = false, Rising = false;
        std::array<std::uint32_t, 5> Colors{};
        bool IsAnimating = false;
        friend bool operator==(const Evaluation&, const Evaluation&) = default;
    };

    MotiveArrowsState();
    const std::array<MotiveColorRamp, 5>& Ramps() const { return ramps_; }
    bool Visible() const { return visible_; }
    bool Stopping() const { return stopping_; }
    int LastRate() const { return lastRate_; }
    bool IsRising() const { return lastRate_ >= 0; }
    void Reset(bool hasTracker = true, std::uint64_t nowMs = 0);
    void Update(int rate, std::uint64_t nowMs, bool effectsEnabled = true);
    Evaluation Evaluate(std::uint64_t nowMs);
    friend bool operator==(const MotiveArrowsState&, const MotiveArrowsState&) = default;

private:
    std::array<MotiveColorRamp, 5> ramps_;
    bool visible_ = false, stopping_ = false;
    int lastRate_ = 0;
};

class MotiveBarState {
public:
    static constexpr int CriticalMotiveThreshold = -50;

    struct Evaluation {
        std::uint32_t GreenRgb = 0, RedRgb = 0;
        bool IsAnimating = false;
        friend bool operator==(const Evaluation&, const Evaluation&) = default;
    };

    // C#'s `new MotiveBarState()` is the zeroed struct (black ramps), not the constructor with value 0.
    MotiveBarState() = default;
    explicit MotiveBarState(int value);
    int Value() const { return value_; }
    const MotiveColorRamp& GreenRamp() const { return greenRamp_; }
    const MotiveColorRamp& RedRamp() const { return redRamp_; }
    void Reset(int value, std::uint64_t nowMs = 0, bool effectsEnabled = true);
    void SetValue(int value, std::uint64_t nowMs = 0, bool effectsEnabled = true);
    Evaluation Evaluate(std::uint64_t nowMs);
    // _effectsDisabled is left out, as in the C#.
    friend bool operator==(const MotiveBarState& a, const MotiveBarState& b) {
        return a.value_ == b.value_ && a.greenRamp_ == b.greenRamp_ && a.redRamp_ == b.redRamp_;
    }

private:
    int value_ = 0;
    MotiveColorRamp greenRamp_, redRamp_;
    bool effectsDisabled_ = false;
};

struct HorizontalSpan {
    double MinX = 0, MaxX = 0;
    double Width() const;
    friend bool operator==(const HorizontalSpan&, const HorizontalSpan&) = default;
};

struct CenteredSubpanelBay {
    static constexpr double ClassicWidth = 304;
    HorizontalSpan Bay;
    std::optional<double> DividerLeftX, DividerRightX;
    bool IsFramed() const { return DividerLeftX && DividerRightX; }
    friend bool operator==(const CenteredSubpanelBay&, const CenteredSubpanelBay&) = default;
};

struct SkillGridSlot {
    CGRect Label, Bar;
    CGRect HitRect() const;
    friend bool operator==(const SkillGridSlot&, const SkillGridSlot&) = default;
};

struct TraitGridLayout {
    double HeaderX = 0;
    std::vector<CGRect> TraitRects;
    CGPoint ZodiacOrigin;
    bool UsesBottomAlignedZodiac = false;
    friend bool operator==(const TraitGridLayout&, const TraitGridLayout&) = default;
};

struct CareerSubpanelLayout {
    CGPoint HeaderOrigin, JobIconOrigin;
    CGRect JobSummaryRect, SalaryRect, PerformanceRect, FriendsRect, ReportCardRect;
    std::optional<double> SkillsHeaderX;
    std::vector<SkillGridSlot> Skills;
    friend bool operator==(const CareerSubpanelLayout&, const CareerSubpanelLayout&) = default;
};

struct FameSubpanelLayout {
    CGPoint HeaderOrigin;
    CGRect StarBar, TitleRect, FriendsRect;
    std::optional<double> SkillsHeaderX;
    std::vector<SkillGridSlot> Skills;
    friend bool operator==(const FameSubpanelLayout&, const FameSubpanelLayout&) = default;
};

struct HouseSubpanelLayout {
    CGPoint HeaderOrigin;
    std::vector<CGRect> InfoRects;
    std::optional<double> RatingsHeaderX;
    std::vector<CGRect> ScoreBars;
    std::vector<double> ScoreLabelRightXs, ScoreLabelYs;
    friend bool operator==(const HouseSubpanelLayout&, const HouseSubpanelLayout&) = default;
};

// The C# returns a tuple.
struct PetSkillsLayout {
    CGPoint HeaderOrigin;
    std::vector<SkillGridSlot> Skills;
};

// Fixed Live subpanels stay anchored at x = 520..800 without dividers even on wider panels.
CenteredSubpanelBay CenteredBay(double canvasWidth);
double ClassicStripOffsetX(double canvasWidth);
CGRect NeedRect(int index, double canvasWidth);
CGPoint NeedsHeaderOrigin(double canvasWidth, bool asian = false);
TraitGridLayout PersonalitySubpanelLayout(double canvasWidth, int labelWidth, bool asian = false);
CareerSubpanelLayout GetCareerSubpanelLayout(double canvasWidth, bool asian = false);
FameSubpanelLayout GetFameSubpanelLayout(double canvasWidth, bool asian = false);
PetSkillsLayout PetSkillsSubpanelLayout(double canvasWidth);
HouseSubpanelLayout GetHouseSubpanelLayout(double canvasWidth, bool asian = false);

}  // namespace SimsSDL::OriginalGameplayLayout
