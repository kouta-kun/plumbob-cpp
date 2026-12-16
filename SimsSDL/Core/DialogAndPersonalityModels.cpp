// DialogAndPersonalityModels.cs
#include "SimsSDL/Core/DialogAndPersonalityModels.hpp"

#include <algorithm>
#include <filesystem>
#include <set>

#include "Base/File.hpp"
#include "Base/Path.hpp"
#include "Base/Text.hpp"
#include "SimsSDL/Core/LotScene.hpp"

namespace SimsSDL {
namespace {

using Base::Json;
using Image = GameplayPanelState::Image;

[[noreturn]] void Bad(std::string_view name) {
    throw Base::JsonException("Invalid game dialog JSON: " + std::string(name));
}

const Json& Required(const Json& json, std::string_view name) {
    const auto* member = json.Find(name);
    if (member == nullptr) Bad(name);
    return *member;
}

// An optional member: absent and null are the same.
const Json* Present(const Json& json, std::string_view name) {
    const auto* member = json.Find(name);
    return member == nullptr || member->IsNull() ? nullptr : member;
}

int Int(const Json& json, std::string_view name) {
    const auto value = json.TryInt32();
    if (!value) Bad(name);
    return *value;
}

std::uint8_t Byte(const Json& json, std::string_view name) {
    const auto value = json.TryByte();
    if (!value) Bad(name);
    return *value;
}

bool Bool(const Json& json, std::string_view name) {
    if (!json.IsBool()) Bad(name);
    return json.GetBoolean();
}

std::string String(const Json& json, std::string_view name) {
    if (!json.IsString()) Bad(name);
    return json.GetString();
}

const std::vector<Json>& Array(const Json& json, std::string_view name) {
    if (!json.IsArray()) Bad(name);
    return json.Items();
}

std::optional<std::string> OptionalString(const Json& json, std::string_view name) {
    if (const auto* member = Present(json, name)) return String(*member, name);
    return std::nullopt;
}

std::optional<bool> OptionalBool(const Json& json, std::string_view name) {
    if (const auto* member = Present(json, name)) return Bool(*member, name);
    return std::nullopt;
}

std::optional<Image> OptionalImage(const Json& json, std::string_view name) {
    const auto* member = Present(json, name);
    if (member == nullptr) return std::nullopt;
    if (!member->IsObject()) Bad(name);
    return Image{String(Required(*member, "file"), name), Int(Required(*member, "columns"), name),
                 Int(Required(*member, "rows"), name)};
}

bool TooLong(const std::string& text, std::size_t limit) { return Base::Utf16Length(text) > limit; }

bool BadName(const std::string& text) { return TooLong(text, 512) || text.find('\0') != std::string::npos; }

}  // namespace

std::vector<GameDialog::Button> GameDialog::Buttons() const {
    if (HasProgressBar) return {};

    const auto ok = [&] { return std::vector<Button>{{Yes.value_or("OK"), 0}}; };
    const auto yesNo = [&] { return std::vector<Button>{{Yes.value_or("Yes"), 0}, {No.value_or("No"), 1}}; };
    switch (Kind) {
        case 3:
            if (No) return {{Yes.value_or("OK"), 0}, {*No, 1}};
            return ok();
        case 0:
        case 4: return Blocking ? ok() : std::vector<Button>{};
        case 1: return yesNo();
        case 2: return {{Yes.value_or("Yes"), 0}, {No.value_or("No"), 1}, {Cancel.value_or("Cancel"), 2}};
        case 10: return {{Yes.value_or("Call"), 1}, {No.value_or("Cancel"), 0}};
        // Fallback cancel button for wardrobe (6) and pet selection (9) dialogs.
        case 6:
        case 9: return {{Cancel ? *Cancel : No.value_or("Cancel"), 0}};
        // Transform dialog (14).
        case 14: return yesNo();
        // Spellbook (12) and Cookbook (15) screens.
        case 12:
        case 15: return IsBookScreen() || Blocking ? ok() : std::vector<Button>{};
        default: return Kind >= 16 && Blocking ? ok() : std::vector<Button>{};
    }
}

GameDialog GameDialog::FromJson(const Base::Json& json) {
    if (!json.IsObject()) Bad("dialog");
    GameDialog dialog;
    dialog.Token = String(Required(json, "token"), "token");
    dialog.Blocking = Bool(Required(json, "blocking"), "blocking");
    dialog.Caller = Int(Required(json, "caller"), "caller");
    dialog.Tutorial = OptionalBool(json, "tutorial");
    dialog.Icon = Int(Required(json, "icon"), "icon");
    dialog.Kind = Byte(Required(json, "kind"), "kind");
    dialog.Title = String(Required(json, "title"), "title");
    dialog.Message = String(Required(json, "message"), "message");
    dialog.Yes = OptionalString(json, "yes");
    dialog.No = OptionalString(json, "no");
    dialog.Cancel = OptionalString(json, "cancel");
    dialog.Image = OptionalImage(json, "image");

    if (const auto* families = Present(json, "phoneBook")) {
        auto& book = dialog.PhoneBook.emplace();
        for (const auto& item : Array(*families, "phoneBook")) {
            auto& family = book.emplace_back();
            family.FamilyId = Int(Required(item, "familyId"), "familyId");
            family.Name = String(Required(item, "name"), "name");
            for (const auto& entry : Array(Required(item, "contacts"), "contacts")) {
                auto& contact = family.Contacts.emplace_back();
                contact.NeighborId = Int(Required(entry, "neighborId"), "neighborId");
                contact.Name = String(Required(entry, "name"), "name");
                contact.Portrait = OptionalImage(entry, "portrait");
            }
        }
    }

    if (const auto* mode = Present(json, "bookMode")) dialog.BookMode = Byte(*mode, "bookMode");
    if (const auto* entries = Present(json, "bookAvailability")) {
        auto& availability = dialog.BookAvailability.emplace();
        for (const auto& item : Array(*entries, "bookAvailability"))
            availability.push_back({Int(Required(item, "contextItemId"), "contextItemId"),
                                    Int(Required(item, "itemId"), "itemId"), Bool(Required(item, "made"), "made")});
    }
    dialog.HideBookItem9 = OptionalBool(json, "hideBookItem9");
    dialog.HideBookItem4 = OptionalBool(json, "hideBookItem4");
    return dialog;
}

GameDialog GameDialog::LocalFeedback(std::string token, std::string title, std::string message, std::string ok) {
    return LocalPrompt(std::move(token), std::move(title), std::move(message), 0, std::move(ok), std::nullopt,
                       std::nullopt);
}

GameDialog GameDialog::LocalPrompt(std::string token, std::string title, std::string message, std::uint8_t kind,
                                   std::optional<std::string> yes, std::optional<std::string> no,
                                   std::optional<std::string> cancel, std::optional<std::string> contentImagePath) {
    GameDialog dialog;
    dialog.Token = std::move(token);
    dialog.Blocking = true;
    dialog.Tutorial = false;
    dialog.Kind = kind;
    dialog.Title = std::move(title);
    dialog.Message = std::move(message);
    dialog.Yes = std::move(yes);
    dialog.No = std::move(no);
    dialog.Cancel = std::move(cancel);
    dialog.ContentImagePath = std::move(contentImagePath);
    return dialog;
}

GameDialog GameDialog::LocalProgress(std::string token, std::string title, std::string message,
                                     std::optional<std::string> contentImagePath) {
    auto dialog = LocalPrompt(std::move(token), std::move(title), std::move(message), 0, std::nullopt, std::nullopt,
                              std::nullopt, std::move(contentImagePath));
    dialog.HasProgressBar = true;
    return dialog;
}

std::optional<SimsBitmap> GameDialog::ReadBitmap(const std::optional<GameplayPanelState::Image>& image,
                                                 const std::string& directory) {
    if (!image) return std::nullopt;

    image->Validate();
    if (directory.empty()) throw ContentError("Missing dialog image directory");

    const auto root = LotScene::ResolveRealPath(directory);
    const auto file = LotScene::ResolveRealPath(Base::Path::Combine(root, image->File));
    if (std::filesystem::path(file).parent_path().string() != root) throw ContentError("Invalid dialog image file");

    std::error_code error;
    const auto length = std::filesystem::file_size(file, error);
    if (error) throw Base::FileNotFoundException("Dialog image file not found: " + file);
    if (length > 4 * 1024 * 1024) throw ContentError("Invalid dialog image file");

    SimsBitmap bitmap(Base::ReadAllBytes(file));
    if (bitmap.Width() > 512 || bitmap.Height() > 512) throw ContentError("Oversized dialog image");

    return bitmap;
}

void GameDialog::Validate() const {
    const auto buttons = Buttons();
    if (Token.empty() || TooLong(Token, 64) || TooLong(Title, 512) || TooLong(Message, 8192) ||
        Title.find('\0') != std::string::npos || Message.find('\0') != std::string::npos ||
        std::any_of(buttons.begin(), buttons.end(), [](const Button& b) { return TooLong(b.Label, 512); }))
        throw ContentError("Invalid game dialog");

    if (Image) {
        Image->Validate();
        if (Image->Columns < 1 || Image->Columns > 5 || Image->Rows < 1 || Image->Rows > 4)
            throw ContentError("Invalid dialog image sheet");
    }

    if (Kind == 10) {
        if (!PhoneBook || PhoneBook->size() > 512) throw ContentError("Invalid phone-book dialog");

        std::set<int> neighborIds;
        for (const auto& family : *PhoneBook) {
            if (family.FamilyId < 1 || family.FamilyId > 65535 || BadName(family.Name) || family.Contacts.size() > 512)
                throw ContentError("Invalid phone-book family");

            for (const auto& contact : family.Contacts) {
                if (contact.NeighborId < 1 || contact.NeighborId > 32767 || BadName(contact.Name) ||
                    !neighborIds.insert(contact.NeighborId).second)
                    throw ContentError("Invalid phone-book contact");

                if (contact.Portrait) contact.Portrait->Validate();
            }
        }
    } else if (PhoneBook) {
        throw ContentError("Unexpected phone-book dialog data");
    }
}

std::optional<int> PersonalityPopup::Selection(std::optional<int> current, int clicked) {
    if (clicked < 0 || clicked >= 5) return current;
    if (current == clicked) return std::nullopt;
    return clicked;
}

std::optional<PersonalityPopup::TraitText> PersonalityPopup::Text(int trait, int value,
                                                                const std::vector<std::string>& strings) {
    if (trait < 0 || trait >= 5) return std::nullopt;

    const int points = value / 100;
    const int category = points < 3 ? 0 : points > 7 ? 2 : 1;
    const int start = 1 + trait * 7;
    const auto name = static_cast<std::size_t>(start + 1 + category);
    const auto description = static_cast<std::size_t>(start + 4 + category);
    if (description >= strings.size() || name >= strings.size()) return std::nullopt;

    return TraitText{strings[name], strings[description]};
}

}  // namespace SimsSDL
