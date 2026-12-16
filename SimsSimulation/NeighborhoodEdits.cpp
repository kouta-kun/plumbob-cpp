#include "SimsSimulation/NeighborhoodEdits.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <random>
#include <set>

#include "Base/Base64.hpp"
#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Formats/Family.hpp"
#include "SimsEngine/Formats/Neighbors.hpp"
#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsEngine/Formats/ObjectTypeTable.hpp"
#include "SimsEngine/Formats/PersonState.hpp"
#include "SimsEngine/Formats/ResourceReader.hpp"
#include "SimsEngine/Formats/SimulationState.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/Simulation/SavedLotObjectLoader.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/TreeRunner.hpp"
#include "SimsEngine/World/LotFloors.hpp"
#include "SimsEngine/World/LotPool.hpp"
#include "SimsEngine/World/LotRoof.hpp"
#include "SimsEngine/World/LotTerrain.hpp"
#include "SimsEngine/World/LotTiles.hpp"
#include "SimsEngine/World/LotWalls.hpp"
#include "SimsEngine/World/LotWater.hpp"
#include "SimsSimulation/AtomicSaveCommitter.hpp"
#include "SimsSimulation/AvatarSceneGeometry.hpp"
#include "SimsSimulation/LotCamera.hpp"
#include "SimsSimulation/NeighborhoodExport.hpp"
#include "SimsSimulation/Neighborhoods.hpp"
#include "SimsSimulation/SimPortrait.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using namespace SimsEngine::World;
using SimsEngine::Content::GlobalLibrary;
using SimsEngine::Content::ObjectRegistry;
using Base::Json;
using RegistryPointer = NeighborhoodEdits::RegistryPointer;

namespace {

constexpr long long MaximumFamFileSize = 32 * 1024 * 1024;
constexpr std::uint32_t TemplatePersonGuid = 0x7FD96B54, TemplateCatGuid = 0x7BEA0977, TemplateDogGuid = 0x4A70DF92;

std::string TwoDigits(int value) {
    char text[16];
    std::snprintf(text, sizeof text, "%02d", value);
    return text;
}

std::string HousePath(int house) { return Base::Path::Combine("Houses", "House" + TwoDigits(house) + ".iff"); }

std::string Lower(std::string_view text) {
    std::string result(text);
    for (auto& c : result)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return result;
}

std::shared_ptr<const IffFile> Open(const std::string& path) { return std::make_shared<const IffFile>(IffFile::Open(path)); }

void WriteReplace(const std::string& path, Base::ByteSpan bytes) {
    const auto temporary = path + ".tmp";
    struct Cleanup {
        const std::string& Path;
        ~Cleanup() {
            try {
                if (Base::FileExists(Path)) Base::DeleteFile(Path);
            } catch (const std::exception&) {
            }
        }
    } cleanup{temporary};
    Base::WriteAllBytes(temporary, bytes);
    Base::MoveFile(temporary, path, true);
}

void WriteReplace(const std::string& path, const IffFile& file) {
    const auto bytes = file.Bytes();
    WriteReplace(path, bytes.Span());
}

std::string RequireUserFile(const std::string& userPath, const std::string& game, const std::string& relative,
                            const std::string& missing) {
    auto path = NeighborhoodExport::ResolveUserFile(userPath, game, relative);
    if (!path) throw Base::FileNotFoundException(missing);
    return *path;
}

std::string RequireNeighborhood(const std::string& userPath, const std::string& game) {
    return RequireUserFile(userPath, game, "Neighborhood.iff", "Neighborhood.iff not found");
}

std::uint16_t CheckedUInt16(long long value) {
    if (value < 0 || value > 0xFFFF) throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    return static_cast<std::uint16_t>(value);
}

bool HasZoning(const Base::Dictionary<std::int16_t, std::int16_t>& zoning, int house) {
    return zoning.ContainsKey(static_cast<std::int16_t>(house));
}

std::vector<std::pair<std::uint16_t, Family>> ReadFamilies(const IffFile& ngh, int skip = 0) {
    std::vector<std::pair<std::uint16_t, Family>> families;
    for (const auto* chunk : ngh.OfType(ResourceType::Parse("FAMI")))
        if (chunk->Id != 0 && chunk->Id != skip) families.emplace_back(chunk->Id, Family::Read(ngh, *chunk));
    return families;
}

std::optional<std::pair<std::uint16_t, Family>> FindFamilyForHouse(const IffFile& ngh, int house) {
    const auto all = ReadFamilies(ngh);
    for (const auto& f : all)
        if (f.second.HouseNumber() == house && (f.second.Flags() & 1) != 0) return f;
    for (const auto& f : all)
        if (f.second.HouseNumber() == house) return f;
    return std::nullopt;
}

bool Contains(const std::vector<std::uint32_t>& values, std::uint32_t value) {
    return std::find(values.begin(), values.end(), value) != values.end();
}

Json SetLotDescription(const std::string& userPath, const std::string& game, int house, const std::string& name,
                       const std::string& description, std::uint8_t language) {
    const auto zoning = NeighborhoodExport::ReadZoningDictionary(userPath, game);
    if (!HasZoning(zoning, house)) throw Base::InvalidOperationException("The lot has no zoning record");
    const std::string noResource = "The lot has no editable name and description resource";
    const auto descPath = NeighborhoodExport::ResolveHouseDescriptionFile(userPath, game, house);
    if (!descPath) throw Base::InvalidOperationException(noResource);
    const auto housesRoot = Base::GetFullPath(Base::Path::Combine(userPath, "Houses"));
    Base::CreateDirectory(housesRoot);
    const auto profileDescPath = Base::GetFullPath(Base::Path::Combine(housesRoot, Base::Path::GetFileName(*descPath)));
    if (!profileDescPath.starts_with(housesRoot + "/"))
        throw Base::InvalidOperationException("The lot description resource is not a writable profile file");
    const auto file = IffFile::Open(Base::FileExists(profileDescPath) ? profileDescPath : *descPath);
    const auto chunkId = CheckedUInt16(house + 2000);
    const auto* chunk = file.Find(ResourceType::Str, chunkId);
    if (chunk == nullptr) throw Base::InvalidOperationException(noResource);
    const auto table = StringTable::Read(file, *chunk);
    if (table.ForLanguage(language).size() < 2) throw Base::InvalidOperationException(noResource);
    const auto intermediate =
        file.WithChunkDataResized(ResourceType::Str, chunkId, Base::ReadOnlyMemory(table.WriteWithValue(1, name, language)));
    const auto data2 = StringTable::Read(intermediate, *intermediate.Find(ResourceType::Str, chunkId))
                           .WriteWithValue(2, description, language);
    WriteReplace(profileDescPath, intermediate.WithChunkDataResized(ResourceType::Str, chunkId, Base::ReadOnlyMemory(data2)));
    return Json::Object({{"house", house}, {"name", name}, {"description", description}});
}

// Rewrites one house's row of LotZoning.iff; false when the table does not list it.
bool WriteZoning(const std::string& userPath, const IffFile& file, const IffChunk& chunk, int house, int type) {
    const auto table = StringTable::Read(file, chunk);
    const auto list = table.ForLanguage(1);
    int index = -1;
    for (std::size_t i = 0; i < list.size() && index < 0; i++) {
        const auto parts = Base::Split(list[i], ',');
        if (Base::Trim(parts[0]) == std::to_string(house)) index = static_cast<int>(i);
    }
    if (index < 0) return false;
    const auto value = std::to_string(house) + ", " + (type == 1 ? "community" : "residential");
    const auto updated = file.WithChunkDataResized(ResourceType::Str, 1, Base::ReadOnlyMemory(table.WriteWithValue(index + 1, value, 1)));
    WriteReplace(Base::Path::Combine(userPath, "LotZoning.iff"), updated);
    Neighborhoods::ForgetZoning();
    return true;
}

Json Rezone(const std::string& userPath, const std::string& game, int house, int type, std::uint8_t) {
    if (type != 0 && type != 1) throw Base::ArgumentException("Zoning type must be 0 (residential) or 1 (community)");
    const auto zoning = NeighborhoodExport::ReadZoningDictionary(userPath, game);
    if (!HasZoning(zoning, house)) throw Base::InvalidOperationException("The lot has no zoning record");
    const auto ngh = IffFile::Open(RequireNeighborhood(userPath, game));
    if (FindFamilyForHouse(ngh, house)) throw Base::InvalidOperationException("Evict the family before rezoning its lot");
    if (!NeighborhoodEdits::IsBulldozed(userPath, house, game))
        throw Base::InvalidOperationException("Bulldoze the lot before rezoning it");

    const auto file = IffFile::Open(RequireUserFile(userPath, game, "LotZoning.iff", "LotZoning.iff not found"));
    const auto* chunk = file.Find(ResourceType::Str, 1);
    if (chunk == nullptr) throw Base::InvalidDataException("LotZoning.iff has no zoning table");
    if (!WriteZoning(userPath, file, *chunk, house, type))
        throw Base::InvalidOperationException("The lot is missing from the zoning table");
    return Json::Object({{"rezoned", house}, {"type", type}});
}

void ForceLotZoning(const std::string& userPath, const std::string& game, int house, int type) {
    const auto path = NeighborhoodExport::ResolveUserFile(userPath, game, "LotZoning.iff");
    if (!path) return;
    const auto file = IffFile::Open(*path);
    if (const auto* chunk = file.Find(ResourceType::Str, 1)) WriteZoning(userPath, file, *chunk, house, type);
}

bool LeavesOnEvict(XObject* entity) {
    if (((*entity)[ObjectData::MovementFlags] & 0x10) != 0) return false;
    if (dynamic_cast<XPerson*>(entity) != nullptr) return true;
    return entity->Definition.at(static_cast<std::size_t>(ObjdField::BuildModeType)) == 0;
}

Base::Bytes WriteFamilyWithFlags(const Family& family, std::uint16_t chunkId, std::uint32_t flags) {
    auto bytes = family.Write(chunkId);
    const std::span<std::uint8_t> at = std::span(bytes).subspan(32, 4);
    if (!bytes.empty() && bytes[0] != 0) Base::BinaryPrimitives::WriteUInt32BigEndian(at, flags);
    else Base::BinaryPrimitives::WriteUInt32LittleEndian(at, flags);
    return bytes;
}

std::shared_ptr<const IffFile> ZeroSimiFunds(const std::shared_ptr<const IffFile>& lot) {
    const auto simiType = ResourceType::Parse("SIMI");
    const auto* chunk = lot->Find(simiType, 1);
    if (chunk == nullptr) return lot;
    const auto simi = SimulationState::Read(*lot, *chunk);
    if (simi.Version() <= 1) return lot;
    const int globalCount = simi.Version() < 0x12 ? 0x10 : simi.Version() < 0x41 ? 0x20 : 0x40;
    const std::size_t offset = 12 + globalCount * 2 + (simi.Version() < 0x12 ? 4 : 0) + 6;
    const auto data = chunk->Data();
    Base::Bytes bytes(data.Span().begin(), data.Span().end());
    if (bytes.size() < offset + 4) return lot;
    std::fill(bytes.begin() + offset, bytes.begin() + offset + 4, std::uint8_t{0});
    return std::make_shared<const IffFile>(lot->WithChunkData(simiType, 1, bytes));
}

void TryClearDescriptionChunk(const std::string& sourcePath, const std::string& targetPath, std::uint16_t chunkId,
                              std::uint8_t language) {
    try {
        const auto file = IffFile::Open(Base::FileExists(targetPath) ? targetPath : sourcePath);
        const auto* chunk = file.Find(ResourceType::Str, chunkId);
        if (chunk == nullptr) return;
        const auto table = StringTable::Read(file, *chunk);
        const auto has = [](const StringTable& t, std::uint8_t l) {
            return std::count_if(t.Entries().begin(), t.Entries().end(), [l](const auto& e) { return e.Language == l; });
        };
        const std::uint8_t lang = has(table, language) ? language
                                  : has(table, 1)      ? std::uint8_t{1}
                                  : table.Entries().empty() ? language
                                                            : static_cast<std::uint8_t>(table.Entries().front().Language);
        if (has(table, lang) < 1) return;
        auto updated = file.WithChunkDataResized(ResourceType::Str, chunkId, Base::ReadOnlyMemory(table.WriteWithValue(1, "", lang)));
        const auto table2 = StringTable::Read(updated, *updated.Find(ResourceType::Str, chunkId));
        if (has(table2, lang) >= 2)
            updated = updated.WithChunkDataResized(ResourceType::Str, chunkId,
                                                   Base::ReadOnlyMemory(table2.WriteWithValue(2, "", lang)));
        if (const auto directory = Base::Path::GetDirectoryName(targetPath)) Base::CreateDirectory(*directory);
        WriteReplace(targetPath, updated);
    } catch (const std::exception&) {
    }
}

void ClearLotDescriptionStrings(const std::string& userPath, const std::string& game, int house, std::uint8_t language) {
    const auto chunkId = CheckedUInt16(house + 2000);
    std::vector<std::string> fileNames = {"NeighborhoodDesc.iff", "Desc.iff"};
    if (house >= 21 && house <= 31) fileNames.insert(fileNames.begin(), "DTDesc.iff");
    else if (house >= 40 && house <= 49) fileNames.insert(fileNames.begin(), "VIDesc.iff");
    else if (house >= 81 && house <= 89) fileNames.insert(fileNames.begin(), "STDesc.iff");
    else if (house >= 90 && house <= 99) fileNames.insert(fileNames.begin(), "MTDesc.iff");

    for (const auto& fileName : fileNames) {
        const auto houses = NeighborhoodExport::ResolveUserFile(userPath, game, Base::Path::Combine("Houses", fileName));
        if (houses) {
            const auto target = Base::Path::Combine(Base::Path::Combine(userPath, "Houses"), Base::Path::GetFileName(*houses));
            TryClearDescriptionChunk(*houses, target, chunkId, language);
        }
        if (const auto direct = NeighborhoodExport::ResolveUserFile(userPath, game, fileName))
            TryClearDescriptionChunk(*direct, Base::Path::Combine(userPath, Base::Path::GetFileName(*direct)), chunkId, language);
    }
}

void RemoveEntity(SimulationWorld& world, XObject* entity) {
    XObject* master = entity->MultiTileMasterId != 0 ? world.ObjectById(entity->MultiTileMasterId) : nullptr;
    if (master != nullptr) world.RemoveCreatedObjectGroup(master);
    else world.Remove(entity->Id);
}

std::vector<std::int16_t> Ids(const SimulationWorld& world) {
    std::vector<std::int16_t> ids;
    for (const XObject* item : world.WalkOrder) ids.push_back(item->Id);
    return ids;
}

void ClearBudgetDays(SimulationWorld& world) {
    const auto& simi = world.SavedSimulationState;
    if (!simi || simi->BudgetDays().empty()) return;
    const std::vector<BudgetDay> cleared(simi->BudgetDays().size(), BudgetDay{true, std::vector<std::int32_t>(8)});
    world.ReplaceSavedBudgetDays(cleared);
}

std::shared_ptr<const IffFile> WriteSavedLot(SimulationWorld& world, const IffFile& lot) {
    const auto withObjects = world.WriteSavedLotObjectsTo(lot).Lot;
    return ZeroSimiFunds(world.WriteSavedSimulationStateTo(*withObjects));
}

struct RemovedNeighbors {
    std::set<std::int16_t> Ids;
    void DropRelationships(std::vector<Neighbor>& entries) const {
        if (Ids.empty()) return;
        for (auto& entry : entries) {
            Neighbor::RelationshipMap kept;
            for (const auto& [key, values] : entry.Relationships)
                if (!Ids.contains(static_cast<std::int16_t>(key))) kept.Set(key, values);
            entry.Relationships = std::move(kept);
        }
    }
};

// Queues the character file of a removed neighbor when it lives in the profile.
void StageCharacterDelete(const ObjectRegistry& registry, std::uint32_t guid, const std::string& charDir,
                          std::vector<std::string>& deletes) {
    const auto entry = registry.Find(guid);
    if (!entry || entry->Scan != SimsEngine::Content::ObjectScan::People) return;
    const auto path = Base::GetFullPath(entry->Source);
    if (path.size() >= charDir.size() && Base::EqualsOrdinalIgnoreCase(std::string_view(path).substr(0, charDir.size()), charDir))
        deletes.push_back(path);
}

std::string CharacterRoot(const std::string& userPath) {
    return Base::GetFullPath(Base::Path::Combine(userPath, "Characters")) + "/";
}

Json Delete(const std::string& userPath, const std::string& game, int familyId) {
    auto ngh = IffFile::Open(RequireNeighborhood(userPath, game));
    const auto famiType = ResourceType::Parse("FAMI");
    const auto* famiChunk = ngh.Find(famiType, CheckedUInt16(familyId));
    if (famiChunk == nullptr) throw Base::ArgumentException("The family does not exist");
    const std::uint16_t famiId = famiChunk->Id;
    const auto family = Family::Read(ngh, *famiChunk);
    if (family.HouseNumber() != 0) throw Base::InvalidOperationException("Evict a family before deleting it");
    const auto others = ReadFamilies(ngh, famiId);

    std::vector<std::string> stagedDeletes;
    const auto nbrsChunks = ngh.OfType(ResourceType::Parse("NBRS"));
    if (!nbrsChunks.empty()) {
        const IffChunk& nbrsChunk = *nbrsChunks.front();
        const auto nbrs = Neighbors::ReadRecoveringSupportedPrefix(ngh, nbrsChunk);
        if (nbrs.IsComplete()) {
            auto entries = nbrs.Entries();
            RemovedNeighbors removed;
            const auto charDir = CharacterRoot(userPath);
            const auto registry = ObjectRegistry::Scan(game, Base::Path::Combine(userPath, "Characters"));
            for (const auto guid : family.Members()) {
                const auto found = std::find_if(entries.begin(), entries.end(), [guid](const Neighbor& e) { return e.Guid == guid; });
                if (found == entries.end()) continue;
                if (found->PersonData && found->PersonData->size() > 61) (*found->PersonData)[61] = 0;
                if (std::any_of(others.begin(), others.end(),
                                [guid](const auto& other) { return Contains(other.second.Members(), guid); }))
                    continue;
                removed.Ids.insert(found->NeighborId);
                entries.erase(found);
                StageCharacterDelete(*registry, guid, charDir, stagedDeletes);
            }
            removed.DropRelationships(entries);
            const bool swap = nbrsChunk.Data().Span()[0] != 0;
            const std::uint16_t nbrsId = nbrsChunk.Id;
            ngh = ngh.WithChunkDataResized(ResourceType::Parse("NBRS"), nbrsId,
                                           Base::ReadOnlyMemory(nbrs.WithEntries(std::move(entries)).WriteChunkData(swap)));
        }
    }

    ngh = ngh.WithoutChunk(ResourceType::Parse("FAMs"), famiId).WithoutChunk(famiType, famiId);
    const auto bytes = ngh.Bytes();
    AtomicSaveCommitter::Commit(userPath, {{Base::Path::Combine(userPath, "Neighborhood.iff"), bytes.Span()}}, stagedDeletes);
    return Json::Object({{"deleted", familyId}});
}

struct ParsedMember {
    std::int16_t OldId = 0;
    std::string Name, Bio;
    const IffChunk* BodyChunk = nullptr;
    std::optional<StringTable> BodyTable;
    const IffChunk* CtssChunk = nullptr;
    std::optional<Neighbor> Record;
    bool IsPet = false, IsDog = false, IsChild = false, IsFemale = false;
    std::string Skin;
};

struct ParsedFam {
    std::shared_ptr<const IffFile> Iff;
    std::optional<Family> FamilyRecord;
    const IffChunk* FamsChunk = nullptr;
    std::string FamilyName;
    std::vector<ParsedMember> Members;
    std::vector<std::int16_t> OldIds;
    Base::Dictionary<std::int16_t, std::vector<NeighborhoodData::InventoryItem>> Inventories;
};

ParsedFam ParseFam(const std::string& path, std::uint8_t language) {
    if (Base::ReadFileStamp(path).Length > MaximumFamFileSize) throw Base::InvalidDataException("The family file is too large");
    ParsedFam fam;
    fam.Iff = Open(path);
    const IffFile& iff = *fam.Iff;
    const auto famiChunks = iff.OfType(ResourceType::Parse("FAMI"));
    if (famiChunks.empty()) throw Base::InvalidDataException("The file has no family record");
    const IffChunk* famiChunk = famiChunks.front();
    for (const auto* chunk : famiChunks) {
        if (chunk->Id != 0) {
            famiChunk = chunk;
            break;
        }
    }
    fam.FamilyRecord = Family::Read(iff, *famiChunk);

    const auto famsType = ResourceType::Parse("FAMs");
    fam.FamsChunk = iff.Find(famsType, famiChunk->Id);
    if (fam.FamsChunk == nullptr) {
        const auto all = iff.OfType(famsType);
        if (!all.empty()) fam.FamsChunk = all.front();
    }
    if (fam.FamsChunk != nullptr) fam.FamilyName = StringTable::Read(iff, *fam.FamsChunk).GetString(0, language);
    if (fam.FamilyName.empty()) fam.FamilyName = fam.FamilyRecord->Name().value_or("");
    if (fam.FamilyName.empty()) fam.FamilyName = Base::Path::GetFileNameWithoutExtension(path);

    const auto expiChunks = iff.OfType(ResourceType::Parse("EXPi"));
    if (expiChunks.empty()) throw Base::InvalidDataException("The file lists no Sims");
    const auto expiData = expiChunks.front()->Data();
    const auto expi = expiData.Span();
    if (expi.size() < 14) throw Base::InvalidDataException("The family's Sim list is truncated");
    for (std::size_t offset = 14; offset + 2 <= expi.size() && fam.OldIds.size() < 8; offset += 2) {
        const auto id = Base::BinaryPrimitives::ReadInt16LittleEndian(expi.subspan(offset));
        if (id == 0) break;
        fam.OldIds.push_back(id);
    }
    if (fam.OldIds.empty()) throw Base::InvalidDataException("The family has no Sims");

    const auto nbrsChunks = iff.OfType(ResourceType::Parse("NBRS"));
    std::vector<Neighbor> neighbors;
    if (!nbrsChunks.empty()) neighbors = Neighbors::ReadRecoveringSupportedPrefix(iff, *nbrsChunks.front()).Entries();

    for (const auto oldId : fam.OldIds) {
        ParsedMember member;
        member.OldId = oldId;
        member.BodyChunk = iff.Find(ResourceType::Parse("uChr"), static_cast<std::uint16_t>(oldId));
        if (member.BodyChunk == nullptr)
            throw Base::InvalidDataException("Sim " + std::to_string(oldId) + " has no body strings");
        member.BodyTable = StringTable::Read(iff, *member.BodyChunk);
        member.CtssChunk = iff.Find(ResourceType::Ctss, static_cast<std::uint16_t>(oldId));
        if (member.CtssChunk == nullptr) member.CtssChunk = iff.Find(ResourceType::Ctss, static_cast<std::uint16_t>(oldId + 2000));
        std::optional<StringTable> ctss;
        if (member.CtssChunk != nullptr) ctss = StringTable::Read(iff, *member.CtssChunk);
        for (const auto& n : neighbors) {
            if (n.NeighborId == oldId) {
                member.Record = n;
                break;
            }
        }
        if (ctss) member.Name = ctss->GetString(0, language);
        if (member.Name.empty() && member.Record) member.Name = member.Record->Name.value_or("");
        if (ctss) member.Bio = ctss->GetString(1, language);

        const auto field = [&](int index) { return Lower(Base::Trim(member.BodyTable->GetString(index, 1))); };
        const auto age = field(0);
        member.IsPet = age == "kat" || age == "dog" || age == "cat";
        member.IsDog = age == "dog";
        member.IsChild = age == "child";
        const auto gender = field(12);
        member.IsFemale = member.IsPet ? gender.ends_with("female") : !gender.starts_with("m");
        const auto skin = field(14);
        member.Skin = skin == "lgt" || skin == "med" || skin == "drk" ? skin : "lgt";
        fam.Members.push_back(std::move(member));
    }

    for (const auto* chunk : iff.OfType(ResourceType::Parse("FINV"))) {
        const auto memory = chunk->Data();
        const auto data = memory.Span();
        const auto id = std::to_string(chunk->Id);
        if (data.size() < 6) throw Base::InvalidDataException("Sim inventory " + id + " is truncated");
        const auto owner = Base::BinaryPrimitives::ReadInt16LittleEndian(data);
        const auto count = Base::BinaryPrimitives::ReadInt32LittleEndian(data.subspan(2));
        if (count < 0 || count > 65536 || data.size() < 6 + static_cast<std::size_t>(count) * 12)
            throw Base::InvalidDataException("Sim inventory " + id + " has an invalid token vector");
        std::vector<NeighborhoodData::InventoryItem> tokens;
        for (int i = 0; i < count; i++) {
            const auto token = data.subspan(6 + i * 12, 12);
            tokens.push_back({Base::BinaryPrimitives::ReadInt32LittleEndian(token), Base::BinaryPrimitives::ReadUInt32LittleEndian(token.subspan(4)),
                              Base::BinaryPrimitives::ReadUInt16LittleEndian(token.subspan(8))});
        }
        if (owner != 0) fam.Inventories.Set(owner, std::move(tokens));
    }
    return fam;
}

std::shared_ptr<const IffFile> ResolveTemplateCharacterIff(const std::string& userPath, const std::string& game,
                                                           const std::string& charDir, const ObjectRegistry& registry,
                                                           std::uint32_t templateGuid, bool isPet) {
    if (isPet) {
        if (const auto entry = registry.Find(templateGuid)) return entry->File;
    }
    const auto join = [](std::string path, std::initializer_list<const char*> parts) {
        for (const auto* part : parts) path = Base::Path::Combine(path, part);
        return path;
    };
    for (const auto& candidate : {join(userPath, {"Characters", "User00000.iff"}),
                                  join(game, {"UserData", "Characters", "User00000.iff"}),
                                  join(game, {"TemplateUserData", "Characters", "User00000.iff"}),
                                  join(game, {"TemplateUserData", "UserData", "Characters", "User00000.iff"})}) {
        if (Base::FileExists(candidate)) return Open(candidate);
    }
    if (const auto entry = registry.Find(templateGuid)) return entry->File;
    if (Base::Directory::Exists(charDir)) {
        std::vector<std::string> files;
        for (const auto& file : Base::Directory::EnumerateFiles(charDir)) {
            const auto name = Base::Path::GetFileName(file);
            if (name.starts_with("User") && name.ends_with(".iff")) files.push_back(file);
        }
        std::optional<std::string> chosen;
        if (!isPet) {
            for (const auto& file : files) {
                try {
                    const auto iff = IffFile::Open(file);
                    const auto objds = iff.OfType(ResourceType::Objd);
                    if (objds.empty()) continue;
                    const auto bodyId = Objd::Read(iff, *objds.front())[ObjdField::BodyStringsId];
                    const auto* strings = bodyId == 0 ? nullptr : iff.Find(ResourceType::Str, bodyId);
                    if (strings != nullptr) {
                        const auto list = StringTable::Read(iff, *strings).ForLanguage(1);
                        const auto mode = list.size() > 12 ? Lower(Base::Trim(list[12])) : std::string();
                        if (mode.starts_with("dog") || mode.starts_with("cat")) continue;
                    }
                    chosen = file;
                    break;
                } catch (const std::exception&) {
                }
            }
        }
        if (!chosen && !files.empty()) chosen = files.front();
        if (chosen) return Open(*chosen);
    }
    throw Base::FileNotFoundException("Cannot find character template to clone in " + userPath + " or " + game + ".");
}

std::unique_ptr<XPerson> CreateImportPreviewPerson(const ParsedMember& member) {
    const auto pair = [](const std::string& value) -> PersonCharacter::Pair {
        const auto semicolon = value.find(';');
        const std::string_view trimmed = Base::Trim(std::string_view(value).substr(0, semicolon));
        const auto separator = trimmed.find(',');
        if (separator == std::string_view::npos) return {std::string(trimmed), ""};
        std::string mesh(Base::Trim(trimmed.substr(0, separator)));
        const std::string texture(Base::Trim(trimmed.substr(separator + 1)));
        const auto lower = Lower(mesh);
        if (!mesh.empty() && !lower.ends_with(".apr") && lower != "none") mesh += ".apr";
        return {mesh, texture};
    };

    std::vector<PersonCharacter::Pair> parts(5);
    parts[0] = pair(member.BodyTable->GetString(1, 1));
    if (!member.IsPet) {
        const std::string hand = member.IsChild ? "u" : member.IsFemale ? "f" : "m";
        const auto texture = "huao" + member.Skin;
        parts[2] = {"h" + hand + "lo.apr", texture};
        parts[3] = {"h" + hand + "ro.apr", texture};
        parts[4] = pair(member.BodyTable->GetString(2, 1));
    }

    PersonCharacter character;
    character.Parts = std::move(parts);
    character.Names = {"", "", ""};
    character.Value0x190 = 3;
    character.Values = std::vector<float>(9);
    auto person = std::make_unique<XPerson>(1, std::vector<std::int16_t>(XObject::DefinitionCount));
    person->SavedCharacter = std::move(character);
    person->Position = ObjectPosition{64 * 16, 64 * 16, 1};
    (*person)[PersonData::PersonAge] = static_cast<std::int16_t>(member.IsChild ? 9 : 27);
    (*person)[ObjectData::Direction] = 3;
    person->AnimatorBodyStringMode = static_cast<std::int16_t>(
        member.IsPet ? (member.IsDog ? (member.IsFemale ? 3 : 2) : (member.IsFemale ? 5 : 4)) : (member.IsFemale ? 1 : 0));
    return person;
}

bool IsFamilyChunk(const IffChunk& chunk, const std::set<std::int16_t>& oldIds) {
    static const std::set<std::string> familyTypes = {"FAMI", "FAMs", "EXPi", "uChr", "NBRS", "CTSS", "FINV", "XXXX"};
    const auto type = chunk.Type.ToString();
    return familyTypes.contains(type) || (type == "BMP_" && oldIds.contains(static_cast<std::int16_t>(chunk.Id)));
}

void Append(Base::Bytes& out, Base::ByteSpan bytes) { out.insert(out.end(), bytes.begin(), bytes.end()); }

Base::Bytes ExtractLotIffBytes(const IffFile& iff, const std::vector<std::int16_t>& oldIds, const ObjectTypeTable::GuidTable& guidTable) {
    const std::set<std::int16_t> oldIdSet(oldIds.begin(), oldIds.end());
    const auto gtabType = ResourceType::Parse("Gtab");
    std::optional<Base::Bytes> gtab;
    if (!guidTable.empty()) gtab = ObjectTypeTable::WriteGuidTable(false, guidTable);
    try {
        auto lot = iff;
        for (const auto& chunk : iff.Chunks())
            if (IsFamilyChunk(chunk, oldIdSet)) lot = lot.WithoutChunk(chunk.Type, chunk.Id);
        if (gtab) lot = lot.WithAddedOrReplacedChunk(gtabType, 1, Base::ReadOnlyMemory(Base::Bytes(*gtab)));
        const auto bytes = lot.Bytes();
        return Base::Bytes(bytes.Span().begin(), bytes.Span().end());
    } catch (const ResourceFormatException&) {
        const auto whole = iff.Bytes();
        Base::Bytes out(whole.Span().begin(), whole.Span().begin() + IffFile::HeaderSize);
        Base::BinaryPrimitives::WriteUInt32BigEndian(std::span(out).subspan(60, 4), 0);
        const auto header = [&](std::uint32_t code, std::size_t length, std::uint16_t id, std::uint16_t flags, const std::string& label) {
            Base::Bytes head(IffFile::ChunkHeaderSize);
            Base::BinaryPrimitives::WriteUInt32BigEndian(std::span(head), code);
            Base::BinaryPrimitives::WriteUInt32BigEndian(std::span(head).subspan(4), static_cast<std::uint32_t>(IffFile::ChunkHeaderSize + length));
            Base::BinaryPrimitives::WriteUInt16BigEndian(std::span(head).subspan(8), id);
            Base::BinaryPrimitives::WriteUInt16BigEndian(std::span(head).subspan(10), flags);
            const auto text = Base::Encoding::Latin1().GetBytes(label);
            std::copy_n(text.begin(), std::min<std::size_t>(text.size(), 64), head.begin() + 12);
            Append(out, head);
        };
        for (const auto& chunk : iff.Chunks()) {
            if (chunk.Type == ResourceType::Rsmp) continue;
            if (gtab && chunk.Id == 1 && chunk.Type.ToString() == "Gtab") continue;
            if (IsFamilyChunk(chunk, oldIdSet)) continue;
            const auto data = chunk.Data();
            header(chunk.Type.Code, data.Span().size(), chunk.Id, chunk.Flags, chunk.Label);
            Append(out, data.Span());
        }
        if (gtab) {
            header(gtabType.Code, gtab->size(), 1, 0, "");
            Append(out, *gtab);
        }
        return out;
    }
}

Base::Bytes UpdateNgbhChunk(Base::Bytes ngbh, std::int16_t house, bool isTutorialLot,
                            const Base::Dictionary<std::int16_t, std::int16_t>& newIds,
                            const Base::Dictionary<std::int16_t, std::vector<NeighborhoodData::InventoryItem>>& imported) {
    if (ngbh.size() < 16 || ngbh[0] != 0) return ngbh;
    const std::span<std::uint8_t> bytes(ngbh);
    const auto version = Base::BinaryPrimitives::ReadInt32LittleEndian(bytes.subspan(4));
    if (version >= 0x14 && ngbh.size() >= 44 && house > 0) {
        // NGBH offsets 12 and 14 are NeighborhoodData[0] (tutorial house) and [1] (tutorial progress).
        const auto tutorialHouse = Base::BinaryPrimitives::ReadInt16LittleEndian(bytes.subspan(12));
        if (isTutorialLot) {
            Base::BinaryPrimitives::WriteInt16LittleEndian(bytes.subspan(12, 2), house);
            Base::BinaryPrimitives::WriteInt16LittleEndian(bytes.subspan(14, 2), 0);
        } else if (tutorialHouse == house) {
            Base::BinaryPrimitives::WriteInt16LittleEndian(bytes.subspan(12, 2), 0);
        }
    }

    Base::Dictionary<std::int16_t, std::vector<NeighborhoodData::InventoryItem>> remapped;
    for (const auto& [oldId, newId] : newIds)
        if (const auto* items = imported.Find(oldId)) remapped.Set(newId, *items);
    if (remapped.Count() == 0 || version < 0x40 || ngbh.size() < 48) return ngbh;

    std::size_t cursor = 44;
    const auto entryCount = Base::BinaryPrimitives::ReadInt32LittleEndian(bytes.subspan(cursor));
    if (entryCount < 0 || entryCount > 65536) return ngbh;
    cursor += 4;
    using Slot = std::optional<std::pair<std::int16_t, std::vector<NeighborhoodData::InventoryItem>>>;
    std::vector<Slot> existing;
    for (int i = 0; i < entryCount; i++) {
        if (cursor + 4 > ngbh.size()) return ngbh;
        const auto present = Base::BinaryPrimitives::ReadInt32LittleEndian(bytes.subspan(cursor));
        cursor += 4;
        if (present == 0) {
            existing.emplace_back();
            continue;
        }
        if (cursor + 6 > ngbh.size()) return ngbh;
        const auto neighborId = Base::BinaryPrimitives::ReadInt16LittleEndian(bytes.subspan(cursor));
        const auto itemCount = Base::BinaryPrimitives::ReadInt32LittleEndian(bytes.subspan(cursor + 2));
        cursor += 6;
        if (itemCount < 0 || itemCount > 65536 || cursor + static_cast<std::size_t>(itemCount) * 10 > ngbh.size()) return ngbh;
        std::vector<NeighborhoodData::InventoryItem> items;
        for (int j = 0; j < itemCount; j++) {
            const auto item = bytes.subspan(cursor + j * 10, 10);
            items.push_back({Base::BinaryPrimitives::ReadInt32LittleEndian(item), Base::BinaryPrimitives::ReadUInt32LittleEndian(item.subspan(4)),
                             Base::BinaryPrimitives::ReadUInt16LittleEndian(item.subspan(8))});
        }
        cursor += static_cast<std::size_t>(itemCount) * 10;
        existing.emplace_back(std::pair{neighborId, std::move(items)});
    }

    for (const auto& [newId, items] : remapped) {
        const auto found = std::find_if(existing.begin(), existing.end(), [&](const Slot& e) { return e && e->first == newId; });
        if (found != existing.end()) *found = std::pair{newId, items};
        else existing.emplace_back(std::pair{newId, items});
    }

    Base::Bytes out(ngbh.begin(), ngbh.begin() + 44);
    const auto put = [&out](std::uint64_t value, int size) {
        for (int i = 0; i < size; i++) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
    };
    put(existing.size(), 4);
    for (const auto& entry : existing) {
        if (!entry) {
            put(0, 4);
            continue;
        }
        put(1, 4);
        put(static_cast<std::uint16_t>(entry->first), 2);
        put(entry->second.size(), 4);
        for (const auto& item : entry->second) {
            put(static_cast<std::uint32_t>(item.Type), 4);
            put(item.GUID, 4);
            put(item.Count, 2);
        }
    }
    if (cursor < ngbh.size()) out.insert(out.end(), ngbh.begin() + cursor, ngbh.end());
    return out;
}

// A string-table chunk (format -3) with one value per entry.
Base::Bytes BuildStringChunk(const std::vector<std::string>& values, std::uint8_t language) {
    const auto& encoding = ResourceReader::EncodingForLanguage(language);
    Base::Bytes out = {0xFD, 0xFF, static_cast<std::uint8_t>(values.size()), 0};
    for (const auto& value : values) {
        out.push_back(language);
        Append(out, encoding.GetBytes(value));
        out.push_back(0);
        out.push_back(0);
    }
    return out;
}

Json Strings(const std::vector<std::string>& values) {
    auto array = Json::Array();
    for (const auto& value : values) array.Add(value);
    return array;
}

std::uint32_t NewGuidCandidate() {
    static std::mt19937 random{std::random_device{}()};
    const auto ticks = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    return (static_cast<std::uint32_t>(ticks) << 16) ^ (random() & 0xffffu);
}

Base::ReadOnlyMemory Copy(const Base::ReadOnlyMemory& data) {
    return Base::ReadOnlyMemory(Base::Bytes(data.Span().begin(), data.Span().end()));
}

}  // namespace

Json NeighborhoodEdits::Apply(const std::string& edit, const std::string& game, const std::string& profile, std::uint8_t language,
                              int mapMode) {
    const auto userPath = Neighborhoods::UserData(profile);
    const auto parts = Base::Split(edit, ':');
    const auto value = parts.size() >= 2 ? Base::TryParseInt32(parts[1]) : std::nullopt;
    if (!value)
        throw Base::ArgumentException(
            "Neighborhood edits look like evict:HOUSE, delete:FAMILY, bulldoze:HOUSE, import:INDEX, rezone:HOUSE:TYPE or "
            "description:HOUSE:NAME_BASE64:TEXT_BASE64");
    const auto decode = [](std::string_view text) {
        try {
            return Base::Encoding::UTF8().GetString(Base::FromBase64(text));
        } catch (const Base::FormatException&) {
            throw Base::ArgumentException("Lot description text is not valid base64");
        }
    };
    const auto third = parts.size() >= 3 ? Base::TryParseInt32(parts[2]) : std::nullopt;
    const auto& kind = parts[0];
    if (kind == "rezone" && parts.size() == 3 && third) return Rezone(userPath, game, *value, *third, language);
    if ((kind == "movein" || kind == "moveIn") && parts.size() == 3 && third) return MoveIn(userPath, game, *value, *third, language);
    if (kind == "description") {
        if (parts.size() == 4 && mapMode == 1) {
            const auto name = decode(parts[2]);
            return SetLotDescription(userPath, game, *value, name, decode(parts[3]), language);
        }
        throw Base::InvalidOperationException("Lot descriptions can only be edited from the home neighborhood map");
    }
    if (kind == "evict") return Evict(userPath, game, *value, language);
    if (kind == "delete") return Delete(userPath, game, *value);
    if (kind == "bulldoze") return Bulldoze(userPath, game, *value, language);
    if (kind == "import") return ImportCandidate(userPath, profile, game, *value, language);
    throw Base::ArgumentException("Unknown neighborhood edit");
}

bool NeighborhoodEdits::IsBulldozed(const std::string& userPath, int house, const std::optional<std::string>& gameRoot) {
    const auto target = NeighborhoodExport::ResolveUserFile(userPath, gameRoot, HousePath(house));
    if (!target) return false;
    try {
        const auto lot = IffFile::Open(*target);
        const auto* simiChunk = lot.Find(ResourceType::Parse("SIMI"), 1);
        if (simiChunk == nullptr) return false;
        const auto simi = SimulationState::Read(lot, *simiChunk);
        if (simi.Field0xA4() == 0 && simi.Field0xA0() == 0) return true;
        const auto tiles = LotTiles::Read(lot);
        for (int level = 1; level <= 2; level++) {
            auto walls = LotWalls::Read(lot, level);
            const auto floors = LotFloors::Read(lot, level);
            for (int x = 0; x < LotWalls::Size; x++)
                for (int y = 0; y < LotWalls::Size; y++) {
                    if (!tiles.Buildable(x, y, level)) continue;
                    if (walls.At(x, y)[0] != 0 || floors.At(x, y) != 0) return false;
                }
        }
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

void NeighborhoodEdits::RunNamedTreeOnAllObjects(SimulationWorld& world, const std::string& treeName) {
    for (const auto id : Ids(world)) {
        XObject* item = world.ObjectById(id);
        if (item == nullptr || !item->TypeRecord) continue;
        const auto table = item->TypeRecord->BehaviorScope;
        const auto* scope = dynamic_cast<const SimsEngine::Content::BehaviorScope*>(table.get());
        if (scope == nullptr) continue;
        const auto treeId = scope->FindNamedTree(treeName);
        if (treeId == 0) continue;
        try {
            TreeRunner::RunWithParameters(world, item, table, treeId, 0, {});
        } catch (const SimulationException&) {
        }
    }
    if (!world.PendingRemovals.empty()) {
        std::vector<std::int16_t> ids;
        for (const auto id : world.PendingRemovals)
            if (std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
        for (const auto id : ids) world.KillObject(id);
        world.PendingRemovals.clear();
    }
}

Json NeighborhoodEdits::MoveIn(const std::string& userPath, const std::string& game, int house, int familyId, std::uint8_t) {
    const auto zoning = NeighborhoodExport::ReadZoningDictionary(userPath, game);
    if (const auto* zone = zoning.Find(static_cast<std::int16_t>(house)); zone != nullptr && *zone != 0)
        throw Base::InvalidOperationException("Only a residential lot can be moved into");
    auto ngh = IffFile::Open(RequireNeighborhood(userPath, game));
    if (FindFamilyForHouse(ngh, house)) throw Base::InvalidOperationException("Someone already lives on this lot");
    const auto famiType = ResourceType::Parse("FAMI");
    const auto* famiChunk = ngh.Find(famiType, CheckedUInt16(familyId));
    if (famiChunk == nullptr) throw Base::ArgumentException("The family does not exist");
    const std::uint16_t famiId = famiChunk->Id;
    const auto family = Family::Read(ngh, *famiChunk);
    if (family.HouseNumber() != 0) throw Base::InvalidOperationException("The family already lives in a house");

    int lotPrice = 0;
    if (const auto path = NeighborhoodExport::ResolveUserFile(userPath, game, HousePath(house))) {
        const auto lot = IffFile::Open(*path);
        if (const auto* simiChunk = lot.Find(ResourceType::Parse("SIMI"), 1)) {
            const auto simi = SimulationState::Read(lot, *simiChunk);
            lotPrice = std::max(0, simi.Field0x9C() + simi.Field0xA0() + static_cast<int>(simi.Field0xA4() * 0.7f));
        }
    }

    const int availableFunds = family.Budget() + family.Value();
    if (availableFunds < lotPrice) throw Base::InvalidOperationException("The family cannot afford this lot");

    const IffChunk* ngbhChunk = house >= 90 && house <= 92 ? ngh.Find(ResourceType::Parse("NGBH"), 1) : nullptr;
    if (ngbhChunk != nullptr) {
        const int required = house == 91 ? 150 : 100;
        const auto ngbhData = NeighborhoodData::Read(ngh, *ngbhChunk);
        const auto nbrsChunks = ngh.OfType(ResourceType::Parse("NBRS"));
        std::vector<Neighbor> neighbors;
        if (!nbrsChunks.empty()) neighbors = Neighbors::ReadRecoveringSupportedPrefix(ngh, *nbrsChunks.front()).Entries();
        NeighborhoodExport::NeighborsByGuid byGuid;
        for (const auto& n : neighbors)
            if (!byGuid.ContainsKey(n.Guid)) byGuid.Set(n.Guid, n);

        const bool tracked =
            ngbhData.Version() >= 0x40 &&
            (ngbhData.Inventories().Count() > 0 ||
             std::any_of(family.Members().begin(), family.Members().end(), [&](std::uint32_t g) {
                 const auto* n = byGuid.Find(g);
                 return n != nullptr && ngbhData.Inventories().ContainsKey(n->NeighborId);
             }));
        if (tracked) {
            if (NeighborhoodExport::GetMagicoinsForFamily(family, neighbors, &ngbhData) < required)
                throw Base::InvalidOperationException("The family does not have enough MagiCoins for this lot");

            auto inventories = ngbhData.Inventories();
            int remaining = required;
            for (const auto guid : family.Members()) {
                if (remaining <= 0) break;
                const auto* neighbor = byGuid.Find(guid);
                if (neighbor == nullptr) continue;
                const auto* stored = inventories.Find(neighbor->NeighborId);
                if (stored == nullptr) continue;
                auto items = *stored;
                for (std::size_t i = 0; i < items.size() && remaining > 0; i++) {
                    if (!NeighborhoodExport::IsMagiCoinItem(items[i])) continue;
                    const int deduct = std::min(remaining, static_cast<int>(items[i].Count));
                    const auto count = static_cast<std::uint16_t>(items[i].Count - deduct);
                    remaining -= deduct;
                    if (count == 0) {
                        items.erase(items.begin() + static_cast<std::ptrdiff_t>(i));
                        i--;
                    } else {
                        items[i].Count = count;
                    }
                }
                inventories.Set(neighbor->NeighborId, std::move(items));
            }
            const auto data = ngbhChunk->Data();
            const bool swap = !data.Span().empty() && data.Span()[0] != 0;
            const auto type = ngbhChunk->Type;
            const auto id = ngbhChunk->Id;
            ngh = ngh.WithChunkDataResized(
                type, id, Base::ReadOnlyMemory(ngbhData.WithInventories(std::move(inventories)).WriteChunkData(swap)));
        }
    }

    const auto updated = family.WithHouseNumber(house).WithBudget(availableFunds - lotPrice).WithValue(lotPrice);
    const auto flags = (static_cast<std::uint32_t>(family.Flags()) & ~8u) | 4u;
    ngh = ngh.WithAddedOrReplacedChunk(famiType, famiId, Base::ReadOnlyMemory(WriteFamilyWithFlags(updated, famiId, flags)));
    Base::CreateDirectory(userPath);
    WriteReplace(Base::Path::Combine(userPath, "Neighborhood.iff"), ngh);
    return Json::Object({{"movedIn", static_cast<int>(famiId)}, {"house", house}, {"budget", updated.Budget()},
                         {"value", updated.Value()}});
}

Json NeighborhoodEdits::Evict(const std::string& userPath, const std::string& game, int house, std::uint8_t language) {
    const auto zoning = NeighborhoodExport::ReadZoningDictionary(userPath, game);
    const auto* zone = zoning.Find(static_cast<std::int16_t>(house));
    if (zone == nullptr || *zone != 0) throw Base::InvalidOperationException("Only a residential lot can be evicted");
    auto ngh = IffFile::Open(RequireNeighborhood(userPath, game));
    const auto found = FindFamilyForHouse(ngh, house);
    if (!found) throw Base::InvalidOperationException("Nobody lives on this lot");
    const auto& [familyChunkId, family] = *found;
    if (family.Field0x13C() != 0) throw Base::InvalidOperationException("This family is on vacation");

    const auto lotPath = RequireUserFile(userPath, game, HousePath(house), "House" + TwoDigits(house) + ".iff not found");
    const auto lot = IffFile::Open(lotPath);
    const auto registry = ObjectRegistry::Scan(game, Base::Path::Combine(userPath, "Characters"));
    const auto library = GlobalLibrary::Open(game);
    const auto loaded = SavedLotObjectLoader::Load(lot, registry, *library, language);
    auto& world = *loaded;

    RunNamedTreeOnAllObjects(world, "evict lot");

    int removed = 0;
    for (const auto id : Ids(world)) {
        XObject* entity = world.ObjectById(id);
        if (entity == nullptr || !LeavesOnEvict(entity)) continue;
        RemoveEntity(world, entity);
        removed++;
    }

    world[SimulationGlobal::IsTutorialHouseNoYes] = 0;
    world[SimulationGlobal::DaysRunning] = 0;
    world.ReplaceSavedValuation(0, world.SavedSimulationState ? world.SavedSimulationState->Field0xA4() : 0);
    ClearBudgetDays(world);

    const auto savedLot = WriteSavedLot(world, lot);
    const auto houses = Base::Path::Combine(userPath, "Houses");
    Base::CreateDirectory(houses);
    const auto profileHousePath = Base::Path::Combine(houses, "House" + TwoDigits(house) + ".iff");
    WriteReplace(profileHousePath, *savedLot);
    const auto runtimePath = profileHousePath + ".runtime.json";
    if (Base::FileExists(runtimePath)) Base::DeleteFile(runtimePath);

    const auto updated = family.WithHouseNumber(0).WithBudget(family.Budget() + family.Value()).WithValue(0);
    const auto flags = (static_cast<std::uint32_t>(family.Flags()) & ~8u) | 4u;
    ngh = ngh.WithAddedOrReplacedChunk(ResourceType::Parse("FAMI"), familyChunkId,
                                       Base::ReadOnlyMemory(WriteFamilyWithFlags(updated, familyChunkId, flags)));
    WriteReplace(Base::Path::Combine(userPath, "Neighborhood.iff"), ngh);
    return Json::Object({{"evicted", static_cast<int>(familyChunkId)}, {"house", house}, {"removedObjects", removed}});
}

Json NeighborhoodEdits::Bulldoze(const std::string& userPath, const std::string& game, int house, std::uint8_t language) {
    const auto zoning = NeighborhoodExport::ReadZoningDictionary(userPath, game);
    if (!HasZoning(zoning, house)) throw Base::InvalidOperationException("The lot has no zoning record");
    auto ngh = IffFile::Open(RequireNeighborhood(userPath, game));
    if (FindFamilyForHouse(ngh, house)) throw Base::InvalidOperationException("Evict the family before bulldozing its house");

    const auto lotPath = RequireUserFile(userPath, game, HousePath(house), "House" + TwoDigits(house) + ".iff not found");
    auto lot = IffFile::Open(lotPath);
    const auto registry = ObjectRegistry::Scan(game, Base::Path::Combine(userPath, "Characters"));
    const auto library = GlobalLibrary::Open(game);
    const auto loaded = SavedLotObjectLoader::Load(lot, registry, *library, language);
    auto& world = *loaded;
    const auto tiles = LotTiles::Read(lot);

    world[SimulationGlobal::LotHasHouse] = 0;
    world[SimulationGlobal::LotSize] = 0;
    world[SimulationGlobal::IsTutorialHouseNoYes] = 0;
    world[SimulationGlobal::FilterFlagsForTransitScreen] = 0;
    world[SimulationGlobal::DaysRunning] = 0;
    world.ReplaceSavedValuation(0, 0);
    ClearBudgetDays(world);

    int deleted = 0;
    for (const auto id : Ids(world)) {
        XObject* entity = world.ObjectById(id);
        if (entity == nullptr) continue;
        const bool stays = ((*entity)[ObjectData::MovementFlags] & 0x10) != 0;
        const bool inWorld = entity->Position.X >= 0 && entity->Position.Y >= 0;
        const int tileX = entity->Position.X >> 4;
        const int tileY = entity->Position.Y >> 4;
        const bool buildable =
            tileX >= 0 && tileX < LotWalls::Size && tileY >= 0 && tileY < LotWalls::Size && tiles.Buildable(tileX, tileY, 1);
        if (!LeavesOnEvict(entity) && inWorld && (stays || !buildable)) continue;
        RemoveEntity(world, entity);
        deleted++;
    }

    const int builtStories = LotTiles::BuiltStories(lot, &world.WalkOrder);
    for (int level = 1; level <= builtStories; level++) {
        auto walls = LotWalls::Read(lot, level);
        auto floors = LotFloors::Read(lot, level);
        for (int x = 1; x < LotWalls::Size - 1; x++)
            for (int y = 1; y < LotWalls::Size - 1; y++) {
                if (!tiles.InsideLot(x, y) || (level == 1 && !tiles.Buildable(x, y, 1))) continue;
                const auto record = walls.At(x, y);
                std::fill(record.begin(), record.end(), std::uint8_t{0});
                floors.Set(x, y, 0);
            }
        if (level == 1) {
            for (int x = 0; x < LotWalls::Size; x++)
                for (int y = 0; y < LotWalls::Size; y++)
                    if (floors.At(x, y) > 65533) floors.Set(x, y, 0);
        }
        lot = floors.WriteTo(walls.WriteTo(lot));
    }
    lot = LotTiles::RefreshStructuralFlags(lot);

    const auto arryType = ResourceType::Parse("Arry");
    if (lot.Find(arryType, 9) != nullptr) {
        auto pool = LotPool::Read(lot);
        for (int x = 0; x < LotWalls::Size; x++)
            for (int y = 0; y < LotWalls::Size; y++) pool.RemovePool(x, y);
        auto walls = LotWalls::Read(lot, 1);
        pool.RebuildDeck(LotTiles::Read(lot), LotTerrain::Read(lot), walls);
        lot = pool.WriteTo(lot);
    }
    if (lot.Find(arryType, 10) != nullptr) {
        auto water = LotWater::Read(lot);
        for (int x = 0; x < LotWalls::Size; x++)
            for (int y = 0; y < LotWalls::Size; y++) water.ClearWater(x, y);
        lot = water.WriteTo(lot);
    }
    auto roof = LotRoof::Read(lot);
    if (roof.Present()) {
        roof.SetPitch(LotRoof::DefaultPitch);
        roof.SetStyle("");
        lot = roof.WriteTo(lot);
    }

    const auto savedLot = WriteSavedLot(world, lot);
    const auto profileHousePath =
        Base::Path::Combine(Base::Path::Combine(userPath, "Houses"), "House" + TwoDigits(house) + ".iff");
    const auto savedBytes = savedLot->Bytes();
    Base::ReadOnlyMemory neighborhoodBytes;
    std::vector<AtomicSaveCommitter::StagedWrite> writes = {{profileHousePath, savedBytes.Span()}};
    std::vector<std::string> deletes = {profileHousePath + ".runtime.json"};

    const auto nbrsChunks = ngh.OfType(ResourceType::Parse("NBRS"));
    if (!nbrsChunks.empty()) {
        const IffChunk& nbrsChunk = *nbrsChunks.front();
        const auto nbrs = Neighbors::ReadRecoveringSupportedPrefix(ngh, nbrsChunk);
        if (nbrs.IsComplete()) {
            const auto allFamilies = ReadFamilies(ngh);
            auto entries = nbrs.Entries();
            RemovedNeighbors removed;
            const auto charDir = CharacterRoot(userPath);
            for (int index = static_cast<int>(entries.size()) - 1; index >= 0; index--) {
                const auto entry = entries[index];
                if (!entry.PersonData || entry.PersonData->size() <= 67 || (*entry.PersonData)[67] != house) continue;
                if (std::any_of(allFamilies.begin(), allFamilies.end(),
                                [&](const auto& f) { return Contains(f.second.Members(), entry.Guid); }))
                    continue;
                removed.Ids.insert(entry.NeighborId);
                entries.erase(entries.begin() + index);
                StageCharacterDelete(*registry, entry.Guid, charDir, deletes);
            }
            if (!removed.Ids.empty()) {
                removed.DropRelationships(entries);
                const bool swap = nbrsChunk.Data().Span()[0] != 0;
                const std::uint16_t nbrsId = nbrsChunk.Id;
                ngh = ngh.WithChunkDataResized(ResourceType::Parse("NBRS"), nbrsId,
                                               Base::ReadOnlyMemory(nbrs.WithEntries(std::move(entries)).WriteChunkData(swap)));
                neighborhoodBytes = ngh.Bytes();
                writes.push_back({Base::Path::Combine(userPath, "Neighborhood.iff"), neighborhoodBytes.Span()});
            }
        }
    }

    AtomicSaveCommitter::Commit(userPath, writes, deletes);
    ClearLotDescriptionStrings(userPath, game, house, language);
    return Json::Object({{"bulldozed", house}, {"deletedObjects", deleted}});
}

std::pair<std::vector<NeighborhoodEdits::ImportCandidateEntry>, bool> NeighborhoodEdits::EnumerateImportCandidates(
    const std::string& userPath, const std::optional<std::string>& profile, const std::optional<std::string>& gameRoot,
    std::uint8_t language) {
    const bool hasProfile = profile && !profile->empty();
    const auto importUnder = [](const std::string& root) { return Base::Path::Combine(root, "Import"); };
    std::vector<std::string> candidates = {importUnder(userPath)};
    if (hasProfile) candidates.push_back(importUnder(Base::Path::Combine(*profile, "UserData")));
    if (!Base::Directory::Exists(userPath) &&
        (!hasProfile || !Base::Directory::Exists(Base::Path::Combine(*profile, "UserData"))) && gameRoot && !gameRoot->empty())
        candidates.push_back(importUnder(Base::Path::Combine(*gameRoot, "UserData")));

    std::vector<std::string> folders;
    for (const auto& candidate : candidates) {
        if (!Base::Directory::Exists(candidate)) continue;
        const auto full = Base::GetFullPath(candidate);
        if (std::none_of(folders.begin(), folders.end(),
                         [&](const std::string& f) { return Base::EqualsOrdinalIgnoreCase(f, full); }))
            folders.push_back(full);
    }
    std::pair<std::vector<ImportCandidateEntry>, bool> result{{}, false};
    std::vector<std::string> seen;
    for (const auto& folder : folders) {
        auto files = Base::Directory::EnumerateFiles(folder);
        std::stable_sort(files.begin(), files.end(), [](const std::string& a, const std::string& b) {
            return Base::CompareOrdinalIgnoreCase(Base::Path::GetFileName(a), Base::Path::GetFileName(b)) < 0;
        });
        for (const auto& file : files) {
            const auto extension = Lower(Base::Path::GetExtension(file));
            const bool family = extension == ".fam" || extension == ".rdt" || extension == ".cmt";
            if (family || extension == ".pub") result.second = true;
            if (!family) continue;
            const auto fileName = Base::Path::GetFileName(file);
            if (std::any_of(seen.begin(), seen.end(),
                            [&](const std::string& s) { return Base::EqualsOrdinalIgnoreCase(s, fileName); }))
                continue;
            seen.push_back(fileName);
            try {
                const auto parsed = ParseFam(file, language);
                ImportCandidateEntry entry{fileName, file, parsed.FamilyName, parsed.FamilyRecord->HouseNumber(), {}};
                for (const auto& member : parsed.Members) entry.Members.push_back(member.Name);
                result.first.push_back(std::move(entry));
            } catch (const Base::InvalidDataException&) {
            } catch (const Base::FormatException&) {
            } catch (const Base::IOException&) {
            } catch (const Base::ArgumentException&) {
            }
        }
    }
    return result;
}

Json NeighborhoodEdits::ImportCandidate(const std::string& userPath, const std::optional<std::string>& profile, const std::string& game,
                                        int index, std::uint8_t language) {
    const auto candidates = EnumerateImportCandidates(userPath, profile, game, language).first;
    if (index < 0 || index >= static_cast<int>(candidates.size()))
        throw Base::ArgumentException("There is no family to import at that position");
    RegistryPointer registry;
    return ImportFile(candidates[index].FullPath, userPath, game, registry, language);
}

std::optional<Json> NeighborhoodEdits::ImportTutorialIfPresent(const std::string& userPath, const std::string& game,
                                                               RegistryPointer& sharedRegistry, std::uint8_t language) {
    const auto importDir = Base::Path::Combine(userPath, "Import");
    std::optional<std::string> path;
    if (Base::Directory::Exists(importDir)) {
        for (const auto& file : Base::Directory::EnumerateFiles(importDir)) {
            if (Base::EqualsOrdinalIgnoreCase(Base::Path::GetFileName(file), "Tutorial.FAM")) {
                path = file;
                break;
            }
        }
    }
    if (!path) return std::nullopt;
    const auto failed = [](const std::exception& error) -> std::optional<Json> {
        std::fprintf(stderr, "SimsSimulation: Couldn't import the family: %s\n", error.what());
        return std::nullopt;
    };
    try {
        const int house = ParseFam(*path, language).FamilyRecord->HouseNumber();
        std::optional<std::int16_t> previousZone;
        if (house > 0 && house < 100) {
            const auto zoning = NeighborhoodExport::ReadZoningDictionary(userPath, game);
            if (const auto* zone = zoning.Find(static_cast<std::int16_t>(house)); zone != nullptr && *zone != 0) {
                previousZone = *zone;
                ForceLotZoning(userPath, game, house, 0);
            }
        }
        try {
            return ImportFile(*path, userPath, game, sharedRegistry, language);
        } catch (...) {
            if (previousZone) ForceLotZoning(userPath, game, house, *previousZone);
            throw;
        }
    } catch (const Base::InvalidDataException& error) {
        return failed(error);
    } catch (const Base::FormatException& error) {
        return failed(error);
    } catch (const Base::IOException& error) {
        return failed(error);
    } catch (const Base::InvalidOperationException& error) {
        return failed(error);
    } catch (const Base::ArgumentException& error) {
        return failed(error);
    }
}

std::optional<Json> NeighborhoodEdits::SeedStraysIfNeeded(const std::string& userPath, const std::string& game,
                                                          RegistryPointer& sharedRegistry, std::uint8_t language) {
    if (!Base::Directory::Exists(Base::Path::Combine(game, "ExpansionPack5"))) return std::nullopt;
    const auto templatePath = Base::Path::Combine(Base::Path::Combine(game, "TemplateFamilyUnleashed"), "Strays_4000.FAM");
    if (!Base::FileExists(templatePath)) return std::nullopt;
    const auto nghPath = NeighborhoodExport::ResolveUserFile(userPath, game, "Neighborhood.iff");
    if (!nghPath) return std::nullopt;
    if (IffFile::Open(*nghPath).Find(ResourceType::Parse("FAMI"), StrayFamilyId) != nullptr) return std::nullopt;
    Base::CreateDirectory(userPath);
    const auto copy = Base::Path::Combine(userPath, "Strays_" + Base::NewGuidN() + ".tmp");
    struct Cleanup {
        const std::string& Path;
        ~Cleanup() {
            try {
                if (Base::FileExists(Path)) Base::DeleteFile(Path);
            } catch (const std::exception&) {
            }
        }
    } cleanup{copy};
    const auto failed = [](const std::exception& error) -> std::optional<Json> {
        std::fprintf(stderr, "SimsSimulation: Couldn't seed the strays: %s\n", error.what());
        return std::nullopt;
    };
    try {
        Base::WriteAllBytes(copy, Base::ReadAllBytes(templatePath));
        return ImportFile(copy, userPath, game, sharedRegistry, language, StrayFamilyId);
    } catch (const Base::InvalidDataException& error) {
        return failed(error);
    } catch (const Base::FormatException& error) {
        return failed(error);
    } catch (const Base::IOException& error) {
        return failed(error);
    } catch (const Base::InvalidOperationException& error) {
        return failed(error);
    } catch (const Base::ArgumentException& error) {
        return failed(error);
    }
}

Json NeighborhoodEdits::ImportFile(const std::string& path, const std::string& userPath, const std::string& game,
                                   RegistryPointer& sharedRegistry, std::uint8_t language, std::optional<std::uint16_t> keepChunkId) {
    const auto parsed = ParseFam(path, language);
    const IffFile& fam = *parsed.Iff;
    const Family& parsedFamily = *parsed.FamilyRecord;
    const bool unleashed = Base::Directory::Exists(Base::Path::Combine(game, "ExpansionPack5"));
    std::vector<const ParsedMember*> people;
    for (const auto& member : parsed.Members)
        if (unleashed || !member.IsPet) people.push_back(&member);
    if (people.empty()) throw Base::InvalidDataException("The family has no Sims that can be imported");

    auto ngh = IffFile::Open(RequireNeighborhood(userPath, game));
    const auto charDir = Base::Path::Combine(userPath, "Characters");
    Base::CreateDirectory(charDir);
    const auto registry = sharedRegistry ? sharedRegistry->WithRefreshedPeople(charDir) : ObjectRegistry::Scan(game, charDir);
    sharedRegistry = registry;

    const auto famiType = ResourceType::Parse("FAMI");
    const auto famsType = ResourceType::Parse("FAMs");
    const auto nbrsType = ResourceType::Parse("NBRS");
    const auto bmpType = ResourceType::Parse("BMP_");

    const auto existingFamilies = ReadFamilies(ngh);
    std::set<std::uint16_t> usedFamilyIds;
    for (const auto& f : existingFamilies) usedFamilyIds.insert(f.first);
    std::uint16_t familyChunkId = 1;
    if (keepChunkId) {
        if (usedFamilyIds.contains(*keepChunkId))
            throw Base::InvalidDataException("Family " + std::to_string(*keepChunkId) + " already exists");
        familyChunkId = *keepChunkId;
    } else {
        while (usedFamilyIds.contains(familyChunkId)) familyChunkId++;
    }

    int familyNumber = parsedFamily.FamilyNumber();
    const bool free = std::all_of(existingFamilies.begin(), existingFamilies.end(),
                                  [&](const auto& f) { return f.second.FamilyNumber() != parsedFamily.FamilyNumber(); });
    if (!(familyNumber > 0 && free)) {
        familyNumber = 1;
        if (!existingFamilies.empty()) {
            int highest = existingFamilies.front().second.FamilyNumber();
            for (const auto& f : existingFamilies) highest = std::max(highest, static_cast<int>(f.second.FamilyNumber()));
            familyNumber = std::max(0, highest) + 1;
        }
    }

    const auto nbrsChunks = ngh.OfType(nbrsType);
    const bool hasNbrs = !nbrsChunks.empty();
    const std::uint16_t nbrsId = hasNbrs ? nbrsChunks.front()->Id : std::uint16_t{1};
    bool nbrsSwap = false;
    std::optional<Neighbors> existingNeighbors;
    if (hasNbrs) {
        const auto data = nbrsChunks.front()->Data();
        nbrsSwap = !data.Span().empty() && data.Span()[0] != 0;
        existingNeighbors = Neighbors::ReadRecoveringSupportedPrefix(ngh, *nbrsChunks.front());
    }
    std::vector<Neighbor> entries;
    if (existingNeighbors) {
        for (const auto& e : existingNeighbors->Entries())
            if (registry->Find(e.Guid)) entries.push_back(e);
    }
    std::set<std::int16_t> usedNeighborIds;
    std::set<int> usedSlots;
    std::set<std::uint32_t> existingGuids;
    for (const auto& e : entries) {
        usedNeighborIds.insert(e.NeighborId);
        usedSlots.insert(e.Slot);
        existingGuids.insert(e.Guid);
    }
    for (const auto& entry : registry->Entries()) existingGuids.insert(entry->Guid());

    int charNumber = 1;
    std::vector<std::uint32_t> memberGuids;
    Base::Dictionary<std::int16_t, std::int16_t> newIds;
    Base::Dictionary<std::int16_t, Neighbor> newNeighbors;
    auto guidTable = ObjectTypeTable::ReadGuidTable(fam);

    for (const auto* memberPointer : people) {
        const ParsedMember& member = *memberPointer;
        const auto characterPath = [&charDir](int number) {
            char name[24];
            std::snprintf(name, sizeof name, "User%05d.iff", number);
            return Base::Path::Combine(charDir, name);
        };
        while (Base::FileExists(characterPath(charNumber))) {
            charNumber++;
            if (charNumber > 32000) charNumber = 1;
        }
        const auto charPath = characterPath(charNumber);
        charNumber++;

        std::uint32_t newGuid;
        do {
            newGuid = NewGuidCandidate();
        } while (newGuid == 0 || !existingGuids.insert(newGuid).second);
        memberGuids.push_back(newGuid);
        if (member.Record && member.Record->Guid != 0) guidTable.emplace_back(member.Record->Guid, newGuid);

        const auto templateGuid = member.IsPet ? (member.IsDog ? TemplateDogGuid : TemplateCatGuid) : TemplatePersonGuid;
        const auto templateIff = ResolveTemplateCharacterIff(userPath, game, charDir, *registry, templateGuid, member.IsPet);
        const IffChunk* objdChunk = templateIff->Find(ResourceType::Objd, 128);
        if (objdChunk == nullptr) {
            const auto all = templateIff->OfType(ResourceType::Objd);
            if (all.empty()) throw Base::InvalidDataException("Template character has no OBJD chunk.");
            objdChunk = all.front();
        }
        const auto objd = objdChunk->Data();
        Base::Bytes objdBytes(objd.Span().begin(), objd.Span().end());
        if (objdBytes.size() < 0x90) throw Base::ArgumentOutOfRangeException("Template character OBJD is truncated");
        Base::BinaryPrimitives::WriteUInt32LittleEndian(std::span(objdBytes).subspan(0x8c, 4), templateGuid);
        Base::BinaryPrimitives::WriteUInt32LittleEndian(std::span(objdBytes).subspan(0x1c, 4), newGuid);

        auto character = templateIff->WithChunkDataResized(objdChunk->Type, objdChunk->Id, Base::ReadOnlyMemory(std::move(objdBytes)));
        character = character.WithAddedOrReplacedChunk(ResourceType::Str, 200, Copy(member.BodyChunk->Data()), 0, "body strings");

        const bool hasCatalog =
            member.CtssChunk != nullptr && !StringTable::Read(fam, *member.CtssChunk).GetString(0, language).empty();
        const auto ctss = hasCatalog ? Copy(member.CtssChunk->Data())
                                     : Base::ReadOnlyMemory(BuildStringChunk({member.Name, member.Bio}, language));
        character = character.WithAddedOrReplacedChunk(ResourceType::Ctss, 2000, ctss, 0, "catalog strings");

        bool renderedPortrait = false;
        try {
            const auto preview = CreateImportPreviewPerson(member);
            const auto headMeshes = AvatarSceneGeometry::For(game, registry.get())
                                        ->BuildHeadMeshes(preview.get(), 1, 0, [](float, float) { return 0.0f; }, LotCamera(0, 128, 128));
            character = SimPortrait::WithPortraits(character, headMeshes);
            renderedPortrait = true;
        } catch (const std::exception& error) {
            std::fprintf(stderr, "SimsSimulation: portrait for %s failed: %s\n", member.Name.c_str(), error.what());
        }

        if (!renderedPortrait) {
            if (const auto* bmp = fam.Find(bmpType, static_cast<std::uint16_t>(member.OldId)))
                character = character.WithAddedOrReplacedChunk(bmpType, 2004, Copy(bmp->Data()), 0, "thumbnail");
        }

        WriteReplace(charPath, character);
        registry->RegisterFile(std::make_shared<const IffFile>(character), charPath);

        int nextSlot = 0;
        while (usedSlots.contains(nextSlot) || usedNeighborIds.contains(static_cast<std::int16_t>(nextSlot + 1))) nextSlot++;
        if (nextSlot + 1 > 32767) throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
        const auto neighborId = static_cast<std::int16_t>(nextSlot + 1);
        usedSlots.insert(nextSlot);
        usedNeighborIds.insert(neighborId);
        newIds.Set(member.OldId, neighborId);

        const Neighbor* record = member.Record ? &*member.Record : nullptr;
        std::vector<std::int16_t> personData(80);
        if (record != nullptr && record->PersonData && !record->PersonData->empty()) {
            personData.resize(std::max<std::size_t>(80, record->PersonData->size()));
            std::copy(record->PersonData->begin(), record->PersonData->end(), personData.begin());
        } else {
            personData[58] = static_cast<std::int16_t>(member.IsChild ? 9 : 18);
            personData[65] = static_cast<std::int16_t>(member.IsFemale ? 1 : 0);
        }
        personData[61] = static_cast<std::int16_t>(familyChunkId);
        if (member.IsPet) personData[65] = static_cast<std::int16_t>((personData[65] & 1) | (member.IsDog ? 2 : 4));

        Neighbor neighbor;
        neighbor.Slot = nextSlot;
        neighbor.RecordVersion = record != nullptr && record->RecordVersion > 0 ? record->RecordVersion : 8;
        neighbor.Name = record != nullptr && record->Name && !record->Name->empty() ? *record->Name : member.Name;
        neighbor.Field0x1C = record != nullptr ? record->Field0x1C : 0;
        neighbor.PersonData = std::move(personData);
        neighbor.NeighborId = neighborId;
        neighbor.Guid = newGuid;
        neighbor.StoredFormat = record != nullptr && (record->StoredFormat == 4 || record->StoredFormat == 10) ? record->StoredFormat : 10;
        neighbor.PersonDataTrailingWord = record != nullptr ? record->PersonDataTrailingWord : std::int16_t{0};
        newNeighbors.Set(member.OldId, std::move(neighbor));
    }

    for (const auto* member : people) {
        auto neighbor = *newNeighbors.Find(member->OldId);
        if (member->Record) {
            for (const auto& [otherKey, values] : member->Record->Relationships) {
                if (const auto* otherNewId = newIds.Find(static_cast<std::int16_t>(otherKey)))
                    neighbor.Relationships.Set(*otherNewId, values);
            }
        }
        entries.push_back(std::move(neighbor));
    }

    const auto house = static_cast<std::int16_t>(parsedFamily.HouseNumber());
    const auto zoning = NeighborhoodExport::ReadZoningDictionary(userPath, game);
    const bool housed = house > 0 && house < 100 && zoning.ContainsKey(house);
    std::optional<std::int16_t> evicted;
    bool isTutorialLot = false;

    if (housed) {
        if (const auto previous = FindFamilyForHouse(ngh, house)) {
            evicted = static_cast<std::int16_t>(previous->first);
            const Family& old = previous->second;
            const auto movedOut = old.WithHouseNumber(0).WithBudget(old.Budget() + old.Value()).WithValue(0);
            const auto flags = (static_cast<std::uint32_t>(old.Flags()) & ~8u) | 4u;
            ngh = ngh.WithAddedOrReplacedChunk(famiType, previous->first,
                                               Base::ReadOnlyMemory(WriteFamilyWithFlags(movedOut, previous->first, flags)));
        }

        if (const auto* simiChunk = fam.Find(ResourceType::Parse("SIMI"), 1)) {
            try {
                const auto simi = SimulationState::Read(fam, *simiChunk);
                const auto index = static_cast<std::size_t>(SimulationGlobal::IsTutorialHouseNoYes);
                isTutorialLot = simi.Globals().size() > index && simi.Globals()[index] != 0;
            } catch (const std::exception&) {
            }
        }

        const auto lotBytes = ExtractLotIffBytes(fam, parsed.OldIds, guidTable);
        const auto houses = Base::Path::Combine(userPath, "Houses");
        Base::CreateDirectory(houses);
        const auto target = Base::Path::Combine(houses, "House" + TwoDigits(house) + ".iff");
        WriteReplace(target, Base::ByteSpan(lotBytes));
        const auto runtimePath = target + ".runtime.json";
        if (Base::FileExists(runtimePath)) Base::DeleteFile(runtimePath);
    }

    const auto imported = parsedFamily.WithMembership(familyNumber, memberGuids).WithHouseNumber(housed ? house : 0);
    const int friends = NeighborhoodExport::RecountFamilyFriends(imported, entries);
    auto famiBytes = imported.Write(familyChunkId);
    Base::BinaryPrimitives::WriteInt32LittleEndian(std::span(famiBytes).subspan(28, 4), friends);
    const auto importedFlags =
        (imported.Flags() == 0 ? 1u : static_cast<std::uint32_t>(imported.Flags())) | 0x8u;
    Base::BinaryPrimitives::WriteUInt32LittleEndian(std::span(famiBytes).subspan(32, 4), importedFlags);
    ngh = ngh.WithAddedOrReplacedChunk(famiType, familyChunkId, Base::ReadOnlyMemory(std::move(famiBytes)), 0, parsed.FamilyName);

    const bool hasFams =
        parsed.FamsChunk != nullptr && !StringTable::Read(fam, *parsed.FamsChunk).GetString(0, language).empty();
    const auto famsBytes =
        hasFams ? Copy(parsed.FamsChunk->Data()) : Base::ReadOnlyMemory(BuildStringChunk({parsed.FamilyName}, language));
    ngh = ngh.WithAddedOrReplacedChunk(famsType, familyChunkId, famsBytes, 0, parsed.FamilyName);

    int maxSlot = 0;
    for (const auto& e : entries) maxSlot = std::max(maxSlot, e.Slot + 1);
    const int slotCount = std::max(existingNeighbors ? existingNeighbors->SlotCount() : 0, maxSlot);
    const int version = existingNeighbors ? existingNeighbors->Version() : 73;
    ngh = ngh.WithAddedOrReplacedChunk(
        nbrsType, nbrsId, Base::ReadOnlyMemory(Neighbors(version, slotCount, entries).WriteChunkData(nbrsSwap)));

    if (const auto* ngbhChunk = ngh.Find(ResourceType::Parse("NGBH"), 1)) {
        const auto data = ngbhChunk->Data();
        auto updated = UpdateNgbhChunk(Base::Bytes(data.Span().begin(), data.Span().end()),
                                       housed ? house : std::int16_t{0}, isTutorialLot, newIds, parsed.Inventories);
        const auto type = ngbhChunk->Type;
        const auto id = ngbhChunk->Id;
        ngh = ngh.WithChunkDataResized(type, id, Base::ReadOnlyMemory(std::move(updated)));
    }

    Base::CreateDirectory(userPath);
    WriteReplace(Base::Path::Combine(userPath, "Neighborhood.iff"), ngh);
    Base::DeleteFile(path);

    std::vector<std::string> names;
    for (const auto* member : people) names.push_back(member->Name);
    return Json::Object({{"imported", static_cast<int>(familyChunkId)},
                         {"name", parsed.FamilyName},
                         {"members", Strings(names)},
                         {"house", static_cast<int>(housed ? house : 0)},
                         {"evicted", evicted ? Json(static_cast<int>(*evicted)) : Json()},
                         {"skippedPets", static_cast<int>(parsed.Members.size() - people.size())}});
}

}  // namespace SimsSimulation
