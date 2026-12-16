#include "SimsSDL/Core/NeighborhoodLogic.hpp"

namespace SimsSDL {

int LotPopupIndex::Index(Mode mode, Zoning zoning, bool tutorialHouse, bool occupied, bool lotHasHouse, bool canAfford) {
    if (mode == Mode::Visit) return zoning == Zoning::Community ? 21 : occupied ? 0 : 20;

    if (tutorialHouse) return mode == Mode::MoveIn ? 8 : mode == Mode::Evict ? 9 : 6;

    if (occupied) return mode == Mode::Evict || mode == Mode::Rezone ? 9 : 0;

    switch (mode) {
        case Mode::Evict: return lotHasHouse ? 10 : 11;
        case Mode::Rezone: return 19;
        case Mode::MoveIn:
            return zoning == Zoning::Community ? 18 : lotHasHouse ? (canAfford ? 3 : 2) : (canAfford ? 5 : 4);
        default: return zoning == Zoning::Residential ? 1 : 17;
    }
}

bool LotPopupText::IsPackLot(int house) {
    return (house >= 21 && house <= 30) || (house >= 40 && house <= 48) || (house >= 81 && house <= 89) ||
           (house >= 93 && house <= 99);
}

std::string LotPopupText::Text(int index, bool visit, const Lot& lot, const MovingIn* movingIn,
                               const Template& templates, const Format& format) {
    const std::string description = lot.Description + "\n ";
    std::string body;
    if (IsPackLot(lot.House)) {
        body = format("%s\n%s", {lot.Name, description});
    } else if (lot.Zoning == LotPopupIndex::Zoning::Community) {
        body = format(templates(index), {lot.Name, description});
    } else if (lot.Zoning == LotPopupIndex::Zoning::Residential) {
        switch (index) {
            case 0:
            case 9: {
                const auto family = format(templates(index), {lot.FamilyName, lot.FamilyNetWorth,
                                                              std::to_string(lot.FamilyFriends)});
                body = visit ? format(templates(20), {family, ""}) : family;
                break;
            }
            case 1: body = format(templates(index), {lot.Name, description, lot.Cost}); break;
            case 2:
            case 4:
                body = format(templates(index), {lot.Name, description, lot.Cost, movingIn ? movingIn->Name : "",
                                                 movingIn ? movingIn->Cash : ""});
                break;
            case 3:
            case 5:
                body = format(templates(index),
                              {lot.Name, description, lot.Cost, movingIn ? movingIn->Remaining : ""});
                break;
            case 17:
            case 18:
            case 19:
            case 20:
            case 21: body = format(templates(index), {lot.Name, description}); break;
            case 6:
            case 8:
            case 10:
            case 11:
            case 12: body = format(templates(index), {}); break;
            default: break;
        }
    }

    return lot.Address + "\n\n" + body;
}

}  // namespace SimsSDL
