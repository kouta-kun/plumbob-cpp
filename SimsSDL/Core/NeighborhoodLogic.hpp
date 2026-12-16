#pragma once

// NeighborhoodLogic.cs: which of the game's strings the popup over a lot shows. The travel filter and the tutorial
// reset are not ported.
#include <functional>
#include <string>
#include <vector>

namespace SimsSDL {

// Resolves string indices in STR# 134 (NghRollover) for neighborhood lot popups.
namespace LotPopupIndex {

enum class Mode { Browse, MoveIn, Evict, Rezone, Visit };
enum class Zoning { Unlisted, Residential, Community };

int Index(Mode mode, Zoning zoning, bool tutorialHouse, bool occupied, bool lotHasHouse, bool canAfford = false);

}  // namespace LotPopupIndex

namespace LotPopupText {

struct Lot {
    int House = 0;
    LotPopupIndex::Zoning Zoning = LotPopupIndex::Zoning::Unlisted;
    std::string Address, Name, Description, Cost, FamilyName, FamilyNetWorth;
    int FamilyFriends = 0;
};

struct MovingIn {
    std::string Name, Cash, Remaining;
};

// Expansion destination house IDs: Downtown 21-30, Vacation Island 40-48, Studio Town 81-89, Magic Town 93-99.
bool IsPackLot(int house);

using Template = std::function<std::string(int index)>;
using Format = std::function<std::string(const std::string&, const std::vector<std::string>&)>;

// `movingIn` is null when no family is moving in.
std::string Text(int index, bool visit, const Lot& lot, const MovingIn* movingIn, const Template& templates,
                 const Format& format);

}  // namespace LotPopupText

}  // namespace SimsSDL
