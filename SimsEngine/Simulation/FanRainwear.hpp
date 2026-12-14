#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include <span>

namespace SimsEngine::Simulation {

struct FanRaincoat {
    int Coat = 0;
    int Colour = 0;
    std::string Suit;
    std::string Texture;
    int Code() const { return 10 * Coat + Colour; }
    friend bool operator==(const FanRaincoat&, const FanRaincoat&) = default;
};

class FanRainwear {
public:
    static constexpr std::int16_t Outfit = 61;
    static constexpr std::int16_t UmbrellaPreviewOutfit = 62;
    static constexpr int CoatField = 240;
    static constexpr int UmbrellaField = 241;
    static constexpr int ClothingTypeRaincoat = 6;
    static constexpr int ClothingTypeUmbrella = 7;
    static constexpr int Colours = 6;
    static constexpr int TryOnBase = 100;

private:
    static constexpr int Trench = 1;
    static constexpr int Anorak = 2;
    static constexpr int Cape = 3;
    static constexpr int Slicker = 4;

public:
    static const std::vector<std::string> UmbrellaSuits;

    struct Wearer {
        std::uint32_t Guid = 0;
        bool Child = false;
        bool Female = false;
        std::string Body;
        std::string Skin;
        std::int16_t OwnedCode = 0;
        std::int16_t TryOnOffset = 0;
    };

    class ICatalog {
    public:
        virtual ~ICatalog() = default;
        virtual bool HasSuit(const std::string& name) const = 0;
        virtual bool HasTexture(const std::string& name) const = 0;
    };

    class Catalog : public ICatalog {
    public:
        using Lookup = std::function<bool(const std::string&)>;
        Catalog(Lookup hasSuit, Lookup hasTexture)
            : hasSuit_(std::move(hasSuit)), hasTexture_(std::move(hasTexture)) {}
        bool HasSuit(const std::string& name) const override { return hasSuit_(name); }
        bool HasTexture(const std::string& name) const override { return hasTexture_(name); }

    private:
        Lookup hasSuit_;
        Lookup hasTexture_;
    };

    static Wearer WearerOf(XPerson* person);
    static std::string BodyFit(const std::string& appearance);
    static bool Fits(int coat, bool child);
    static std::optional<FanRaincoat> Resolve(const Wearer& wearer, const ICatalog& catalog);
    static std::vector<int> InstalledCodes(const Wearer& wearer, const ICatalog& catalog);
    static std::int16_t TryOnOffsetAfterChange(std::int16_t previous) {
        return previous >= TryOnBase ? previous : static_cast<std::int16_t>(0);
    }

private:
    struct CoatChoice {
        int Coat = 0;
        int Colour = 0;
    };
    static CoatChoice Choice(const Wearer& wearer);
    static std::optional<FanRaincoat> Exact(const Wearer& wearer, const ICatalog& catalog, int coat, int colour);
    static std::optional<std::string> Suit(const Wearer& wearer, const ICatalog& catalog, int coat,
                                           const std::string& body);
    static std::uint32_t Hash32(std::uint32_t x);
};

}  // namespace SimsEngine::Simulation
