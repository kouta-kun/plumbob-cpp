#include "SimsSimulation/MenuTextSources.hpp"

#include "Base/File.hpp"
#include "Base/Path.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsSimulation/FamilyBudget.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Formats;

MenuTextSources MenuTextSources::Load(SimsEngine::Simulation::SimulationWorld& world, const std::string& gameRoot,
                                      std::uint8_t language, const IffFile* neighborhood) {
    const std::string path = Base::Path::Combine(Base::Path::Combine(gameRoot, "GameData"), "fame.iff");
    std::optional<std::vector<std::string>> titles;
    if (Base::FileExists(path)) {
        const IffFile file = IffFile::Open(path);
        if (const IffChunk* chunk = file.Find(ResourceType::Str, 1)) titles = StringTable::Read(file, *chunk).ForLanguage(language);
    }
    return MenuTextSources(world, std::move(titles), neighborhood, language);
}

std::optional<MenuTextSources::Found> MenuTextSources::Find(int familyNumber) const {
    if (!neighborhood_) return std::nullopt;
    constexpr ResourceType fami = ResourceType::Parse("FAMI");
    if (const IffChunk* byId = neighborhood_->Find(fami, static_cast<std::uint16_t>(familyNumber)))
        return Found{byId, Family::Read(*neighborhood_, *byId)};
    for (const IffChunk* chunk : neighborhood_->OfType(fami)) {
        Family family = Family::Read(*neighborhood_, *chunk);
        if (family.FamilyNumber() == familyNumber) return Found{chunk, std::move(family)};
    }
    return std::nullopt;
}

std::optional<std::string> MenuTextSources::FamilyName(int familyNumber) {
    const auto found = Find(familyNumber);
    if (!found) return std::nullopt;
    if (found->Family.Name()) return found->Family.Name();
    const IffChunk* names = neighborhood_->Find(ResourceType::Parse("FAMs"), found->Chunk->Id);
    if (!names) return std::nullopt;
    const auto strings = StringTable::Read(*neighborhood_, *names).ForLanguage(language_);
    return strings.empty() ? std::nullopt : std::optional<std::string>(strings.front());
}

std::optional<int> MenuTextSources::FamilyAssets(int familyNumber) {
    const auto found = Find(familyNumber);
    if (!found) return std::nullopt;
    if (auto* budget = dynamic_cast<FamilyBudget*>(world_.FamilyBudget)) {
        if (budget->ActiveFamily() && budget->FamilyChunkId() && *budget->FamilyChunkId() == found->Chunk->Id)
            return budget->ReadFamilyBudget() + budget->ActiveFamily()->Value();
    }
    return static_cast<int>(static_cast<std::uint32_t>(found->Family.Budget()) + static_cast<std::uint32_t>(found->Family.Value()));
}

std::optional<std::string> MenuTextSources::FameTitle(int level) {
    if (fameTitles_ && static_cast<unsigned>(level) < fameTitles_->size()) return (*fameTitles_)[static_cast<std::size_t>(level)];
    return std::nullopt;
}

}  // namespace SimsSimulation
