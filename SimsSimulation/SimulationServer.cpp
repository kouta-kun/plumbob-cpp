#include "SimsSimulation/SimulationServer.hpp"
#include "Base/MemMark.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <thread>

#include "Base/Base64.hpp"
#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Path.hpp"
#include "Base/Sha256.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Formats/Neighbors.hpp"
#include "SimsEngine/Formats/TypeAttributes.hpp"
#include "SimsEngine/Simulation/AvatarInventory.hpp"
#include "SimsEngine/Simulation/PersonAgeCategory.hpp"
#include "SimsEngine/Simulation/WardrobeSuitService.hpp"
#include "SimsSimulation/FanSeasonsGround.hpp"
#include "SimsSimulation/SceneExporter.hpp"
#include "SimsSimulation/Neighborhoods.hpp"
#include "SimsSimulation/ServerRequest.hpp"
#include "SimsSimulation/SimPortrait.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using Base::Json;
namespace Path = Base::Path;

namespace {

constexpr double BlockingWaitMarginSeconds = 0.0005;

double TickIntervalSeconds(int speed) {
    switch (speed) {
        case 3: return (172.0 - 171.0 * 924.0 / 1000.0) / 1000.0;
        case 10: return (172.0 - 171.0 * 994.0 / 1000.0) / 1000.0;
        default: return (172.0 - 171.0 * 760.0 / 1000.0) / 1000.0;
    }
}

std::string ReadText(const std::string& path) {
    const auto bytes = Base::ReadAllBytes(path);
    return {bytes.begin(), bytes.end()};
}

bool HasText(const std::optional<std::string>& value) { return value && !value->empty(); }

std::string HousePath(const std::string& userData, int house) {
    char name[32];
    std::snprintf(name, sizeof name, "House%02d.iff", house);
    return Path::Combine(Path::Combine(userData, "Houses"), name);
}

Base::ByteSpan TextBytes(const std::string& text) {
    return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

}  // namespace

bool SimulationServer::IsExplicitNativeEnv() {
    const auto* value = std::getenv("SIMS_ENGINE");
    if (value == nullptr) return false;
    std::string text(value);
    const auto first = text.find_first_not_of(" \t\r\n");
    const auto last = text.find_last_not_of(" \t\r\n");
    if (first == std::string::npos) return false;
    text = text.substr(first, last - first + 1);
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
    return text == "native";
}

std::string SimulationServer::SceneDirectory() const {
    return IsExplicitNativeEnv() ? session : Path::Combine(session, "scene");
}

void SimulationServer::RestoreWallModeAfterRoofs() {
    if (wallModeBeforeRoofs) wallMode = *wallModeBeforeRoofs;
    wallModeBeforeRoofs.reset();
}

void SimulationServer::ResetAppearanceTransitions() {
    if (appearanceTransitions) appearanceTransitions->Reset(world);
}

SimulationServer::SimulationServer(std::ostream& output, std::string session, std::string profile, std::string game,
                                   std::int16_t house, std::unique_ptr<WorldBootstrap> setup,
                                   std::optional<std::string> loadError, std::uint8_t language,
                                   std::optional<std::string> installRoot,
                                   std::shared_ptr<const DirectPackOverlay> packOverlay)
    : output(output), session(std::move(session)), profile(std::move(profile)), game(std::move(game)), house(house),
      language(language), loadError(std::move(loadError)), profile_(std::getenv("SIMS_PROFILE") != nullptr),
      traceActions(std::getenv("SIMS_NATIVE_TRACE_ACTIONS") != nullptr &&
                   std::string_view(std::getenv("SIMS_NATIVE_TRACE_ACTIONS")) == "1"),
      testFixtureEnabled(std::getenv("SIMS_NATIVE_TEST_FIXTURE") != nullptr &&
                         std::string_view(std::getenv("SIMS_NATIVE_TEST_FIXTURE")) == "1"),
      explicitInstallRoot(std::move(installRoot)), packOverlay(std::move(packOverlay)) {
    if (setup) {
        registry = setup->Registry;
        lot = setup->Lot;
        global = setup->Global;
        neighborhoodPath = setup->NeighborhoodPath;
        neighborhood = setup->Neighborhood;
        activeFamilyChunkId = setup->ActiveFamilyChunkId;
        AdoptSetup(std::move(setup));
    }
    Base::CreateDirectory(this->session);
    Base::CreateDirectory(SceneDirectory());
    if (registry) images = std::make_unique<PanelImages>(SceneDirectory(), registry);
    const auto metadata = Path::Combine(this->game, ".pack-stack.json");
    std::optional<std::string> metadataJson;
    if (this->packOverlay) metadataJson = this->packOverlay->PackStackJson;
    else if (Base::FileExists(metadata)) metadataJson = ReadText(metadata);
    packFingerprint = "unmounted-base-1.90";
    if (metadataJson) {
        const auto root = Json::Parse(*metadataJson);
        packFingerprint = Request::Required(root, "fingerprint").TryString().value_or("unmounted-base-1.90");
        if (const auto* core = root.Find("coreFingerprint"); core != nullptr && core->IsString())
            corePackFingerprint = core->GetString();
    }
    audio = std::make_unique<HitAudioRuntime>(Path::Combine(this->session, "audio"), this->profile,
                                              [this](const Json& value) { Write(value); }, this->game);
    audio->SuppressActiveDuplicates = true;
    dataRoot = Base::GetFullPath(Path::Combine(Path::Combine(Path::Combine(this->profile, ".."), ".."), ".."));
    plugins = std::make_unique<PluginHost>(this->game, this->packOverlay.get());
    if (world != nullptr) {
        if (registry) {
            if (!world->UiTextFile) world->UiTextFile = registry->UiText();
            AvatarSceneGeometry::For(this->game, registry.get());
        }
        AttachTutorialFlash(*world);
    }
    if (traceActions && world != nullptr) world->CaptureExecutionTrace = true;
    selectedSim = DefaultSelectedSimId();
    if (world != nullptr) SyncSelectedSimFlags(*world, selectedSim);
    InitializeViewLevelFromSelectedSim();
    Base::CreateDirectory(this->session);
    if (world != nullptr) AttachNoticeListener(*world);
    ResetLotValuationBaseline();
}

SimulationServer::~SimulationServer() { SceneExporter::ForgetFileCaches(); }

void SimulationServer::AdoptSetup(std::unique_ptr<WorldBootstrap> setup) {
    if (setup_) retired_.push_back(std::move(setup_));
    setup_ = std::move(setup);
    world = setup_ ? setup_->World.get() : nullptr;
}

void SimulationServer::AttachTutorialFlash(World& targetWorld) {
    auto* target = &targetWorld;
    targetWorld.TutorialFlash = [this, target](TutorialFlashKind kind, std::int16_t value, bool on) {
        if (world != target) return;
        const auto send = [&](const char* name, int id) {
            Write(Json::Object({{"type", "tutorialFlash"}, {"target", name}, {"value", id}, {"on", on}}));
        };
        switch (kind) {
            case TutorialFlashKind::ImageButton: send("image", value); break;
            case TutorialFlashKind::PersonButton:
                if (!target->Neighbors.ContainsKey(value)) break;
                for (auto* item : target->WalkOrder) {
                    auto* sim = dynamic_cast<XPerson*>(item);
                    if (sim != nullptr && (*sim)[PersonData::NeighborId] == value) {
                        send("person", sim->Id);
                        break;
                    }
                }
                break;
            case TutorialFlashKind::RelationshipButton:
                if (target->Neighbors.ContainsKey(value)) send("relationship", value);
                break;
            default: break;
        }
    };
}

SimsEngine::Content::ObjectRegistry& SimulationServer::EnsureRegistry() {
    if (!registry) {
        const auto charsDir = Path::Combine(Neighborhoods::UserData(profile), "Characters");
        registry = SimsEngine::Content::ObjectRegistry::Scan(game, charsDir);
    }
    if (!images) images = std::make_unique<PanelImages>(SceneDirectory(), registry);
    if (!global) global = WorldBootstrap::GetOrLoadGlobalLibrary(game)->Global();
    return *registry;
}

SimAppearanceTransitionService* SimulationServer::EnsureAppearanceTransitions() {
    if (!appearanceTransitions && registry)
        appearanceTransitions = std::make_unique<SimAppearanceTransitionService>(game, registry.get());
    return appearanceTransitions.get();
}

std::string SimulationServer::ResolveInstallRoot() const {
    const auto hasUserData = [](const std::string& root) {
        return Base::Directory::Exists(Path::Combine(root, "UserData"));
    };
    if (HasText(explicitInstallRoot) && hasUserData(*explicitInstallRoot)) return Base::GetFullPath(*explicitInstallRoot);
    if (hasUserData(game)) return game;
    const auto gameDataPath = Path::Combine(game, "GameData");
    std::error_code error;
    if (std::filesystem::is_symlink(gameDataPath, error)) {
        const auto resolved = std::filesystem::weakly_canonical(gameDataPath, error);
        if (!error && Base::Directory::Exists(gameDataPath)) {
            const auto parent = resolved.parent_path().string();
            if (!parent.empty() && hasUserData(parent)) return parent;
        }
    }
    if (const auto saved = TryReadSavedInstallRoot(dataRoot); saved && hasUserData(*saved))
        return Base::GetFullPath(*saved);
    if (const auto* envGame = std::getenv("SIMS_GAME_DIR"); envGame != nullptr && *envGame != '\0' && hasUserData(envGame))
        return Base::GetFullPath(envGame);
    for (const auto& candidate : {Path::Combine(Path::Combine(dataRoot, "runtime"), "game"),
                                  Path::Combine(dataRoot, "The Sims 1")})
        if (hasUserData(candidate)) return Base::GetFullPath(candidate);
    return game;
}

std::optional<std::string> SimulationServer::TryReadSavedInstallRoot(const std::string& root) {
    try {
        const auto settingsFile = Path::Combine(Path::Combine(root, "Settings"), "install.json");
        if (!Base::FileExists(settingsFile)) return std::nullopt;
        const auto document = Json::Parse(ReadText(settingsFile));
        if (const auto* path = document.Find("gamePath"); path != nullptr && path->IsString() && !path->GetString().empty())
            return path->GetString();
    } catch (const std::exception&) {
    }
    return std::nullopt;
}

void SimulationServer::AttachNoticeListener(World& targetWorld) {
    auto* target = &targetWorld;
    target->PlaySoundEvent = [this, target](const std::string& name, std::int16_t owner, bool pan, bool zoom) {
        if (world != target || !audio) return false;
        std::optional<char> voiceCode;
        std::optional<int> pianoSkill;
        if (auto* person = dynamic_cast<XPerson*>(target->ObjectById(owner))) {
            if (((*person)[PersonData::RenderDisplayFlags] & 0x0C) != 0 && audio->IsDemographicVoxEvent(name)) return false;
            voiceCode = PersonAgeCategory::VoiceCode(person);
            pianoSkill = (*person)[PersonData::CreativitySkill] / 100;
        }
        const auto played = audio->PlayForSimulationObject(name, owner, pan, zoom, voiceCode, pianoSkill);
        if (played) target->PositionalSoundOwners.Add(owner);
        return played;
    };
    target->StopOwnerSounds = [this, target](std::int16_t owner) {
        if (world == target && audio) audio->RemoveOwner(owner);
        target->PositionalSoundOwners.Remove(owner);
    };
    target->AnimationSound = [this, target](std::int16_t ownerId, const AvatarAnimationSoundEvent& cue) {
        if (world == target) HandleAnimationSound(ownerId, cue);
    };
    if (!target->PictureInPicture) target->PictureInPicture = pictureInPicture;
    target->PersistNeighborhoodStateImmediately = [this, target] {
        if (world == target) {
            SyncNeighborhoodStateInMemory(false);
            saveDirty = true;
        }
    };
    target->PersistLotSimulationStateImmediately = [this, target] {
        if (world != target || !lot) return;
        lot = target->WriteSavedSimulationStateTo(*lot);
        saveDirty = true;
    };
    target->LiveLotValuationProvider = [this, target]() -> World::LotValuation {
        const auto state = target->SavedSimulationState;
        if (!state) return {0, 0};
        if (world != target) return {state->Field0xA0(), state->Field0xA4()};
        const auto value = CurrentLotValuation(*state);
        return {value.FurnishingsValue, value.ArchitectureValue};
    };
    WorldBootstrap::WireNeighborhoodDelegates(
        *target, [this, target]() -> const IffFile* { return world == target ? neighborhood.get() : nullptr; });
    {
        const auto* budget = dynamic_cast<FamilyBudget*>(target->FamilyBudget);
        const Family* activeFamily = budget != nullptr && budget->ActiveFamily() ? &*budget->ActiveFamily() : nullptr;
        WorldBootstrap::SyncFamilyBridgeState(*target, activeFamily,
                                              budget != nullptr ? budget->FamilyChunkId() : std::nullopt);
    }
    target->ReleaseGenericSimsCall03PrimaryHandle = [this, target](int) {
        target->DismissVisibleDialogRecords();
        if (world == target && !HasBlockingDialog(target) && dialogResumeSpeed > 0) {
            SetSimulationSpeed(dialogResumeSpeed);
            dialogResumeSpeed = 0;
        }
    };
    target->ReleaseGenericSimsCall03SecondaryHandle = [target](int) { target->DismissVisibleDialogRecords(); };
    World::InventoryChangedHandler inventoryHandler = [this, target](std::int16_t, AvatarInventory&) {
        if (world == target) {
            SyncNeighborhoodStateInMemory(false);
            saveDirty = true;
        }
    };
    if (const auto found = neighborInventoryHandlers.find(target); found != neighborInventoryHandlers.end() &&
        found->second < target->NeighborInventoryChanged.size()) {
        target->NeighborInventoryChanged[found->second] = std::move(inventoryHandler);
    } else {
        neighborInventoryHandlers[target] = target->NeighborInventoryChanged.size();
        target->NeighborInventoryChanged.push_back(std::move(inventoryHandler));
    }
    // A world at a reused address has no listeners of ours yet.
    if (const auto found = attachedNoticeWorlds.find(target); found != attachedNoticeWorlds.end()) {
        for (auto* listener = target->NoticeListeners.get(); listener != nullptr; listener = listener->Next.get())
            if (listener == found->second.get()) return;
    }
    auto listener = std::make_shared<SimulationNoticeListener>([this, target](int message, int value) {
        if (world != target) return false;
        if (message == 0x88 || message == 0xda || message == 0xdb || message == 0xe4 || message == 0xe8 ||
            message == 0xee)
            saveDirty = true;
        if (message == 0x20000000) {
            if (RefreshPendingPersonPortraits()) {
                saveDirty = true;
                Write(Json::Object({{"type", "state"}, {"state", State()}}));
            }
            return true;
        }
        if (message == 0xe4) {
            XPerson* selected = nullptr;
            if (value != 0) {
                for (auto* item : target->WalkOrder) {
                    auto* person = dynamic_cast<XPerson*>(item);
                    if (person != nullptr && (person->RequestKey() == value || person->Id == value)) {
                        selected = person;
                        break;
                    }
                }
            }
            if (value == 0 || (selected != nullptr && IsHouseholdPerson(*selected))) {
                selectedSim = selected != nullptr ? selected->Id : static_cast<std::int16_t>(0);
                SyncSelectedSimFlags(*target, selectedSim);
            }
        }
        if (message == 0xe8) {
            familyMembershipChangedDuringTick = true;
            ReconcileSelectedSim(*target);
        }
        if (message == 0x88 && selectedSim != 0 && value == selectedSim) ReconcileSelectedSim(*target);
        if (message == 0x108) {
            if (IsEmergencyBuyBuildLocked()) {
                editingView = false;
                doorWindowBuildToolActive = false;
                wallpaperBuildToolActive = false;
                if (viewerMode == 1 || viewerMode == 2) viewerMode = 0;
                if (world != nullptr) (*world)[SimulationGlobal::Mode] = viewerMode;
            }
            if (streaming) Write(Json::Object({{"type", "state"}, {"state", State(false)}}));
            return true;
        }
        if (message == 0xda) {
            Write(Json::Object({{"type", "state"}, {"state", State()}}));
            return true;
        }
        return false;
    });
    attachedNoticeWorlds[target] = listener;
    target->AddNoticeListener(listener);
}

SimulationServer::Family SimulationServer::UpdateFamilyFields(const Family& family, std::uint16_t chunkId,
                                                              std::optional<int> field0x120,
                                                              std::optional<std::uint32_t> flags,
                                                              std::optional<int> value) {
    const int familyNumber = chunkId == 0 ? 0 : family.FamilyNumber() != 0 ? family.FamilyNumber() : chunkId;
    return family.WithFields(familyNumber, value, field0x120, flags);
}

int SimulationServer::RecountFamilyFriends(World& currentWorld, const Family& family, std::int16_t familyNumber) {
    std::vector<NeighborState*> neighbors;
    if (!currentWorld.NeighborWalkOrder.empty()) {
        for (const auto& neighbor : currentWorld.NeighborWalkOrder)
            if (neighbor) neighbors.push_back(neighbor.get());
    } else {
        for (const auto& [id, neighbor] : currentWorld.Neighbors) neighbors.push_back(neighbor.get());
    }
    const auto threshold = currentWorld.FriendshipThreshold > 0 ? currentWorld.FriendshipThreshold : 50;
    const auto isMember = [&](const NeighborState& n) {
        const auto& members = family.Members();
        return std::find(members.begin(), members.end(), static_cast<std::uint32_t>(n.TypeRecordKey)) != members.end() ||
               (familyNumber != 0 &&
                n.PersonData[static_cast<std::size_t>(PersonData::FamilyNumber)] == familyNumber);
    };
    std::vector<NeighborState*> memberNeighbors;
    for (auto* n : neighbors)
        if (isMember(*n)) memberNeighbors.push_back(n);
    if (memberNeighbors.empty()) return 0;
    auto count = 0;
    for (auto* candidate : neighbors) {
        if (isMember(*candidate) ||
            candidate->PersonData[static_cast<std::size_t>(PersonData::FamilyNumber)] == 0 ||
            candidate->PersonData[static_cast<std::size_t>(PersonData::Gender)] >= 2)
            continue;
        for (auto* member : memberNeighbors) {
            if (candidate->Relationships.Count(member->Id) <= 0 || member->Relationships.Count(candidate->Id) <= 0)
                continue;
            if (candidate->Relationships.Get(member->Id, 0) < threshold ||
                member->Relationships.Get(candidate->Id, 0) < threshold)
                continue;
            count++;
            break;
        }
    }
    return count;
}

void SimulationServer::SyncNeighborhoodStateInMemory(bool commitVacationField) {
    if (auto updated = BuildUpdatedNeighborhoodInMemory(commitVacationField)) neighborhood = std::move(updated);
}

SimulationServer::FilePointer SimulationServer::BuildUpdatedNeighborhoodInMemory(bool commitVacationField) {
    if (world == nullptr || !neighborhood || !neighborhoodPath) return nullptr;

    RefreshPendingPersonPortraits();
    world->SaveAllPersistentPersonData();
    std::shared_ptr<IffFile> updated = world->WriteSavedNeighborRelationshipsTo(*neighborhood);
    const auto famiType = ResourceType::Parse("FAMI");
    const auto replace = [&](ResourceType type, std::uint16_t id, Base::Bytes data) {
        updated = std::make_shared<IffFile>(updated->WithAddedOrReplacedChunk(type, id, std::move(data)));
    };
    auto* budget = dynamic_cast<FamilyBudget*>(world->FamilyBudget);

    if (world->DirtyRelationshipFamilies.Count() > 0) {
        std::vector<std::int16_t> dirtyIds;
        for (const auto id : world->DirtyRelationshipFamilies) dirtyIds.push_back(id);
        world->DirtyRelationshipFamilies.Clear();
        for (const auto dirtyFamilyId : dirtyIds) {
            if (dirtyFamilyId == 0) continue;
            std::optional<std::uint16_t> targetChunkId;
            std::optional<Family> targetFamily;
            if (activeFamilyChunkId && budget != nullptr && budget->ActiveFamily() &&
                (*activeFamilyChunkId == static_cast<std::uint16_t>(dirtyFamilyId) ||
                 budget->ActiveFamily()->FamilyNumber() == dirtyFamilyId)) {
                targetChunkId = activeFamilyChunkId;
                targetFamily = budget->ActiveFamily();
            } else {
                for (const auto* chunk : updated->OfType(famiType)) {
                    if (chunk->Id == 0) continue;
                    auto candidate = Family::Read(*updated, *chunk);
                    if (chunk->Id == static_cast<std::uint16_t>(dirtyFamilyId) || candidate.FamilyNumber() == dirtyFamilyId) {
                        targetChunkId = chunk->Id;
                        targetFamily = std::move(candidate);
                        break;
                    }
                }
            }
            if (targetChunkId && targetFamily) {
                const auto friendCount = RecountFamilyFriends(*world, *targetFamily, dirtyFamilyId);
                auto updatedFamily = UpdateFamilyFields(*targetFamily, *targetChunkId, friendCount);
                if (activeFamilyChunkId == targetChunkId && budget != nullptr) budget->SetActiveFamily(updatedFamily);
                replace(famiType, *targetChunkId, updatedFamily.Write(*targetChunkId));
            }
        }
    }

    if (activeFamilyChunkId && budget != nullptr && budget->ActiveFamily()) {
        const auto familyChunkId = *activeFamilyChunkId;
        auto family = *budget->ActiveFamily();
        const auto valueState = world->SavedSimulationState;
        if (!suspendedHomeLot && !IsAwayLot(Path::GetDirectoryName(*neighborhoodPath).value_or(""), house) &&
            valueState) {
            const auto value = CurrentLotValuation(*valueState);
            family = family.WithValue(valueState->Field0x9C() + value.FurnishingsValue +
                                      static_cast<int>(value.ArchitectureValue *
                                                       world->ArchitectureValueMultiplier.value_or(0.7f)));
            budget->SetActiveFamily(family);
        }
        auto diskFamily = family;
        if (!commitVacationField && committedVacationState && committedVacationState->first == familyChunkId &&
            diskFamily.Field0x13C() != committedVacationState->second) {
            diskFamily = diskFamily.WithFields({}, {}, {}, {}, committedVacationState->second);
        }
        replace(famiType, familyChunkId, diskFamily.Write(familyChunkId));
    }
    if (auto* families = dynamic_cast<NeighborhoodFamilies*>(world->NeighborhoodFamilies))
        for (const auto& [chunkId, changedFamily] : families->Changed())
            replace(famiType, chunkId, changedFamily.Write(chunkId));

    if ((*world)[SimulationGlobal::IsTutorialHouseNoYes] != 0) world->NeighborhoodData[0] = house;
    const auto ngbhType = ResourceType::Parse("NGBH");
    std::optional<SimsEngine::Formats::NeighborhoodData> existingNgbh;
    auto hasNgbhChunk = false;
    auto ngbhSwap = false;
    if (const auto* chunk = updated->Find(ngbhType, 1)) {
        hasNgbhChunk = true;
        existingNgbh = SimsEngine::Formats::NeighborhoodData::Read(*updated, *chunk);
        ngbhSwap = !chunk->Data().IsEmpty() && chunk->Data().Span()[0] != 0;
    }
    SimsEngine::Formats::NeighborhoodData::InventoryMap inventories;
    std::set<std::int16_t> neighborIds;
    if (existingNgbh) {
        for (const auto& [id, items] : existingNgbh->Inventories())
            if (world->Neighbors.Count() == 0 || world->Neighbors.ContainsKey(id)) neighborIds.insert(id);
    }
    for (const auto& [id, neighbor] : world->Neighbors) neighborIds.insert(id);
    for (const auto id : neighborIds) {
        const auto inventory = world->NeighborInventory(id);
        const auto& entries = inventory->Entries();
        if (!entries.empty() || (existingNgbh && existingNgbh->Inventories().ContainsKey(id))) {
            std::vector<SimsEngine::Formats::NeighborhoodData::InventoryItem> items;
            for (const auto& entry : entries)
                items.push_back({entry.Key1, static_cast<std::uint32_t>(entry.Key2), static_cast<std::uint16_t>(entry.Count)});
            inventories.Set(id, std::move(items));
        }
    }
    (void)hasNgbhChunk;
    auto ngbhBytes = existingNgbh && (existingNgbh->Version() >= 0x40 || inventories.Count() == 0)
        ? existingNgbh->WithData(world->NeighborhoodData).WithInventories(inventories).Write(ngbhSwap)
        : SimsEngine::Formats::NeighborhoodData::Write(world->NeighborhoodData, inventories, 0x49, ngbhSwap);
    replace(ngbhType, 1, std::move(ngbhBytes));
    if (const auto* refreshed = updated->Find(ngbhType, 1))
        world->LoadNeighborhoodData(SimsEngine::Formats::NeighborhoodData::Read(*updated, *refreshed));

    const auto tattType = ResourceType::Parse("TATT");
    std::optional<SimsEngine::Formats::TypeAttributes> existingTatt;
    auto tattSwap = false;
    auto tattCoded = true;
    if (const auto* chunk = updated->Find(tattType, 1)) {
        existingTatt = SimsEngine::Formats::TypeAttributes::Read(*updated, *chunk);
        const auto data = chunk->Data().Span();
        tattSwap = !data.empty() && data[0] != 0;
        tattCoded = data.size() <= 12 || data[12] != 0;
    }
    SimsEngine::Formats::TypeAttributes::Map tattMap;
    if (existingTatt) tattMap = existingTatt->AttributesByGuid();
    for (const auto& [id, obj] : world->Objects) {
        const auto guid = static_cast<std::uint32_t>(obj->TypeRecord ? obj->TypeRecord->Key : 0);
        if (guid != 0 && !obj->TypeAttributes->empty()) tattMap.Set(guid, *obj->TypeAttributes);
    }
    if (existingTatt || tattMap.Count() > 0) {
        replace(tattType, 1,
                SimsEngine::Formats::TypeAttributes::Write(tattMap, existingTatt ? existingTatt->Version() : 0x49,
                                                           tattCoded, tattSwap));
    }
    return updated;
}

std::vector<AtomicSaveCommitter::StagedWrite> SimulationServer::StageDirtyCharacterWrites(
    const std::optional<std::string>& userData, std::vector<FilePointer>& keep,
    const Base::HashSet<std::uint32_t>* excludedGuids) {
    std::vector<AtomicSaveCommitter::StagedWrite> writes;
    if (!HasText(userData) || !registry || registry->DirtyPeopleGuids.Count() == 0) return writes;
    const auto charactersDir = Path::Combine(*userData, "Characters");
    for (const auto dirtyGuid : registry->DirtyPeopleGuids) {
        if (excludedGuids != nullptr && excludedGuids->Contains(dirtyGuid)) continue;
        const auto entry = registry->Find(dirtyGuid);
        if (!entry || entry->Scan != SimsEngine::Content::ObjectScan::People) continue;
        const auto fileName = Path::GetFileName(entry->Source);
        if (fileName.empty()) continue;
        keep.push_back(entry->File);
        writes.push_back({Path::Combine(charactersDir, fileName), entry->File->Bytes().Span()});
    }
    return writes;
}

std::pair<std::int16_t, std::optional<std::uint16_t>> SimulationServer::ResolveVacationRedirect(
    const std::string& userData, std::int16_t requestedHouse) {
    const auto nghPath = Path::Combine(userData, "Neighborhood.iff");
    if (!Base::FileExists(nghPath)) return {requestedHouse, std::nullopt};
    try {
        const auto ngh = IffFile::Open(nghPath);
        for (const auto* chunk : ngh.OfType(ResourceType::Parse("FAMI"))) {
            if (chunk->Id == 0) continue;
            const auto family = Family::Read(ngh, *chunk);
            if (((requestedHouse > 0 && requestedHouse < 20) || (requestedHouse >= 90 && requestedHouse <= 92)) &&
                !Neighborhoods::IsCommunityLot(userData, requestedHouse) && family.HouseNumber() == requestedHouse &&
                family.Field0x13C() > 0) {
                if (family.Field0x13C() > INT16_MAX) throw Base::OverflowException("Vacation house out of range");
                const auto vacHouse = static_cast<std::int16_t>(family.Field0x13C());
                if (Base::FileExists(HousePath(userData, vacHouse))) return {vacHouse, chunk->Id};
            } else if (requestedHouse >= 40 && requestedHouse <= 49 && family.Field0x13C() == requestedHouse) {
                return {requestedHouse, chunk->Id};
            }
        }
    } catch (const std::exception&) {
    }
    return {requestedHouse, std::nullopt};
}

void SimulationServer::HydrateTypeAttributesFromNeighborhood(World& targetWorld, const FilePointer& lotFile,
                                                             const FilePointer& neighborhoodFile,
                                                             bool overwriteExisting) {
    const auto tattType = ResourceType::Parse("TATT");
    if (!neighborhoodFile || (!overwriteExisting && lotFile && lotFile->Find(tattType, 1) != nullptr)) return;
    const auto* chunk = neighborhoodFile->Find(tattType, 1);
    if (chunk == nullptr) return;
    const auto attributes = SimsEngine::Formats::TypeAttributes::Read(*neighborhoodFile, *chunk);
    for (const auto& [id, obj] : targetWorld.Objects) {
        const auto guid = static_cast<std::uint32_t>(obj->TypeRecord ? obj->TypeRecord->Key : 0);
        if (guid == 0) continue;
        const auto* saved = attributes.AttributesByGuid().Find(guid);
        if (saved == nullptr || saved->empty()) continue;
        if (obj->TypeAttributes->size() < saved->size())
            obj->TypeAttributes = std::make_shared<std::vector<std::int16_t>>(saved->size());
        std::copy(saved->begin(), saved->end(), obj->TypeAttributes->begin());
    }
}

std::unique_ptr<SimulationServer> SimulationServer::Load(const std::string& game, const std::string& session,
                                                         const std::string& profile, std::int16_t house,
                                                         std::ostream& output, std::uint8_t language,
                                                         const std::optional<std::string>& installRoot,
                                                         std::shared_ptr<const DirectPackOverlay> packOverlay) {
    const auto create = [&](std::int16_t lotNumber, std::unique_ptr<WorldBootstrap> setup,
                            std::optional<std::string> error) {
        return std::unique_ptr<SimulationServer>(new SimulationServer(output, session, profile, game, lotNumber,
                                                                      std::move(setup), std::move(error), language,
                                                                      installRoot, packOverlay));
    };
    try {
        AtomicSaveCommitter::RecoverIfNeeded(profile);
        if (house == 0) return create(0, nullptr, std::nullopt);
        const auto userData = Neighborhoods::UserData(profile);
        const auto [effectiveHouse, redirectedFamilyChunkId] = ResolveVacationRedirect(userData, house);
        house = effectiveHouse;
        const auto path = HousePath(userData, house);
        if (!Base::FileExists(path)) return create(house, nullptr, "Lot " + std::to_string(house) + " not found.");
        const auto runtime = ReadSavedRuntimeMetadata(CanonicalRuntimePath(path), Base::ReadAllBytes(path));
        WorldBootstrap::Options options;
        options.Language = language;
        options.IsPaused = [] { return false; };
        options.LotKey = house;
        options.UserDataPath = userData;
        options.ActiveFamilyChunkId = redirectedFamilyChunkId;
        Base::MemMark("server load: bootstrap begin");
        auto setup = std::make_unique<WorldBootstrap>(WorldBootstrap::Load(game, path, options));
        Base::MemMark("server load: bootstrap end");
        HydrateTypeAttributesFromNeighborhood(*setup->World, setup->Lot, setup->Neighborhood);
        if (!setup->ActiveFamilyChunkId && !WorldBootstrap::HasResidentHouseholdSim(*setup->World)) {
            (*setup->World)[SimulationGlobal::SimlessBuildMode] = 1;
        } else if (setup->ActiveFamilyChunkId) {
            (*setup->World)[SimulationGlobal::SimlessBuildMode] = 0;
        }
        RestorePersonAnimationRuntime(*setup->World, runtime.PersonAnimations ? &*runtime.PersonAnimations : nullptr);
        RestoreDialogRecords(*setup->World, runtime.Dialogs ? &*runtime.Dialogs : nullptr);
        if (runtime.ClockTicks) setup->World->Clock.RestoreProgress(*runtime.ClockTicks, runtime.ClockDay.value_or(0));
        const auto familyChunkId = setup->ActiveFamilyChunkId;
        const auto activeFamily = setup->ActiveFamily;
        const auto globalFile = setup->Global;
        auto server = create(house, std::move(setup), std::nullopt);
        auto& world = *server->world;
        server->RestoreTravelRuntimeState(world, userData, house, familyChunkId,
                                          activeFamily ? &*activeFamily : nullptr, runtime);
        server->ClampAwayLotEditingState();
        if (activeFamily && !activeFamily->Members().empty()) {
            const auto* budget = dynamic_cast<FamilyBudget*>(world.FamilyBudget);
            std::vector<int> expectedKeys;
            if (budget != nullptr && budget->RestrictedActivePersonKeys()) {
                expectedKeys = *budget->RestrictedActivePersonKeys();
            } else {
                for (const auto member : activeFamily->Members()) expectedKeys.push_back(static_cast<int>(member));
            }
            const auto present = std::any_of(world.WalkOrder.begin(), world.WalkOrder.end(), [&](XObject* item) {
                if (dynamic_cast<XPerson*>(item) == nullptr) return false;
                const auto key = item->TypeRecord ? item->TypeRecord->Key : 0;
                return std::find(expectedKeys.begin(), expectedKeys.end(), key) != expectedKeys.end();
            });
            if (!present)
                server->EnsureSelectedHouseholdMember(&*activeFamily, server->LotWidth() / 2, server->LotHeight() / 2);
        }
        if (!server->IsValidSelectedSim(&world, server->selectedSim)) {
            server->selectedSim = server->DefaultSelectedSimId();
            SyncSelectedSimFlags(world, server->selectedSim);
        }
        server->SetSimulationSpeed(0);
        server->lastRunningSpeed = runtime.Speed;
        if (HasBlockingDialog(&world) && runtime.Speed > 0) server->dialogResumeSpeed = runtime.Speed;
        server->InitializeFameCallbackTarget(world);
        if (globalFile) server->AttachAutonomyHost(world, house);
        server->InitializeViewLevelFromSelectedSim();
        return server;
    } catch (const Base::IOException& error) {
        return create(house, nullptr, error.what());
    } catch (const Base::InvalidDataException& error) {
        return create(house, nullptr, error.what());
    } catch (const std::filesystem::filesystem_error& error) {
        return create(house, nullptr, error.what());
    }
}

// Plugins do not take part in autonomy yet, so only the pause check is given to the host.
void SimulationServer::AttachAutonomyHost(World& targetWorld, std::int16_t targetHouse) {
    auto host = std::make_unique<AutonomyHost>(targetWorld, targetHouse, [this] { return speed == 0; });
    targetWorld.AutonomyHost = host.get();
    if (setup_ && setup_->World.get() == &targetWorld) setup_->Autonomy = std::move(host);
}

Json SimulationServer::HelloMessage() const {
    auto panels = Json::Array();
    for (const auto& panel : plugins->Panels().Items()) {
        const auto field = [&](const char* name) {
            const auto* found = panel.Find(name);
            return found != nullptr ? *found : Json();
        };
        panels.Add(Json::Object({{"packId", field("packId")}, {"id", field("id")}, {"path", field("path")}}));
    }
    auto commands = Json::Array(
        {"state", "audio", "audioEvent", "audioStopOwner", "audioEnded", "audioVolume", "audioState", "modeMusic", "speed",
         "blockSimulator", "tutorialInfo", "uiButton", "relationshipPopup", "tutorialPanelCheck", "step", "scene",
         "stream", "sceneAck", "selectSim", "setMotive", "menu", "groundMenu", "groundInteract", "interact", "catalog",
         "catalogPage", "buyCatalogViews", "buildCatalogPage", "previewObject", "buildCursor", "pieHeadPreview",
         "buyObject", "sellObject", "moveObject", "architecture", "architectureBatch", "wallPreview",
         "foundationPreview", "roof", "undo", "redo", "cancelAction", "dialogResponse", "genericSimsCallPersonPicker",
         "appearanceCatalog", "appearancePreview", "createHousehold", "moveInFamily", "neighborhood", "saveBackups",
         "restoreBackup", "outfitChoices", "outfitPreview", "freeWill", "fanSeasonsOptions", "fanSeasonsCalendar",
         "cheat", "pictureInPicture", "voxelMap", "walls", "cutaway", "roofs", "cameraOrientation", "level", "view",
         "viewScrolling", "cursorObjectCreated", "tutorialResetState", "save", "load", "travelFilter", "plugins",
         "pluginPanels", "pluginAction", "warmup", "openLot", "closeLot", "quit"});
    if (testFixtureEnabled) {
        commands.Add("setTestPersonTile");
        commands.Add("testTileContents");
    }
    return Json::Object(
        {{"type", "hello"},
         {"protocolVersion", 1},
         {"architecture", Request::Architecture()},
         {"engine", "native-simsengine-v0"},
         {"packFingerprint", packFingerprint},
         {"packWarnings", Json::Array()},
         {"languageCode", 1},
         {"saveSchemaVersion", 2},
         {"plugins", plugins->Statuses()},
         {"pluginPanels", panels},
         {"nativeEngine", true},
         {"house", static_cast<int>(house)},
         {"homeHouse", static_cast<int>(EffectiveHomeHouse())},
         {"away", IsVisitingAwayLot()},
         {"simless", world != nullptr && (*world)[SimulationGlobal::SimlessBuildMode] != 0},
         {"loadError", loadError ? Json(*loadError) : Json()},
         {"commands", commands}});
}

std::string SimulationServer::VisibleDialogTokens() const {
    if (world == nullptr) return "";
    std::vector<const SimulationDialogRecord*> visible;
    for (const auto& record : world->DialogRecords)
        if (record->Visible) visible.push_back(record.get());
    std::stable_sort(visible.begin(), visible.end(),
                     [](const auto* a, const auto* b) { return a->Blocking && !b->Blocking; });
    std::string joined;
    for (std::size_t i = 0; i < visible.size(); i++) joined += (i == 0 ? "" : ",") + visible[i]->Token;
    return joined;
}

void SimulationServer::Begin(std::shared_ptr<LineChannel> input) {
    Base::MemMark("server run: hello");
    Write(HelloMessage());
    const auto start = std::chrono::steady_clock::now();
    const auto since = [](std::chrono::steady_clock::time_point from) {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
    };
    if (world != nullptr) {
        const auto initialExport = std::chrono::steady_clock::now();
        Export();
        Write(Json::Object({{"type", "state"}, {"state", State()}}));
        if (profile_)
            std::cerr << "Native load: first scene export " << std::llround(since(initialExport) * 1000) << " ms\n";
    }
    loop_ = Loop{};
    loop_.Input = input ? std::move(input) : LineChannel::FromStandardInput();
    loop_.Start = start;
    loop_.NextUpdate = since(start);
    loop_.NextAudioTick = loop_.NextUpdate;
    loop_.ScheduledSpeed = speed;
    loop_.NextScene = loop_.NextUpdate + 1;
    loop_.LastDialogToken = VisibleDialogTokens();
}

std::optional<double> SimulationServer::Step(double budget) {
    if (!running) return std::nullopt;
    const auto since = [](std::chrono::steady_clock::time_point from) {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
    };
    const auto start = loop_.Start;
    const auto stepStart = since(start);
    auto* const input = loop_.Input.get();
    auto& nextUpdate = loop_.NextUpdate;
    auto& nextAudioTick = loop_.NextAudioTick;
    auto& nextScene = loop_.NextScene;
    auto& scheduledSpeed = loop_.ScheduledSpeed;
    auto& lastDialogToken = loop_.LastDialogToken;
    auto& pending = loop_.Pending;
    {
        // Worlds replaced during the last iteration are no longer on the stack.
        retired_.clear();
        while (true) {
            if (!pending) pending = input->TryRead();
            if (!pending) break;
            const auto began = since(start);
            const auto line = budget > 0 ? *pending : std::string();
            if (!Handle(*pending)) break;
            pending.reset();
            retired_.clear();
            if (budget > 0) {
                if (since(start) - began > Worst.Command) {
                    Worst.Command = since(start) - began;
                    Worst.SlowestCommand = line.substr(0, 80);
                }
                // The rest wait for the next step, in order.
                if (since(start) - stepStart >= budget) break;
            }
        }
        if (input->Completed() && !pending) return std::nullopt;
        auto now = since(start);
        if (speed != scheduledSpeed) {
            scheduledSpeed = speed;
            nextUpdate = now;
        }
        if (now >= nextUpdate) {
            if (!simulatorBlocked && speed > 0 && world != nullptr) {
                const auto tickInterval = TickIntervalSeconds(speed);
                // A client's frames can be many ticks apart; there the budget is the limit.
                const auto maxBatchTicks = speed >= 10 ? 48 : budget > 0 ? (speed >= 3 ? 24 : 8) : speed >= 3 ? 6 : 2;
                auto batchTicks = 0;
                const auto batchStartHouse = house;
                const auto batchDeadline =
                    budget > 0 ? stepStart + budget : now + (streaming ? (speed >= 10 ? 0.011 : 0.005) : 0.014);
                auto longestTick = 0.0;
                while (now >= nextUpdate && batchTicks < maxBatchTicks && !simulatorBlocked && speed > 0 && !pending &&
                       (batchTicks == 0 || !input->HasLine())) {
                    const auto started = std::chrono::steady_clock::now();
                    if (AdvanceOneTick()) {
                        updates++;
                        lastSubTickAlpha = 0.0f;
                    }
                    const auto elapsed = std::chrono::steady_clock::now() - started;
                    tickTime += elapsed;
                    const auto ms = std::chrono::duration<double, std::milli>(elapsed).count();
                    if (ms > maxTickMs) maxTickMs = ms;
                    ticksTimed++;
                    batchTicks++;
                    longestTick = std::max(longestTick, ms / 1000.0);
                    nextUpdate += tickInterval;
                    now = since(start);
                    if (house != batchStartHouse || HasBlockingDialog(world) || now >= batchDeadline) break;
                }
                if (now - nextUpdate > 0.25) nextUpdate = now;
                if (budget > 0 && batchTicks > 0) {
                    loop_.TickEnd = now;
                    Worst.Tick = std::max(Worst.Tick, longestTick);
                    // Frames without a tick follow a long one; the animation is drawn on across them.
                    if (longestTick > budget) nextUpdate = std::max(nextUpdate, now + longestTick);
                }
            } else {
                if (!simulatorBlocked && speed == 0 && world != nullptr &&
                    (updates > 0 || (*world)[SimulationGlobal::IsTutorialHouseNoYes] != 0))
                    AdvancePausedTick();
                nextUpdate += TickIntervalSeconds(speed);
                if (now - nextUpdate > 0.25) nextUpdate = now;
            }
            const auto currentDialogToken = VisibleDialogTokens();
            if (currentDialogToken != lastDialogToken) {
                lastDialogToken = currentDialogToken;
                if (streaming && !DirectClient) Write(Json::Object({{"type", "state"}, {"state", State(false)}}));
            }
        }
        if (now >= nextAudioTick) {
            if (audio) {
                if (world != nullptr) audio->Tick(*world);
                else audio->Tick();
            }
            nextAudioTick += 1.0 / 60;
            if (now - nextAudioTick > 0.25) nextAudioTick = now;
        }
        Drawing([&] {
            if (!simulatorBlocked && streaming && world != nullptr && lot && registry) {
                const auto currentCutawaySimKey = CutawaySimKey();
                if (currentCutawaySimKey != exportedCutawaySimKey) {
                    if (!SceneExporter::CutawayMaskMatches(*world, animationState, revision, viewLevel, wallMode,
                                                           cameraOrientation, cutawayTile, &cutawayRooms, CutawaySimTile(),
                                                           cutawayZoom, wallpaperBuildToolActive))
                        ExportCutawayChange(false);
                    else
                        exportedCutawaySimKey = currentCutawaySimKey;
                }
            }
            if (!simulatorBlocked && streaming && speed > 0 && world != nullptr && lot && registry && now >= nextAnimation &&
                !(DirectAnimationReady && !DirectAnimationReady())) {
                if (!animationState.KeptState || animationState.Revision != revision) Export();
                const auto started = std::chrono::steady_clock::now();
                const auto currentTickInterval = TickIntervalSeconds(speed);
                // A tick held back by Step's budget is that much further from the last.
                const auto span = budget > 0 ? std::max(currentTickInterval, nextUpdate - loop_.TickEnd)
                                             : currentTickInterval;
                const auto subTickAlpha = currentTickInterval > 0
                    ? static_cast<float>(std::clamp(1.0 - (nextUpdate - now) / span, 0.0, 0.999))
                    : 0.0f;
                lastSubTickAlpha = subTickAlpha;
                SceneExporter::BuildOptions options;
                options.ShowLoweredPortals = doorWindowBuildToolActive;
                options.SubTickAlpha = subTickAlpha;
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
                {
                    if (profileWindowStart == std::chrono::steady_clock::time_point{}) profileWindowStart = started;
                    const auto animationElapsed = std::chrono::steady_clock::now() - started;
                    const auto elapsedMs = std::chrono::duration<double, std::milli>(animationElapsed).count();
                    animationTime += animationElapsed;
                    if (elapsedMs > maxAnimationMs) maxAnimationMs = elapsedMs;
                    animationsTimed++;
                    Worst.Animation = std::max(Worst.Animation, elapsedMs / 1000.0);
                    const auto windowSec = std::max(since(profileWindowStart), 1e-6);
                    if (profile_ ? animationsTimed == 120 : windowSec >= 30) {
                        const auto animationMs = std::chrono::duration<double, std::milli>(animationTime).count();
                        const auto avgTick = ticksTimed > 0
                            ? std::chrono::duration<double, std::milli>(tickTime).count() / ticksTimed
                            : 0.0;
                        const auto ticksPerSec = ticksTimed / windowSec;
                        char text[320];
                        if (profile_) {
                            std::snprintf(text, sizeof text,
                                          "Native profile (speed %d): animation %.2f ms/frame, ticks %d (%.0f/s, avg %.2f ms, max %.1f ms)",
                                          speed, animationMs / animationsTimed, ticksTimed, ticksPerSec, avgTick, maxTickMs);
                        } else {
                            const auto people = std::count_if(world->WalkOrder.begin(), world->WalkOrder.end(), [](XObject* item) {
                                return dynamic_cast<XPerson*>(item) != nullptr;
                            });
                            std::snprintf(text, sizeof text,
                                          "Simulation performance (house %d, speed %d, %d people, %d objects): animation %.0f/s, avg %.2f ms, worst %.1f ms; ticks %.0f/s, avg %.2f ms, worst %.1f ms",
                                          house, speed, static_cast<int>(people), static_cast<int>(world->WalkOrder.size()),
                                          animationsTimed / windowSec, animationMs / animationsTimed, maxAnimationMs,
                                          ticksPerSec, avgTick, maxTickMs);
                        }
                        std::cerr << text << "\n";
                        animationTime = {};
                        animationsTimed = 0;
                        tickTime = {};
                        ticksTimed = 0;
                        maxTickMs = 0;
                        maxAnimationMs = 0;
                        profileWindowStart = std::chrono::steady_clock::now();
                    }
                }
                nextAnimation = now + (speed >= 10 ? 1.0 / 60 : 1.0 / 120);
            } else if (now >= nextAnimation && DirectAnimationReady) {
                nextAnimation = now + 1.0 / 240;
            }
            if (now >= nextScene && streaming) {
                if (!simulatorBlocked && world != nullptr) {
                    if (FanSeasonsGround::KeyFor(world, house, false) != exportedFanGroundKey) {
                        Export();
                    } else if (speed > 0 && !DirectClient) {
                        const auto includeObjects =
                            editingView || ComputeObjectsSignature() != lastStreamedObjectsSignature;
                        Write(Json::Object({{"type", "state"}, {"state", State(false, includeObjects)}}));
                    }
                }
                nextScene = now + 0.25;
            } else if (now >= nextScene) {
                if (speed > 0 && !simulatorBlocked && world != nullptr) {
                    const auto started = std::chrono::steady_clock::now();
                    Export();
                    if (profile_ && ticksTimed > 0) {
                        char text[200];
                        std::snprintf(text, sizeof text, "Native profile: %d ticks, %.2f ms/tick, scene export %.0f ms",
                                      ticksTimed, std::chrono::duration<double, std::milli>(tickTime).count() / ticksTimed,
                                      since(started) * 1000);
                        std::cerr << text << "\n";
                    }
                    tickTime = {};
                    ticksTimed = 0;
                }
                nextScene = now + 1;
            }
        });
    }
    const auto afterWork = since(start);
    auto nextDeadline = std::min(nextUpdate, nextAudioTick);
    if (streaming && speed > 0 && !simulatorBlocked && world != nullptr && lot && registry && nextAnimation < nextDeadline)
        nextDeadline = nextAnimation;
    if (!running) return std::nullopt;
    return nextDeadline - afterWork;
}

void SimulationServer::End() {
    if (audio) audio->Dispose();
}

void SimulationServer::Run(std::shared_ptr<LineChannel> input) {
    Begin(std::move(input));
    auto& channel = *loop_.Input;
    while (running) {
#ifdef _EE
        // The PS2's threads are not time-sliced: a server that cannot keep up would never let the client draw.
        std::this_thread::sleep_for(std::chrono::microseconds(500));
#endif
        const auto sleepSeconds = Step();
        if (!sleepSeconds) break;
        if (*sleepSeconds > 0 && !channel.HasLine()) {
            const auto blockMs = static_cast<int>((*sleepSeconds - BlockingWaitMarginSeconds) * 1000.0);
            if (blockMs < 1) std::this_thread::sleep_for(std::chrono::duration<double>(*sleepSeconds));
            else channel.Wait(std::min(blockMs, 15));
        }
    }
    End();
}

int SimulationServer::BatchRun(int requestedTicks) {
    if (world == nullptr || requestedTicks <= 0) return 0;
    const auto previous = speed;
    if (previous == 0) speed = 1;
    const auto restore = [&] {
        if (previous == 0) {
            speed = 0;
            dialogResumeSpeed = 0;
        }
    };
    auto completed = 0;
    try {
        for (auto i = 0; i < requestedTicks; i++)
            if (AdvanceOneTick(previous > 0)) completed++;
    } catch (...) {
        restore();
        throw;
    }
    restore();
    return completed;
}

bool SimulationServer::Handle(const std::string& line) {
    std::string id;
    std::string op;
    const auto fail = [&](const std::string& error) {
        return Json::Object({{"type", "response"}, {"id", id}, {"operation", op}, {"ok", false}, {"error", error}});
    };
    Json root;
    try {
        root = Json::Parse(line);
    } catch (const Base::JsonException&) {
        Write(fail("invalid json"));
        return true;
    }
    if (const auto* value = root.Find("id"); value != nullptr && value->IsString()) id = value->GetString();
    if (const auto* value = root.Find("op"); value != nullptr && value->IsString()) op = value->GetString();
    try {
        return HandleCore(root, id, op);
    } catch (const SaveCompatibility::MissingPacksException& error) {
        auto packs = Json::Array();
        for (const auto& pack : error.Packs) packs.Add(pack);
        auto response = fail(error.what());
        response.Set("missingPacks", packs);
        Write(response);
    } catch (const std::exception& error) {
        Write(fail(error.what()));
    }
    return true;
}

Json SimulationServer::SaveLotToSlot(const std::string& slot, bool isCanonical, bool saveLot) {
    if (world == nullptr || !lot) throw Base::InvalidOperationException("There is no native lot to save.");
    RefreshPendingPersonPortraits();
    UpdatePreSaveState(*world, lot);
    if (const auto state = world->SavedSimulationState) {
        const auto value = CurrentLotValuation(*state);
        world->ReplaceSavedValuation(value.FurnishingsValue, value.ArchitectureValue);
    }
    const auto withObjects = world->WriteSavedLotObjectsTo(*lot).Lot;
    const std::shared_ptr<const IffFile> saved = world->WriteSavedSimulationStateTo(*withObjects);
    const auto savedBytes = saved->Bytes();
    const auto saveSpeed = speed > 0 ? speed : lastRunningSpeed;
    std::shared_ptr<const SavedSuspendedHomeLot> savedSuspendedHome;
    if (suspendedHomeLot) {
        savedSuspendedHome = std::make_shared<SavedSuspendedHomeLot>(SavedSuspendedHomeLot{
            suspendedHomeLot->HomeHouse, suspendedHomeLot->HomeFamilyChunkId,
            Base::ToBase64(suspendedHomeLot->LotBytes), suspendedHomeLot->Runtime, suspendedHomeLot->Speed});
    }
    const auto runtimeMetadata = CaptureRuntimeMetadata(*world, savedBytes.Span(), saveSpeed, savedSuspendedHome);
    const auto runtimeJson = runtimeMetadata.ToJson().ToString();

    const auto neighborhoodUserData = Neighborhoods::UserData(profile);
    const auto housePath = HousePath(neighborhoodUserData, house);
    const auto ordinarySimulationMode = (*world)[SimulationGlobal::SimlessBuildMode] == 0;
    const auto skipCanonicalLotWrite =
        ordinarySimulationMode &&
        ((house >= 20 && house <= 30) || (house >= 81 && house <= 89) || (house >= 93 && house <= 98) ||
         (house >= 40 && house <= 49 ? activeFamilyChunkId.value_or(0) == 0
                                     : Neighborhoods::IsCommunityLot(neighborhoodUserData, house)));
    const auto lotWritten = saveLot && !skipCanonicalLotWrite;

    const auto savePath = SavePath(slot);
    const auto saveRuntimePath = SaveRuntimePath(slot);
    std::vector<AtomicSaveCommitter::StagedWrite> stagedWrites;
    if (SlotCopies) {
        stagedWrites.push_back({savePath, savedBytes.Span()});
        stagedWrites.push_back({saveRuntimePath, TextBytes(runtimeJson)});
    }
    std::vector<std::string> stagedDeletes;
    std::optional<Base::HashSet<std::uint32_t>> removedUnhousedGuids;

    if (lotWritten) {
        stagedWrites.push_back({housePath, savedBytes.Span()});
        stagedWrites.push_back({CanonicalRuntimePath(housePath), TextBytes(runtimeJson)});
        StageUnhousedCharacterDeletes(neighborhoodUserData, stagedDeletes, removedUnhousedGuids.emplace());
    }

    std::optional<std::uint16_t> pendingCommittedVacFamily;
    auto pendingCommittedVacHouse = 0;
    if (auto* budget = dynamic_cast<FamilyBudget*>(world->FamilyBudget);
        lotWritten && activeFamilyChunkId && budget != nullptr && budget->ActiveFamily()) {
        const int committedVac = house >= 40 && house <= 49 ? house : 0;
        if (budget->ActiveFamily()->Field0x13C() != committedVac)
            budget->SetActiveFamily(budget->ActiveFamily()->WithFields({}, {}, {}, {}, committedVac));
        pendingCommittedVacFamily = activeFamilyChunkId;
        pendingCommittedVacHouse = committedVac;
    }

    std::vector<FilePointer> keep;
    auto updatedNeighborhood = neighborhood;
    if (neighborhood && neighborhoodPath) {
        if (auto built = BuildUpdatedNeighborhoodInMemory(lotWritten)) updatedNeighborhood = std::move(built);
        const auto characterWrites = StageDirtyCharacterWrites(
            Path::GetDirectoryName(*neighborhoodPath), keep,
            removedUnhousedGuids ? &*removedUnhousedGuids : nullptr);
        stagedWrites.insert(stagedWrites.end(), characterWrites.begin(), characterWrites.end());
    }
    Base::ReadOnlyMemory neighborhoodBytes;
    if (updatedNeighborhood) neighborhoodBytes = updatedNeighborhood->Bytes();
    if (neighborhood && neighborhoodPath) stagedWrites.push_back({*neighborhoodPath, neighborhoodBytes.Span()});
    if (SlotCopies && !isCanonical && updatedNeighborhood)
        stagedWrites.push_back({SaveNeighborhoodPath(slot), neighborhoodBytes.Span()});

    const auto envelopePath = SaveEnvelopePath(slot);
    std::optional<std::string> backup;
    std::string envelopeJson;
    if (SlotCopies) {
        const auto storageSlot = Neighborhoods::StorageSlot(slot, Neighborhoods::Current());
        Base::CreateDirectory(Path::GetDirectoryName(envelopePath).value_or(""));
        backup = Base::FileExists(envelopePath)
            ? SaveCompatibility::Backup(profile, storageSlot, envelopePath)
            : std::nullopt;
        SaveEnvelope envelope;
        envelope.SchemaVersion = 2;
        envelope.Engine = "native-simsengine-v0";
        envelope.PackFingerprint = packFingerprint;
        envelope.House = house;
        envelope.Updates = updates;
        envelope.State = Base::ToBase64(savedBytes.Span());
        envelope.Packs.emplace();
        for (const auto& pack : plugins->MigratedPacks()) envelope.Packs->push_back({pack.Id, pack.Version});
        envelope.Plugins = plugins->Save();
        envelope.Neighborhood = Neighborhoods::Current();
        envelope.Runtime = runtimeMetadata;
        envelope.Runtime->SuspendedHome = nullptr;
        if (!isCanonical && updatedNeighborhood) envelope.NeighborhoodState = Base::ToBase64(neighborhoodBytes.Span());
        if (savedSuspendedHome) envelope.SuspendedHome = *savedSuspendedHome;
        envelope.RestrictedActivePersonKeys = runtimeMetadata.RestrictedActivePersonKeys;
        envelope.CorePackFingerprint = corePackFingerprint;
        envelopeJson = envelope.ToJson().ToString();
        stagedWrites.push_back({envelopePath, TextBytes(envelopeJson)});
    }

    AtomicSaveCommitter::Commit(profile, stagedWrites, stagedDeletes);

    lot = saved;
    neighborhood = updatedNeighborhood;
    if (pendingCommittedVacFamily) committedVacationState = {*pendingCommittedVacFamily, pendingCommittedVacHouse};
    if (removedUnhousedGuids && registry)
        for (const auto guid : *removedUnhousedGuids) registry->Remove(guid);
    if (registry) registry->DirtyPeopleGuids.Clear();
    ResetLotValuationBaseline();
    saveDirty = false;
    return Json::Object({{"slot", slot},
                         {"path", envelopePath},
                         {"saved", true},
                         {"bytes", static_cast<long long>(savedBytes.Span().size())},
                         {"backup", backup ? Json(*backup) : Json()},
                         {"updates", static_cast<long long>(updates)},
                         {"canonical", isCanonical},
                         {"lot", lotWritten},
                         {"lotSkipped", saveLot && skipCanonicalLotWrite ? Json("away") : Json()}});
}

Json SimulationServer::CloseLotInternal(bool save) {
    auto saved = false;
    const auto hadOpenWorld = world != nullptr;
    if (save && world != nullptr && lot) {
        SaveLotToSlot("manual", false, true);
        saved = true;
    } else {
        ReconcileCommittedVacationFieldOnDisk();
    }
    RemoveTileCursor();
    ResetAppearanceTransitions();
    if (audio) {
        audio->Reset();
        audio->SetMusicModeActive(false);
    }
    AdoptSetup(nullptr);
    lot = nullptr;
    house = 0;
    activeFamilyChunkId.reset();
    neighborhood = nullptr;
    neighborhoodPath.reset();
    suspendedHomeLot.reset();
    committedVacationState.reset();
    refreshedPersonFiles.Clear();
    simulationError.reset();
    saveDirty = false;
    simulatorBlocked = false;
    speed = 0;
    lastRunningSpeed = 1;
    autoSpeedSaved = -1;
    dialogResumeSpeed = 0;
    selectedSim = 0;
    pieHead.reset();
    cutawayTile.reset();
    cutawayRooms.clear();
    exportedCutawaySimKey = -1;
    ClearBuildHistory();
    revision = 0;
    previewRevision = 0;
    animationSequence = 0;
    animationState.Revision = 0;
    animationState.KeptState = nullptr;
    lastStreamedObjectsSignature.reset();
    buildableLot = nullptr;
    cachedEffectiveTiles.reset();
    buildableMask.reset();
    buildableLevel2Mask.reset();
    stateFloorsLot = nullptr;
    stateFloorsCache.reset();
    stateWallsLot = nullptr;
    stateWallsCache.reset();
    cachedRoofLot = nullptr;
    initialObjectValuation = {};
    initialValuationLot = nullptr;
    lotValuationEdited = false;
    viewLevel = 1;
    viewerMode = 0;
    editingView = false;
    doorWindowBuildToolActive = false;
    wallpaperBuildToolActive = false;
    roofsVisible = false;
    if (!saved) {
        const auto userDataOnClose = Neighborhoods::UserData(profile);
        if (hadOpenWorld && registry) {
            WardrobeSuitService::DrainPendingPortraitGuids(registry);
            registry->DirtyPeopleGuids.Clear();
            registry = registry->WithRefreshedPeople(Path::Combine(userDataOnClose, "Characters"));
            if (images) images->SetRegistry(registry);
        }
    }
    return Json::Object({{"closed", true}, {"saved", saved}, {"house", 0}});
}

Json SimulationServer::OpenLotInternal(std::int16_t requestedHouse, std::optional<std::uint16_t> moveInFamily,
                                       std::optional<std::uint16_t> activeFamilyOverride, SpawnCenter spawnCenter,
                                       std::optional<std::string>* memberInstantiation) {
    if (memberInstantiation != nullptr) memberInstantiation->reset();
    AtomicSaveCommitter::RecoverIfNeeded(profile);
    CloseLotInternal(false);
    const auto userData = Neighborhoods::UserData(profile);
    const auto [effectiveHouse, redirectedFamilyChunkId] = ResolveVacationRedirect(userData, requestedHouse);
    const auto path = HousePath(userData, effectiveHouse);
    if (!Base::FileExists(path))
        throw Base::FileNotFoundException("Lot " + std::to_string(effectiveHouse) + " not found.");
    const auto runtime = ReadSavedRuntimeMetadata(CanonicalRuntimePath(path), Base::ReadAllBytes(path));
    EnsureRegistry();
    registry = registry->WithRefreshedPeople(Path::Combine(userData, "Characters"));
    WorldBootstrap::Options options;
    options.Language = language;
    options.IsPaused = [this] { return speed == 0; };
    options.LotKey = effectiveHouse;
    options.UserDataPath = userData;
    options.ActiveFamilyChunkId = activeFamilyOverride ? activeFamilyOverride : redirectedFamilyChunkId;
    options.ExistingRegistry = registry;
    auto setup = std::make_unique<WorldBootstrap>(WorldBootstrap::Load(game, path, options));
    house = effectiveHouse;
    lot = setup->Lot;
    if (!global) global = setup->Global;
    registry = setup->Registry;
    neighborhoodPath = setup->NeighborhoodPath;
    neighborhood = setup->Neighborhood;
    activeFamilyChunkId = setup->ActiveFamilyChunkId;
    const auto activeFamily = setup->ActiveFamily;
    AdoptSetup(std::move(setup));
    HydrateTypeAttributesFromNeighborhood(*world, lot, neighborhood);
    if (!activeFamilyChunkId && !moveInFamily && !WorldBootstrap::HasResidentHouseholdSim(*world)) {
        (*world)[SimulationGlobal::SimlessBuildMode] = 1;
    } else if (activeFamilyChunkId) {
        (*world)[SimulationGlobal::SimlessBuildMode] = 0;
    }
    if (registry && !world->UiTextFile) world->UiTextFile = registry->UiText();
    AttachTutorialFlash(*world);
    if (traceActions) world->CaptureExecutionTrace = true;
    if (viewerScale != 0) (*world)[SimulationGlobal::ZoomLevelSML] = viewerScale;
    (*world)[SimulationGlobal::Mode] = viewerMode;
    ClampAwayLotEditingState();
    AttachNoticeListener(*world);
    RestorePersonAnimationRuntime(*world, runtime.PersonAnimations ? &*runtime.PersonAnimations : nullptr);
    RestoreDialogRecords(*world, runtime.Dialogs ? &*runtime.Dialogs : nullptr);
    if (runtime.ClockTicks) world->Clock.RestoreProgress(*runtime.ClockTicks, runtime.ClockDay.value_or(0));
    RestoreTravelRuntimeState(*world, userData, house, activeFamilyChunkId, activeFamily ? &*activeFamily : nullptr,
                              runtime);
    ClampAwayLotEditingState();
    if (activeFamily && !activeFamily->Members().empty()) {
        const auto* budget = dynamic_cast<FamilyBudget*>(world->FamilyBudget);
        std::vector<int> expectedKeys;
        if (budget != nullptr && budget->RestrictedActivePersonKeys()) {
            expectedKeys = *budget->RestrictedActivePersonKeys();
        } else {
            for (const auto member : activeFamily->Members()) expectedKeys.push_back(static_cast<int>(member));
        }
        const auto present = std::any_of(world->WalkOrder.begin(), world->WalkOrder.end(), [&](XObject* item) {
            if (dynamic_cast<XPerson*>(item) == nullptr) return false;
            const auto key = item->TypeRecord ? item->TypeRecord->Key : 0;
            return std::find(expectedKeys.begin(), expectedKeys.end(), key) != expectedKeys.end();
        });
        if (!present) {
            auto placed = EnsureSelectedHouseholdMember(&*activeFamily, spawnCenter.X.value_or(LotWidth() / 2),
                                                        spawnCenter.Y.value_or(LotHeight() / 2));
            if (memberInstantiation != nullptr) *memberInstantiation = std::move(placed);
        }
    }
    selectedSim = DefaultSelectedSimId();
    SyncSelectedSimFlags(*world, selectedSim);
    SetSimulationSpeed(0);
    lastRunningSpeed = runtime.Speed;
    if (HasBlockingDialog(world) && runtime.Speed > 0) dialogResumeSpeed = runtime.Speed;
    InitializeFameCallbackTarget(*world);
    if (global) AttachAutonomyHost(*world, house);
    ResetLotValuationBaseline();
    if (moveInFamily) {
        auto moved = MoveInFamilyCore(*moveInFamily, spawnCenter.X.value_or(LotWidth() / 2),
                                      spawnCenter.Y.value_or(LotHeight() / 2));
        if (memberInstantiation != nullptr) *memberInstantiation = std::move(moved.MemberInstantiation);
        if (world != nullptr) (*world)[SimulationGlobal::SimlessBuildMode] = 0;
    } else {
        InitializeViewLevelFromSelectedSim();
        Export();
    }
    if (audio && audio->Enabled()) audio->PlayLotAmbience(house);
    Write(Json::Object({{"type", "state"}, {"state", State()}}));
    return Json::Object({{"house", static_cast<int>(house)},
                         {"homeHouse", static_cast<int>(EffectiveHomeHouse())},
                         {"away", IsVisitingAwayLot()},
                         {"simless", (*world)[SimulationGlobal::SimlessBuildMode] != 0}});
}

std::string SimulationServer::Saves() const { return Path::Combine(profile, "native-saves"); }

bool SimulationServer::HasBlockingDialog(const World* world) {
    if (world == nullptr) return false;
    if (world->HasVisibleBlockingDialog()) return true;
    return std::any_of(world->DialogRecords.begin(), world->DialogRecords.end(), [](const auto& record) {
        return record->Visible && record->State < 2 &&
               (record->Blocking || ((record->Kind == 12 || record->Kind == 15) && record->BookMode));
    });
}

void SimulationServer::SetSimulationSpeed(int value, bool blockingDialog) {
    speed = std::clamp(value, 0, 1000);
    if (audio) {
        audio->SetSimulationSpeed(speed);
        audio->SetSimulationPaused(speed == 0, blockingDialog);
    }
    if (world == nullptr) return;
    if (speed > 0) (*world)[SimulationGlobal::Speed] = speed == 3 ? 924 : speed == 10 ? 994 : 760;
    (*world)[SimulationGlobal::Paused] = static_cast<std::int16_t>(speed == 0 ? 1 : 0);
}

void SimulationServer::MarkSaveDirtyIfChanged(const Json& result) {
    if (!result.IsObject()) return;
    const auto isTrue = [&](const char* name) {
        const auto* found = result.Find(name);
        return found != nullptr && found->kind() == Json::Kind::True;
    };
    if (isTrue("bought") || isTrue("sold") || isTrue("moved") || (isTrue("applied") && result.Find("changed") == nullptr)) {
        saveDirty = true;
        return;
    }
    if (const auto* changed = result.Find("changed"))
        if (changed->kind() == Json::Kind::True || (changed->IsNumber() && changed->TryInt32().value_or(0) > 0))
            saveDirty = true;
}

void SimulationServer::WriteReplace(const std::string& path, Base::ByteSpan bytes) {
    const auto temporary = path + ".tmp";
    try {
        Base::WriteAllBytes(temporary, bytes);
        Base::MoveFile(temporary, path, true);
    } catch (...) {
        if (Base::FileExists(temporary)) Base::DeleteFile(temporary);
        throw;
    }
}

int SimulationServer::CountVisibleDialogs(const World& targetWorld) {
    return static_cast<int>(std::count_if(targetWorld.DialogRecords.begin(), targetWorld.DialogRecords.end(),
                                          [](const auto& record) { return record->Visible; }));
}

void SimulationServer::AdvancePausedTick() {
    try {
        const auto visible = CountVisibleDialogs(*world);
        const auto total = world->DialogRecords.size();
        world->AdvanceSimulationTick(SimulationClockControl{0, 0, 0}, 0, world->Clock.Ticks);
        LogNewThreadErrors();
        if (!streaming && (CountVisibleDialogs(*world) != visible || world->DialogRecords.size() != total)) Export();
    } catch (const std::exception& error) {
        std::cerr << "Native paused tick failed: " << error.what() << "\n";
    }
}

bool SimulationServer::AdvanceOneTick(bool allowAutoSpeed) {
    try {
        const auto hadBlockingDialog = HasBlockingDialog(world);
        const auto previousHour = world->Clock.Hour;
        SoundFrames routeAnimBefore;
        if (!world->AvatarAnimationRootOnly) {
            for (auto* item : world->WalkOrder) {
                auto* person = dynamic_cast<XPerson*>(item);
                if (person == nullptr) continue;
                const auto& playback = person->AnimationPlayback;
                if (playback && playback->RouteDriven && playback->PracticeWeight > 0.0f &&
                    playback->Clip->SoundEvents && !playback->Clip->SoundEvents->empty())
                    routeAnimBefore[person->Id] = {playback->Clip->Name, playback->Frame};
            }
        }
        const auto previousSelectedSim = selectedSim;
        familyMembershipChangedDuringTick = false;
        auto* ticking = world;
        ticking->AdvanceSimulationTick(SimulationClockControl{1, 1, 1}, 0, ticking->Clock.Ticks);
        if (world->PendingLotSwitch) {
            const auto pendingLotSwitch = *world->PendingLotSwitch;
            world->PendingLotSwitch.reset();
            if (TryApplyPendingLotSwitch(*world, pendingLotSwitch)) return true;
        }
        if (RefreshPendingPersonPortraits()) {
            saveDirty = true;
            Write(Json::Object({{"type", "state"}, {"state", State()}}));
        }
        ReconcileSelectedSim(*world);
        if (selectedSim != previousSelectedSim || familyMembershipChangedDuringTick) {
            familyMembershipChangedDuringTick = false;
            Export();
            Write(Json::Object({{"type", "state"}, {"state", State()}}));
        }
        if (!world->AvatarAnimationRootOnly && !routeAnimBefore.empty())
            DispatchRouteAnimationSounds(*world, routeAnimBefore);
        if (!world->AvatarAnimationRootOnly) {
            if (auto* transitions = EnsureAppearanceTransitions()) transitions->Tick(*world);
        }
        if (world->Clock.Hour != previousHour) world->DispatchNotice(0xdb, world->Clock.Hour);
        if (allowAutoSpeed) UpdateAutoSpeed(*world);
        LogNewThreadErrors();
        LogNewInteractionGuardErrors();
        if (!hadBlockingDialog && HasBlockingDialog(world)) {
            dialogResumeSpeed = speed;
            SetSimulationSpeed(0, true);
            RefreshDynamicOrExport();
        }
        return true;
    } catch (const std::exception& error) {
        simulationError = std::string("Exception: ") + error.what();
        SetSimulationSpeed(0);
        std::cerr << "Native simulation paused: " << *simulationError << "\n";
        Export();
        return false;
    }
}

void SimulationServer::LogNewThreadErrors() {
    if (world == nullptr) return;
    while (loggedThreadErrors < static_cast<int>(world->ThreadErrors.size())) {
        const auto& error = world->ThreadErrors[static_cast<std::size_t>(loggedThreadErrors++)];
        std::cerr << "Native SimAntics thread error: object " << error.ObjectId << " (" << DescribeObject(error.ObjectId)
                  << "): " << error.Message << "\n";
    }
}

std::string SimulationServer::DescribeObject(std::int16_t id) const {
    const auto* item = world != nullptr ? world->ObjectById(id) : nullptr;
    if (item == nullptr) return "none";
    const auto guid = static_cast<std::uint32_t>(item->TypeRecord ? item->TypeRecord->Key : 0);
    std::string name;
    if (const auto entry = registry ? registry->Find(guid) : nullptr) {
        const auto catalog = entry->CatalogString(0, language);
        name = catalog ? *catalog : Path::GetFileName(entry->Source);
    }
    char text[32];
    std::snprintf(text, sizeof text, "GUID 0x%08X ", guid);
    return text + name;
}

void SimulationServer::LogNewInteractionGuardErrors() {
    if (world == nullptr) return;
    while (loggedInteractionGuardErrors < static_cast<int>(world->InteractionGuardErrors.size())) {
        const auto& error = world->InteractionGuardErrors[static_cast<std::size_t>(loggedInteractionGuardErrors++)];
        std::cerr << "Native interaction check rejected: person " << error.PersonId << ", object " << error.ObjectId
                  << ", TTAB entry " << error.InteractionId << ", BHAV " << error.GuardTree << ": error "
                  << static_cast<std::int16_t>(error.Error) << " " << error.Message << "\n";
    }
}

CatalogLotType SimulationServer::CurrentCatalogLotType() const {
    if (world == nullptr || (*world)[SimulationGlobal::SimlessBuildMode] == 0) return CatalogLotType::Residential;
    std::optional<std::string> directory;
    if (neighborhoodPath) directory = Path::GetDirectoryName(*neighborhoodPath);
    const auto userData = directory ? *directory : Neighborhoods::UserData(profile);
    if (house >= 21 && house <= 31) return CatalogLotType::Downtown;
    if (house >= 40 && house <= 49) return CatalogLotType::Vacation;
    if (house >= 81 && house <= 89) return CatalogLotType::StudioTown;
    if (house >= 93 && house <= 99) return CatalogLotType::MagicTown;
    if (house > 0 && Neighborhoods::IsCommunityLot(userData, house)) return CatalogLotType::Community;
    return CatalogLotType::Residential;
}

// Buy catalog views come from plugins, so nothing is hidden yet.
std::optional<Base::HashSet<std::uint32_t>> SimulationServer::ResolveHiddenCatalogGuids() const { return std::nullopt; }

}  // namespace SimsSimulation
