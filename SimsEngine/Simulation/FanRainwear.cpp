#include "SimsEngine/Simulation/FanRainwear.hpp"

#include <algorithm>

#include "Base/Number.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

namespace {

bool EndsWithIgnoreCase(std::string_view text, std::string_view end) {
    return text.size() >= end.size() && Base::EqualsOrdinalIgnoreCase(text.substr(text.size() - end.size()), end);
}

}  // namespace

const std::vector<std::string> FanRainwear::UmbrellaSuits = {
    "",
    "suit-seasons-umbrella-yellow",
    "suit-seasons-umbrella-striped",
    "suit-seasons-umbrella",
    "suit-seasons-umbrella-navy",
    "suit-seasons-umbrella-red",
    "suit-seasons-umbrella-green",
    "suit-seasons-umbrella-white",
    "suit-seasons-umbrella-polka",
    "suit-seasons-umbrella-tartan",
    "suit-seasons-umbrella-floral",
    "suit-seasons-umbrella-rainbow",
    "suit-seasons-umbrella-bubble",
    "suit-seasons-umbrella-duck",
};

FanRainwear::Wearer FanRainwear::WearerOf(XPerson* person) {
    const auto age = (*person)[PersonData::PersonAge];
    const std::string bodyName = person->SavedCharacter && !person->SavedCharacter->Parts.empty()
                                     ? person->SavedCharacter->Parts[0].first
                                     : std::string();
    const auto skinColor = (*person)[PersonData::SkinColor];
    Wearer wearer;
    wearer.Guid = static_cast<std::uint32_t>(person->TypeRecord ? person->TypeRecord->Key : 0);
    wearer.Child = age > 0 && age < 18;
    wearer.Female = ((*person)[PersonData::Gender] & 1) != 0;
    wearer.Body = BodyFit(bodyName);
    wearer.Skin = skinColor == 2 ? "drk" : skinColor == 3 ? "med" : "lgt";
    wearer.OwnedCode = person->PersonData.at(CoatField);
    wearer.TryOnOffset = (*person)[PersonData::CostumeTrunkOffsetHouseParty];
    return wearer;
}

std::string FanRainwear::BodyFit(const std::string& appearance) {
    const auto comma = appearance.find(',');
    std::string stem(Base::Trim(comma != std::string::npos ? appearance.substr(0, comma) : appearance));
    if (EndsWithIgnoreCase(stem, ".apr")) stem.resize(stem.size() - 4);
    const auto underscore = stem.find('_');
    if (underscore != std::string::npos) stem.resize(underscore);
    if (EndsWithIgnoreCase(stem, "fat")) return "fat";
    if (EndsWithIgnoreCase(stem, "skn")) return "skn";
    return "fit";
}

bool FanRainwear::Fits(int coat, bool child) {
    return child ? coat == Anorak || coat == Slicker : coat >= Trench && coat <= Cape;
}

std::optional<FanRaincoat> FanRainwear::Resolve(const Wearer& wearer, const ICatalog& catalog) {
    const auto [coat, colour] = Choice(wearer);
    const int order[] = {coat, Anorak, Trench, Cape, Slicker};
    const int colours[] = {colour, (colour - 1) % 3 + 1, 1};
    for (std::size_t i = 0; i < std::size(order); i++) {
        const int candidate = order[i];
        if (!Fits(candidate, wearer.Child) || (i > 0 && candidate == coat)) continue;
        for (const int shade : colours)
            if (auto found = Exact(wearer, catalog, candidate, shade)) return found;
    }
    return std::nullopt;
}

std::vector<int> FanRainwear::InstalledCodes(const Wearer& wearer, const ICatalog& catalog) {
    std::vector<int> codes;
    for (int coat = Trench; coat <= Slicker; coat++) {
        if (!Fits(coat, wearer.Child)) continue;
        for (int colour = 1; colour <= Colours; colour++)
            if (Exact(wearer, catalog, coat, colour)) codes.push_back(10 * coat + colour);
    }
    return codes;
}

FanRainwear::CoatChoice FanRainwear::Choice(const Wearer& wearer) {
    const auto hash = Hash32(wearer.Guid);
    int coat = wearer.Child ? ((hash & 1) != 0 ? Slicker : Anorak) : 1 + static_cast<int>(hash % 3);
    int colour = 1 + static_cast<int>((hash >> 8) % Colours);
    for (const int code : {static_cast<int>(wearer.OwnedCode), wearer.TryOnOffset - TryOnBase}) {
        if (code < 10 || code > 49 || !Fits(code / 10, wearer.Child)) continue;
        coat = code / 10;
        if (code % 10 >= 1 && code % 10 <= Colours) colour = code % 10;
    }
    return {coat, colour};
}

std::optional<FanRaincoat> FanRainwear::Exact(const Wearer& wearer, const ICatalog& catalog, int coat, int colour) {
    auto suit = Suit(wearer, catalog, coat, wearer.Child ? "chd" : wearer.Body);
    if (!suit) suit = Suit(wearer, catalog, coat, wearer.Child ? "chd" : "fit");
    if (!suit) return std::nullopt;
    const auto shared = suit->substr(0, std::min<std::size_t>(16, suit->size()));
    for (const auto& stem : {*suit, shared})
        for (const auto& tone : {wearer.Skin, std::string()}) {
            const auto texture = stem + tone + "_" + std::to_string(colour);
            if (catalog.HasTexture(texture)) return FanRaincoat{coat, colour, *suit, texture};
        }
    return std::nullopt;
}

std::optional<std::string> FanRainwear::Suit(const Wearer& wearer, const ICatalog& catalog, int coat,
                                             const std::string& body) {
    const char age = wearer.Child ? 'c' : 'a';
    for (const char gender : {wearer.Female ? 'f' : 'm', 'u'}) {
        const auto name = "seasons-rain" + std::to_string(coat) + "-" + gender + age + body;
        if (catalog.HasSuit(name)) return name;
    }
    return std::nullopt;
}

std::uint32_t FanRainwear::Hash32(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

}  // namespace SimsEngine::Simulation
