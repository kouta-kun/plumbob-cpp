#include "Base/FloatClass.hpp"
#include "Base/GsImage.hpp"
#include "SimsSDL/Core/LotScene.hpp"
#include "SimsSDL/UI/OriginalNeighborhoodOverlay.hpp"

#include "SimsSimulation/BitmapCodec.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <limits>

#include "Base/Base64.hpp"
#include "Base/File.hpp"
#include "Base/Json.hpp"
#include "Base/Path.hpp"
#include "SimsSDL/Core/GeometryAndJsonPrimitives.hpp"
#include "SimsSDL/Core/NeighborhoodLogic.hpp"
#include "SimsSDL/Core/OriginalUiLayouts.hpp"
#include "SimsSDL/Core/PlacementTooltip.hpp"

namespace SimsSDL {

// --- BannerActions -----------------------------------------------------------------------------------------------

std::vector<BannerAction> BannerActions::ActionsForMapMode(int mode) {
    if (mode == 1) {
        std::vector<BannerAction> all(AllCases.begin(), AllCases.end());
        std::erase(all, BannerAction::ReturnHome);
        return all;
    }
    std::vector<BannerAction> list{BannerAction::ReturnHome, BannerAction::Internet, BannerAction::SimsLogo,
                                   BannerAction::ImportFamily, BannerAction::Bulldoze};
    if (mode == 7) list.push_back(BannerAction::SelectFamily);
    return list;
}

float BannerActions::RingCenterX1x(BannerAction action) {
    switch (action) {
        case BannerAction::Internet: return 19.97f;
        case BannerAction::SelectFamily: return 24.32f;
        case BannerAction::ImportFamily: return 24.56f;
        case BannerAction::Downtown: return 24.87f;
        case BannerAction::ReturnHome: return 27.14f;
        case BannerAction::Quit: return 25.59f;
        default: return 25.22f;
    }
}

std::string BannerActions::Resource(BannerAction action, int mapMode) {
    switch (action) {
        case BannerAction::Bulldoze:
            return mapMode == 1 ? "UIGraphics/NghUI/Bulldoze.bmp" : "UIGraphics/Downtown/Bulldoze.bmp";
        case BannerAction::Quit: return "UIGraphics/NghUI/Exit.bmp";
        case BannerAction::Internet: return "UIGraphics/NghUI/InetBtn.bmp";
        case BannerAction::Credits: return "UIGraphics/Nbhd/CreditBtn.BMP";
        case BannerAction::ImportFamily:
            switch (mapMode) {
                case 2: return "UIGraphics/Downtown/Import.bmp";
                case 3: return "UIGraphics/VIsland/Import.bmp";
                case 5: return "UIGraphics/Studiotown/Import.bmp";
                case 7: return "UIGraphics/Magicland/Import.bmp";
                default: return "UIGraphics/NghUI/Import.bmp";
            }
        case BannerAction::Downtown: return "UIGraphics/NghUI/Downtown.bmp";
        case BannerAction::SimsLogo: return "UIGraphics/Downtown/TheSimsLogo.bmp";
        case BannerAction::Vacation: return "UIGraphics/NghUI/Vacation.bmp";
        case BannerAction::Rezone: return "UIGraphics/NghUI/Rezone.bmp";
        case BannerAction::StudioTown: return "UIGraphics/NghUI/Studiotown.bmp";
        case BannerAction::MagicTown: return "UIGraphics/NghUI/Magicland.bmp";
        case BannerAction::ReturnHome: return "UIGraphics/Downtown/Return.bmp";
        default: return "UIGraphics/NghUI/MoveIn.bmp";
    }
}

CGPoint BannerActions::Position(BannerAction action, int mapMode) {
    switch (action) {
        case BannerAction::SelectFamily: return {200, 0};
        case BannerAction::Bulldoze: return {mapMode == 1 ? 300.0 : 373.0, 0};
        case BannerAction::Quit: return {600, 0};
        case BannerAction::Internet: return {758, 0};
        case BannerAction::Credits: return {195, 540};
        case BannerAction::Neighborhoods: return {150, 0};
        case BannerAction::ImportFamily: return {mapMode == 1 ? 250.0 : 422.0, 0};
        case BannerAction::Downtown: return {400, 0};
        case BannerAction::SimsLogo: return {5, 0};
        case BannerAction::Vacation: return {450, 0};
        case BannerAction::Rezone: return {350, 0};
        case BannerAction::StudioTown: return {500, 0};
        case BannerAction::MagicTown: return {550, 0};
        case BannerAction::ReturnHome: return {323, 0};
    }
    return {0, 0};
}

int BannerActions::FrameCount(BannerAction action) { return action == BannerAction::SimsLogo ? 1 : 4; }

int BannerActions::TooltipIndex(BannerAction action) {
    switch (action) {
        case BannerAction::SelectFamily: return 0;
        case BannerAction::Bulldoze: return 1;
        case BannerAction::Quit: return 2;
        case BannerAction::Internet: return 3;
        case BannerAction::ImportFamily: return 6;
        case BannerAction::Downtown: return 7;
        case BannerAction::Credits:
        case BannerAction::SimsLogo: return 8;
        case BannerAction::Vacation: return 9;
        case BannerAction::Rezone: return 10;
        case BannerAction::StudioTown: return 11;
        case BannerAction::MagicTown: return 12;
        default: return 0;
    }
}

std::string BannerActions::FallbackTooltip(BannerAction action) {
    static constexpr std::array<const char*, 13> FallbackTooltips{
        "Select or Create Family",
        "Evict or Bulldoze",
        "Quit",
        "View Web Pages",
        "Switch To Previous Neighborhood",
        "Switch To Next Neighborhood",
        "Import Family",
        "Switch to Downtown View",
        "Credits",
        "Switch to Vacation Island View",
        "Evict or Rezone",
        "Switch to Studio Town View",
        "Switch to Magic Town View",
    };
    if (action == BannerAction::ReturnHome) return "Return to Neighborhood View";
    if (action == BannerAction::Neighborhoods) return "Choose Neighborhood";
    return FallbackTooltips[static_cast<std::size_t>(TooltipIndex(action))];
}

std::optional<int> BannerActions::MapMode(BannerAction action) {
    switch (action) {
        case BannerAction::Downtown: return 2;
        case BannerAction::Vacation: return 3;
        case BannerAction::StudioTown: return 5;
        case BannerAction::MagicTown: return 7;
        default: return std::nullopt;
    }
}

std::optional<std::string> BannerActions::RequiredPackFolder(BannerAction action) {
    switch (action) {
        case BannerAction::Downtown: return "ExpansionPack3";
        case BannerAction::Vacation: return "ExpansionPack4";
        case BannerAction::StudioTown: return "ExpansionPack6";
        case BannerAction::MagicTown: return "ExpansionPack7";
        default: return std::nullopt;
    }
}

std::optional<int> BannerActions::MissingPackTooltipIndex(BannerAction action) {
    switch (action) {
        case BannerAction::Downtown: return 0;
        case BannerAction::Vacation: return 1;
        case BannerAction::StudioTown: return 3;
        case BannerAction::MagicTown: return 4;
        default: return std::nullopt;
    }
}

// --- loading -----------------------------------------------------------------------------------------------------

namespace {

int Whole(const Base::Json& object, const char* name, int fallback = 0) {
    const auto* value = object.Find(name);
    if (!value || !value->IsNumber()) return fallback;
    return value->TryInt32().value_or(fallback);
}

std::optional<int> OptionalWhole(const Base::Json& object, const char* name) {
    const auto* value = object.Find(name);
    return value && value->IsNumber() ? value->TryInt32() : std::nullopt;
}

float Real(const Base::Json& object, const char* name) {
    const auto* value = object.Find(name);
    if (!value || !value->IsNumber()) return 0;
    return static_cast<float>(value->TryDouble().value_or(0));
}

std::optional<std::string> String(const Base::Json& object, const char* name) {
    const auto* value = object.Find(name);
    return value ? value->TryString() : std::nullopt;
}

std::optional<bool> Flag(const Base::Json& object, const char* name) {
    const auto* value = object.Find(name);
    return value && value->IsBool() ? std::optional(value->GetBoolean()) : std::nullopt;
}

const std::vector<Base::Json>& Items(const Base::Json& object, const char* name) {
    static const std::vector<Base::Json> none;
    const auto* value = object.Find(name);
    return value && value->IsArray() ? value->Items() : none;
}

OriginalNeighborhoodOverlay::Entry ReadEntry(const Base::Json& json) {
    OriginalNeighborhoodOverlay::Entry entry;
    entry.House = Whole(json, "house");
    entry.X = Real(json, "x");
    entry.Y = Real(json, "y");
    entry.ClosedImagePath = String(json, "closedImagePath").value_or("");
    entry.OpenImagePath = String(json, "openImagePath").value_or("");
    entry.ClosedImageWidth = Whole(json, "closedImageWidth");
    entry.ClosedImageHeight = Whole(json, "closedImageHeight");
    entry.OpenImageWidth = Whole(json, "openImageWidth");
    entry.OpenImageHeight = Whole(json, "openImageHeight");
    entry.XOff = Whole(json, "xOff");
    entry.BaseYOff = Whole(json, "baseYOff");
    entry.AddYOff = Whole(json, "addYOff");
    entry.Occupied = Flag(json, "occupied").value_or(false);
    entry.Residential = Flag(json, "residential").value_or(false);
    entry.AvailableForCreation = Flag(json, "availableForCreation").value_or(false);
    entry.Community = Flag(json, "community").value_or(false);
    entry.Price = OptionalWhole(json, "price");
    entry.FilterFlags = OptionalWhole(json, "filterFlags");
    entry.StreetTemplate = String(json, "streetTemplate");
    entry.FamilyName = String(json, "familyName");
    entry.PopupName = String(json, "popupName");
    entry.PopupDescription = String(json, "popupDescription");
    entry.FamilyNetWorth = OptionalWhole(json, "familyNetWorth");
    entry.FamilyCashBalance = OptionalWhole(json, "familyCashBalance");
    entry.FamilyFriends = OptionalWhole(json, "familyFriends");
    entry.Bulldozed = Flag(json, "bulldozed");
    entry.LotHasHouse = Flag(json, "lotHasHouse");
    entry.TutorialHouse = Flag(json, "tutorialHouse").value_or(false);
    entry.OnVacation = Flag(json, "onVacation").value_or(false);
    for (const auto& image : Items(json, "memberImages")) entry.MemberImages.push_back(image.TryString());
    return entry;
}

UIImage ClassicBitmapImage(const GameContent& content, const std::string& path) {
    return DecodeImage(content.Read(path));
}

// Four frames as in the game's button sheets: normal, pressed, under the pointer, disabled.
UIImage NeighborhoodsButton(CGSize sheet) {
    const int frame = std::max(16, static_cast<int>(sheet.Width) / 4), height = std::max(16, static_cast<int>(sheet.Height));
    const int width = frame * 4;
    Base::Bytes rgba(static_cast<std::size_t>(width) * height * 4);
    constexpr std::array<std::array<std::uint8_t, 3>, 4> Colors{
        {{195, 205, 205}, {0, 255, 255}, {255, 255, 255}, {108, 120, 152}}};
    const int size = std::min(frame, height);
    for (int state = 0; state < 4; state++) {
        for (int y = 0; y < height; y++) {
            for (int x = 0; x < frame; x++) {
                const float dx = x + 0.5f - frame * 0.5f, dy = y + 0.5f - height * 0.5f;
                if (std::hypot(dx, dy) > size * 0.45f) continue;
                // Three houses: a triangle on a box, the middle one higher.
                const float u = dx / size, v = dy / size;
                bool house = false;
                for (const auto& [cx, cy] : {std::pair{-0.22f, 0.08f}, std::pair{0.0f, -0.08f}, std::pair{0.22f, 0.08f}}) {
                    const float a = std::abs(u - cx), b = v - cy;
                    house = house || (a < 0.09f && b >= 0 && b < 0.16f) || (b < 0 && b > -0.12f && a < 0.12f + b);
                }
                auto* out = &rgba[(static_cast<std::size_t>(y) * width + state * frame + x) * 4];
                const auto& color = Colors[static_cast<std::size_t>(state)];
                out[0] = house ? color[0] : 30;
                out[1] = house ? color[1] : 48;
                out[2] = house ? color[2] : 112;
                out[3] = 255;
            }
        }
    }
    return CreateImage(width, height, rgba);
}

UIImage TryBannerImage(const GameContent& content, const std::string& path) {
    try {
        return ClassicBitmapImage(content, path);
    } catch (const std::exception&) {
        return {};
    }
}

SimsBitmapFont TooltipFont(const GameContent& content, const SimsBitmapFont& font) {
    for (const char* path : {"UIGraphics/Fonts/variablesans_09.ffn", "UIGraphics/Fonts/variablesans_08.ffn"}) {
        try {
            return SimsBitmapFont(content.Read(path));
        } catch (const std::exception&) {
        }
    }
    return font;
}

// A file the manifest names, which must be in the session.
std::string ResolveSessionFile(const std::filesystem::path& root, const std::string& path) {
    const std::filesystem::path named(path);
    // ResolveRealPath, not std::filesystem: on the PS2 that would misread a device path.
    const std::filesystem::path resolved = LotScene::ResolveRealPath((named.is_absolute() ? named : root / named).string());
    const auto prefix = root.string() + "/";
    if (path.empty() || !resolved.string().starts_with(prefix) || !std::filesystem::is_regular_file(resolved))
        throw ContentError("Neighborhood file escapes its session: " + path);
    return resolved.string();
}

// Without a size, at most 64 pixels each way.
SimsBitmap ReadHouseBitmap(const std::filesystem::path& root, const std::string& path, std::optional<int> width,
                           std::optional<int> height) {
    const auto file = ResolveSessionFile(root, path);
    if (std::filesystem::file_size(file) > 4 * 1024 * 1024)
        throw ContentError("Neighborhood house image escapes its session or exceeds 4 MiB");
    SimsBitmap bitmap(Base::ReadAllBytes(file));
    const bool validWidth = width ? bitmap.Width() == *width : bitmap.Width() <= 64;
    const bool validHeight = height ? bitmap.Height() == *height : bitmap.Height() <= 64;
    if (!validWidth || !validHeight)
        throw ContentError("Neighborhood house image dimensions differ from its manifest");
    return bitmap;
}

float GammaCoverageToLinear(float gammaAlpha) {
    const float clamped = std::clamp(gammaAlpha, 0.0f, 1.0f);
    if (clamped <= 0.0f || clamped >= 1.0f) return clamped;
    return 1.0f - std::pow(1.0f - clamped, 1.8f);
}

float ReadRolloverInteriorAlpha(const GameContent& content) {
    try {
        const SimsBitmap alpha(content.Read("UIGraphics/Nbhd/HotSpotPopupBkgAlpha.bmp"));
        if (alpha.Width() > 0 && alpha.Height() > 0) {
            const auto centre = static_cast<std::size_t>((alpha.Height() / 2) * alpha.Width() + alpha.Width() / 2) * 4;
            return alpha.Rgba()[centre] / 255.0f;
        }
    } catch (const std::exception&) {
    }
    return 176.0f / 255.0f;
}

void NineSlice(const UIImage& image, const CGRect& rect, double edge, double sourceEdge, float opacity,
               std::vector<UIPart>& items) {
    const auto snap = [&](double value) { return opacity < 1.0f ? std::round(value) : value; };
    const double minX = snap(rect.MinX()), maxX = snap(rect.MaxX()), minY = snap(rect.MinY()), maxY = snap(rect.MaxY());
    const double width = std::max(0.0, maxX - minX), height = std::max(0.0, maxY - minY);
    double clamped = std::min(edge, std::min(width / 2.0, height / 2.0));
    if (opacity < 1.0f) clamped = std::min(std::round(clamped), std::floor(std::min(width, height) / 2.0));
    const auto u = static_cast<float>(std::min(1.0 / 3.0, sourceEdge / std::max(1.0, image.Size.Width)));
    const auto v = static_cast<float>(std::min(1.0 / 3.0, sourceEdge / std::max(1.0, image.Size.Height)));
    const double xs[] = {minX, minX + clamped, maxX - clamped, maxX};
    const double ys[] = {minY, minY + clamped, maxY - clamped, maxY};
    const float us[] = {0.0f, u, 1.0f - u, 1.0f};
    const float vs[] = {0.0f, v, 1.0f - v, 1.0f};
    for (int row = 0; row < 3; row++) {
        for (int column = 0; column < 3; column++) {
            const double w = xs[column + 1] - xs[column], h = ys[row + 1] - ys[row];
            if (w <= 0 || h <= 0) continue;
            items.push_back({image, {xs[column], ys[row], w, h},
                             {us[column], vs[row], us[column + 1] - us[column], vs[row + 1] - vs[row]}, opacity});
        }
    }
}

}  // namespace

OriginalNeighborhoodOverlay::OriginalNeighborhoodOverlay(const GameContent& content, const std::string& manifestPath,
                                                         const std::string& sessionPath, const SimsBitmapFont& font)
    : strings_(content), font_(font), tooltipFont_(TooltipFont(content, font)) {
    const float interiorGammaAlpha = ReadRolloverInteriorAlpha(content);
    const float interiorLinearOpacity = GammaCoverageToLinear(interiorGammaAlpha);
    rolloverBackgroundOpacity_ = interiorLinearOpacity;
    {
        auto file = content.Read("UIGraphics/Nbhd/HotSpotPopupTiler.tga");
        if (Base::GsImage::Is(file)) {  // the PS2's disc has its alpha worked out already (tools/index/gsi.cpp)
            rolloverBackground_ = DecodeTarga(std::move(file));
        } else {
            const SimsTarga tiler(file);
            auto rgba = tiler.Rgba();
            if (interiorLinearOpacity > 0.0f) {
                for (std::size_t i = 0; i < rgba.size(); i += 4) {
                    const auto raw = rgba[i + 3];
                    if (raw == 0 || raw == 255) continue;
                    const float coverage = GammaCoverageToLinear(raw / 255.0f * interiorGammaAlpha);
                    rgba[i + 3] = static_cast<std::uint8_t>(
                        std::clamp(std::nearbyint(255.0f * coverage / interiorLinearOpacity), 0.0f, 255.0f));
                }
            }
            rolloverBackground_ = CreateImage(tiler.Width(), tiler.Height(), rgba);
        }
    }

    if (std::filesystem::file_size(manifestPath) > 4 * 1024 * 1024)
        throw ContentError("Neighborhood manifest exceeds 4 MiB");
    const auto data = Base::ReadAllBytes(manifestPath);
    const auto manifest = Base::Json::Parse(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()));

    mode_ = Whole(manifest, "mode");
    canvasWidth_ = Whole(manifest, "canvasWidth");
    canvasHeight_ = Whole(manifest, "canvasHeight");
    houseScale_ = Real(manifest, "scale");
    pulsate_ = Flag(manifest, "pulsate").value_or(false);
    const int frameDuration = Whole(manifest, "frameDuration");
    frameDuration_ = frameDuration / 60.0;
    music_ = String(manifest, "music").value_or("");
    importEnabled_ = Flag(manifest, "importEnabled").value_or(false);
    for (const auto& json : Items(manifest, "families")) {
        Family family;
        family.Id = Whole(json, "id");
        family.Name = String(json, "name").value_or("");
        family.Budget = Whole(json, "budget");
        family.NetWorth = Whole(json, "netWorth");
        family.Friends = Whole(json, "friends");
        family.MagiCoins = OptionalWhole(json, "magiCoins");
        for (const auto& member : Items(json, "members")) family.Members.push_back(member.TryString().value_or(""));
        for (const auto& thumbnail : Items(json, "memberThumbnails")) {
            std::optional<Base::Bytes> bytes;
            if (const auto text = thumbnail.TryString()) {
                try {
                    bytes = Base::FromBase64(*text);
                } catch (const std::exception&) {
                }
            }
            family.MemberThumbnails.push_back(std::move(bytes));
        }
        families_.push_back(std::move(family));
    }
    for (const auto& json : Items(manifest, "imports")) {
        if (imports_.size() >= 256) break;
        Import import;
        import.File = String(json, "file").value_or("");
        import.FamilyName = String(json, "familyName").value_or("");
        import.House = Whole(json, "house");
        for (const auto& member : Items(json, "members"))
            if (const auto text = member.TryString()) import.Members.push_back(*text);
        imports_.push_back(std::move(import));
    }

    vacationMark_ = TryBannerImage(content, mode_ == 3 ? "UIGraphics/VIsland/no_vacancy.bmp"
                                                       : "UIGraphics/VIsland/vacationlogosmall.bmp");
    if (mode_ == 7) {
        try {
            for (int i = 1; i <= 16; i++) {
                auto file = content.Read("UIGraphics/Magicland/Nhood_balloon" + std::to_string(i) + ".bmp");
                if (Base::GsImage::Is(file)) {  // padded already
                    balloonFrames_.push_back(DecodeImage(std::move(file)));
                    continue;
                }
                const SimsBitmap bitmap(file);
                if (bitmap.Width() == 64 && bitmap.Height() == 64) {
                    // A keyed border, so that sampling does not take the other edge's colour.
                    Base::Bytes padded(66 * 66 * 4, 255);
                    for (std::size_t p = 1; p < padded.size(); p += 4) padded[p] = 0;
                    for (int y = 0; y < 64; y++)
                        std::copy_n(bitmap.Rgba().data() + y * 64 * 4, 64 * 4, padded.data() + ((y + 1) * 66 + 1) * 4);
                    balloonFrames_.push_back(CreateImage(66, 66, padded, true));
                } else {
                    balloonFrames_.push_back(CreateImage(bitmap.Width(), bitmap.Height(), bitmap.Rgba(), true));
                }
            }
        } catch (const std::exception&) {
            balloonFrames_.clear();
        }
    }

    for (const auto action : BannerActions::ActionsForMapMode(mode_)) {
        bool present = true;
        if (const auto folder = BannerActions::RequiredPackFolder(action)) {
            const auto path = Base::Path::Combine(content.Root(), *folder);
            present = Base::Directory::Exists(path) || Base::FileExists(path);
        }
        if (present) installedBannerActions_[action] = true;

        const auto missing = BannerActions::MissingPackTooltipIndex(action);
        if (!present && missing)
            bannerTooltips_[action] = strings_.MissingPackTip(*missing, "Please purchase the expansion pack to use this");
        else if (action == BannerAction::Neighborhoods)
            // The C# takes game string 0 for it, which is the family button's.
            bannerTooltips_[action] = BannerActions::FallbackTooltip(action);
        else if (action == BannerAction::ReturnHome)
            bannerTooltips_[action] = strings_.ReturnTip(BannerActions::FallbackTooltip(action));
        else
            bannerTooltips_[action] = strings_.NeighborhoodButtonTip(BannerActions::TooltipIndex(action),
                                                                     BannerActions::FallbackTooltip(action));
    }
    RebuildBannerChrome(content);

    const auto& entries = Items(manifest, "entries");
    const auto& layers = Items(manifest, "animationLayers");
    if (Whole(manifest, "schemaVersion") != 2 || mode_ <= 0 || canvasWidth_ != 800 || canvasHeight_ != 600 ||
        !Base::IsFinite(houseScale_) || houseScale_ <= 0 || houseScale_ > 4 || entries.size() > 256 ||
        frameDuration <= 0 || frameDuration > 600 || layers.size() > 16)
        throw ContentError("Invalid neighborhood manifest");

    const std::filesystem::path root = LotScene::ResolveRealPath(sessionPath);

    // The PS2's disc holds the background in strips of 75 rows under its name, and the frames of the animations cut to
    // their boxes, all as the GS draws them: nothing is decoded or put together here.
    const auto backgroundName = String(manifest, "backgroundResource").value_or("");
    std::vector<UIImage> strips;
    try {
        for (int i = 0; i * 75 < canvasHeight_; i++) {
            auto file = content.Read(backgroundName + "~" + std::to_string(i));
            strips.push_back(DecodeImage(std::move(file)));
        }
    } catch (const ContentError&) {
        strips.clear();
    }
    basePatches_.clear();

    Base::Bytes backgroundData;
    if (strips.empty()) {
        backgroundData = String(manifest, "backgroundImagePath")
                             ? Base::ReadAllBytes(ResolveSessionFile(root, *String(manifest, "backgroundImagePath")))
                             : content.Read(backgroundName);
        const SimsBitmap header(backgroundData, std::pair{0, 0});  // checked; its pixels are read below
        if (header.Width() != canvasWidth_ || header.Height() != canvasHeight_)
            throw ContentError("Neighborhood background dimensions differ from its manifest");
    }
    // What each layer's first frame adds to the background: only the box around what is not the key colour is kept.
    struct Patch {
        int X = 0, Y = 0, Width = 0, Height = 0;
        Base::Bytes Rgba;
    };
    std::vector<Patch> patches;
    const auto keyed = [](const std::uint8_t* p) { return p[0] >= 180 && p[1] <= 70 && p[2] >= 180; };

    for (const auto& layer : layers) {
        const float positionX = Real(layer, "positionX"), positionY = Real(layer, "positionY");
        const auto& resources = Items(layer, "frameResources");
        if (!Base::IsFinite(positionX) || !Base::IsFinite(positionY) || resources.empty() || resources.size() > 32)
            throw ContentError("Invalid neighborhood animation layer");
        const int ox = static_cast<int>(std::round(positionX)), oy = static_cast<int>(std::round(positionY));
        Animation animation{{positionX, positionY}, {}};
        for (std::size_t frame = 0; frame < resources.size(); frame++) {
            auto data = content.Read(resources[frame].GetString());
            if (const auto view = Base::GsImage::Read(data); view && !strips.empty()) {
                const int left = view->Left, top = view->Top;
                animation.Frames.push_back({DecodeImage(std::move(data)), left, top});
                // The first frame of each layer is part of the background: drawn over it, under everything else.
                if (frame == 0) basePatches_.push_back({animation.Frames.back(), animation.Position});
                continue;
            }
            const SimsBitmap header(data, std::pair{0, 0});
            const int width = header.Width(), height = header.Height();
            if (width > 4096 || height > 4096) throw ContentError("Neighborhood animation frame exceeds 4096 pixels");
            // A frame is mostly the key colour: it is decoded a strip of rows at a time, once to find the box around
            // what is not, and once to take that box, so that the whole picture is never held.
            constexpr int Strip = 75;
            int left = width, top = height, right = 0, bottom = 0;
            for (int first = 0; first < height; first += Strip) {
                const SimsBitmap strip(data, std::pair{first, std::min(Strip, height - first)});
                const auto* pixel = strip.Rgba().data();
                for (int y = first; y < std::min(first + Strip, height); y++)
                    for (int x = 0; x < width; x++, pixel += 4) {
                        if (keyed(pixel)) continue;
                        left = std::min(left, x), top = std::min(top, y);
                        right = std::max(right, x + 1), bottom = std::max(bottom, y + 1);
                    }
            }
            if (left >= right) left = 0, top = 0, right = 1, bottom = 1;  // all key: one clear pixel
            const int boxWidth = right - left, boxHeight = bottom - top;
            Base::Bytes box;
            box.reserve(static_cast<std::size_t>(boxWidth) * boxHeight * 4);
            for (int first = top; first < bottom; first += Strip) {
                const int rows = std::min(Strip, bottom - first);
                const SimsBitmap strip(data, std::pair{first, rows});
                for (int y = 0; y < rows; y++) {
                    const auto from = strip.Rgba().begin() + static_cast<std::ptrdiff_t>(y * width + left) * 4;
                    box.insert(box.end(), from, from + static_cast<std::ptrdiff_t>(boxWidth) * 4);
                }
            }
            if (frame == 0) patches.push_back({ox + left, oy + top, boxWidth, boxHeight, box});
            animation.Frames.push_back({CreateImage(boxWidth, boxHeight, std::move(box), true), left, top});
        }
        animations_.push_back(std::move(animation));
    }

    outerFill_ = CreateImage(1, 1, Base::Bytes{0, 50, 0, 255});
    std::array<const char*, 3> largeBack{"UIGraphics/Downtown/largeback.bmp", "UIGraphics/Studiotown/largeback.bmp",
                                         "UIGraphics/Magicland/largeback.bmp"};
    if (mode_ == 5) std::swap(largeBack[0], largeBack[1]);
    if (mode_ == 7) largeBack = {largeBack[2], largeBack[0], largeBack[1]};
    for (const char* path : largeBack) {
        try {
            try {
                largeBackground_ = DecodeImage(content.Read(std::string(path) + "~l"));
                break;
            } catch (const ContentError&) {
            }
            const auto data = content.Read(path);
            const SimsBitmap header(data, std::pair{0, 0});
            if (header.Width() >= 64 && header.Height() >= 64) {
                // Only one column of it is used.
                const auto column = SimsSimulation::BitmapCodec::ReadColumns(data, std::min(32, header.Width() - 1), 1);
                const int fh = column.Height;
                Base::Bytes frame(static_cast<std::size_t>(64 * fh * 4), 255);
                for (int y = 0; y < fh; y++) {
                    const int sy = std::clamp(y, 16, std::max(16, fh - 17));
                    const auto src = static_cast<std::size_t>(sy) * 4;
                    for (int x = 0; x < 64; x++)
                        std::copy_n(column.Rgba.data() + src, 3, frame.data() + static_cast<std::size_t>(y * 64 + x) * 4);
                }
                largeBackground_ = CreateImage(64, fh, frame);
            } else {
                const SimsBitmap bmp(data);
                largeBackground_ = CreateImage(bmp.Width(), bmp.Height(), bmp.Rgba());
            }
            break;
        } catch (const std::exception&) {
        }
    }
    // The background with the layers' first frames drawn in. The PS2 builds it in strips: the whole picture decoded is
    // a larger block than its heap has.
#ifdef _EE
    constexpr int StripRows = 75;
#else
    const int StripRows = canvasHeight_;
#endif
    background_ = std::move(strips);
    const int width = canvasWidth_;
    const bool made = !background_.empty();
    for (int first = 0; !made && first < canvasHeight_; first += StripRows) {
        const int rows = std::min(StripRows, canvasHeight_ - first);
        auto pixels = SimsBitmap(backgroundData, std::pair{first, rows}).TakeRgba();
        for (const auto& patch : patches) {
            for (int y = std::max(0, first - patch.Y); y < patch.Height && patch.Y + y < first + rows; y++) {
                for (int x = std::max(0, -patch.X); x < patch.Width && patch.X + x < width; x++) {
                    const auto* from = &patch.Rgba[static_cast<std::size_t>(y * patch.Width + x) * 4];
                    if (keyed(from)) continue;
                    auto* to = &pixels[static_cast<std::size_t>((patch.Y + y - first) * width + patch.X + x) * 4];
                    to[0] = from[0];
                    to[1] = from[1];
                    to[2] = from[2];
                    to[3] = 255;
                }
            }
        }
        background_.push_back(CreateImage(width, rows, std::move(pixels)));
    }

    std::vector<int> seen;
    for (const auto& json : entries) {
        auto entry = ReadEntry(json);
        if (std::find(seen.begin(), seen.end(), entry.House) != seen.end())
            throw ContentError("Invalid neighborhood manifest");
        seen.push_back(entry.House);
        if (entry.House == 99) continue;
        if (entry.House < 0 || entry.House > 100 || !Base::IsFinite(entry.X) || !Base::IsFinite(entry.Y) ||
            entry.ClosedImageWidth <= 0 || entry.ClosedImageHeight <= 0 || entry.OpenImageWidth <= 0 ||
            entry.OpenImageHeight <= 0 || entry.ClosedImageWidth > 2048 || entry.ClosedImageHeight > 2048 ||
            entry.OpenImageWidth > 2048 || entry.OpenImageHeight > 2048)
            throw ContentError("Invalid neighborhood house entry");

        House house;
        const auto closed = ReadHouseBitmap(root, entry.ClosedImagePath, entry.ClosedImageWidth, entry.ClosedImageHeight);
        const auto open = ReadHouseBitmap(root, entry.OpenImagePath, entry.OpenImageWidth, entry.OpenImageHeight);
        house.Closed = CreateImage(closed.Width(), closed.Height(), closed.Rgba(), true);
        house.Open = CreateImage(open.Width(), open.Height(), open.Rgba(), true);
        const double width = entry.ClosedImageWidth / static_cast<double>(houseScale_);
        const double height = entry.ClosedImageHeight / static_cast<double>(houseScale_);
        house.HitRect = {entry.X - width / 2.0, entry.Y - height / 2.0, width, height};
        for (std::size_t m = 0; m < std::min<std::size_t>(8, entry.MemberImages.size()); m++) {
            house.MemberPortraits.emplace_back();
            if (!entry.MemberImages[m]) continue;
            try {
                const auto bmp = ReadHouseBitmap(root, *entry.MemberImages[m], std::nullopt, std::nullopt);
                house.MemberPortraits.back() = CreateImage(bmp.Width(), bmp.Height(), bmp.Rgba(), true);
            } catch (const std::exception&) {
            }
        }
        house.Entry_ = std::move(entry);
        houses_.push_back(std::move(house));
    }

    // Painter's order, so that tall roofs in front cover the lawns behind. The manifest's order is kept for scripts.
    std::vector<int> ids;
    for (const auto& house : houses_) ids.push_back(house.Entry_.House);
    std::stable_sort(houses_.begin(), houses_.end(), [](const House& a, const House& b) {
        const auto& x = a.Entry_;
        const auto& y = b.Entry_;
        if (x.Y != y.Y) return x.Y < y.Y;
        if (x.X != y.X) return x.X < y.X;
        return x.House < y.House;
    });
    for (const int id : ids)
        for (std::size_t i = 0; i < houses_.size(); i++)
            if (houses_[i].Entry_.House == id) manifestOrder_.push_back(static_cast<int>(i));
}

void OriginalNeighborhoodOverlay::RebuildBannerChrome(const GameContent& content) {
    banner_ = TryBannerImage(content, mode_ == 1 ? "UIGraphics/NghUI/banner_neighborhood.bmp"
                                                 : "UIGraphics/NghUI/banner_downtown.bmp");
    bannerButtons_.clear();
    for (const auto action : BannerActions::ActionsForMapMode(mode_))
        if (action != BannerAction::Neighborhoods)
            bannerButtons_[action] = ClassicBitmapImage(content, BannerActions::Resource(action, mode_));
    // The C# draws the Neighborhoods button from vector art; this one is three houses, in the size of the others.
    if (mode_ == 1)
        bannerButtons_[BannerAction::Neighborhoods] =
            NeighborhoodsButton(bannerButtons_.at(BannerAction::SelectFamily).Size);
}

// --- hit testing -------------------------------------------------------------------------------------------------

OriginalNeighborhoodOverlay::Transformed OriginalNeighborhoodOverlay::Transform(CGSize canvas) const {
    const double w = canvasWidth_, h = canvasHeight_;
    const double factor = std::max(0.001, std::min(canvas.Width / w, canvas.Height / h));
    return {(canvas.Width - w * factor) / 2.0, (canvas.Height - h * factor) / 2.0, factor};
}

CGPoint OriginalNeighborhoodOverlay::Logical(CGPoint point, CGSize canvas) const {
    const auto [left, top, factor] = Transform(canvas);
    return {(point.X - left) / factor, (point.Y - top) / factor};
}

void OriginalNeighborhoodOverlay::UpdateHover(CGPoint point, CGSize canvas) {
    const auto logical = Logical(point, canvas);
    hoveredHouse_.reset();
    if (!CGRect{0, 0, static_cast<double>(canvasWidth_), static_cast<double>(canvasHeight_)}.Contains(logical)) return;

    double best = std::numeric_limits<double>::infinity();
    for (const auto& house : houses_) {
        if (!house.HitRect.Contains(logical)) continue;
        const double dx = logical.X - house.HitRect.MidX(), dy = logical.Y - house.HitRect.MidY();
        const double distance = dx * dx + dy * dy;
        if (distance <= best) {
            best = distance;
            hoveredHouse_ = house.Entry_.House;
        }
    }
}

std::optional<int> OriginalNeighborhoodOverlay::HouseAt(CGPoint point, CGSize canvas) {
    UpdateHover(point, canvas);
    return hoveredHouse_;
}

const OriginalNeighborhoodOverlay::House* OriginalNeighborhoodOverlay::FindHouse(int house) const {
    for (const auto& candidate : houses_)
        if (candidate.Entry_.House == house) return &candidate;
    return nullptr;
}

const OriginalNeighborhoodOverlay::Entry* OriginalNeighborhoodOverlay::FindEntry(int house) const {
    const auto* found = FindHouse(house);
    return found ? &found->Entry_ : nullptr;
}

bool OriginalNeighborhoodOverlay::IsCommunityLot(const Entry& entry) const {
    const int house = entry.House;
    return entry.Community ||
           (!entry.Residential && ((mode_ == 2 && house >= 21 && house <= 30) || (mode_ == 3 && house >= 40 && house <= 49) ||
                                   (mode_ == 5 && house >= 81 && house <= 89)));
}

bool OriginalNeighborhoodOverlay::CanCreateHousehold(int house) const {
    const auto* entry = FindEntry(house);
    return (mode_ == 1 || mode_ == 7) && entry && entry->AvailableForCreation;
}

bool OriginalNeighborhoodOverlay::IsOnVacation(int house) const {
    const auto* entry = FindEntry(house);
    return entry && entry->OnVacation;
}

std::optional<OriginalNeighborhoodOverlay::Family> OriginalNeighborhoodOverlay::Occupant(int house) const {
    const auto* entry = FindEntry(house);
    if (!entry || !entry->Occupied || !entry->Residential) return std::nullopt;
    Family family;
    family.Name = entry->FamilyName.value_or("");
    family.NetWorth = entry->FamilyNetWorth.value_or(0);
    family.Friends = entry->FamilyFriends.value_or(0);
    return family;
}

void OriginalNeighborhoodOverlay::SetEvictMode(bool value) {
    evictMode_ = value;
    rolloverCache_.reset();
}

void OriginalNeighborhoodOverlay::SetMovingInFamily(std::optional<Family> value) {
    movingInFamily_ = std::move(value);
    rolloverCache_.reset();
}

void OriginalNeighborhoodOverlay::SetRezoneMode(bool value) {
    rezoneMode_ = value;
    rolloverCache_.reset();
}

bool OriginalNeighborhoodOverlay::IsBulldozed(int house) const {
    const auto* entry = FindEntry(house);
    return entry && entry->Bulldozed == true;
}

int OriginalNeighborhoodOverlay::ZoningIndex(int house) const {
    const auto* entry = FindEntry(house);
    return entry && entry->Residential ? 0 : 1;
}

std::optional<int> OriginalNeighborhoodOverlay::Price(int house) const {
    const auto* entry = FindEntry(house);
    return entry ? entry->Price : std::nullopt;
}

bool OriginalNeighborhoodOverlay::IsVacantResidential(int house) const {
    const auto* entry = FindEntry(house);
    return (mode_ == 1 || mode_ == 7) && entry && entry->Residential && !entry->Occupied;
}

// --- popups over lots --------------------------------------------------------------------------------------------

std::optional<std::string> OriginalNeighborhoodOverlay::RolloverText(int house) const {
    const auto* found = FindEntry(house);
    if (!found) return std::nullopt;
    const auto& entry = *found;

    const auto zoning = IsCommunityLot(entry) ? LotPopupIndex::Zoning::Community
                        : entry.Residential   ? LotPopupIndex::Zoning::Residential
                                              : LotPopupIndex::Zoning::Unlisted;
    const auto popupMode = evictMode_        ? LotPopupIndex::Mode::Evict
                           : rezoneMode_     ? LotPopupIndex::Mode::Rezone
                           : movingInFamily_ ? LotPopupIndex::Mode::MoveIn
                                             : LotPopupIndex::Mode::Browse;

    const int price = entry.Price.value_or(0);
    const bool magic = entry.House >= 90 && entry.House <= 92;
    const int requiredMagiCoins = entry.House == 91 ? 150 : 100;
    bool canAffordLot = false;
    if (movingInFamily_ && price <= movingInFamily_->Budget)
        canAffordLot = !magic || movingInFamily_->MagiCoins.value_or(0) >= requiredMagiCoins;

    const int index = LotPopupIndex::Index(popupMode, zoning, entry.TutorialHouse, entry.Occupied,
                                           entry.LotHasHouse == true, canAffordLot);

    static const std::map<int, const char*> RolloverFallbacks{
        {0, "The %s Family\r\nNet Worth: %s\r\nFriends: %d"},
        {1, "%s\r\n%s\r\nCost: %s\r\nPick or create a family and move them in to play."},
        {2, "%s\r\n%s\r\nCost: %s\r\nThe %s family only has %s.  They can't afford this house."},
        {3, "%s\r\n%s\r\nCost: %s\r\nThis could be the house of your dreams!  If you buy, the family will have %s to "
            "spend on household items."},
        {4, "%s\r\n%s\r\nCost: %s\r\nThe %s family only has %s.  They can't afford this lot."},
        {5, "%s\r\n%s\r\nCost: %s\r\nThis could be the lot of your dreams!  If you buy this lot, the family will have %s "
            "to spend to build a house and buy household items."},
        {6, "To learn how to play the game..."},
        {8, "Can't move in to the tutorial house!"},
        {9, "The %s Family\r\nNet Worth: %s\r\nFriends: %d\r\nClick to evict this family."},
        {10, "Click to demolish this house."},
        {11, "There is no one to evict and nothing to demolish."},
        {12, "You cannot bulldoze the tutorial house until after you do the tutorial."},
        {17, "%s\r\n%s\r\nThis is a community lot."},
        {18, "%s\r\n%s\r\nYou cannot move in here. It is not a residential lot. "},
        {19, "%s\r\n%s\r\nClick to rezone this lot."},
        {20, "%s\r\n%s\r\nThis is a Residential lot. You cannot visit here."},
        {21, "%s\r\n%s\r\nThis is a Community lot. Please click here to visit."},
        {22, "No Name"},
        {23, "No Description"},
        {28, "%s\r\n%s\r\nThis is a private Creepy Hollow lot. You cannot visit here."},
        {29, "%s\r\n%s\r\nCost: %s   MagiCoins: %s\r\nPick or create a family and move them in to play."},
        {31, "%s\r\n%s\r\nCost: %s   MagiCoins: %s\r\nThis could be the house of your dreams, or other people's "
             "nightmares! You have enough Simoleons and MagiCoins to move in."},
        {34, "The %s Family\r\nNet Worth: %s  MagiCoins: %s\r\nFriends: %d"},
        {35, "The %s Family\r\nNet Worth: %s  MagiCoins: %s\r\nFriends: %d\r\nClick to evict this family."},
        {36, "%s\r\n%s\r\nCost: %s   MagiCoins: %s\r\nThe %s family has %s MagiCoins. They don't have enough MagiCoins "
             "to move in."},
        {37, "%s\r\n%s\r\nCost: %s   MagiCoins: %s\r\nThe %s family has %s MagiCoins. They don't have enough MagiCoins "
             "or Simoleons to move in."},
        {38, "%s\r\n%s\r\nCost: %s   MagiCoins: %s\r\nThe %s family only has %s. They can't afford this house."},
    };
    const auto templates = [this](int i) {
        const auto fallback = RolloverFallbacks.find(i);
        return strings_.NeighborhoodRollover(i, fallback == RolloverFallbacks.end() ? "" : fallback->second);
    };
    const auto format = [](const std::string& text, const std::vector<std::string>& arguments) {
        return OriginalUIStrings::Format(text, arguments);
    };

    const auto address = format(StreetTemplate(entry), {std::to_string(entry.House)});
    if (magic) {
        const std::string lotName = entry.PopupName ? *entry.PopupName : templates(22);
        const std::string description = (entry.PopupDescription ? *entry.PopupDescription : templates(23)) + "\n ";
        const auto cost = OriginalUIStrings::Simoleons(price);
        const auto magiCost = std::to_string(requiredMagiCoins);

        std::string body;
        if (entry.Occupied) {
            body = format(templates(popupMode == LotPopupIndex::Mode::Evict ? 35 : 34),
                          {entry.FamilyName.value_or(""),
                           OriginalUIStrings::Simoleons(entry.FamilyNetWorth.value_or(0)),
                           std::to_string(entry.FamilyCashBalance.value_or(0)),
                           std::to_string(entry.FamilyFriends.value_or(0))});
        } else if (popupMode == LotPopupIndex::Mode::Rezone) {
            body = format(templates(19), {lotName, description});
        } else if (popupMode == LotPopupIndex::Mode::Evict) {
            body = format(templates(entry.LotHasHouse == true ? 10 : 11), {});
        } else if (movingInFamily_) {
            const bool hasSimoleons = price <= movingInFamily_->Budget;
            const int famMagiCoins = movingInFamily_->MagiCoins.value_or(0);
            const bool hasMagiCoins = famMagiCoins >= requiredMagiCoins;
            const auto& name = movingInFamily_->Name;
            if (hasSimoleons && hasMagiCoins)
                body = format(templates(31), {lotName, description, cost, magiCost});
            else if (hasSimoleons)
                body = format(templates(36),
                              {lotName, description, cost, magiCost, name, std::to_string(famMagiCoins)});
            else if (hasMagiCoins)
                body = format(templates(38), {lotName, description, cost, magiCost, name,
                                              OriginalUIStrings::Simoleons(movingInFamily_->Budget)});
            else
                body = format(templates(37),
                              {lotName, description, cost, magiCost, name, std::to_string(famMagiCoins)});
        } else {
            body = format(templates(29), {lotName, description, cost, magiCost});
        }
        return address + "\n\n" + body;
    }

    const LotPopupText::Lot lot{entry.House,
                                zoning,
                                address,
                                entry.PopupName ? *entry.PopupName : templates(22),
                                entry.PopupDescription ? *entry.PopupDescription : templates(23),
                                OriginalUIStrings::Simoleons(price),
                                entry.FamilyName.value_or(""),
                                OriginalUIStrings::Simoleons(entry.FamilyNetWorth.value_or(0)),
                                entry.FamilyFriends.value_or(0)};
    std::optional<LotPopupText::MovingIn> movingIn;
    if (movingInFamily_)
        movingIn = {movingInFamily_->Name, OriginalUIStrings::Simoleons(movingInFamily_->Budget),
                    OriginalUIStrings::Simoleons(movingInFamily_->Budget - price)};

    return LotPopupText::Text(index, false, lot, movingIn ? &*movingIn : nullptr, templates, format);
}

std::string OriginalNeighborhoodOverlay::StreetTemplate(const Entry& entry) const {
    const int house = entry.House;
    const bool downtown = house >= 21 && house <= 31, island = house >= 40 && house <= 49;
    std::optional<int> index;
    if (downtown)
        index = house < 24 ? 13 : 14;
    else if (island)
        index = house < 43 ? 15 : 16;
    else if (house >= 81 && house <= 89)
        index = house < 84 ? 24 : 25;
    else if (house >= 93 && house <= 99)
        index = 27;

    if (index) {
        if ((downtown || island) && entry.StreetTemplate) return *entry.StreetTemplate;
        return strings_.NeighborhoodRollover(*index, "%s Sim Lane");
    }
    return entry.StreetTemplate ? *entry.StreetTemplate : strings_.NeighborhoodRollover(7, "%s Sim Lane");
}

const OriginalNeighborhoodOverlay::RolloverCard* OriginalNeighborhoodOverlay::RolloverCardForHouse(int houseNumber) {
    if (rolloverCache_ && rolloverCache_->House == houseNumber) return &*rolloverCache_;

    const auto* house = FindHouse(houseNumber);
    if (!house) return nullptr;
    const auto text = RolloverText(houseNumber);
    if (!text) return nullptr;

    const int memberCount =
        house->Entry_.Occupied ? std::min(8, static_cast<int>(house->MemberPortraits.size())) : 0;
    const NeighborhoodRolloverLayout layout(
        *text, font_.LineHeight(), memberCount, [this](std::string_view line) { return font_.TextWidth(line); },
        [this](std::string_view paragraph, int width) -> std::vector<std::string> {
            try {
                return font_.WrappedLines(paragraph, width);
            } catch (const std::exception&) {
                return {std::string(paragraph)};
            }
        });
    if (layout.Lines().empty() || layout.Width() <= 0 || layout.Height() <= 0) return nullptr;

    RolloverCard card;
    card.House = houseNumber;
    card.BoxSize = {static_cast<double>(layout.Width()), static_cast<double>(layout.Height())};
    card.LineHeight = font_.LineHeight();
    for (const auto& line : layout.Lines()) {
        card.Lines.emplace_back();
        if (line.empty()) continue;
        try {
            card.Lines.back() = CreateImage(font_.RasterizeHiDpi(line, 255, 255, 255, 0));
        } catch (const std::exception&) {
        }
    }
    const auto heads = std::min(layout.Heads().size(), house->MemberPortraits.size());
    for (std::size_t i = 0; i < heads; i++) {
        const auto& rect = layout.Heads()[i];
        if (house->MemberPortraits[i])
            card.Portraits.push_back({{static_cast<double>(rect.X), static_cast<double>(rect.Y),
                                       static_cast<double>(rect.Width), static_cast<double>(rect.Height)},
                                      *house->MemberPortraits[i]});
    }
    rolloverCache_ = std::move(card);
    return &*rolloverCache_;
}

void OriginalNeighborhoodOverlay::AppendRolloverItems(double left, double top, double factor,
                                                      std::vector<UIPart>& items) {
    if (!hoveredHouse_) return;
    const auto* house = FindHouse(*hoveredHouse_);
    if (!house) return;
    const auto* card = RolloverCardForHouse(*hoveredHouse_);
    if (!card) return;

    const auto box = card->BoxSize;
    const auto& hit = house->HitRect;
    double originX = std::trunc((hit.MinX() + hit.MaxX()) / 2.0);
    double originY = hit.MinY() - box.Height - 1;
    if (originY < 3) originY = hit.MaxY() + 2;
    if (originX < 0)
        originX = 0;
    else if (originX + box.Width >= canvasWidth_)
        originX = canvasWidth_ - box.Width - 1;
    if (originY < 0)
        originY = 0;
    else if (originY + box.Height >= canvasHeight_)
        originY = canvasHeight_ - box.Height - 1;

    NineSlice(rolloverBackground_,
              {left + originX * factor, top + originY * factor, box.Width * factor, box.Height * factor}, 23 * factor, 23,
              rolloverBackgroundOpacity_, items);

    constexpr int inset = NeighborhoodRolloverLayout::Inset;
    for (std::size_t i = 0; i < card->Lines.size(); i++) {
        const auto& line = card->Lines[i];
        if (!line) continue;
        items.push_back({*line,
                         {left + (originX + inset) * factor,
                          top + (originY + inset + static_cast<int>(i) * card->LineHeight) * factor,
                          line->Size.Width * factor, line->Size.Height * factor}});
    }
    for (const auto& [head, portrait] : card->Portraits)
        items.push_back({portrait,
                         {left + (originX + head.X) * factor, top + (originY + head.Y) * factor,
                          std::min(head.Width, portrait.Size.Width) * factor,
                          std::min(head.Height, portrait.Size.Height) * factor}});
}

// --- the banner --------------------------------------------------------------------------------------------------

bool OriginalNeighborhoodOverlay::IsEnabled(BannerAction action) const {
    switch (action) {
        case BannerAction::Quit:
        case BannerAction::Bulldoze:
        case BannerAction::ReturnHome:
        case BannerAction::SimsLogo:
        case BannerAction::Rezone: return true;
        case BannerAction::ImportFamily: return importEnabled_;
        case BannerAction::SelectFamily: return mode_ == 1 || mode_ == 7;
        case BannerAction::Credits:
        case BannerAction::Neighborhoods: return mode_ == 1;
        case BannerAction::Internet: return mode_ == 1 || mode_ == 2 || mode_ == 3 || mode_ == 5;
        case BannerAction::Downtown:
        case BannerAction::Vacation:
        case BannerAction::StudioTown:
        case BannerAction::MagicTown: return installedBannerActions_.count(action) != 0;
    }
    return false;
}

CGRect OriginalNeighborhoodOverlay::BannerRect(BannerAction action, CGSize canvas) const {
    const auto [left, top, factor] = Transform(canvas);
    const auto sheet = bannerButtons_.find(action);
    if (sheet == bannerButtons_.end()) return {};
    const auto position = BannerActions::Position(action, mode_);
    const auto& size = sheet->second.Size;
    return {left + position.X * factor, top + position.Y * factor,
            size.Width / BannerActions::FrameCount(action) * factor, size.Height * factor};
}

std::optional<BannerAction> OriginalNeighborhoodOverlay::BannerActionAt(CGPoint point, CGSize canvas) const {
    const auto [left, top, factor] = Transform(canvas);
    std::optional<BannerAction> best;
    double bestDx = std::numeric_limits<double>::infinity();
    for (const auto action : BannerActions::AllCases) {
        if (!bannerButtons_.count(action)) continue;
        const auto rect = BannerRect(action, canvas);
        if (!rect.Contains(point)) continue;
        const double cx = action == BannerAction::Credits || action == BannerAction::SimsLogo
                              ? rect.MidX()
                              : left + (BannerActions::Position(action, mode_).X + BannerActions::RingCenterX1x(action)) * factor;
        const double dx = std::abs(point.X - cx);
        if (dx < bestDx) {
            bestDx = dx;
            best = action;
        }
    }
    return best;
}

void OriginalNeighborhoodOverlay::UpdateBannerHover(CGPoint point, CGSize canvas, float) {
    const auto hit = BannerActionAt(point, canvas);
    hoveredBanner_ = hit && IsEnabled(*hit) ? hit : std::nullopt;
    hoveredTipAction_ = hit;

    const auto text = BannerTooltip(point, canvas);
    if (hit && text) {
        if (!bannerTip_ || bannerTip_->Action != *hit || bannerTip_->Text != *text) {
            bannerTipStartedAt_.reset();
            try {
                bannerTip_ = Tip{*hit, *text, CreateImage(PlacementTooltip::RasterizeHiDpi(*text, tooltipFont_))};
            } catch (const std::exception&) {
                bannerTip_.reset();
            }
        }
    } else {
        bannerTip_.reset();
        bannerTipStartedAt_.reset();
    }

    if (bannerTipQuickTips_ != QuickTips) {
        bannerTipStartedAt_.reset();
        bannerTipQuickTips_ = QuickTips;
    }
}

std::optional<std::string> OriginalNeighborhoodOverlay::BannerTooltip(CGPoint point, CGSize canvas) const {
    const auto action = BannerActionAt(point, canvas);
    if (!action) return std::nullopt;
    const auto text = bannerTooltips_.find(*action);
    if (text == bannerTooltips_.end()) return std::nullopt;
    return text->second;
}

std::vector<std::pair<std::string, CGRect>> OriginalNeighborhoodOverlay::BannerControls(CGSize canvas) const {
    const bool hasCredits = bannerButtons_.count(BannerAction::Credits) && IsEnabled(BannerAction::Credits);
    std::vector<std::pair<std::string, CGRect>> result;
    for (const auto action : BannerActions::AllCases) {
        if (!bannerButtons_.count(action) || !IsEnabled(action)) continue;
        if (action == BannerAction::SimsLogo && hasCredits) continue;
        const auto label = bannerTooltips_.find(action);
        result.emplace_back(label != bannerTooltips_.end() ? label->second : BannerActions::FallbackTooltip(action),
                            BannerRect(action, canvas));
    }
    return result;
}

std::vector<std::pair<std::string, CGRect>> OriginalNeighborhoodOverlay::Controls(CGSize canvas) const {
    const auto [left, top, factor] = Transform(canvas);
    std::vector<std::pair<std::string, CGRect>> result;
    for (const int i : manifestOrder_) {
        const auto& house = houses_[static_cast<std::size_t>(i)];
        const auto& hit = house.HitRect;
        const int id = house.Entry_.House;
        result.emplace_back((CanCreateHousehold(id) ? "Create a household on vacant lot " : "Open house ") +
                                std::to_string(id),
                            CGRect{left + hit.MinX() * factor, top + hit.MinY() * factor, hit.Width * factor,
                                   hit.Height * factor});
    }
    return result;
}

// --- drawing -----------------------------------------------------------------------------------------------------

std::vector<UIPart> OriginalNeighborhoodOverlay::DrawItems(CGSize canvas, float uiScale, double time) {
    if (!startedAt_) startedAt_ = time;
    const double elapsed = std::max(0.0, time - *startedAt_);
    const auto [left, top, factor] = Transform(canvas);
    const CGRect mapRect{left, top, canvasWidth_ * factor, canvasHeight_ * factor};
    std::vector<UIPart> items;

    const bool hasSurround = mapRect.MinX() > 0.5 || mapRect.MinY() > 0.5 || mapRect.MaxX() < canvas.Width - 0.5 ||
                             mapRect.MaxY() < canvas.Height - 0.5;
    const auto& fill = largeBackground_.Texture ? largeBackground_ : outerFill_;
    if (hasSurround) items.push_back({fill, {0, 0, canvas.Width, canvas.Height}});
    double stripTop = mapRect.MinY();
    for (const auto& strip : background_) {
        const double height = strip.Size.Height * factor;
        items.push_back({strip, {mapRect.MinX(), stripTop, mapRect.Width, height}});
        stripTop += height;
    }
    for (const auto& [shown, position] : basePatches_)
        items.push_back({shown.Image,
                         {left + (position.X + shown.X) * factor, top + (position.Y + shown.Y) * factor,
                          shown.Image.Size.Width * factor, shown.Image.Size.Height * factor}});

    const auto appendAnimations = [&](bool multiFrame) {
        for (const auto& animation : animations_) {
            const int count = static_cast<int>(animation.Frames.size());
            if ((count > 1) != multiFrame) continue;
            const int totalFrames = pulsate_ ? count * 2 - 2 : count;
            const int frame = static_cast<int>(elapsed / frameDuration_) % std::max(1, totalFrames);
            const int current = frame < count ? frame : std::max(0, totalFrames - frame);
            const auto& shown = animation.Frames[static_cast<std::size_t>(current)];
            const auto& image = shown.Image;
            items.push_back({image,
                             {left + (animation.Position.X + shown.X) * factor, top + (animation.Position.Y + shown.Y) * factor,
                              image.Size.Width * factor, image.Size.Height * factor}});
        }
    };
    appendAnimations(true);

    std::optional<UIPart> vacationBadge;
    for (const auto& house : houses_) {
        const auto& entry = house.Entry_;
        const double scale = factor / houseScale_;
        const double closedW = house.Closed.Size.Width, closedH = house.Closed.Size.Height;
        const double x = left + entry.X * factor + (entry.XOff / 2.0 - closedW / 2.0) * scale;
        const double y = top + entry.Y * factor + (entry.BaseYOff / 2.0 - closedH / 2.0) * scale;
        items.push_back({house.Closed, {x, y, closedW * scale, closedH * scale}});
        if (hoveredHouse_ != entry.House) continue;

        const double openW = house.Open.Size.Width, openH = house.Open.Size.Height;
        const CGRect openRect{left + entry.X * factor + (entry.XOff / 2.0 - openW / 2.0) * scale,
                              y - entry.AddYOff * scale, openW * scale, openH * scale};
        items.push_back({house.Open, openRect});
        if (entry.OnVacation && vacationMark_.Texture) {
            const double markW = vacationMark_.Size.Width * scale, markH = vacationMark_.Size.Height * scale;
            vacationBadge = UIPart{vacationMark_,
                                   {openRect.MidX() - markW / 2.0, openRect.MidY() - markH / 2.0, markW, markH}};
        }
    }
    if (vacationBadge) items.push_back(*vacationBadge);

    appendAnimations(false);

    if (mode_ == 7 && balloonFrames_.size() == 16) {
        constexpr double Tau = 6.283185307179586;
        const double angle = elapsed * 0.15;
        const double bx = 400.0 + 250.0 * std::cos(angle), by = 260.0 + 110.0 * std::sin(angle);
        const int direction = static_cast<int>(std::floor(std::fmod(angle, Tau) / Tau * 16.0)) % 16;
        const auto& image = balloonFrames_[static_cast<std::size_t>(direction)];
        items.push_back({image,
                         {left + (bx - image.Size.Width / 2.0) * factor, top + (by - image.Size.Height / 2.0) * factor,
                          image.Size.Width * factor, image.Size.Height * factor}});
    }

    if (hasSurround) AppendSurroundMask(canvas, mapRect, items);

    if (banner_.Texture)
        items.push_back({banner_, {mapRect.MinX(), top, banner_.Size.Width * factor, banner_.Size.Height * factor}});

    for (const auto action : BannerActions::AllCases) {
        const auto sheet = bannerButtons_.find(action);
        if (sheet == bannerButtons_.end()) continue;
        const float frame = !IsEnabled(action) ? 3.0f
                            : (action == BannerAction::Bulldoze && evictMode_) ||
                                    (action == BannerAction::Rezone && rezoneMode_)
                                ? 2.0f
                            : hoveredBanner_ == action ? 1.0f
                                                       : 0.0f;
        const float frames = static_cast<float>(BannerActions::FrameCount(action));
        items.push_back({sheet->second, BannerRect(action, canvas),
                         {std::min(frame, frames - 1.0f) / frames, 0.0f, 1.0f / frames, 1.0f}});
    }

    if (uiScale > 0) {
        AppendRolloverItems(left, top, factor, items);
        AppendBannerTipItems(canvas, uiScale, time, items);
    }
    return items;
}

void OriginalNeighborhoodOverlay::AppendSurroundMask(CGSize canvas, const CGRect& mapRect,
                                                     std::vector<UIPart>& items) const {
    const CGRect margins[] = {
        {0, 0, std::max(0.0, mapRect.MinX()), canvas.Height},
        {mapRect.MaxX(), 0, std::max(0.0, canvas.Width - mapRect.MaxX()), canvas.Height},
        {mapRect.MinX(), 0, mapRect.Width, std::max(0.0, mapRect.MinY())},
        {mapRect.MinX(), mapRect.MaxY(), mapRect.Width, std::max(0.0, canvas.Height - mapRect.MaxY())},
    };
    const auto& fill = largeBackground_.Texture ? largeBackground_ : outerFill_;
    const double ch = std::max(1.0, canvas.Height);
    for (const auto& mask : margins) {
        if (mask.Width <= 0.5 || mask.Height <= 0.5) continue;
        items.push_back({fill, mask,
                         {0.0f, static_cast<float>(mask.MinY() / ch), 1.0f, static_cast<float>(mask.Height / ch)}});
    }
}

void OriginalNeighborhoodOverlay::AppendBannerTipItems(CGSize canvas, float uiScale, double time,
                                                       std::vector<UIPart>& items) {
    if (!bannerTip_ || hoveredTipAction_ != bannerTip_->Action) return;
    const auto progress = PlacementTooltip::Progress(bannerTipStartedAt_, bannerTipQuickTips_, time);
    if (!progress) return;

    const auto [left, top, factor] = Transform(canvas);
    const double tipScale = std::min(factor, std::max(0.25, static_cast<double>(uiScale)));
    const double panelRight = left + canvasWidth_ * factor, panelBottom = top + canvasHeight_ * factor;
    const auto button = BannerRect(bannerTip_->Action, canvas);
    const double width = bannerTip_->Image.Size.Width * tipScale, height = bannerTip_->Image.Size.Height * tipScale;
    const double minX = left + 4 * factor;
    const double maxX = std::max(minX, panelRight - width - 4 * factor);
    const double x = std::min(std::max(minX, button.MidX() - width / 2.0), maxX);
    double y = button.MaxY() + 4 * factor;
    if (y + height > panelBottom - 4 * factor) y = std::max(top + 4 * factor, button.MinY() - height - 4 * factor);

    if (*progress >= 1.0) {
        items.push_back({bannerTip_->Image, {x, y, width, height}});
        return;
    }
    const double lift = (1.0 - *progress) * 2.0 * tipScale;
    items.push_back({bannerTip_->Image, {x, y + lift, width, height}, {0, 0, 1, 1},
                     static_cast<float>(std::clamp(*progress, 0.0, 1.0))});
}

void OriginalNeighborhoodOverlay::Draw(const UIFrame& frame, std::vector<UIDraw>& draws) {
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    const CGSize canvas{static_cast<double>(frame.Canvas.X), static_cast<double>(frame.Canvas.Y)};
    Append(draws, DrawItems(canvas, SuppressTooltips ? 0.0f : UIScale, now), 1.0f);
}

}  // namespace SimsSDL
