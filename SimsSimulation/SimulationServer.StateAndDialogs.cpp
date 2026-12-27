#include "Base/FloatClass.hpp"
#include "SimsSimulation/InMemorySessionAssets.hpp"
#include "SimsSimulation/AvatarSceneGeometry.hpp"
#include "SimsSimulation/SimulationServer.hpp"
#include "Base/MemMark.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <set>

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Path.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/CareerCatalog.hpp"
#include "SimsEngine/Formats/FameTuning.hpp"
#include "SimsEngine/Formats/HouseLayoutHistory.hpp"
#include "SimsEngine/Formats/InteractionTable.hpp"
#include "SimsEngine/Simulation/FanSeasons.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/Simulation/PersonAgeCategory.hpp"
#include "SimsEngine/World/LotFloors.hpp"
#include "SimsEngine/World/LotPool.hpp"
#include "SimsEngine/World/LotRoof.hpp"
#include "SimsEngine/World/LotRoofPlan.hpp"
#include "SimsEngine/World/LotTiles.hpp"
#include "SimsEngine/World/LotWalls.hpp"
#include "SimsEngine/World/LotWater.hpp"
#include "SimsEngine/World/RoomMap.hpp"
#include "SimsEngine/World/WallCatalog.hpp"
#include "SimsEngine/World/WallpaperCatalog.hpp"
#include "SimsSimulation/FanSeasonsGround.hpp"
#include "SimsSimulation/LotCamera.hpp"
#include "SimsSimulation/NeighborhoodExport.hpp"
#include "SimsSimulation/PanelImages.hpp"
#include "SimsSimulation/SceneExporter.hpp"
#include "SimsSimulation/ServerRequest.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using namespace SimsEngine::World;
using Base::Json;
namespace Path = Base::Path;

namespace {

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
    return text;
}

bool Blank(const std::string& text) { return text.find_first_not_of(" \t\r\n\f\v") == std::string::npos; }
bool Blank(const std::optional<std::string>& text) { return !text || Blank(*text); }

template <typename T>
Json Opt(const std::optional<T>& value) {
    return value ? Json(*value) : Json();
}
Json Opt16(const std::optional<std::int16_t>& value) { return value ? Json(static_cast<int>(*value)) : Json(); }
int Int(std::int16_t value) { return value; }

std::vector<XPerson*> People(const std::vector<XObject*>& walkOrder) {
    std::vector<XPerson*> people;
    for (auto* item : walkOrder)
        if (auto* person = dynamic_cast<XPerson*>(item)) people.push_back(person);
    return people;
}

XPerson* PersonByNeighbor(const std::vector<XObject*>& walkOrder, int neighborId) {
    for (auto* person : People(walkOrder))
        if ((*person)[PersonData::NeighborId] == neighborId) return person;
    return nullptr;
}

const NeighborState* FindNeighbor(const SimulationWorld& world, int id) {
    if (id < INT16_MIN || id > INT16_MAX) return nullptr;
    const auto* found = world.Neighbors.Find(static_cast<std::int16_t>(id));
    return found != nullptr ? found->get() : nullptr;
}

bool Contains(const std::vector<std::uint32_t>& items, std::uint32_t value) {
    return std::find(items.begin(), items.end(), value) != items.end();
}

// int.TryParse and float.TryParse with the invariant culture: surrounding white space and a leading sign are allowed.
template <typename T>
bool ParseNumber(const std::string& text, T& value) {
    auto first = text.find_first_not_of(" \t\r\n\f\v");
    if (first == std::string::npos) return false;
    const auto last = text.find_last_not_of(" \t\r\n\f\v") + 1;
    if (text[first] == '+' && first + 1 < last && text[first + 1] != '-') first++;
    const auto result = std::from_chars(text.data() + first, text.data() + last, value);
    return result.ec == std::errc{} && result.ptr == text.data() + last;
}

Json Personality(const std::vector<std::int16_t>& data) {
    const auto at = [&](PersonData field) { return Int(data.at(static_cast<std::size_t>(field))); };
    return Json::Object({{"Neat", at(PersonData::NeatQuietPersonality)},
                         {"Outgoing", at(PersonData::OutgoingFriendlyPersonality)},
                         {"Active", at(PersonData::ActivePlayfulPersonality)},
                         {"Playful", at(PersonData::PlayfulSmartPersonality)},
                         {"Nice", at(PersonData::NiceLoyalPersonality)}});
}

}  // namespace

void SimulationServer::DispatchRouteAnimationSounds(World& current, const SoundFrames& before) {
    for (const auto& [personId, prev] : before) {
        auto* person = dynamic_cast<XPerson*>(current.ObjectById(personId));
        if (person == nullptr) continue;
        const auto playback = person->AnimationPlayback;
        if (!playback || !playback->RouteDriven || !(playback->PracticeWeight > 0.0f)) continue;
        const auto clip = playback->Clip;
        if (!clip || clip->FrameCount <= 0 || !clip->SoundEvents || clip->SoundEvents->empty() ||
            Lower(clip->Name) != Lower(prev.first))
            continue;
        const auto& sounds = *clip->SoundEvents;
        const float duration = clip->DurationMilliseconds > 0.0f
            ? clip->DurationMilliseconds
            : static_cast<float>(clip->FrameCount) * (1000.0f / 30.0f);
        const float prevTime = prev.second * (duration / static_cast<float>(clip->FrameCount));
        const float currTime = playback->Frame * (duration / static_cast<float>(clip->FrameCount));
        if (std::fabs(currTime - prevTime) < 0.01f) continue;
        const auto id = person->Id;
        const auto at = [](const AvatarAnimationSoundEvent& sound) { return static_cast<float>(sound.TimeMilliseconds); };
        if (!(playback->PracticeScale < 0.0f)) {
            if (currTime >= prevTime) {
                for (const auto& sound : sounds)
                    if (at(sound) > prevTime && at(sound) <= currTime) HandleAnimationSound(id, sound);
            } else {
                auto dispatchedWrap = false;
                for (const auto& sound : sounds) {
                    if (at(sound) > prevTime && at(sound) <= duration) {
                        HandleAnimationSound(id, sound);
                        dispatchedWrap = true;
                    }
                }
                if (!dispatchedWrap) {
                    for (const auto& sound : sounds)
                        if (sound.TimeMilliseconds >= 0 && at(sound) <= currTime) HandleAnimationSound(id, sound);
                }
            }
        } else {
            if (currTime <= prevTime) {
                for (auto it = sounds.rbegin(); it != sounds.rend(); ++it)
                    if (at(*it) < prevTime && at(*it) >= currTime) HandleAnimationSound(id, *it);
            } else {
                auto dispatchedWrap = false;
                for (auto it = sounds.rbegin(); it != sounds.rend(); ++it) {
                    if (at(*it) < prevTime && it->TimeMilliseconds >= 0) {
                        HandleAnimationSound(id, *it);
                        dispatchedWrap = true;
                    }
                }
                if (!dispatchedWrap) {
                    for (auto it = sounds.rbegin(); it != sounds.rend(); ++it)
                        if (at(*it) <= duration && at(*it) >= currTime) HandleAnimationSound(id, *it);
                }
            }
        }
    }
}

void SimulationServer::HandleAnimationSound(std::int16_t ownerId, const AvatarAnimationSoundEvent& cue) {
    if (!cue.PackId.empty()) return;  // a plugin pack's own sound; there is no plugin host yet
    auto* current = world;
    if (current == nullptr) return;
    auto* found = dynamic_cast<XPerson*>(current->ObjectById(ownerId));
    if (found == nullptr || Blank(cue.Cue)) return;
    auto& person = *found;
    const auto play = [&](const std::string& name) {
        if (current->PlaySoundEvent) current->PlaySoundEvent(name, person.Id, true, true);
    };

    if (cue.Resource == "sound") {
        const auto inWorld = person[ObjectData::Hidden] == 0 && person.Position.X >= 0 && person.Position.Y >= 0;
        if (!inWorld) {
            if (person[PersonData::Gender] >= 2 && audio) audio->Play(cue.Cue, -4);
        } else {
            play(cue.Cue);
        }
    } else if (cue.Resource == "selectedsound") {
        if (person.Id == selectedSim) play(cue.Cue);
    } else if (cue.Resource == "deselectedsound") {
        if (person.Id != selectedSim) play(cue.Cue);
    } else if (cue.Resource == "footstep") {
        if ((person[PersonData::IsLivingGhost] & 1) != 0 || (person[PersonData::IsGhost] & 1) != 0 ||
            (person[PersonData::RenderDisplayFlags] & 8) != 0)
            return;
        std::int32_t stepValue = 0;
        if (ParseNumber(cue.Cue, stepValue)) {
            const auto backward =
                (person.AnimationPlayback ? person.AnimationPlayback->PracticeScale : 1.0f) < 0.0f;
            if (!backward && stepValue != 1 && stepValue != 2) return;
            if (backward && stepValue != -1 && stepValue != -2) return;
        }
        if (person[ObjectData::Hidden] != 0 || person.Position.X < 0 || person.Position.Y < 0) return;
        play(ResolveFootstepCue(person));
    }
}

SimulationServer::FootstepSurfaceCache& SimulationServer::FootstepCache(const FilePointer& current) {
    if (!footstepCache || footstepCache->Lot != current) footstepCache = FootstepSurfaceCache{current, {}, {}, {}};
    return *footstepCache;
}

const LotPool& SimulationServer::FootstepPool(const FilePointer& current) {
    auto& cache = FootstepCache(current);
    if (!cache.Pool) cache.Pool = LotPool::Read(*current);
    return *cache.Pool;
}

const LotWater& SimulationServer::FootstepWater(const FilePointer& current) {
    auto& cache = FootstepCache(current);
    if (!cache.Water) cache.Water = LotWater::Read(*current);
    return *cache.Water;
}

const LotFloors* SimulationServer::FootstepFloors(const FilePointer& current, int level) {
    auto& cache = FootstepCache(current);
    auto found = cache.Floors.find(level);
    if (found == cache.Floors.end()) {
        std::optional<LotFloors> floors;
        try {
            floors = LotFloors::Read(*current, level);
        } catch (const std::exception&) {
        }
        found = cache.Floors.emplace(level, std::move(floors)).first;
    }
    return found->second ? &*found->second : nullptr;
}

std::string SimulationServer::ResolveFootstepCue(XPerson& person) {
    // Outfit values 1, 2, 5, and 14 represent barefoot attire for footsteps.
    const auto outfit = person[PersonData::CurrentOutfit];
    const auto barefoot = outfit == 1 || outfit == 2 || outfit == 5 || outfit == 14;
    const auto tx = person.Position.X >> 4;
    const auto ty = person.Position.Y >> 4;
    const auto level = std::max(1, static_cast<int>(person.Position.Height));

    if (person[PersonData::IsSwimming] != 0 || (level == 1 && lot && FootstepPool(lot).IsPool(tx, ty, 1)))
        return "footstep_pool_swim_stroke";

    if (level == 1 && lot && FootstepWater(lot).IsWater(tx, ty, 1)) return "footstep_puddle";

    if (const auto objectCue = ResolveObjectSurfaceFootstepCue(world, tx, ty, level)) return *objectCue;

    std::uint16_t floorPattern = 0;
    if (lot && tx >= 0 && tx < LotFloors::Size && ty >= 0 && ty < LotFloors::Size) {
        if (const auto* floors = FootstepFloors(lot, level)) floorPattern = floors->At(tx, ty);
    }

    if (floorPattern == 0) {
        if (GroundSnow()) return "footstep_snow";
        if (house == 99) return barefoot ? "footstep_soft_noshoe" : "footstep_soft";
        return barefoot ? "footstep_terrain_noshoe" : "footstep_terrain";
    }

    if (floorPattern == 0xff) return barefoot ? "footstep_hard_noshoe" : "footstep_hard";

    switch (GetFloorSoundCode(floorPattern)) {
        case 'H': return barefoot ? "footstep_medium_noshoe" : "footstep_medium";
        case 'S': return barefoot ? "footstep_soft_noshoe" : "footstep_soft";
        default: return barefoot ? "footstep_hard_noshoe" : "footstep_hard";
    }
}

std::optional<std::string> SimulationServer::ResolveObjectSurfaceFootstepCue(World* currentWorld, int tx, int ty,
                                                                             int level) {
    if (currentWorld == nullptr) return std::nullopt;

    auto bestPriority = 0;
    const auto checkObject = [&](XObject* item) {
        if (dynamic_cast<XPerson*>(item) != nullptr || (*item)[ObjectData::ContainerId] != 0) return;
        const std::uint32_t guid = item->TypeRecord
            ? static_cast<std::uint32_t>(item->TypeRecord->Key)
            : static_cast<std::uint32_t>(static_cast<std::uint16_t>(item->Definition[static_cast<std::size_t>(ObjdField::Guid1)])) |
                  (static_cast<std::uint32_t>(static_cast<std::uint16_t>(item->Definition[static_cast<std::size_t>(ObjdField::Guid2)])) << 16);
        auto priority = 0;
        switch (guid) {
            case 0x3E7470F6u: case 0x5C67FC8Fu: case 0x9BE030B9u: priority = 10; break;
            case 99999999u: priority = 9; break;
            case 0x63416BA1u: priority = 8; break;
            case 0x7F907075u: case 0xBF62F653u: priority = 7; break;
            case 0x96E3398Du: case 0xA2DAA08Cu: case 0xC02B406Au: case 0x65274A4Fu: priority = 6; break;
            default: break;
        }
        bestPriority = std::max(bestPriority, priority);
    };

    for (auto* item : currentWorld->ObjectsAtTile(tx, ty, level)) checkObject(item);

    for (auto* item : currentWorld->WalkOrder) {
        if ((item->Position.X >> 4) == tx && (item->Position.Y >> 4) == ty &&
            std::max(1, static_cast<int>(item->Position.Height)) == level)
            checkObject(item);
    }

    switch (bestPriority) {
        case 10: return "footstep_puddle";
        case 9: return "footstep_roach";
        case 8: return "footstep_ash";
        case 7: return "footstep_trash";
        case 6: return "footstep_plant";
        default: return std::nullopt;
    }
}

char SimulationServer::GetFloorSoundCode(std::uint16_t pattern) {
    if (!floorSoundCodes) {
        floorSoundCodes.emplace();
        try {
            auto gameData = Path::Combine(game, "GameData");
            if (!Base::Directory::Exists(gameData)) gameData = game;
            if (Base::Directory::Exists(gameData)) {
                for (const auto& path : Base::Directory::EnumerateFiles(gameData)) {
                    if (Lower(Path::GetFileName(path)) != "floors.iff") continue;
                    const auto globals = IffFile::Open(path);
                    for (std::uint16_t id = 1; id <= 29; id++) {
                        if (const auto code = ReadNonEmptyFloorSoundCode(globals, {id, static_cast<std::uint16_t>(id + 256)}))
                            (*floorSoundCodes)[id] = *code;
                    }
                    break;
                }
                for (const auto& entry : FloorCatalog::DynamicEntries(game)) {
                    try {
                        const auto iff = entry.Open();
                        if (const auto code = ReadNonEmptyFloorSoundCode(*iff, {1, 257}))
                            (*floorSoundCodes)[static_cast<std::uint16_t>(entry.PatternId)] = *code;
                    } catch (const std::exception&) {
                    }
                }
            }
        } catch (const std::exception&) {
        }
    }
    const auto found = floorSoundCodes->find(pattern);
    return found != floorSoundCodes->end() ? found->second : 'M';
}

std::optional<char> SimulationServer::ReadNonEmptyFloorSoundCode(const IffFile& iff,
                                                                 std::initializer_list<std::uint16_t> ids) {
    const auto spr2 = ResourceType::Parse("SPR2");
    for (const auto id : ids) {
        const auto* chunk = iff.Find(spr2, id);
        if (chunk != nullptr && !chunk->Label.empty())
            return static_cast<char>(std::toupper(static_cast<unsigned char>(chunk->Label.str()[0])));
    }
    return std::nullopt;
}

namespace {

// The name the phone book and the relationship panel show for a neighbor.
std::string ContactName(const XPerson* livePerson, const NeighborState& contact, bool internalLabel,
                        const std::optional<std::string>& catalogName) {
    if (livePerson != nullptr && !Blank(livePerson->Name)) return *livePerson->Name;
    if (!internalLabel) return contact.Name.value_or("");
    if (!Blank(catalogName)) return *catalogName;
    if (livePerson != nullptr && livePerson->TypeRecord && livePerson->TypeRecord->CatalogName &&
        !livePerson->TypeRecord->CatalogName->empty())
        return *livePerson->TypeRecord->CatalogName;
    if (contact.Name) return *contact.Name;
    if (livePerson != nullptr && livePerson->TypeRecord) return livePerson->TypeRecord->Name.value_or("");
    return "";
}

}  // namespace

Json SimulationServer::PhoneBook(const SimulationDialogRecord& record) {
    auto* current = world;
    const auto* owner = dynamic_cast<const XPerson*>(record.Owner);
    if (current == nullptr || owner == nullptr) return Json::Array();
    const auto* caller = FindNeighbor(*current, (*owner)[PersonData::NeighborId]);
    if (caller == nullptr) return Json::Array();

    std::optional<Base::Dictionary<std::uint16_t, std::string>> familyStrings;
    if (neighborhood) familyStrings = NeighborhoodExport::ReadFamilyStrings(*neighborhood, language);
    const auto familyName = [&](std::uint16_t key, int number) {
        const auto* label = familyStrings ? familyStrings->Find(key) : nullptr;
        return label != nullptr && !label->empty() ? *label : std::to_string(number);
    };
    const auto catalogNameFor = [&](std::uint32_t guid) -> std::optional<std::string> {
        const auto entry = registry ? registry->Find(guid) : nullptr;
        return entry ? entry->CatalogString(0, language) : std::nullopt;
    };
    const auto portrait = [&](std::uint32_t guid) { return images ? images->Portrait(guid) : Json(); };
    const auto familyNumberOf = [](const NeighborState& neighbor) {
        return neighbor.PersonData[static_cast<std::size_t>(PersonData::FamilyNumber)];
    };
    const auto genderOf = [](const NeighborState& neighbor) {
        return neighbor.PersonData[static_cast<std::size_t>(PersonData::Gender)];
    };

    if (neighborhood) {
        std::map<std::uint32_t, const NeighborState*> neighborsByGuid;
        for (const auto& [id, neighbor] : current->Neighbors)
            if (neighbor->TypeRecordKey != 0)
                neighborsByGuid.emplace(static_cast<std::uint32_t>(neighbor->TypeRecordKey), neighbor.get());
        const int callerFamilyId = familyNumberOf(*caller);
        auto result = Json::Array();

        for (const auto* chunk : neighborhood->OfType(ResourceType::Parse("FAMI"))) {
            const int familyId = chunk->Id;
            const auto family = Family::Read(*neighborhood, *chunk);
            if (familyId == callerFamilyId ||
                (activeFamilyChunkId && familyId == static_cast<int>(*activeFamilyChunkId)) ||
                !(familyId > 1999 || (familyId != 0 && family.HouseNumber() > 0)))
                continue;

            auto familyContacts = Json::Array();
            auto any = false;
            for (const auto guid : family.Members()) {
                const auto found = neighborsByGuid.find(guid);
                if (found == neighborsByGuid.end()) continue;
                const auto& contact = *found->second;
                if (contact.Id == caller->Id || genderOf(contact) >= 2 || caller->Relationships.Count(contact.Id) < 1)
                    continue;
                const auto* livePerson = PersonByNeighbor(current->WalkOrder, contact.Id);
                familyContacts.Add(Json::Object(
                    {{"neighborId", Int(contact.Id)},
                     {"name", ContactName(livePerson, contact, IsInternalUserLabel(contact.Name.value_or("")),
                                          catalogNameFor(guid))},
                     {"portrait", portrait(guid)}}));
                any = true;
            }

            if (any) {
                result.Add(Json::Object({{"familyId", familyId},
                                         {"name", familyName(chunk->Id, familyId)},
                                         {"contacts", familyContacts}}));
            }
        }
        return result;
    }

    struct Contact {
        std::int16_t Family;
        std::int16_t Neighbor;
        std::string Name;
        Json Portrait;
    };
    std::vector<Contact> contacts;
    for (const auto& [relation, values] : caller->Relationships.Snapshot()) {
        if (relation <= 0 || relation > INT16_MAX || relation == caller->Id ||
            caller->Relationships.Count(static_cast<std::int16_t>(relation)) < 1)
            continue;
        const auto* contact = FindNeighbor(*current, relation);
        if (contact == nullptr) continue;
        const auto family = familyNumberOf(*contact);
        if (family <= 0 || family == familyNumberOf(*caller) || genderOf(*contact) > 1) continue;
        const auto guid = static_cast<std::uint32_t>(contact->TypeRecordKey);
        const auto* livePerson = PersonByNeighbor(current->WalkOrder, relation);
        contacts.push_back({family, static_cast<std::int16_t>(relation),
                            ContactName(livePerson, *contact, IsInternalUserLabel(contact->Name.value_or("")),
                                        catalogNameFor(guid)),
                            portrait(guid)});
    }

    std::vector<std::int16_t> order;
    for (const auto& contact : contacts)
        if (std::find(order.begin(), order.end(), contact.Family) == order.end()) order.push_back(contact.Family);
    auto result = Json::Array();
    for (const auto family : order) {
        auto members = Json::Array();
        for (const auto& contact : contacts)
            if (contact.Family == family)
                members.Add(Json::Object({{"neighborId", Int(contact.Neighbor)},
                                          {"name", contact.Name},
                                          {"portrait", contact.Portrait}}));
        result.Add(Json::Object({{"familyId", Int(family)},
                                 {"name", familyName(static_cast<std::uint16_t>(family), family)},
                                 {"contacts", members}}));
    }
    return result;
}

bool SimulationServer::IsInternalUserLabel(const std::string& value) {
    if (Blank(value)) return true;
    return value.size() >= 5 && Lower(value.substr(0, 4)) == "user" &&
           std::all_of(value.begin() + 4, value.end(), [](char c) { return c >= '0' && c <= '9'; });
}

const SimulationServer::Family* SimulationServer::ActiveFamily() const {
    if (world == nullptr) return nullptr;
    const auto* budget = dynamic_cast<FamilyBudget*>(world->FamilyBudget);
    return budget != nullptr && budget->ActiveFamily() ? &*budget->ActiveFamily() : nullptr;
}

std::uint32_t SimulationServer::PersonGuid(const XPerson& person) const {
    if (person.TypeRecord) return static_cast<std::uint32_t>(person.TypeRecord->Key);
    if (world == nullptr) return 0;
    const auto* neighbor = FindNeighbor(*world, person[PersonData::NeighborId]);
    return neighbor != nullptr ? static_cast<std::uint32_t>(neighbor->TypeRecordKey) : 0;
}

bool SimulationServer::IsHouseholdPerson(const XPerson& person) const {
    if ((person[PersonData::IsGhost] & 1) != 0) return false;
    const auto* family = ActiveFamily();
    return family != nullptr && Contains(family->Members(), PersonGuid(person));
}

bool SimulationServer::IsValidSelectedSim(World* target, std::int16_t simId) const {
    if (simId <= 0 || target == nullptr) return false;
    const auto* person = dynamic_cast<XPerson*>(target->ObjectById(simId));
    return person != nullptr && IsHouseholdPerson(*person);
}

bool SimulationServer::ReconcileSelectedSim(World& target) {
    if (IsValidSelectedSim(&target, selectedSim)) return false;
    const auto nextSelected = DefaultSelectedSimId();
    if (nextSelected == selectedSim) return false;
    selectedSim = nextSelected;
    SyncSelectedSimFlags(target, selectedSim);
    return true;
}

bool SimulationServer::IsControllableHuman(const XPerson& person) {
    return person[PersonData::Gender] < 2 && (person.AnimatorBodyStringMode & 6) == 0;
}

std::int16_t SimulationServer::DefaultSelectedSimId() const {
    const auto people = PanelPeople();
    for (const auto* p : people)
        if (IsHouseholdPerson(*p) && IsControllableHuman(*p) && PersonAgeCategory::IsAdult((*p)[PersonData::PersonAge]))
            return p->Id;
    for (const auto* p : people)
        if (IsHouseholdPerson(*p) && IsControllableHuman(*p)) return p->Id;
    for (const auto* p : people)
        if (IsHouseholdPerson(*p)) return p->Id;
    return 0;
}

std::vector<XPerson*> SimulationServer::PanelPeople() const {
    if (world == nullptr) return {};
    auto people = People(world->WalkOrder);
    std::map<std::uint32_t, int> order;
    if (const auto* family = ActiveFamily()) {
        const auto roster = family->Members();
        for (std::size_t index = 0; index < roster.size(); index++)
            if (!order.emplace(roster[index], static_cast<int>(index)).second)
                throw Base::ArgumentException("An item with the same key has already been added.");
    }
    const auto rank = [&](const XPerson* person) {
        const auto found = order.find(PersonGuid(*person));
        return found != order.end() ? found->second : INT32_MAX;
    };
    std::stable_sort(people.begin(), people.end(), [&](const XPerson* a, const XPerson* b) {
        const auto ra = rank(a), rb = rank(b);
        return ra != rb ? ra < rb : a->Id < b->Id;
    });
    return people;
}

Json SimulationServer::PersonalityOf(const std::vector<std::int16_t>& data) { return Personality(data); }

Json SimulationServer::Skills(const XPerson& person) {
    return Json::Object({{"Cooking", Int(person[PersonData::CookingHouseBrokenSkill])},
                         {"Mechanical", Int(person[PersonData::MechanicalTricksSkill])},
                         {"Charisma", Int(person[PersonData::CharismaObedienceSkill])},
                         {"Body", Int(person[PersonData::BodyFurnitureSkill])},
                         {"Logic", Int(person[PersonData::LogicSkill])},
                         {"Creativity", Int(person[PersonData::CreativitySkill])}});
}

Json SimulationServer::PetSkills(const XPerson& person) {
    return Json::Object({{"HouseBroken", Int(person[PersonData::CookingHouseBrokenSkill])},
                         {"Obedience", Int(person[PersonData::CharismaObedienceSkill])},
                         {"Tricks", Int(person[PersonData::MechanicalTricksSkill])}});
}

int SimulationServer::FamilyFriends() {
    auto* current = world;
    const auto* family = ActiveFamily();
    if (current == nullptr || family == nullptr) return 0;
    const auto data = [](const NeighborState& n, PersonData field) {
        return n.PersonData[static_cast<std::size_t>(field)];
    };
    std::vector<const NeighborState*> members;
    for (const auto guid : family->Members()) {
        for (const auto& [id, neighbor] : current->Neighbors) {
            if (static_cast<std::uint32_t>(neighbor->TypeRecordKey) != guid) continue;
            if (data(*neighbor, PersonData::PersonType) <= 1 && data(*neighbor, PersonData::Gender) < 2)
                members.push_back(neighbor.get());
            break;
        }
    }
    const auto familyMembers = family->Members();
    const std::set<std::uint32_t> memberGuids(familyMembers.begin(), familyMembers.end());
    std::set<std::int16_t> friends;
    for (const auto* member : members) {
        for (const auto& [key, values] : member->Relationships.Snapshot()) {
            if (key <= 0 || key > INT16_MAX) continue;
            const auto* found = FindNeighbor(*current, key);
            if (found == nullptr) continue;
            const auto& target = *found;
            if (memberGuids.contains(static_cast<std::uint32_t>(target.TypeRecordKey)) ||
                data(target, PersonData::PersonType) > 1 || data(target, PersonData::Gender) >= 2 || values.empty() ||
                target.Relationships.Count(member->Id) == 0)
                continue;
            auto back = target.Relationships.Snapshot();
            if (values[0] >= current->FriendshipThreshold &&
                (*back.Find(member->Id)).at(0) >= current->FriendshipThreshold)
                friends.insert(static_cast<std::int16_t>(key));
        }
    }
    return static_cast<int>(friends.size());
}

Json SimulationServer::Relationships(XPerson& person) {
    auto* current = world;
    if (current == nullptr) return Json::Array();
    const auto* owner = FindNeighbor(*current, person[PersonData::NeighborId]);
    if (owner == nullptr) return Json::Array();
    std::set<std::uint32_t> familyGuids;
    if (const auto* family = ActiveFamily()) {
        const auto members = family->Members();
        familyGuids.insert(members.begin(), members.end());
    }
    const auto snapshot = owner->Relationships.Snapshot();
    std::vector<std::pair<int, std::vector<int>>> ordered;
    for (const auto& [key, values] : snapshot) ordered.emplace_back(key, values);
    std::stable_sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

    auto result = Json::Array();
    for (const auto& [key, values] : ordered) {
        if (key <= 0 || key > INT16_MAX) continue;
        const auto* target = FindNeighbor(*current, key);
        if (target == nullptr || target->Id == owner->Id ||
            (target->FriendEligibilityObjectFlagsB4 && (*target->FriendEligibilityObjectFlagsB4 & 0xC) != 4))
            continue;
        const auto guid = static_cast<std::uint32_t>(target->TypeRecordKey);
        const auto back = target->Relationships.Snapshot();
        const auto* reverse = back.Find(owner->Id);
        const int reverseDaily = reverse != nullptr && !reverse->empty() ? (*reverse)[0] : 0;
        const int daily = !values.empty() ? values[0] : 0;
        const auto entry = registry ? registry->Find(guid) : nullptr;
        const auto catalogName = entry ? entry->CatalogString(0, language) : std::nullopt;
        const auto* livePerson = PersonByNeighbor(current->WalkOrder, target->Id);
        const auto& targetData = livePerson != nullptr ? livePerson->PersonData : target->PersonData;
        const auto at = [&](PersonData field) { return Int(targetData.at(static_cast<std::size_t>(field))); };
        auto valueList = Json::Array();
        for (const auto value : values) valueList.Add(value);
        result.Add(Json::Object(
            {{"neighborID", Int(target->Id)},
             {"guid", guid},
             {"name", ContactName(livePerson, *target, IsInternalUserLabel(target->Name.value_or("")), catalogName)},
             {"description", entry ? entry->CatalogString(1, language).value_or("") : std::string()},
             {"zodiac", at(PersonData::Zodiac)},
             {"personality", Personality(targetData)},
             {"values", valueList},
             {"household", familyGuids.contains(guid)},
             {"portrait", images ? images->NeighborPortrait(guid) : Json()},
             {"reverseDaily", reverseDaily},
             {"famous", targetData.size() > 81 && targetData[81] != 0},
             {"mutualFriend",
              daily >= current->FriendshipThreshold && reverseDaily >= current->FriendshipThreshold},
             {"livePosition", livePerson == nullptr
                  ? Json()
                  : Json::Object({{"x", livePerson->Position.X / 16.0f},
                                  {"y", livePerson->Position.Y / 16.0f},
                                  {"level", static_cast<int>(livePerson->Position.Height)}})}}));
    }
    return result;
}

Json SimulationServer::CareerPanel(XPerson& person, std::optional<int> cachedFamilyFriends) {
    if (person[PersonData::PersonType] < 0 || person[PersonData::PersonType] > 1 || person[PersonData::Gender] >= 2)
        return Json();
    if (IsFamePanelEligible(person)) return Json();
    const auto* career = world != nullptr ? dynamic_cast<const CareerCatalog*>(world->CareerHost) : nullptr;
    const auto type = person[PersonData::JobType];
    const auto level = person[PersonData::JobPromotionLevel];
    const auto age = person[PersonData::PersonAge];
    const auto female = (person[PersonData::Gender] & 1) != 0;
    const auto school = PersonAgeCategory::IsChild(&person);
    const auto requirements = [&](int levelIndex) -> Json {
        const auto row = static_cast<std::int16_t>(levelIndex);
        if (career == nullptr || !career->CareerExists(type) || !career->JobData(type, row, 0)) return Json();
        auto values = Json::Array();
        for (auto i = 0; i < 10; i++) {
            const auto value = career->JobData(type, row, static_cast<std::int16_t>(i + 2));
            if (!value) return Json();
            values.Add(Int(*value));
        }
        return values;
    };
    const int performance = person[PersonData::JobPerformance];
    const auto ratingIndex = school ? std::clamp(performance + 1, 0, 15)
        : performance < -60 ? 0 : performance < -30 ? 1 : performance < 30 ? 2 : performance < 60 ? 3 : 4;
    const auto data = [&](int field) {
        return career != nullptr ? Opt16(career->JobData(type, level, static_cast<std::int16_t>(field))) : Json();
    };
    return Json::Object(
        {{"type", Int(type)},
         {"level", Int(level)},
         {"performance", performance},
         {"age", Int(age)},
         {"atWorkSchool", Int(person[PersonData::JobData])},
         {"school", school},
         {"track", career != nullptr ? Opt(career->TrackName(type)) : Json()},
         {"title", career != nullptr ? Opt(career->JobText(type, level, JobTextKind::Title, female, language)) : Json()},
         {"jobDescription",
          career != nullptr ? Opt(career->JobText(type, level, JobTextKind::Description, female, language)) : Json()},
         {"salary", data(1)},
         {"startHour", data(12)},
         {"endHour", data(13)},
         {"currentLevelRequirements", requirements(level)},
         {"nextLevelRequirements", requirements(level + 1)},
         {"performanceLabel", career != nullptr ? Opt(career->GradeString(ratingIndex, language)) : Json()},
         // School grades index work.iff STR# 0x1001 at performance + 1.
         {"reportCardGrade",
          school && career != nullptr ? Opt(career->GradeString(performance + 1, language)) : Json()},
         {"familyFriends", cachedFamilyFriends ? *cachedFamilyFriends : FamilyFriends()}});
}

Json SimulationServer::FamePanel(XPerson& person) {
    if (!IsFamePanelEligible(person)) return Json();
    const auto& [tuning, titles] = FameResources();
    const auto level = std::clamp(static_cast<int>(person[PersonData::FameStarPower09]), 0, 10);
    const auto title = level < static_cast<int>(titles.size()) ? titles[static_cast<std::size_t>(level)] : "?";
    const std::array<std::int16_t, 6> skillData{
        person[PersonData::CookingHouseBrokenSkill], person[PersonData::MechanicalTricksSkill],
        person[PersonData::CharismaObedienceSkill], person[PersonData::BodyFurnitureSkill],
        person[PersonData::LogicSkill], person[PersonData::CreativitySkill]};
    auto skills = Json::Array();
    auto skillRequirements = Json::Array();
    for (std::size_t index = 0; index < skillData.size(); index++) {
        skills.Add(std::clamp(static_cast<int>(skillData[index]), 0, 1000));
        const auto needed = level < 10 ? tuning.FameSkillThresholds.at(index).at(static_cast<std::size_t>(level)) : 0;
        skillRequirements.Add(level < 10 && skillData[index] < needed * 100 ? needed : 0);
    }
    const auto starPower = world != nullptr ? world->FameFriendStarPower(world->PersonRecordIndex(&person)) : 0;
    const auto& friends = tuning.FameFriendThresholds;
    const auto& stars = tuning.FameStarThresholds;
    return Json::Object(
        {{"score", Int(person[PersonData::FameScore])},
         {"level", level},
         {"title", title},
         {"skills", skills},
         {"skillRequirements", skillRequirements},
         {"friendStarPower", starPower},
         {"friendsNeeded", level < static_cast<int>(friends.size()) ? friends[static_cast<std::size_t>(level)] : 0},
         {"nextScore", level < static_cast<int>(stars.size()) - 1 ? stars[static_cast<std::size_t>(level + 1)] : 1000}});
}

bool SimulationServer::IsFamePanelEligible(const XPerson& person) const {
    if (person[PersonData::PersonType] < 0 || person[PersonData::PersonType] > 1 || person[PersonData::FameScore] <= 0 ||
        !HasSuperstarPack())
        return false;
    const auto* career = world != nullptr ? dynamic_cast<const CareerCatalog*>(world->CareerHost) : nullptr;
    const auto jobType = person[PersonData::JobType];
    return jobType == 0 || career == nullptr || !career->JobData(jobType, person[PersonData::JobPromotionLevel], 0);
}

const SimulationServer::FameData& SimulationServer::FameResources() {
    if (fameData) return *fameData;
    const auto famePath = Path::Combine(Path::Combine(game, "GameData"), "fame.iff");
    const IffFile file(Base::ReadOnlyMemory(Base::ReadAllBytes(famePath)), famePath);
    const auto* titleChunk = file.Find(ResourceType::Str, 1);
    if (titleChunk == nullptr) throw Base::InvalidDataException("fame.iff is missing STR# 1 fame titles");
    auto tuning = FameTuning::Read(file);
    fameData = FameData{std::move(tuning), StringTable::Read(file, *titleChunk).ForLanguage(language)};
    return *fameData;
}

void SimulationServer::InitializeFameCallbackTarget(World& targetWorld) {
    targetWorld.GenericSimsCallRecordCallbackTarget = HasSuperstarPack()
        ? GenericSimsCallRecordTarget::FromFameTuning(FameResources().Tuning)
        : GenericSimsCallRecordTarget();
}

bool SimulationServer::HasSuperstarPack() const {
    const auto folder = Path::Combine(game, "ExpansionPack6");
    return Base::Directory::Exists(folder) || Base::FileExists(folder + ".far");
}

Json SimulationServer::PictureInPictureEvents(World& lotWorld) {
    if (!lotWorld.PictureInPicture) lotWorld.PictureInPicture = pictureInPicture;
    auto result = Json::Array();
    for (const auto& item : lotWorld.PictureInPictureEvents) {
        auto* target = item.ObjectId != 0 ? lotWorld.ObjectById(static_cast<std::int16_t>(item.ObjectId)) : nullptr;
        const auto insideLotEdge = target == nullptr || World::IsInsideLotEdge(target);
        result.Add(Json::Object({{"sequence", static_cast<long long>(item.Sequence)},
                                 {"objectId", item.ObjectId},
                                 {"open", item.Open},
                                 {"force", item.Force},
                                 {"snapshot", item.SnapshotRequested},
                                 {"durationMs", item.DurationMilliseconds},
                                 {"flags", static_cast<int>(item.Flags)},
                                 {"checkOffScreen", (item.Flags & 4) == 0},
                                 {"insideLotEdge", insideLotEdge},
                                 {"size", static_cast<int>(item.Byte2)},
                                 {"zoom", static_cast<int>(item.Byte3)},
                                 {"byte2", static_cast<int>(item.Byte2)},
                                 {"byte3", static_cast<int>(item.Byte3)},
                                 {"text", Opt(item.Text)}}));
    }
    return result;
}

std::uint64_t SimulationServer::ComputeObjectsSignature() {
    if (world == nullptr) return 0;
    std::uint64_t hash = 14695981039346656037ULL;
    const auto mix = [&](long long v) {
        hash ^= static_cast<std::uint64_t>(v);
        hash *= 1099511628211ULL;
    };
    mix(static_cast<long long>(world->WalkOrder.size()));
    for (auto* item : world->WalkOrder) {
        mix(item->Id);
        mix(item->TypeRecord ? item->TypeRecord->Key : 0);
        if (dynamic_cast<XPerson*>(item) != nullptr) continue;
        mix(item->MultiTileMasterId);
        mix(item->MultiTileNextId);
        mix(item->Position.X);
        mix(item->Position.Y);
        mix(item->Position.Height);
        mix((*item)[ObjectData::Direction]);
        mix((*item)[ObjectData::UseCount]);
        mix((*item)[ObjectData::Flags]);
        mix(world->InteractionLifecycle.LeaseCount(item));
        mix(world->InteractionLifecycle.WaiterCount(item));
    }
    return hash;
}

Json SimulationServer::BudgetReport(const std::optional<Valuation>& precomputedValuation) {
    if (world == nullptr) return Json();
    const auto saved = world->SavedSimulationState;
    if (!saved || saved->Version() < 0x26 || saved->BudgetDays().size() != 6) return Json();
    const auto& days = saved->BudgetDays();
    const auto value = [&](std::size_t day, std::size_t index) {
        return days[day].Values.size() > index ? days[day].Values[index] : 0;
    };
    auto today = Json::Array();
    auto threeDay = Json::Array();
    for (std::size_t index = 0; index < 8; index++) {
        today.Add(value(0, index));
        threeDay.Add(value(0, index) + value(1, index) + value(2, index));
    }
    const int daysSinceMoveIn = (*world)[SimulationGlobal::DaysRunning];
    const int funds = world->FamilyBudget != nullptr ? world->FamilyBudget->ReadFamilyBudget() : saved->Field0x90();
    const auto valuation = precomputedValuation ? *precomputedValuation : CurrentLotValuation(*saved);
    const auto architectureValue = static_cast<int>(static_cast<float>(valuation.ArchitectureValue) *
                                                    world->ArchitectureValueMultiplier.value_or(0.7f));
    const auto lotValue = saved->Field0x9C();
    const auto propertyValue = lotValue + valuation.FurnishingsValue + architectureValue;
    const auto netWorth = funds + propertyValue;
    return Json::Object({{"today", today},
                         {"threeDay", threeDay},
                         {"daysSinceMoveIn", daysSinceMoveIn},
                         {"objects", valuation.FurnishingsValue},
                         {"architecture", architectureValue},
                         {"lotValue", lotValue},
                         {"propertyValue", propertyValue},
                         {"netWorth", netWorth}});
}

void SimulationServer::ResetLotValuationBaseline() {
    initialObjectValuation = SumPlacedObjectValues(world);
    initialValuationLot = lot;
    lotValuationEdited = false;
}

SimulationServer::Valuation SimulationServer::CurrentLotValuation(const SimulationState& saved) {
    return ComputeLotValuation(saved);
}

SimulationServer::Valuation SimulationServer::ComputeLotValuation(const SimulationState& saved) {
    const auto currentObjects = SumPlacedObjectValues(world);
    const auto furnishingsDelta = currentObjects.first - initialObjectValuation.first;
    const auto archObjectsDelta = currentObjects.second - initialObjectValuation.second;
    const auto archLayerDelta = lot && initialValuationLot && lot != initialValuationLot
        ? SumArchitectureLayerValue(lot) - SumArchitectureLayerValue(initialValuationLot)
        : 0;
    return {std::max(0, saved.Field0xA0() + furnishingsDelta),
            std::max(0, saved.Field0xA4() + archObjectsDelta + archLayerDelta)};
}

std::pair<int, int> SimulationServer::SumPlacedObjectValues(World* target) {
    if (target == nullptr) return {0, 0};
    auto furnishings = 0;
    auto architecture = 0;
    for (const auto& [id, item] : target->Objects) {
        const auto type = static_cast<std::size_t>(ObjdField::Type);
        if (dynamic_cast<XPerson*>(item) != nullptr ||
            (item->Definition.size() > type && item->Definition[type] == 7))
            continue;
        if (item->MultiTileMasterId != 0 && item->MultiTileMasterId != item->Id) continue;
        if (item->Position.X < 0 || item->Position.Y < 0) continue;
        const auto buildMode = ObjectBuildModeType(*item);
        if (buildMode == 0) {
            const auto movementFlags = static_cast<std::uint16_t>((*item)[ObjectData::MovementFlags]);
            if ((movementFlags & 0x10) == 0 && (movementFlags & 0x08) != 0) furnishings += target->ObjectSaleValue(item);
        } else if (buildMode != 4) {
            architecture += target->ObjectSaleValue(item);
        }
    }
    return {furnishings, architecture};
}

int SimulationServer::SumArchitectureLayerValue(const FilePointer& targetLot) {
    auto found = architectureLayerValueCache.find(targetLot.get());
    if (found == architectureLayerValueCache.end())
        found = architectureLayerValueCache
                    .emplace(targetLot.get(), std::make_pair(targetLot, ComputeArchitectureLayerValue(*targetLot)))
                    .first;
    return found->second.second;
}

int SimulationServer::ComputeArchitectureLayerValue(const IffFile& targetLot) {
    if (!floorCatalog) floorCatalog = std::make_unique<FloorCatalog>(FloorCatalog::Open(game, language));
    if (!wallCatalogCache) wallCatalogCache = std::make_unique<WallCatalog>(WallCatalog::Open(game, language));
    if (!wallpaperCatalogCache)
        wallpaperCatalogCache = std::make_unique<WallpaperCatalog>(WallpaperCatalog::Open(game, language));
    const auto& floorsCatalog = *floorCatalog;
    const auto& wallsCatalog = *wallCatalogCache;
    const auto& wallpaperCatalog = *wallpaperCatalogCache;
    const auto lotTiles = LotTiles::Read(targetLot);
    const auto pool = LotPool::Read(targetLot);
    const int poolPrice = floorsCatalog.Contains(65535) ? floorsCatalog.Price(65535) : 0;
    auto wallTotal = 0;
    auto otherTotal = 0;
    const auto builtStoriesCount = LotTiles::BuiltStories(targetLot, world != nullptr ? &world->WalkOrder : nullptr);
    const auto stylePrice = [&](int style) {
        return style > 0 && wallsCatalog.Contains(style) ? static_cast<int>(wallsCatalog.Price(style)) : 0;
    };
    const auto paperPrice = [&](int style, int pattern) {
        return (style == 1 || style == 7 || style == 8 || style == 9) && pattern > 0 && pattern < 255 &&
                       wallpaperCatalog.Contains(pattern)
            ? static_cast<int>(wallpaperCatalog.Price(pattern))
            : 0;
    };
    const auto splitFloorHalfPrice = [&](int pattern) {
        return pattern > 0 && pattern < 255 && floorsCatalog.Contains(pattern)
            ? static_cast<int>(floorsCatalog.Price(pattern)) / 2
            : 0;
    };
    for (auto level = 1; level <= builtStoriesCount; level++) {
        auto walls = LotWalls::Read(targetLot, level);
        const auto floors = LotFloors::Read(targetLot, level);
        for (auto x = 0; x < LotWalls::Size; x++)
            for (auto y = 0; y < LotWalls::Size; y++) {
                if (!lotTiles.InsideLot(x, y)) continue;
                const auto cell = walls.At(x, y);

                const int segments = cell[0];
                const int style1 = cell[2];
                const int style2 = cell[3];
                const int style4 = x + 1 < LotWalls::Size ? walls.At(x + 1, y)[2] : 0;
                const int style8 = y + 1 < LotWalls::Size ? walls.At(x, y + 1)[3] : 0;
                const int styleDiag = cell[3];
                const int pattern1 = cell[4];
                const int pattern2 = cell[5];
                const int pattern8 = cell[6];
                const int pattern4 = cell[7];

                if ((segments & 1) != 0) wallTotal += stylePrice(style1);
                if ((segments & 2) != 0) wallTotal += stylePrice(style2);
                if ((segments & 4) != 0) wallTotal += stylePrice(style4);
                if ((segments & 8) != 0) wallTotal += stylePrice(style8);
                if ((segments & 16) != 0) wallTotal += 2 * stylePrice(styleDiag);
                if ((segments & 32) != 0) wallTotal += 2 * stylePrice(styleDiag);

                if ((segments & 1) != 0) otherTotal += paperPrice(style1, pattern1);
                if ((segments & 2) != 0) otherTotal += paperPrice(style2, pattern2);
                if ((segments & 4) != 0) otherTotal += paperPrice(style4, pattern4);
                if ((segments & 8) != 0) otherTotal += paperPrice(style8, pattern8);
                if ((segments & 48) != 0) {
                    if (styleDiag == 255)
                        otherTotal += splitFloorHalfPrice(cell[2]) + splitFloorHalfPrice(cell[4]);
                    else
                        otherTotal += paperPrice(styleDiag, pattern8) + paperPrice(styleDiag, pattern4);
                }

                const int floorPattern = floors.At(x, y);
                if (floorPattern > 0 && floorPattern < 65534 && floorsCatalog.Contains(floorPattern))
                    otherTotal += floorsCatalog.Price(floorPattern);
                if (level == 1 && pool.IsPool(x, y, 1)) otherTotal += poolPrice;
            }
    }
    return wallTotal / 2 + otherTotal;
}

SimulationServer::RoofInformation SimulationServer::RoofInfo(const FilePointer& currentLot) {
    if (cachedRoofLot == currentLot) return cachedRoofInfo;
    const auto settings = LotRoof::Read(*currentLot);
    if (!cachedRoofStyles) cachedRoofStyles = LotRoof::Styles(game);
    auto styleIndex = 0;
    for (std::size_t i = 0; i < cachedRoofStyles->size(); i++) {
        if (Lower((*cachedRoofStyles)[i]) == Lower(settings.Style())) {
            styleIndex = static_cast<int>(i);
            break;
        }
    }
    cachedRoofLot = currentLot;
    cachedRoofInfo = {settings.Style(), settings.Pitch(), styleIndex};
    return cachedRoofInfo;
}

const std::vector<std::pair<float, float>>* SimulationServer::FurnishingsCurvePoints() {
    const auto cached = [this] { return cachedFurnishingsCurve ? &*cachedFurnishingsCurve : nullptr; };
    if (furnishingsCurveLoaded) return cached();
    furnishingsCurveLoaded = true;
    const auto* chunk = global ? global->Find(ResourceType::Str, 505) : nullptr;
    if (chunk == nullptr) return nullptr;
    const auto curves = StringTable::Read(*global, *chunk).ForLanguage(language);
    if (curves.size() < 2) return nullptr;
    std::vector<std::pair<float, float>> points;
    std::size_t start = 0;
    const auto& text = curves[1];
    while (start < text.size()) {
        auto end = text.find(' ', start);
        if (end == std::string::npos) end = text.size();
        auto token = text.substr(start, end - start);
        start = end + 1;
        if (token.empty()) continue;
        const auto first = token.find_first_not_of("()");
        token = first == std::string::npos ? "" : token.substr(first, token.find_last_not_of("()") - first + 1);
        const auto semicolon = token.find(';');
        float x = 0, y = 0;
        if (semicolon == std::string::npos || token.find(';', semicolon + 1) != std::string::npos ||
            !ParseNumber(token.substr(0, semicolon), x) ||
            !ParseNumber(token.substr(semicolon + 1), y))
            return nullptr;
        points.emplace_back(x, y);
    }
    std::stable_sort(points.begin(), points.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    if (!points.empty()) cachedFurnishingsCurve = std::move(points);
    return cached();
}

Json SimulationServer::Actions(XPerson& person) {
    auto queued = Json::Array();
    if (const auto current = person.CurrentActionRecord;
        current && current->Owner != nullptr && current->Secondary != nullptr)
        queued.Add(DescribeAction(*current, person, true));
    const auto count = person.ActionQueueEnd - person.ActionQueueCurrent;
    if (count >= 0 && count <= 8) {
        for (auto index = 0; index < count; index++) {
            const auto& action = person.ActionQueue[static_cast<std::size_t>((person.ActionQueueCurrent + index) & 7)];
            if (action->Owner != nullptr && action->Secondary != nullptr)
                queued.Add(DescribeAction(*action, person, false));
        }
    }
    return queued;
}

Json SimulationServer::DescribeAction(const ActionQueueSlot& action, XPerson& person, bool active) {
    std::string name;
    if (action.ActionText) {
        name = *action.ActionText;
    } else if (action.Owner != nullptr && action.Owner->TypeRecord && action.Owner->TypeRecord->Interactions) {
        for (const auto& entry : action.Owner->TypeRecord->Interactions->Interactions()) {
            if (entry.TtaIndex == action.RawDword10) {
                name = entry.Name.value_or("");
                break;
            }
        }
    }
    Json icon;
    if (images) {
        icon = images->Icon(*world, action.Secondary);
        if (icon.IsNull()) icon = images->Icon(*world, action.Owner);
        if (icon.IsNull()) icon = images->Portrait(*world, &person);
    }
    return Json::Object(
        {{"name", name},
         {"callee", action.Owner != nullptr ? Json(Int(action.Owner->Id)) : Json()},
         {"token", "native-" + std::to_string(person.Id) + "-" + std::to_string(action.Sequence)},
         {"active", active && person[PersonData::RoutingComplete] != 0},
         {"visible", true},
         {"cancellable", person[PersonData::Gender] < 2},
         {"cancelRequested", (action.Flags & 0x100) != 0 ||
              world->InteractionLifecycle.ExitRequested(&person, action.Sequence) ||
              (active && person.ActiveActionCancelRequested)},
         {"icon", icon}});
}

int SimulationServer::BuiltStories() const {
    return !lot ? 1 : LotTiles::BuiltStories(*lot, world != nullptr ? &world->WalkOrder : nullptr);
}

int SimulationServer::BuildableStories() const {
    if (!lot) return 1;
    const auto built = BuiltStories();
    if (built >= (LotGeometry::LotEnhancements ? LotGeometry::MaxAboveGroundStories : 2)) return built;
    // EffectiveLotTiles only fills its cache.
    const auto tiles = const_cast<SimulationServer*>(this)->EffectiveLotTiles(*lot, world);
    return tiles.HasAnyBuildableTile(built + 1) ? built + 1 : built;
}

bool SimulationServer::HasBasement() const {
    if (!lot) return false;
    auto& self = *const_cast<SimulationServer*>(this);
    if (basementLot != lot) {
        self.basementLot = lot;
        self.basementCached = LotTiles::HasBasement(*lot);
    }
    return basementCached;
}

bool SimulationServer::LevelExists(int level, int stories) const {
    return (level >= 1 && level <= stories) || (LotGeometry::IsBasement(level) && HasBasement());
}

int SimulationServer::FallbackViewLevel(int stories) const {
    return LotGeometry::IsBasement(viewLevel) ? 1 : stories;
}

int SimulationServer::Stories() const {
    return viewerMode == 1 || (editingView && viewerMode == 0) ? BuildableStories() : BuiltStories();
}

Json SimulationServer::HousePanel(const std::optional<Valuation>& precomputedValuation) {
    const auto squareFeet = HouseSquareFeet();
    const auto roomCounts = HouseRoomCounts();
    auto householdSize = 0;
    if (world != nullptr) householdSize = static_cast<int>(People(world->WalkOrder).size());
    return Json::Object(
        {{"squareFeet", Opt(squareFeet)},
         {"bedrooms", roomCounts ? Json(roomCounts->first) : Json()},
         {"bathrooms", roomCounts ? Json(roomCounts->second) : Json()},
         {"lotSize", HouseLotSizeIndex()},
         {"sizeScore", squareFeet ? Json(HouseSizeScore(*squareFeet, householdSize)) : Json()},
         {"furnishingsScore", Opt(HouseFurnishingsScore(precomputedValuation))},
         {"yardScore", Opt(HouseYardScore())},
         {"upkeepScore", Opt(HouseUpkeepScore())},
         {"layoutScore", Opt(HouseLayoutScore())}});
}

std::optional<int> SimulationServer::HouseFurnishingsScore(const std::optional<Valuation>& precomputedValuation) {
    if (world == nullptr) return std::nullopt;
    const auto saved = world->SavedSimulationState;
    if (!saved || saved->Version() < 0x25) return std::nullopt;
    const auto* found = FurnishingsCurvePoints();
    if (found == nullptr) return std::nullopt;
    const auto& points = *found;

    const auto valuation = precomputedValuation ? *precomputedValuation : CurrentLotValuation(*saved);
    const float input = valuation.FurnishingsValue == 0
        ? 100.0f
        : static_cast<float>(valuation.ArchitectureValue) / static_cast<float>(valuation.FurnishingsValue);
    const auto interpolate = [&](float value) {
        for (int index = static_cast<int>(points.size()) - 2; index >= 0; index--) {
            const auto start = points[static_cast<std::size_t>(index)];
            const auto end = points[static_cast<std::size_t>(index + 1)];
            if (value < start.first) continue;
            const float fraction = (value - start.first) / (end.first - start.first);
            return (1 - fraction) * start.second + fraction * end.second;
        }
        return points[0].second;
    };
    const float curve = input < points.front().first ? points.front().second
        : input >= points.back().first ? points.back().second
        : interpolate(input);
    return static_cast<int>(std::nearbyint(std::clamp(curve, 0.0f, 100.0f)));
}

int SimulationServer::HouseLotSizeIndex() const { return house > 0x31 ? 2 : house > 0x27 ? 1 : 0; }

std::optional<std::pair<int, int>> SimulationServer::HouseRoomCounts() {
    if (world == nullptr || !world->RoomManagerRecordsLoaded || world->LotRoomMaps.Count() == 0) return std::nullopt;
    for (const auto& [level, map] : world->LotRoomMaps)
        if (!map->HasAuthoritativeOutsideRooms) return std::nullopt;
    for (const auto& [id, room] : world->PersonRoomMotiveEntries)
        if (room.NeedsRefresh) return std::nullopt;

    auto bedrooms = 0;
    auto bathrooms = 0;
    for (const auto& [id, room] : world->PersonRoomMotiveEntries) {
        if (room.IsOutside) continue;
        if (room.HouseCategory4ObjectCount58 > 0) bedrooms++;
        if (room.HouseCategory5To7ObjectCount5c > 0) bathrooms++;
    }
    return std::make_pair(bedrooms, bathrooms);
}

std::optional<int> SimulationServer::HouseSquareFeet() {
    if (world == nullptr || world->LotRoomMaps.Count() == 0) return std::nullopt;
    for (const auto& [level, map] : world->LotRoomMaps)
        if (!map->HasAuthoritativeOutsideRooms) return std::nullopt;
    auto tiles = 0;
    for (const auto& [level, map] : world->LotRoomMaps)
        for (const auto room : map->RoomIds)
            if (!map->IsOutside(room)) tiles += static_cast<int>(map->TilesInRoom(room).size());
    const auto feet = static_cast<long long>(tiles) * 9;
    if (feet > INT32_MAX) throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    return static_cast<int>(feet);
}

std::optional<int> SimulationServer::HouseYardScore() {
    if (world == nullptr || !world->RoomManagerRecordsLoaded || !Base::IsFinite(world->HouseYardScoreMultiplier) ||
        world->LotRoomMaps.Count() == 0)
        return std::nullopt;
    for (const auto& [level, map] : world->LotRoomMaps)
        if (!map->HasAuthoritativeOutsideRooms) return std::nullopt;
    for (const auto& [id, room] : world->PersonRoomMotiveEntries)
        if (room.NeedsRefresh) return std::nullopt;
    float sum = 0;
    for (const auto& [id, room] : world->PersonRoomMotiveEntries)
        if (room.IsOutside) sum += room.InteriorValue;
    const float score = sum * world->HouseYardScoreMultiplier;
    if (!Base::IsFinite(score)) return std::nullopt;
    return static_cast<int>(std::nearbyint(std::clamp(score, 0.0f, 100.0f)));
}

std::optional<int> SimulationServer::HouseUpkeepScore() {
    if (world == nullptr) return std::nullopt;
    auto count = 0;
    auto penalty = 0;
    const auto field = [](const XObject& item, ObjdField which) {
        return item.Definition.at(static_cast<std::size_t>(which));
    };
    for (auto* item : world->WalkOrder) {
        if (field(*item, ObjdField::RoomSort) == 0 && field(*item, ObjdField::FunctionSort) == 0 &&
            field(*item, ObjdField::BuildModeType) == 0)
            continue;

        count++;
        if ((*item)[ObjectData::RepairState] != 0) penalty += world->HouseUpkeepPenaltyPerBrokenObject;
        else if ((*item)[ObjectData::DirtyLevel] > 0) penalty += world->HouseUpkeepPenaltyPerDirtyObject;
    }
    if (count == 0) return 0;
    const float ratio = std::clamp(static_cast<float>(count - penalty) / static_cast<float>(count), 0.0f, 1.0f);
    return static_cast<int>(std::nearbyint(ratio * 100.0f));
}

std::optional<int> SimulationServer::HouseLayoutScore() {
    if (world == nullptr || !lot) return std::nullopt;
    const auto history = HouseLayoutHistory::Read(*lot, world->HouseLayoutHistoryFillValue);
    return history ? std::optional<int>(history->Score()) : std::nullopt;
}

int SimulationServer::HouseSizeScore(int squareFeet, int householdSize) {
    if (householdSize == 0) return 0;
    const auto areaPerMember = static_cast<double>(squareFeet) / householdSize;
    if (areaPerMember <= 0) return 0;
    if (areaPerMember >= 1200) return 100;
    const auto start = areaPerMember < 150 ? 0.0 : areaPerMember < 300 ? 150.0 : areaPerMember < 600 ? 300.0 : 600.0;
    const auto end = areaPerMember < 150 ? 150.0 : areaPerMember < 300 ? 300.0 : areaPerMember < 600 ? 600.0 : 1200.0;
    const auto score = areaPerMember < 150 ? 0.0 : areaPerMember < 300 ? 25.0 : areaPerMember < 600 ? 50.0 : 75.0;
    return static_cast<int>(std::nearbyint(score + (areaPerMember - start) / (end - start) * 25.0));
}

int SimulationServer::LotWidth() const { return world == nullptr ? 64 : LotGeometry::LotDimension; }
int SimulationServer::LotHeight() const { return world == nullptr ? 64 : LotGeometry::LotDimension; }

LotTiles SimulationServer::EffectiveLotTiles(const IffFile& currentLot, World* activeWorld) {
    // The cache holds the file it was made from, so a new file cannot take its address.
    if (buildableLot.get() == &currentLot && cachedEffectiveTiles) return *cachedEffectiveTiles;
    const auto refreshed =
        LotTiles::RefreshStructuralFlags(currentLot, activeWorld != nullptr ? &activeWorld->WalkOrder : nullptr);
    auto tiles = LotTiles::Read(refreshed);
    buildableLot = lot.get() == &currentLot ? lot : nullptr;
    cachedEffectiveTiles = tiles;
    buildableMask.reset();
    buildableLevel2Mask.reset();
    return tiles;
}

namespace {

// The tile grids are written as text: thousands of values each, and nothing reads them back on this side.
Json Mask(const std::vector<bool>& mask) {
    std::string text = "[";
    text.reserve(mask.size() * 6 + 2);
    for (const bool value : mask) {
        if (text.size() > 1) text += ',';
        text += value ? "true" : "false";
    }
    text += ']';
    text.shrink_to_fit();
    return Json::RawArray(std::move(text));
}

void AppendWallCell(std::string& text, const std::uint8_t* cell) {
    constexpr std::pair<const char*, int> fields[] = {
        {"segments", 0},          {"topLeftStyle", 2},      {"topRightStyle", 3},    {"topLeftPattern", 4},
        {"topRightPattern", 5},   {"bottomLeftPattern", 6}, {"bottomRightPattern", 7}};
    char separator = '{';
    for (const auto& [name, index] : fields) {
        text += separator;
        text += '"';
        text += name;
        text += "\":";
        text += std::to_string(static_cast<int>(cell[index]));
        separator = ',';
    }
    text += '}';
}

}  // namespace

Json SimulationServer::Buildable() { return Mask(BuildableTiles()); }

const std::vector<bool>& SimulationServer::BuildableTiles() {
    const auto width = LotWidth(), height = LotHeight();
    if (!lot) {
        unbuiltMask.assign(static_cast<std::size_t>(width * height), true);
        return unbuiltMask;
    }
    const auto tiles = EffectiveLotTiles(*lot, world);
    if (!buildableMask) {
        std::vector<bool> mask(static_cast<std::size_t>(width * height));
        for (auto y = 0; y < height; y++)
            for (auto x = 0; x < width; x++)
                mask[static_cast<std::size_t>(y * width + x)] = tiles.InsideLot(x, y) && tiles.Buildable(x, y, 1);
        buildableMask = std::move(mask);
    }
    return *buildableMask;
}

Json SimulationServer::BuildableLevel2() { return Mask(BuildableLevel2Tiles()); }

const std::vector<bool>& SimulationServer::BuildableLevel2Tiles() {
    const auto width = LotWidth(), height = LotHeight();
    if (!lot) {
        unbuiltMask.assign(static_cast<std::size_t>(width * height), false);
        return unbuiltMask;
    }
    const auto targetLevel = std::clamp(std::max(2, viewLevel), 2, LotGeometry::MaxSupportedStories);
    const auto tiles = EffectiveLotTiles(*lot, world);
    if (!buildableLevel2Mask || buildableUpperLevel != targetLevel) {
        std::vector<bool> mask(static_cast<std::size_t>(width * height));
        for (auto y = 0; y < height; y++)
            for (auto x = 0; x < width; x++)
                mask[static_cast<std::size_t>(y * width + x)] =
                    tiles.InsideLot(x, y) && tiles.Buildable(x, y, targetLevel);
        buildableUpperLevel = targetLevel;
        buildableLevel2Mask = std::move(mask);
    }
    return *buildableLevel2Mask;
}

Json SimulationServer::StateFloors() {
    const auto width = LotWidth(), height = LotHeight();
    std::vector<int> result(static_cast<std::size_t>(width * height));
    const auto toJson = [](const std::vector<int>& values) {
        std::string text = "[";
        for (const auto value : values) {
            if (text.size() > 1) text += ',';
            text += std::to_string(value);
        }
        text += ']';
        text.shrink_to_fit();
        return Json::RawArray(std::move(text));
    };
    if (!lot) return toJson(result);
    const auto level = std::clamp(viewLevel, 1, LotGeometry::MaxSupportedStories);
    if (stateFloorsLot == lot && stateFloorsLevel == level && stateFloorsCache) return toJson(*stateFloorsCache);
    try {
        const auto floors = LotFloors::Read(*lot, level);
        std::optional<LotPool> pool;
        std::optional<LotWater> water;
        if (level == 1) {
            pool = LotPool::Read(*lot);
            water = LotWater::Read(*lot);
        }
        for (auto y = 0; y < height; y++)
            for (auto x = 0; x < width; x++) {
                if (x >= LotFloors::Size || y >= LotFloors::Size) continue;
                int pattern = floors.At(x, y);
                if (pattern == 0xff) pattern = 0;
                if (pool && pool->IsPool(x, y, 1)) pattern = 65535;
                else if (water && water->IsWater(x, y, 1)) pattern = 65534;
                result[static_cast<std::size_t>(y * width + x)] = pattern;
            }
    } catch (const std::exception&) {
    }
    stateFloorsLot = lot;
    stateFloorsLevel = level;
    stateFloorsCache = std::move(result);
    return toJson(*stateFloorsCache);
}

Json SimulationServer::StateWalls() {
    const auto width = LotWidth(), height = LotHeight();
    const auto toJson = [](const std::vector<std::array<std::uint8_t, 8>>& cells) {
        std::string text = "[";
        for (const auto& cell : cells) {
            if (text.size() > 1) text += ',';
            AppendWallCell(text, cell.data());
        }
        text += ']';
        text.shrink_to_fit();
        return Json::RawArray(std::move(text));
    };
    std::vector<std::array<std::uint8_t, 8>> result(static_cast<std::size_t>(width * height), std::array<std::uint8_t, 8>{});
    if (!lot) return toJson(result);
    const auto level = std::clamp(viewLevel, 1, LotGeometry::MaxSupportedStories);
    if (stateWallsLot == lot && stateWallsLevel == level && stateWallsCache) return toJson(*stateWallsCache);
    try {
        auto walls = LotWalls::Read(*lot, level);
        for (auto y = 0; y < height; y++)
            for (auto x = 0; x < width; x++) {
                if (x >= LotWalls::Size || y >= LotWalls::Size) continue;
                const auto cell = walls.At(x, y);
                std::copy_n(cell.begin(), 8, result[static_cast<std::size_t>(y * width + x)].begin());
            }
    } catch (const std::exception&) {
    }
    stateWallsLot = lot;
    stateWallsLevel = level;
    stateWallsCache = std::move(result);
    return toJson(*stateWallsCache);
}

Json SimulationServer::Dialogs() {
    auto dialogs = Json::Array();
    if (world != nullptr) {
        std::vector<const SimulationDialogRecord*> visible;
        for (const auto& record : world->DialogRecords)
            if (record->Visible) visible.push_back(record.get());
        std::stable_sort(visible.begin(), visible.end(),
                         [](const auto* a, const auto* b) { return a->Blocking && !b->Blocking; });
        for (const auto* found : visible) {
            const auto& record = *found;
            auto* caller = dynamic_cast<XPerson*>(record.Owner);
            std::string title = record.Title;
            if (record.Kind == 10 && record.Title.empty() && caller != nullptr) {
                const auto* neighbor = FindNeighbor(*world, (*caller)[PersonData::NeighborId]);
                if (!Blank(caller->Name)) {
                    title = *caller->Name;
                } else if (neighbor != nullptr && !IsInternalUserLabel(neighbor->Name.value_or(""))) {
                    title = neighbor->Name.value_or("");
                } else if (caller->TypeRecord && caller->TypeRecord->CatalogName &&
                           !caller->TypeRecord->CatalogName->empty()) {
                    title = *caller->TypeRecord->CatalogName;
                } else {
                    const auto entry = registry ? registry->Find(PersonGuid(*caller)) : nullptr;
                    title = entry ? entry->CatalogString(0, language).value_or("") : "";
                }
            }
            Json image;
            if (images)
                image = record.Kind == 10 && caller != nullptr ? images->Portrait(*world, caller)
                                                               : images->DialogImage(record);
            Json bookAvailability;
            if (record.BookAvailability) {
                bookAvailability = Json::Array();
                for (const auto& item : *record.BookAvailability)
                    bookAvailability.Add(Json::Object({{"contextItemId", Int(item.ContextItemId)},
                                                       {"itemId", Int(item.ItemId)},
                                                       {"made", item.Made}}));
            }
            dialogs.Add(Json::Object(
                {{"token", record.Token},
                 {"blocking", record.Blocking},
                 {"caller", Int(record.Owner->Id)},
                 {"tutorial", world->TutorialOwner != nullptr && record.Owner == world->TutorialOwner},
                 {"icon", record.Icon != nullptr ? Int(record.Icon->Id) : 0},
                 {"kind", static_cast<int>(record.Kind)},
                 {"title", title},
                 {"message", record.Message},
                 {"yes", Opt(record.Yes)},
                 {"no", Opt(record.No)},
                 {"cancel", Opt(record.Cancel)},
                 {"image", image},
                 {"phoneBook", record.Kind == 10 ? PhoneBook(record) : Json()},
                 {"bookMode", record.BookMode ? Json(static_cast<int>(*record.BookMode)) : Json()},
                 {"hideBookItem9", Opt(record.HideBookItem9)},
                 {"hideBookItem4", Opt(record.HideBookItem4)},
                 {"bookAvailability", bookAvailability}}));
        }
    }
    return dialogs;
}

Json SimulationServer::Inventory(XPerson& person) {
    auto inventory = Json::Array();
    const auto items = world->NeighborInventory(person[PersonData::NeighborId]);
    for (const auto& item : items->Entries()) {
        if (item.Key1 == 1 || item.Key1 == 2 || item.Key1 == 3) continue;
        const auto guid = static_cast<std::uint32_t>(item.Key2);
        inventory.Add(Json::Object(
            {{"type", item.Key1},
             {"guid", guid},
             {"count", static_cast<int>(item.Count)},
             {"name", images ? images->ItemName(guid, language)
                             : "Unknown Item (" + std::to_string(item.Key2) + ")"},
             {"description", images ? images->ItemDescription(guid, language) : std::string()},
             {"icon", images ? images->ItemIcon(guid) : Json()}}));
    }
    return inventory;
}

Json SimulationServer::State(bool includeArchitectureGrids, bool includeObjects) {
    if (registry && images) images->SetRegistry(registry);
    if (DirectClient) {
        if (world != nullptr && !world->PictureInPicture) world->PictureInPicture = pictureInPicture;
        return Json::Object();
    }
    if (includeObjects) lastStreamedObjectsSignature = ComputeObjectsSignature();
    std::optional<int> computedFamilyFriends;
    if (world != nullptr) computedFamilyFriends = FamilyFriends();
    std::optional<Valuation> sharedValuation;
    if (world != nullptr && world->SavedSimulationState && world->SavedSimulationState->Version() >= 0x25)
        sharedValuation = CurrentLotValuation(*world->SavedSimulationState);
    std::optional<RoofInformation> roof;
    if (lot) roof = RoofInfo(lot);

    auto payload = Json::Object({});
    payload.Set("house", Int(house));
    payload.Set("homeHouse", Int(EffectiveHomeHouse()));
    payload.Set("away", IsVisitingAwayLot());
    payload.Set("emergencyBuyBuildLocked", IsEmergencyBuyBuildLocked());
    payload.Set("houseStateClass", world != nullptr ? world->StateClass(house) : 0);
    payload.Set("lotTransitInfo", world != nullptr ? Int((*world)[SimulationGlobal::LotTransitInfo]) : 0);
    payload.Set("family", activeFamilyChunkId ? Json(static_cast<int>(*activeFamilyChunkId)) : Json());
    payload.Set("tutorialResetRequiresSave", saveDirty && house != 0);
    Json tutorialIcon;
    if (world != nullptr && world->TutorialOwner != nullptr) {
        if (images) tutorialIcon = images->TutorialIcon(*world);
        if (tutorialIcon.IsNull()) tutorialIcon = Json::Object({{"fallback", true}});
    }
    payload.Set("tutorialIcon", tutorialIcon);
    payload.Set("updates", updates);
    payload.Set("speed", speed);
    payload.Set("simulationError", Opt(simulationError));
    payload.Set("selectedSim", Int(IsValidSelectedSim(world, selectedSim) ? selectedSim : DefaultSelectedSimId()));
    payload.Set("housePanel", HousePanel(sharedValuation));
    payload.Set("freeWill", world != nullptr ? Opt(world->AutonomyForced()) : Json());
    payload.Set("budget", world != nullptr && world->FamilyBudget != nullptr
                              ? Json(world->FamilyBudget->ReadFamilyBudget())
                              : Json());
    payload.Set("familyFriends", Opt(computedFamilyFriends));
    payload.Set("budgetReport", BudgetReport(sharedValuation));
    payload.Set("hours", world != nullptr ? static_cast<int>(world->Clock.Hour) : 0);
    payload.Set("minutes", world != nullptr ? static_cast<int>(world->Clock.Minute) : 0);
    payload.Set("seconds", world != nullptr ? static_cast<int>(world->Clock.Second) : 0);
    Json fanSeasons;
    if (world != nullptr && world->FanSeasons) {
        const auto fanState = world->FanSeasons->State(*world);
        fanSeasons = Json::Object({{"season", static_cast<int>(fanState.Season)},
                                   {"weather", static_cast<int>(fanState.Weather)},
                                   {"intensity", fanState.Intensity},
                                   {"follows", fanState.FollowsSeasons},
                                   {"presented", false}});
    }
    payload.Set("fanSeasons", fanSeasons);
    payload.Set("wallsUp", wallMode == "up");
    payload.Set("wallMode", wallMode);
    payload.Set("editingView", editingView);
    payload.Set("cameraOrientation", cameraOrientation);
    payload.Set("roofsVisible", roofsVisible);
    payload.Set("roofStyle", roof ? Json(roof->Style) : Json());
    payload.Set("roofStyleIndex", roof ? Json(roof->StyleIndex) : Json());
    payload.Set("roofPitch", roof ? Json(roof->Pitch) : Json());
    Json roofAuto, roofTrim, roofTrimColor;
    if (lot) {
        const auto plan = LotRoofPlan::Read(*lot);
        roofAuto = static_cast<int>(plan.Shown());
        roofTrim = static_cast<int>(plan.Trim());
        roofTrimColor = static_cast<int>(plan.TrimColor());
    }
    payload.Set("roofAuto", roofAuto);
    payload.Set("roofTrim", roofTrim);
    payload.Set("roofTrimColor", roofTrimColor);
    payload.Set("roofSelected", SelectedRoofState());
    payload.Set("simlessBuildMode", world != nullptr && (*world)[SimulationGlobal::SimlessBuildMode] != 0);
    payload.Set("canUndo", !undoStack.empty());
    payload.Set("canRedo", !redoStack.empty());
    payload.Set("viewLevel", viewLevel);
    payload.Set("stories", Stories());
    payload.Set("basement", HasBasement());

    payload.Set("dialogs", Dialogs());
    payload.Set("pictureInPicture", world != nullptr ? PictureInPictureEvents(*world) : Json::Array());
    auto uiMessages = Json::Array();
    if (world != nullptr) {
        const auto& messages = world->UiMessages;
        for (std::size_t i = messages.size() > 16 ? messages.size() - 16 : 0; i < messages.size(); i++)
            uiMessages.Add(Json::Object({{"sequence", static_cast<long long>(messages[i].Sequence)},
                                         {"message", messages[i].Message},
                                         {"text", messages[i].Text}}));
    }
    payload.Set("uiMessages", uiMessages);
    payload.Set("width", LotWidth());
    payload.Set("height", LotHeight());
    payload.Set("buildable", includeArchitectureGrids ? Buildable() : Json());
    payload.Set("buildableLevel2", includeArchitectureGrids ? BuildableLevel2() : Json());
    payload.Set("floors", includeArchitectureGrids ? StateFloors() : Json());
    payload.Set("walls", includeArchitectureGrids ? StateWalls() : Json());

    Json objects;
    if (includeObjects) {
        objects = Json::Array();
        if (world != nullptr) {
            for (auto* item : world->WalkOrder) {
                const auto isPerson = dynamic_cast<XPerson*>(item) != nullptr;
                const auto buildType = !isPerson ? ObjectBuildModeType(*item) : 0;
                const auto canSell = !isPerson && world->CanSellObject(item);
                const auto resaleValue =
                    !isPerson ? World::HandResaleValue(world->ObjectSaleValue(item), buildType) : 0;
                objects.Add(Json::Object(
                    {{"id", Int(item->Id)},
                     {"name", item->TypeRecord ? item->TypeRecord->Name.value_or("") : std::string()},
                     {"guid", static_cast<std::uint32_t>(item->TypeRecord ? item->TypeRecord->Key : 0)},
                     {"multiTileMasterID", Int(item->MultiTileMasterId)},
                     {"multiTileNextID", Int(item->MultiTileNextId)},
                     {"x", item->Position.X / 16.0f},
                     {"y", item->Position.Y / 16.0f},
                     {"level", item->Position.Height},
                     {"direction", 1 << ((*item)[ObjectData::Direction] & 7)},
                     {"useCount", Int((*item)[ObjectData::UseCount])},
                     {"interactionLeaseCount", world->InteractionLifecycle.LeaseCount(item)},
                     {"interactionWaiterCount", world->InteractionLifecycle.WaiterCount(item)},
                     {"avatar", isPerson},
                     {"movable", !isPerson && world->CanPickUpObject(item)},
                     {"sellable", canSell},
                     {"buildModeType", buildType},
                     {"resaleValue", resaleValue},
                     {"catalogName", !isPerson ? ObjectCatalogName(*world, *item) : std::string()},
                     {"catalogCategory",
                      buildType >= 1 && buildType <= 7 ? Json(buildType + 7) : Json()}}));
            }
        }
    }
    payload.Set("objects", objects);

    auto sims = Json::Array();
    for (auto* found : PanelPeople()) {
        auto& person = *found;
        const auto* neighbor = FindNeighbor(*world, person[PersonData::NeighborId]);
        const auto neighborName = neighbor != nullptr ? neighbor->Name.value_or("") : std::string();
        const auto namedByNeighbor = neighbor != nullptr && !IsInternalUserLabel(neighborName);
        const auto ownName = !Blank(person.Name) && !IsInternalUserLabel(*person.Name);
        const auto catalog = person.TypeRecord ? person.TypeRecord->CatalogName : std::nullopt;
        const auto typeName = person.TypeRecord ? person.TypeRecord->Name.value_or("") : std::string();
        const auto name = ownName ? *person.Name
            : namedByNeighbor ? neighborName
            : !Blank(catalog) ? *catalog
            : !Blank(neighborName) ? neighborName
            : typeName;
        const auto tooltipName = ownName ? *person.Name
            : namedByNeighbor ? neighborName
            : catalog ? *catalog
            : typeName;
        const auto pd = [&](PersonData field) { return Int(person[field]); };
        const auto motive = [&](Motive which) { return Int(static_cast<std::int16_t>(person[which])); };

        auto interests = Json::Array();
        for (const auto field : {46, 47, 48, 49, 50, 51, 52, 53, 46, 47, 48, 49, 13, 14, 16, 20, 26, 54, 55})
            interests.Add(Int(person.PersonData.at(static_cast<std::size_t>(field))));
        std::vector<std::string> attachments;
        for (const auto& attachment : person.InteractionAttachments) attachments.push_back(attachment);
        std::sort(attachments.begin(), attachments.end());
        auto attachmentList = Json::Array();
        for (const auto& attachment : attachments) attachmentList.Add(attachment);

        sims.Add(Json::Object(
            {{"id", Int(person.Id)},
             {"guid", static_cast<std::uint32_t>(person.TypeRecord ? person.TypeRecord->Key : 0)},
             {"hideHover", (person.Definition.at(91) & 4) != 0},
             {"name", name},
             {"internalName", !Blank(neighborName) ? Json(neighborName) : Json()},
             {"tooltipName", tooltipName},
             {"neighborID", pd(PersonData::NeighborId)},
             {"household", IsHouseholdPerson(person)},
             {"child", PersonAgeCategory::IsChild(&person)},
             {"mood", motive(Motive::Mood)},
             {"personType", pd(PersonData::PersonType)},
             {"gender", pd(PersonData::Gender)},
             {"zodiac", pd(PersonData::Zodiac)},
             {"fameScore", pd(PersonData::FameScore)},
             {"jobType", pd(PersonData::JobType)},
             {"personality", Personality(person.PersonData)},
             // PersonData 46-49 repeat at indices 8-11 because Sims.exe reuses those slots for child-specific interests.
             {"interests", interests},
             {"x", person.Position.X / 16.0f},
             {"y", person.Position.Y / 16.0f},
             {"level", person.Position.Height},
             {"animation", person.AnimationPlayback ? Json(person.AnimationPlayback->Clip->Name) : Json()},
             {"interactionAttachments", attachmentList},
             {"appearanceOverride", appearanceTransitions && appearanceTransitions->HasOverride(person)},
             {"outfitChanging", person.NativeOutfitTransitionActive},
             {"motives", Json::Object({{"Hunger", motive(Motive::Hunger)},
                                       {"Comfort", motive(Motive::Comfort)},
                                       {"Hygiene", motive(Motive::Hygiene)},
                                       {"Bladder", motive(Motive::Bladder)},
                                       {"Energy", motive(Motive::Energy)},
                                       {"Fun", motive(Motive::Fun)},
                                       {"Social", motive(Motive::Social)},
                                       {"Room", motive(Motive::Room)}})},
             {"skills", Skills(person)},
             {"petSkills", PetSkills(person)},
             {"career", CareerPanel(person, computedFamilyFriends)},
             {"fame", FamePanel(person)},
             {"relationships", Relationships(person)},
             {"portrait", images ? images->Portrait(*world, &person) : Json()},
             {"inventory", Inventory(person)},
             {"actions", Actions(person)}}));
    }
    payload.Set("sims", sims);
    payload.Set("nativeEngine", true);
    return payload;
}

std::string SimulationServer::Export(bool includeState) {
    const auto exportStarted = std::chrono::steady_clock::now();
    std::string scenePath;
    Drawing([&] {
        revision++;
        animationSequence = 0;
        exportedCutawaySimKey = CutawaySimKey();
        exportedFanGroundKey = world != nullptr ? FanSeasonsGround::KeyFor(world, house, false) : std::nullopt;
        const auto sceneDirectory = SceneDirectory();
        const auto exportLot = ExportedLot();
        if (world != nullptr && exportLot && registry) {
            SceneExporter::BuildOptions options;
            options.ShowLoweredPortals = doorWindowBuildToolActive;
            options.RaiseHoveredWalls = wallpaperBuildToolActive;
            options.StoriesOverride = Stories();
            options.IncludeVoxelMap = voxelMapEnabled;
            Base::MemMark("export begin");
            scenePath = SceneExporter::Export(exportLot, *world, *registry, game, sceneDirectory, house, revision, viewLevel,
                                              wallMode, cameraOrientation, cutawayTile, roofsVisible, &animationState,
                                              &cutawayRooms, CutawaySimTile(), cutawayZoom, updates, options);
            Base::MemMark("export end");
        } else {
            scenePath = PlaceholderScene();
        }
        auto message = Json::Object({{"type", "frame"}, {"revision", revision}, {"scene", scenePath}});
        if (includeState) message.Set("state", State());
        Write(message);
    });
    Worst.Export = std::max(Worst.Export,
                            std::chrono::duration<double>(std::chrono::steady_clock::now() - exportStarted).count());
    return scenePath;
}

void SimulationServer::DropRebuildable() {
    animationState = {};
    pieHead.reset();
    wallPreview.reset();
    roofPreview.reset();
    stateFloorsCache.reset();
    stateWallsCache.reset();
    InMemorySessionAssets::DeleteDirectory(SceneDirectory());
    SceneExporter::ReleaseDecodedArt();
    SceneExporter::ForgetFileCaches();
    if (registry) AvatarSceneGeometry::For(game, registry.get())->ReleaseCaches();
}

void SimulationServer::RebuildScene() { Export(false); }

void SimulationServer::ExportCutawayChange(bool includeState) {
    Drawing([&] {
        const auto exportLot = ExportedLot();
        if (streaming && DirectAnimationSink && world != nullptr && exportLot && registry) {
            SceneExporter::BuildOptions options;
            options.ShowLoweredPortals = doorWindowBuildToolActive;
            options.RaiseHoveredWalls = wallpaperBuildToolActive;
            options.StoriesOverride = Stories();
            options.IncludeVoxelMap = voxelMapEnabled;
            const auto scenePath = SceneExporter::CutawayDelta(
                exportLot, *world, *registry, game, SceneDirectory(), house, revision + 1, animationState, viewLevel,
                wallMode, cameraOrientation, cutawayTile, &cutawayRooms, CutawaySimTile(), cutawayZoom, updates, options);
            if (scenePath) {
                const auto baseRevision = revision++;
                animationSequence = 0;
                exportedCutawaySimKey = CutawaySimKey();
                Write(Json::Object({{"type", "frame"},
                                    {"revision", revision},
                                    {"scene", *scenePath},
                                    {"cutawayBase", baseRevision}}));
                RefreshDynamicOrExport();
                return;
            }
        }
        Export(includeState);
    });
}

void SimulationServer::RefreshDynamicOrExport() {
    Drawing([&] {
        if (streaming && world != nullptr && lot && registry && animationState.KeptState &&
            animationState.Revision == revision &&
            SceneExporter::CutawayMaskMatches(*world, animationState, revision, viewLevel, wallMode, cameraOrientation,
                                              cutawayTile, &cutawayRooms, CutawaySimTile(), cutawayZoom,
                                              wallpaperBuildToolActive)) {
            exportedCutawaySimKey = CutawaySimKey();
            SceneExporter::BuildOptions options;
            options.ShowLoweredPortals = doorWindowBuildToolActive;
            options.SubTickAlpha = speed > 0 ? lastSubTickAlpha : 0.0f;
            options.RaiseHoveredWalls = wallpaperBuildToolActive;
            options.IncludeVoxelMap = voxelMapEnabled;
            if (DirectAnimationSink) {
                const auto frame = SceneExporter::AnimationDirect(
                    lot, *world, *registry, game, SceneDirectory(), house, revision, animationState, ++animationSequence,
                    updates, viewLevel, wallMode, cameraOrientation, cutawayTile, roofsVisible, &cutawayRooms,
                    CutawaySimTile(), cutawayZoom, options);
                if (frame) DirectAnimationSink(*frame);
            } else {
                const auto frame = SceneExporter::Animation(
                    lot, *world, *registry, game, SceneDirectory(), house, revision, animationState, ++animationSequence,
                    updates, viewLevel, wallMode, cameraOrientation, cutawayTile, roofsVisible, &cutawayRooms,
                    CutawaySimTile(), cutawayZoom, options);
                if (const auto* json = std::get_if<Json>(&frame))
                    Write(Json::Object({{"type", "animation"}, {"frame", *json}}));
            }
            return;
        }
        Export();
    });
}

std::optional<std::pair<int, int>> SimulationServer::CutawaySimTile() {
    if (wallMode != "cutaway" || editingView || world == nullptr) return std::nullopt;
    const auto* person = dynamic_cast<XPerson*>(world->ObjectById(selectedSim));
    if (person == nullptr) return std::nullopt;
    if (person->Position.Height != viewLevel || person->Position.X < 0 || person->Position.Y < 0) return std::nullopt;
    return std::make_pair(person->Position.X >> 4, person->Position.Y >> 4);
}

std::int64_t SimulationServer::CutawaySimKey() {
    const auto tile = CutawaySimTile();
    if (!tile || world == nullptr) return -1;
    const auto* found = world->LotRoomMaps.Find(viewLevel);
    if (found == nullptr) return -1;
    const auto& map = **found;
    if (tile->first >= map.Width || tile->second >= map.Height) return -1;
    const auto room = map.RoomAt(tile->first, tile->second);
    return map.IsOutside(room) ? (static_cast<std::int64_t>(tile->first) << 40) |
                                     (static_cast<std::int64_t>(tile->second) << 20) | room
                               : static_cast<std::int64_t>(room);
}

void SimulationServer::InitializeViewLevelFromSelectedSim() {
    if (world == nullptr) {
        viewLevel = 1;
        return;
    }

    const auto* person = dynamic_cast<XPerson*>(world->ObjectById(selectedSim));
    const int level = person != nullptr ? person->Position.Height : 1;
    viewLevel = LevelExists(level, Stories()) ? level : std::clamp(level, 1, std::max(1, Stories()));
}

void SimulationServer::ApplyCutawayTarget(const Json& request) {
    if (const auto* zoom = request.Find("zoom"); zoom != nullptr && zoom->IsNumber()) {
        if (const auto requestedZoom = zoom->TryInt32()) cutawayZoom = std::clamp(*requestedZoom, 1, 3);
    }
    if (const auto* tool = request.Find("wallpaperTool");
        tool != nullptr && (tool->kind() == Json::Kind::True || tool->kind() == Json::Kind::False))
        wallpaperBuildToolActive = editingView && tool->kind() == Json::Kind::True;
    const auto cutawayX = TileCoordinate(request, "x");
    const auto cutawayY = TileCoordinate(request, "y");
    if (cutawayX < 0 || cutawayY < 0) {
        ClearCutaway();
    } else if (cutawayX >= LotWidth() || cutawayY >= LotHeight()) {
        throw Base::ArgumentException("Cutaway tile is outside the lot.");
    } else {
        cutawayTile = std::make_pair(cutawayX, cutawayY);
        if (world == nullptr) return;
        const auto* found = world->LotRoomMaps.Find(viewLevel);
        if (found == nullptr) return;
        const auto& roomMap = **found;
        if (cutawayX >= roomMap.Width || cutawayY >= roomMap.Height) return;
        const auto add = [this](std::uint16_t room) {
            if (std::find(cutawayRooms.begin(), cutawayRooms.end(), room) != cutawayRooms.end()) return;
            cutawayRooms.push_back(room);
            if (cutawayRooms.size() > 3) cutawayRooms.erase(cutawayRooms.begin());
        };
        const LotCamera cutawayCamera(cameraOrientation, LotWidth(), LotHeight());
        const auto hoveredRoom = roomMap.RoomAt(cutawayX, cutawayY);
        if (hoveredRoom != RoomMap::NoRoom && (!wallpaperBuildToolActive || !roomMap.IsOutside(hoveredRoom)))
            add(hoveredRoom);
        if (!wallpaperBuildToolActive) {
            const auto probeRoom = SceneExporter::CutawayProbeRoom(roomMap, cutawayCamera, LotWidth(), cutawayX,
                                                                   cutawayY, cutawayZoom);
            if (probeRoom != RoomMap::NoRoom) add(probeRoom);
        }
    }
}

void SimulationServer::ClearCutaway() {
    cutawayTile.reset();
    cutawayRooms.clear();
}

std::string SimulationServer::PlaceholderScene() {
    const auto sceneDir = SceneDirectory();
    Base::CreateDirectory(sceneDir);
    const auto scenePath = Path::Combine(sceneDir, "scene-" + std::to_string(revision) + ".json");
    const auto scene = Json::Object({{"schemaVersion", 1},
                                     {"house", Int(house)},
                                     {"width", static_cast<float>(LotWidth()) * 16.0f},
                                     {"height", static_cast<float>(LotHeight()) * 16.0f},
                                     {"cameraOrientation", cameraOrientation},
                                     {"wallMode", wallMode},
                                     {"wallsUp", wallMode == "up"},
                                     {"viewLevel", 1},
                                     {"stories", 1},
                                     {"textures", Json::Array()},
                                     {"sprites", Json::Array()},
                                     {"meshes", Json::Array()},
                                     {"limitations", [] {
                                          auto list = Json::Array();
                                          list.Add("native engine placeholder scene");
                                          return list;
                                      }()}});
    const auto text = scene.ToString();
    Base::WriteAllBytes(scenePath,
                        Base::ByteSpan(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
    return scenePath;
}

void SimulationServer::Write(const Json& message) {
    output << message.ToString() << '\n';
    output.flush();
}

}  // namespace SimsSimulation
