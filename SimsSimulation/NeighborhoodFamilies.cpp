#include "SimsSimulation/NeighborhoodFamilies.hpp"

#include <algorithm>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsSimulation/FamilyBudget.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Formats;

namespace {
constexpr ResourceType FamilyType = ResourceType::Parse("FAMI");

bool Contains(const Family& family, std::uint32_t member) {
    return std::find(family.Members().begin(), family.Members().end(), member) != family.Members().end();
}
}  // namespace

bool NeighborhoodFamilies::HasMember(std::int16_t familyNumber, int guid) {
    const auto family = Find(familyNumber);
    return family && Contains(*family, static_cast<std::uint32_t>(guid));
}

std::int16_t NeighborhoodFamilies::ActiveFamilyNumber() {
    const auto* budget = dynamic_cast<FamilyBudget*>(world_.FamilyBudget);
    return activeChunkId_ && budget && budget->ActiveFamily() ? static_cast<std::int16_t>(*activeChunkId_) : std::int16_t{0};
}

void NeighborhoodFamilies::RemoveMember(std::int16_t familyNumber, int guid) {
    Store(familyNumber, Require(familyNumber).WithoutMember(static_cast<std::uint32_t>(guid)));
}

void NeighborhoodFamilies::AddMember(std::int16_t familyNumber, int guid) {
    Store(familyNumber, Require(familyNumber).WithMember(static_cast<std::uint32_t>(guid)));
}

std::int16_t NeighborhoodFamilies::HouseNumberForMember(int guid) {
    const auto member = static_cast<std::uint32_t>(guid);
    if (neighborhood_) {
        for (const IffChunk* chunk : neighborhood_->OfType(FamilyType)) {
            if (chunk->Id == 0) continue;
            const auto family = Find(static_cast<std::int16_t>(chunk->Id));
            if (family && Contains(*family, member)) return static_cast<std::int16_t>(family->HouseNumber());
        }
    } else if (activeChunkId_ && *activeChunkId_ != 0) {
        const auto active = Find(static_cast<std::int16_t>(*activeChunkId_));
        if (active && Contains(*active, member)) return static_cast<std::int16_t>(active->HouseNumber());
    }
    return 0;
}

int NeighborhoodFamilies::HouseNumber(std::int16_t familyNumber) {
    const auto family = Find(familyNumber);
    return family ? family->HouseNumber() : 0;
}

std::uint32_t NeighborhoodFamilies::Flags(std::int16_t familyNumber) {
    const auto family = Find(familyNumber);
    return family ? family->Flags() : 0;
}

std::vector<int> NeighborhoodFamilies::MemberGuids(std::int16_t familyNumber) {
    std::vector<int> guids;
    if (const auto family = Find(familyNumber))
        for (const auto member : family->Members()) guids.push_back(static_cast<int>(member));
    return guids;
}

Family NeighborhoodFamilies::Require(std::int16_t familyNumber) {
    auto family = Find(familyNumber);
    if (!family) throw Base::InvalidOperationException("Family " + std::to_string(familyNumber) + " is not in the neighborhood.");
    return std::move(*family);
}

void NeighborhoodFamilies::Store(std::int16_t familyNumber, Family family) {
    const auto id = static_cast<std::uint16_t>(familyNumber);
    if (activeChunkId_ && id == *activeChunkId_ && dynamic_cast<FamilyBudget*>(world_.FamilyBudget)) {
        auto* budget = static_cast<FamilyBudget*>(world_.FamilyBudget);
        world_.NeighborInteractionManagerTypeKeys.clear();
        for (const auto member : family.Members()) world_.NeighborInteractionManagerTypeKeys.push_back(static_cast<int>(member));
        budget->SetActiveFamily(std::move(family));
    } else {
        changed_.Set(id, std::move(family));
    }
}

std::optional<Family> NeighborhoodFamilies::Find(std::int16_t familyNumber) {
    if (familyNumber == 0) return std::nullopt;
    const auto id = static_cast<std::uint16_t>(familyNumber);
    if (activeChunkId_ && id == *activeChunkId_) {
        if (const auto* budget = dynamic_cast<FamilyBudget*>(world_.FamilyBudget); budget && budget->ActiveFamily())
            return budget->ActiveFamily();
    }
    if (const Family* edited = changed_.Find(id)) return *edited;
    if (const Family* cached = loaded_.Find(id)) return *cached;
    if (!neighborhood_) return std::nullopt;
    const IffChunk* chunk = neighborhood_->Find(FamilyType, id);
    if (!chunk) return std::nullopt;
    Family read = Family::Read(*neighborhood_, *chunk);
    loaded_.Set(id, read);
    return read;
}

}  // namespace SimsSimulation
