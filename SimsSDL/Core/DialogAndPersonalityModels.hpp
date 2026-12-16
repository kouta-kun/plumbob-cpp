#pragma once

// DialogAndPersonalityModels.cs: one entry of the "dialogs" array of the server's state, and the personality popup.
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Base/Json.hpp"
#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"
#include "SimsSDL/Core/GameplayPanel.hpp"
#include "SimsSDL/Core/GeometryAndJsonPrimitives.hpp"

namespace SimsSDL {

struct GameDialog {
    struct BookAvailabilityEntry {
        int ContextItemId = 0, ItemId = 0;
        bool Made = false;
        friend bool operator==(const BookAvailabilityEntry&, const BookAvailabilityEntry&) = default;
    };

    struct PhoneBookContact {
        int NeighborId = 0;
        std::string Name;
        std::optional<GameplayPanelState::Image> Portrait;
    };

    struct PhoneBookFamily {
        int FamilyId = 0;
        std::string Name;
        std::vector<PhoneBookContact> Contacts;
    };

    struct Button {
        std::string Label;
        std::uint8_t Code = 0;
        friend bool operator==(const Button&, const Button&) = default;
    };

    std::string Token;
    bool Blocking = false;
    int Caller = 0;
    std::optional<bool> Tutorial;
    int Icon = 0;
    std::uint8_t Kind = 0;
    std::string Title;
    std::string Message;
    std::optional<std::string> Yes, No, Cancel;
    std::optional<GameplayPanelState::Image> Image;
    std::optional<std::vector<PhoneBookFamily>> PhoneBook;
    std::optional<std::uint8_t> BookMode;
    std::optional<std::vector<BookAvailabilityEntry>> BookAvailability;
    std::optional<bool> HideBookItem9, HideBookItem4;

    // Not sent by the server; set by the client's own dialogs.
    std::optional<std::string> ContentImagePath;
    bool HasProgressBar = false;

    bool IsBookScreen() const { return (Kind == 12 || Kind == 15) && BookMode.has_value(); }
    std::vector<Button> Buttons() const;

    // Throws Base::JsonException on a missing or mistyped member. Validate() is a separate step, as in the C#.
    static GameDialog FromJson(const Base::Json& json);
    static GameDialog Parse(std::string_view json) { return FromJson(Base::Json::Parse(json)); }

    static GameDialog LocalFeedback(std::string token, std::string title, std::string message, std::string ok = "OK");
    static GameDialog LocalPrompt(std::string token, std::string title, std::string message, std::uint8_t kind,
                                  std::optional<std::string> yes, std::optional<std::string> no,
                                  std::optional<std::string> cancel,
                                  std::optional<std::string> contentImagePath = std::nullopt);
    static GameDialog LocalProgress(std::string token, std::string title, std::string message,
                                    std::optional<std::string> contentImagePath = std::nullopt);

    std::optional<SimsBitmap> ReadImage(const std::string& directory) const { return ReadBitmap(Image, directory); }
    // Nothing for no image. `directory` is the scene directory the server wrote the picture to.
    static std::optional<SimsBitmap> ReadBitmap(const std::optional<GameplayPanelState::Image>& image,
                                                const std::string& directory);

    void Validate() const;
};

// Live.iff trait strings after panel title: 7 per trait (label, 3 rating names, 3 tier descriptions).
namespace PersonalityPopup {

inline constexpr int Width = 559;
inline constexpr int MinimumHeight = 127;
inline constexpr CGRect PortraitPane{0, 0, 168, 127};
inline constexpr int TextLeft = 178;
inline constexpr int TextRight = 545;

struct TraitText {
    std::string Name, Description;
    friend bool operator==(const TraitText&, const TraitText&) = default;
};

std::optional<int> Selection(std::optional<int> current, int clicked);
std::optional<TraitText> Text(int trait, int value, const std::vector<std::string>& strings);

}  // namespace PersonalityPopup

}  // namespace SimsSDL
