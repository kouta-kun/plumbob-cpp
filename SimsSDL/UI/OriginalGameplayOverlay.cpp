#include "SimsSDL/UI/OriginalGameplayOverlay.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "Base/File.hpp"
#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"
#include "SimsSDL/Core/OriginalUiLayouts.hpp"
#include "SimsSDL/LiveUI.hpp"

namespace SimsSDL {

namespace {

namespace Layout = OriginalGameplayLayout;

// The corners of catalog frames are not part of the picture.
Base::Bytes MaskIconFrameCorners(Base::Bytes pixels, int width, int height, int columns, int rows) {
    const int cellWidth = width / std::max(1, columns), cellHeight = height / std::max(1, rows);
    const bool people = cellWidth == 35 && cellHeight == 41;
    if (!people && (cellWidth != 45 || cellHeight != 45)) return pixels;
    for (int y = 0; y < height; y++) {
        const int cy = y % cellHeight, dy = std::min(cy, cellHeight - 1 - cy);
        for (int x = 0; x < width; x++) {
            const int cx = x % cellWidth, dx = std::min(cx, cellWidth - 1 - cx);
            if (people ? dx == 0 && dy == 0 : dy < 3 && dy + dx < 3) {
                const auto offset = static_cast<std::size_t>(y * width + x) * 4;
                std::fill_n(pixels.begin() + static_cast<std::ptrdiff_t>(offset), 4, 0);
            }
        }
    }
    return pixels;
}

std::string Grouped(int value) {
    std::string digits = std::to_string(std::llabs(static_cast<long long>(value)));
    for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3)
        digits.insert(static_cast<std::size_t>(at), 1, ',');
    return (value < 0 ? "-" : "") + digits;
}

UIImage SolidBar(int width, int height, int fill, Layout::Rgb green, Layout::Rgb red) {
    Base::Bytes pixels(static_cast<std::size_t>(width * height * 4));
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            auto color = x < fill ? green : red;
            if (width - fill > 1 && x == fill - 1) color = {};
            const auto offset = static_cast<std::size_t>(y * width + x) * 4;
            pixels[offset] = color.X;
            pixels[offset + 1] = color.Y;
            pixels[offset + 2] = color.Z;
            pixels[offset + 3] = 255;
        }
    }
    return CreateImage(width, height, pixels);
}

std::array<int, 8> MotiveVector(const GameplayPanelState::Sim& sim) {
    std::array<int, 8> values{};
    for (std::size_t i = 0; i < values.size(); i++) {
        const auto found = sim.Motives.find(Layout::Motives[i]);
        values[i] = found == sim.Motives.end() ? 0 : std::clamp(found->second, -100, 100);
    }
    return values;
}

UIImage Sheet(const UIImage& image, int columns, int rows) {
    return {image.Texture, {image.Size.Width / columns, image.Size.Height / rows}};
}

}  // namespace

UIImage OriginalGameplayOverlay::Bitmap(const std::string& asset, bool blue) const {
    const SimsBitmap bitmap(ui_.Content.Read("UIGraphics/" + asset));
    return CreateImage(bitmap.Width(), bitmap.Height(), bitmap.Rgba(), true, blue);
}

UIImage OriginalGameplayOverlay::Text(const std::string& value, const SimsBitmapFont& font, std::uint8_t r,
                                      std::uint8_t g, std::uint8_t b) const {
    return CreateImage(font.RasterizeHiDpi(value, r, g, b, 0));
}

OriginalGameplayOverlay::OriginalGameplayOverlay(LiveUI& ui)
    : ui_(ui),
      careerFont_(ui.Content.Read("UIGraphics/Fonts/variablesans_07.ffn")),
      clockFont_(ui.Content.Read("UIGraphics/Fonts/variablesans_08.ffn")) {
    const SimsTarga base(ui.Content.Read("UIGraphics/cpanel/Backgrounds/UniversalBack.tga"));
    universal_ = CreateImage(base.Width(), base.Height(), base.Rgba());
    patch_ = Bitmap("cpanel/Backgrounds/LivePatch.bmp");
    gadget_ = Bitmap("cpanel/Backgrounds/LiveGadget.bmp");
    people_ = Bitmap("cpanel/People/PeopleTemplate.bmp");
    unknown_ = Bitmap("cpanel/Buttons/UnknownFace.bmp");
    iconFrame_ = Bitmap("cpanel/Buttons/IconFrame.bmp", true);
    const auto masked = [this](const std::string& asset, int columns) {
        const SimsBitmap bitmap(ui_.Content.Read("UIGraphics/cpanel/" + asset));
        return CreateImage(bitmap.Width(), bitmap.Height(),
                           MaskIconFrameCorners(bitmap.Rgba(), bitmap.Width(), bitmap.Height(), columns, 1), true);
    };
    thumbTemplate_ = masked("Catalog/ThumbTemplate.bmp", 4);
    catalogUnknown_ = masked("CatalogUnknown.bmp", 2);
    cancel_ = Bitmap("Other/QueueCancel.bmp");
    greenBars_ = Bitmap("cpanel/Greenbars.bmp");
    redBars_ = Bitmap("cpanel/Redbars.bmp");
    divider_ = CreateImage(2, 1, Base::Bytes{0, 0, 42, 255, 74, 90, 148, 255});
    try {
        divider_ = Bitmap("cpanel/Backgrounds/OptionsToothpkVert.bmp");
    } catch (const std::exception&) {
    }
    const std::array<const char*, 7> buttons{"Mood", "Relationship", "Job", "House", "Personality", "Interest", "Gift"};
    for (std::size_t i = 0; i < buttons.size(); i++)
        buttons_[i] = Bitmap(std::string("cpanel/Buttons/") + buttons[i] + ".bmp");
    for (std::size_t i = 0; i < labels_.size(); i++) {
        const int index = static_cast<int>(i);
        labels_[i] = Text(ui.Strings.MotiveLabel(index, false, Layout::Motives[i]), clockFont_);
        petLabels_[i] = Text(ui.Strings.MotiveLabel(index, true, Layout::Motives[i]), clockFont_);
    }
    needsTitle_ = Text(ui.Strings.NeedsTitle(), ui.Font);
    back_ = ui.LoadTexture("UIGraphics/cpanel/Backgrounds/PanelBack.bmp");
    backPatch_ = ui.LoadTexture("UIGraphics/cpanel/Backgrounds/BackPatch.bmp");
    for (const auto& control : OriginalUniversalControl::All)
        controls_.push_back(ui.LoadTexture("UIGraphics/cpanel/Buttons/" + std::string(control.Asset), true));
}

UIImage OriginalGameplayOverlay::Resource(const GameplayPanelState::Image& reference, const std::string& root,
                                          std::map<std::string, UIImage>& used) {
    if (const auto found = used.find(reference.File); found != used.end()) return found->second;
    if (const auto found = resources_.find(reference.File); found != resources_.end() && root == root_)
        return used.emplace(reference.File, found->second).first->second;
    try {
        const std::filesystem::path file(reference.File);
        if (file.filename() != file) throw ContentError("Gameplay image escapes resource directory");
        const auto path = (std::filesystem::path(root) / file).string();
        if (std::filesystem::file_size(path) > 4u * 1024 * 1024) throw ContentError("Gameplay image is too large");
        const SimsBitmap bitmap(Base::ReadAllBytes(path));
        const int width = bitmap.Width(), height = bitmap.Height();
        if (width > 512 || height > 512 || reference.Columns <= 0 || reference.Rows <= 0 ||
            width % reference.Columns != 0 || height % reference.Rows != 0)
            throw ContentError("Invalid gameplay image dimensions");
        const bool alpha = bitmap.HasAlpha();
        const auto image = CreateImage(
            width, height,
            alpha ? bitmap.Rgba()
                  : MaskIconFrameCorners(bitmap.Rgba(), width, height, reference.Columns, reference.Rows),
            !alpha, false, alpha);
        return used.emplace(reference.File, image).first->second;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s: %s\n", reference.File.c_str(), error.what());
        return {};
    }
}

void OriginalGameplayOverlay::Update(GameplayPanelState next, const std::string& root) {
    next.Validate();
    const auto nowMs = static_cast<std::uint64_t>(std::max(0.0, ui_.CurrentUptime()) * 1000.0);
    UpdateMotiveTracking(next, nowMs);
    std::map<std::string, UIImage> used;

    body_ = {{universal_, {0, -33, 220, 183}},
             {patch_, {7, -3, patch_.Size.Width, patch_.Size.Height}},
             {gadget_, {413, 50, 108, 100}}};

    const auto* selected = next.Selected();
    const bool pet = selected && (selected->Gender.value_or(0) & 6) != 0;
    // Tabs in the C#'s order of panels; only the needs panel is drawn so far.
    const std::array<bool, 7> enabled{
        selected != nullptr,
        selected && selected->Relationships,
        selected && ((selected->HasHumanCareer() && !selected->Fame) || selected->HasPetSkills() || selected->Fame),
        next.House.has_value(),
        selected && selected->Personality,
        selected && selected->HasHumanInterests() && !pet,
        selected && selected->Inventory && !pet};
    const std::array<CGPoint, 7> positions{CGPoint{421, 81}, {489, 54}, {489, 85}, {489, 116},
                                           {457, 85},        {457, 54}, Layout::InventoryButton};
    for (std::size_t i = 0; i < buttons_.size(); i++) {
        if ((pet || !selected) && i >= 5) continue;
        const float column = !enabled[i] ? 0.75f : i == 0 ? 0.25f : 0.0f;
        body_.push_back({buttons_[i],
                         {positions[i].X, positions[i].Y, buttons_[i].Size.Width / 4.0, buttons_[i].Size.Height},
                         {column, 0, 0.25f, 1}});
    }

    const auto household = next.Household();
    const int count = std::min<int>(Layout::MaxHouseholdPortraits, static_cast<int>(household.size()));
    for (int i = 0; i < count; i++) {
        const auto& sim = *household[static_cast<std::size_t>(i)];
        const CGRect rect = Layout::Portrait(i);
        body_.push_back({people_, rect, {sim.Id == next.SelectedSim ? 0.25f : 0.0f, 0, 0.25f, 1}});
        const auto image = sim.Portrait ? Resource(*sim.Portrait, root, used) : UIImage{};
        if (image.Texture) {
            const auto face = Sheet(image, sim.Portrait->Columns, sim.Portrait->Rows);
            body_.push_back({image,
                             {rect.X + rect.Width / 2 - face.Size.Width / 2,
                              rect.Y + rect.Height / 2 - face.Size.Height / 2, face.Size.Width, face.Size.Height},
                             {0, 0, 1.0f / static_cast<float>(sim.Portrait->Columns),
                              1.0f / static_cast<float>(sim.Portrait->Rows)}});
        } else {
            body_.push_back({unknown_, rect, {0, 0, 0.25f, 1.0f / 3.0f}});
        }
    }

    if (selected) {
        const auto bay = Layout::CenteredBay(800);
        for (const auto& x : {bay.DividerLeftX, bay.DividerRightX})
            if (x) body_.push_back({divider_, {*x, 55, 2, 89}});

        const int mood = std::clamp(static_cast<int>((selected->Mood + 100) * 0.05472637f - 5.0f), -5, 5);
        constexpr double BarHeight = 25;
        const auto green = [&](double y, double height, double from) {
            body_.push_back({greenBars_, {425, y, 27, height},
                             {0, static_cast<float>(from / BarHeight), 1, static_cast<float>(height / BarHeight)}});
        };
        const auto red = [&](double height) {
            body_.push_back({redBars_, {425, 123, 27, height}, {0, 0, 1, static_cast<float>(height / BarHeight)}});
        };
        if (mood > 0) {
            const double off = (5 - mood) * 5.0;
            green(53 + off, BarHeight - off, off);
        } else if (mood < 0) {
            red(-mood * 5.0);
        } else {
            green(76, 2, BarHeight - 2);
            red(2);
        }

        // Positions for a panel 800 wide; wider ones move them in Draw.
        const auto& labels = pet ? petLabels_ : labels_;
        const CGPoint title = Layout::NeedsHeaderOrigin(800);
        body_.push_back({needsTitle_, {title.X, title.Y, needsTitle_.Size.Width, needsTitle_.Size.Height}});
        for (std::size_t i = 0; i < labels.size(); i++) {
            const CGRect need = Layout::NeedRect(static_cast<int>(i), 800);
            body_.push_back({labels[i],
                             {need.X + need.Width / 2 - labels[i].Size.Width / 2,
                              need.Y + (10 - clockFont_.LineHeight()) / 2.0, labels[i].Size.Width,
                              labels[i].Size.Height}});
        }
    }

    const int hour = next.Hours % 12 == 0 ? 12 : next.Hours % 12;
    const std::string minutes = (next.Minutes < 10 ? "0" : "") + std::to_string(next.Minutes);
    const auto clock = Text(std::to_string(hour) + ":" + minutes + " " +
                                ui_.Strings.PanelTip(next.Hours < 12 ? 21 : 22, next.Hours < 12 ? "AM" : "PM"),
                            clockFont_, 0x29, 0xe6, 0x5e);
    body_.push_back({clock, {123 - clock.Size.Width / 2, 85, clock.Size.Width, clock.Size.Height}});
    if (next.FamilyFriends) {
        const auto friends = Text(std::to_string(*next.FamilyFriends), clockFont_, 0x29, 0xe6, 0x5e);
        body_.push_back({friends, {80, 132.5, friends.Size.Width, friends.Size.Height}});
    }
    if (next.Budget) {
        const auto money = Text("\xc2\xa7" + Grouped(*next.Budget), ui_.Font, 0x29, 0xe6, 0x5e);
        body_.push_back({money, {178 - money.Size.Width, 125, money.Size.Width, money.Size.Height}});
    }

    queued_.clear();
    if (selected) {
        for (const auto& action : selected->Actions) {
            if (!action.Visible) continue;
            queued_.push_back({action, action.Icon ? Resource(*action.Icon, root, used) : UIImage{}});
        }
    }
    resources_ = std::move(used);
    root_ = root;
    state_ = std::move(next);
}

void OriginalGameplayOverlay::UpdateMotiveTracking(const GameplayPanelState& next, std::uint64_t nowMs) {
    const auto household = next.Household();
    const int minute = next.Hours * 60 + next.Minutes;
    const bool clockReset = lastMinute_ && (minute - *lastMinute_ + 1440) % 1440 > 60;
    const bool otherHousehold =
        !trackers_.empty() && std::none_of(household.begin(), household.end(),
                                           [&](const auto* sim) { return trackers_.count(sim->Id) > 0; });
    if (household.empty() || otherHousehold || clockReset) {
        trackers_.clear();
        lastMotives_.clear();
        lastMinute_.reset();
        trackedSelected_.reset();
        for (auto& arrow : arrows_) arrow.Reset(false, nowMs);
        bars_ = {};
    }
    for (auto it = trackers_.begin(); it != trackers_.end();) {
        const bool here = std::any_of(household.begin(), household.end(),
                                      [&](const auto* sim) { return sim->Id == it->first; });
        if (here) {
            ++it;
        } else {
            lastMotives_.erase(it->first);
            it = trackers_.erase(it);
        }
    }

    const int elapsed = lastMinute_ ? (minute - *lastMinute_ + 1440) % 1440 : 0;
    const bool sampled = !household.empty() && (!lastMinute_ || elapsed > 0);
    const int steps = std::min(elapsed, 10);
    for (const auto* sim : household) {
        const auto current = MotiveVector(*sim);
        const auto found = trackers_.find(sim->Id);
        if (found == trackers_.end()) {
            auto& trackers = trackers_[sim->Id];
            for (std::size_t i = 0; i < trackers.size(); i++) trackers[i].Record(current[i]);
        } else if (sampled) {
            const auto previous = lastMotives_.count(sim->Id) ? lastMotives_[sim->Id] : current;
            for (int step = 1; step <= steps; step++) {
                for (std::size_t i = 0; i < current.size(); i++) {
                    const float between = static_cast<float>(previous[i]) +
                                          static_cast<float>(current[i] - previous[i]) *
                                              (static_cast<float>(step) / static_cast<float>(steps));
                    found->second[i].Record(step == steps ? current[i]
                                                          : Layout::MotiveRateTracker::RoundHalfAwayFromZero(between));
                }
            }
        } else {
            continue;
        }
        lastMotives_[sim->Id] = current;
    }
    if (sampled) lastMinute_ = minute;

    const auto* selected = next.Selected();
    if (!selected) {
        if (trackedSelected_) {
            trackedSelected_.reset();
            for (auto& arrow : arrows_) arrow.Reset(false, nowMs);
        }
        return;
    }
    const auto current = MotiveVector(*selected);
    const bool changed = trackedSelected_ != selected->Id;
    trackedSelected_ = selected->Id;
    const auto found = trackers_.find(selected->Id);
    const bool tracked = found != trackers_.end();
    const bool effects = ui_.InterfaceEffects;
    for (std::size_t i = 0; i < current.size(); i++) {
        if (changed) {
            bars_[i].Reset(current[i], nowMs, effects);
            arrows_[i].Reset(tracked, nowMs);
        } else {
            bars_[i].SetValue(current[i], nowMs, effects);
        }
        if (tracked && (changed || sampled)) arrows_[i].Update(found->second[i].Rate(), nowMs, effects);
    }
}

void OriginalGameplayOverlay::AppendNeeds(double top, std::uint64_t nowMs, std::vector<UIPart>& parts) {
    for (std::size_t i = 0; i < bars_.size(); i++) {
        const CGRect need = Layout::NeedRect(static_cast<int>(i), 800);
        const auto bar = bars_[i].Evaluate(nowMs);
        const int width = Layout::BarWidth(bars_[i].Value());
        const std::array<std::uint32_t, 3> barKey{static_cast<std::uint32_t>(width), bar.GreenRgb, bar.RedRgb};
        auto& barImage = barImages_[i];
        if (!barImage.Image.Texture || barImage.Key != barKey)
            barImage = {barKey, SolidBar(60, 5, width, Layout::MotiveColorRamp::UnpackRgb(bar.GreenRgb),
                                         Layout::MotiveColorRamp::UnpackRgb(bar.RedRgb))};
        parts.push_back({barImage.Image, {need.X + 20, need.Y + 12 + top, 60, 5}});

        const auto arrows = arrows_[i].Evaluate(nowMs);
        if (!arrows.Visible) continue;
        std::array<std::uint32_t, 6> key{arrows.Rising ? 1u : 0u};
        std::copy(arrows.Colors.begin(), arrows.Colors.end(), key.begin() + 1);
        auto& cached = arrowImages_[i];
        if (!cached.Image.Texture || cached.Key != key) {
            Base::Bytes pixels(19 * 5 * 4);
            const CGRect strip = Layout::MotiveArrowStripRect({0, 0, 0, 0}, arrows.Rising);
            for (int arrow = 0; arrow < 5; arrow++) {
                const auto color = arrows.Colors[static_cast<std::size_t>(arrow)];
                if (color == Layout::MotiveArrowBackgroundRgb) continue;
                const auto rgb = Layout::MotiveColorRamp::UnpackRgb(color);
                const int left = static_cast<int>(Layout::MotiveArrowOrigin({0, 0, 0, 0}, arrows.Rising, arrow).X - strip.X);
                for (int y = 0; y < 5; y++) {
                    for (int x = 0; x < 3; x++) {
                        if (!Layout::MotiveArrowMaskPixel(arrows.Rising, x, y)) continue;
                        const auto offset = static_cast<std::size_t>(y * 19 + left + x) * 4;
                        pixels[offset] = rgb.X;
                        pixels[offset + 1] = rgb.Y;
                        pixels[offset + 2] = rgb.Z;
                        pixels[offset + 3] = 255;
                    }
                }
            }
            cached = {key, CreateImage(19, 5, pixels)};
        }
        const CGRect place = Layout::MotiveArrowStripRect(need, arrows.Rising);
        parts.push_back({cached.Image, {place.X, place.Y + top, place.Width, place.Height}});
    }
}

int OriginalGameplayOverlay::ShownActions(double width) const {
    return std::min(static_cast<int>(queued_.size()), std::max(0, static_cast<int>((width - 32) / 50)));
}

void OriginalGameplayOverlay::AppendQueue(double width, std::vector<UIPart>& parts) const {
    const int shown = ShownActions(width);
    for (int i = 0; i < shown; i++) {
        const auto& [action, icon] = queued_[static_cast<std::size_t>(i)];
        CGRect rect = Layout::Action(i);
        // Action rects are on the canvas, not the panel.
        if (icon.Texture && action.Icon) {
            const auto columns = static_cast<float>(action.Icon->Columns), rows = static_cast<float>(action.Icon->Rows);
            const auto face = Sheet(icon, action.Icon->Columns, action.Icon->Rows);
            const double w = face.Size.Width, h = face.Size.Height, scale = std::min({1.0, 45 / w, 45 / h});
            const bool portrait = action.Icon->Columns == 3 || action.Icon->Rows == 3 ||
                                  (action.Icon->Columns == 4 && action.Icon->Rows == 3) ||
                                  (std::lround(w) == 35 && std::lround(h) == 41);
            if (portrait)
                parts.push_back({people_, rect, {0, 0, 0.25f, 1}});
            else if (w * scale < 45 || h * scale < 45)
                parts.push_back({thumbTemplate_, rect, {0, 0, 0.25f, 1}});
            const float row = action.Icon->Columns == 1 && action.Icon->Rows == 3 ? 1.0f : 0.0f;
            parts.push_back({icon,
                             {rect.X + rect.Width / 2 - w * scale / 2, rect.Y + rect.Height / 2 - h * scale / 2,
                              w * scale, h * scale},
                             {0, row / rows, 1 / columns, 1 / rows}});
        } else {
            parts.push_back({catalogUnknown_, rect, {0, 0, 0.5f, 1}});
        }
        parts.push_back({iconFrame_, rect, {action.Active ? 0.5f : 0.0f, 0, 0.5f, 1}});
        if (action.CancelRequested) parts.push_back({cancel_, rect});
    }
}

// The strip behind the panel: its left part as it is, one column stretched, and the bevel at the right.
void OriginalGameplayOverlay::AppendBack(const UIFrame& frame, std::vector<UIDraw>& draws) const {
    const CGSize canvas = frame.Logical();
    const auto slices = OriginalUIScalingLayout::GetPanelBackLayout(canvas.Width, true, 800, back_->Width());
    const double top = canvas.Height - 100, left = OriginalUIScalingLayout::PanelBackLayout::PanelOriginX;
    const float column = 1.0f / static_cast<float>(std::max(1, back_->Width()));
    const auto slice = [&](double x, double width, double from, double columns) {
        if (width <= 0) return;
        draws.push_back({back_, ScaledRect({x, top, width, 100}, frame.Scale),
                         {static_cast<float>(from) * column, 0, static_cast<float>(columns) * column, 1}, 1});
    };
    draws.push_back({backPatch_,
                     ScaledRect({168, top, static_cast<double>(backPatch_->Width()),
                                 static_cast<double>(backPatch_->Height())},
                                frame.Scale),
                     {0, 0, 1, 1}, 1});
    slice(left, slices.LeftBodyWidth, 0, slices.LeftBodyWidth);
    slice(left + slices.LeftBodyWidth, slices.StretchBodyWidth, slices.StretchSampleColumn, 1);
    slice(slices.RightCapX, slices.RightCapWidth, slices.RightCapStartColumn, slices.RightCapWidth);
}

void OriginalGameplayOverlay::AppendControls(const UIFrame& frame, std::vector<UIDraw>& draws) const {
    const bool live = !ui_.LiveModeLocked && !ui_.BuyMode && !ui_.BuildMode && !ui_.OptionsMode && !ui_.CameraVisible;
    using Action = OriginalUniversalControl::Action;
    for (std::size_t i = 0; i < controls_.size(); i++) {
        const auto& control = OriginalUniversalControl::All[i];
        bool selected = false;
        switch (control.Kind) {
            case Action::Live: selected = live; break;
            case Action::Buy: selected = ui_.BuyMode; break;
            case Action::Build: selected = ui_.BuildMode; break;
            case Action::WallsUp: selected = ui_.WallMode == "up"; break;
            case Action::WallsCutaway: selected = ui_.WallMode == "cutaway"; break;
            case Action::WallsDown: selected = ui_.WallMode == "down"; break;
            case Action::Story1: selected = !ui_.RoofsVisible && ui_.ViewLevel == 1; break;
            case Action::Story2: selected = !ui_.RoofsVisible && ui_.ViewLevel == 2; break;
            case Action::Roofs: selected = ui_.RoofsVisible; break;
            case Action::Options: selected = ui_.OptionsMode; break;
            default: break;
        }
        const bool enabled = control.Kind != Action::Live || !ui_.LiveModeLocked;
        const float state = !enabled ? 3.0f : selected ? 1.0f : 0.0f;
        CGSize size = control.Size;
        if (control.Kind == Action::Help)
            size = {controls_[i]->Width() / 4.0, static_cast<double>(controls_[i]->Height())};
        const CGRect rect = control.Rect(frame.Logical(), size);
        draws.push_back({controls_[i], ScaledRect(rect, frame.Scale), {state / 4, 0, 0.25f, 1}, 1});
    }
}

void OriginalGameplayOverlay::Draw(const UIFrame& frame, std::vector<UIDraw>& draws) {
    const CGSize canvas = frame.Logical();
    const double top = canvas.Height - 150;
    std::vector<UIPart> parts;
    if (!state_) parts.push_back({universal_, {0, top - 33, 220, 183}});
    for (const auto& part : body_) {
        if (ui_.PanelMinimized && part.Rect.X >= 220) continue;
        parts.push_back(part);
        parts.back().Rect.Y += top;
    }
    if (!ui_.PanelMinimized && state_ && state_->Selected())
        AppendNeeds(top, static_cast<std::uint64_t>(std::max(0.0, ui_.CurrentUptime()) * 1000.0), parts);
    AppendQueue(canvas.Width, parts);
    if (!ui_.PanelMinimized) AppendBack(frame, draws);
    Append(draws, parts, frame.Scale);
    AppendControls(frame, draws);
}

bool OriginalGameplayOverlay::Covers(const UIFrame& frame, CGPoint point) const {
    const CGPoint local = frame.Local(point);
    const CGSize canvas = frame.Logical();
    if (CGRect{0, canvas.Height - 183, 220, 183}.Contains(local)) return true;
    for (int i = 0; i < ShownActions(canvas.Width); i++)
        if (Layout::Action(i).Contains(local)) return true;
    if (ui_.PanelMinimized) return false;
    return (local.Y >= canvas.Height - 100 && local.X >= 0 && local.X <= canvas.Width) ||
           CGRect{220, canvas.Height - 150, 193, 150}.Contains(local);
}

bool OriginalGameplayOverlay::Press(const UIFrame& frame, CGPoint point) {
    CGPoint local = frame.Local(point);
    for (int i = 0; i < ShownActions(frame.Logical().Width); i++) {
        auto& action = queued_[static_cast<std::size_t>(i)].Action;
        if (!Layout::Action(i).Contains(local)) continue;
        if (action.Cancellable && !action.CancelRequested && !ui_.OptionsMode && ui_.CancelChosen) {
            action.CancelRequested = true;  // until the server says so itself
            ui_.CancelChosen(action.Token);
        }
        return false;
    }
    for (std::size_t i = 0; i < controls_.size(); i++) {
        const auto& control = OriginalUniversalControl::All[i];
        if (!control.Rect(frame.Logical()).Contains(frame.Local(point))) continue;
        if (ui_.ControlChosen) ui_.ControlChosen(control.Kind);
        return false;
    }
    if (!state_ || ui_.PanelMinimized || !ui_.SimChosen) return false;
    local.Y -= frame.Logical().Height - 150;
    const auto household = state_->Household();
    const int count = std::min<int>(Layout::MaxHouseholdPortraits, static_cast<int>(household.size()));
    for (int i = 0; i < count; i++) {
        if (!Layout::Portrait(i).Contains(local)) continue;
        ui_.SimChosen(household[static_cast<std::size_t>(i)]->Id);
        break;
    }
    return false;
}

}  // namespace SimsSDL
