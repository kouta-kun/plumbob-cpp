#include "SimsEngine/Simulation/PictureInPicture.hpp"

#include <atomic>

#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

std::int64_t SimulationWorld::s_pictureInPictureSequence = 0;

bool SimulationWorld::AllowsPictureInPicture(XObject* me, std::uint8_t flags) {
    if (!PictureInPicture) return true;
    const bool force = (flags & PictureInPictureForceFlag) != 0;
    if (!PictureInPicture->Live && !force) return false;
    if (StateClass(static_cast<std::int16_t>(ActiveLotNumber)) == 1 || force) return true;
    auto* person = dynamic_cast<XPerson*>(me);
    if (!person) return false;
    const auto currentFamily = (*this)[SimulationGlobal::CurrentFamily];
    const auto personFamily =
        person->SelectionWord606() != 0 ? person->SelectionWord606() : (*person)[PersonData::FamilyNumber];
    const auto autoFollow = (*person)[PersonData::AutoFollowHotDate];
    return (personFamily == currentFamily || (currentFamily == 0 && autoFollow != 0)) &&
           (personFamily != 0 || autoFollow != 0);
}

bool SimulationWorld::TileInsideLotEdge(XObject* target) {
    const int x = target->Position.X >> 4;
    const int y = target->Position.Y >> 4;
    return x >= 1 && y >= 1 && x < LotGeometry::LotDimension - 1 && y < LotGeometry::LotDimension - 1;
}

void SimulationWorld::RecordPictureInPicture(XObject* me, XObject* stackObject, const SpecialEffectRequest& request,
                                             const Content::BehaviorScope* scope, std::int16_t treeId) {
    if (!PictureInPicture) return;
    const auto flags = request.Byte4;
    std::optional<std::string> text;
    if (request.Byte5 != 0) {
        const int index = request.Byte5 - 1;
        text = ScopeStringTableEntry(scope, treeId, PictureInPictureCaptionTable, index);
        if (!text) text = StringTableEntry(stackObject, me, PictureInPictureCaptionTable, index);
    }
    if (text && text->empty()) text.reset();
    PictureInPictureEvent event;
    event.Sequence = std::atomic_ref<std::int64_t>(s_pictureInPictureSequence).fetch_add(1) + 1;
    event.ObjectId = stackObject->Id;
    event.Open = (flags & 1) != 0;
    event.Force = (flags & PictureInPictureForceFlag) != 0;
    event.SnapshotRequested = (flags & PictureInPictureSnapshotFlag) != 0 && TileInsideLotEdge(stackObject);
    event.DurationMilliseconds = request.DurationMs;
    event.Flags = flags;
    event.Byte2 = request.Byte2;
    event.Byte3 = request.Byte3;
    event.Text = std::move(text);
    PictureInPictureEvents.push_back(std::move(event));
    if (PictureInPictureEvents.size() > 16) PictureInPictureEvents.erase(PictureInPictureEvents.begin());
}

std::optional<std::string> SimulationWorld::ScopeStringTableEntry(const Content::BehaviorScope* scope,
                                                                  std::int16_t treeId, std::int16_t table,
                                                                  int index) {
    if (!scope) return std::nullopt;
    const auto treeFile = scope->FileFor(treeId);
    for (const auto& file : {treeFile, scope->Private, scope->SemiGlobal, scope->Global}) {
        if (!file) continue;
        const auto* chunk = file->Find(Formats::ResourceType::Str, static_cast<std::uint16_t>(table));
        if (!chunk) chunk = file->Find(Formats::ResourceType::Ctss, static_cast<std::uint16_t>(table));
        if (!chunk) continue;
        const auto strings = Formats::StringTable::Read(*file, *chunk).ForLanguage(Language);
        if (index >= 0 && index < static_cast<int>(strings.size())) return strings[index];
        return std::nullopt;
    }
    return std::nullopt;
}

}  // namespace SimsEngine::Simulation
