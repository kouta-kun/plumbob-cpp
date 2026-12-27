#include "SimsEngine/Content/ObjectRegistry.hpp"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <mutex>
#include <set>
#include <unordered_set>

#include "Base/File.hpp"
#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Content/CharacterSearchPath.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Content/TuningOverrideImporter.hpp"
#include "SimsEngine/Formats/FarArchive.hpp"
#include "SimsEngine/Formats/LotObjects.hpp"
#include "SimsEngine/Formats/StringTable.hpp"

namespace SimsEngine::Content {

using namespace Formats;
namespace Path = Base::Path;
namespace Directory = Base::Directory;

namespace {
bool EndsWith(const std::string& text, std::string_view suffix) {
    return text.size() >= suffix.size() &&
           Base::EqualsOrdinalIgnoreCase(std::string_view(text).substr(text.size() - suffix.size()), suffix);
}

struct CachedObjd {
    const IffChunk* Chunk;
    Objd Definition;
};

struct CachedArchiveIff {
    std::string ItemName;
    std::shared_ptr<const IffFile> File;
    std::optional<std::string> SemiGlobal;
    std::vector<CachedObjd> Objds;
};

using ArchiveFiles = std::shared_ptr<const std::vector<CachedArchiveIff>>;

struct ParsedArchive {
    ArchiveFiles Files;
    ObjectRegistry::Errors Unreadable;  // (ItemName, Error)
};

std::optional<std::string> ReadSemiGlobal(const IffFile& file) {
    // GLOB chunk IDs vary in IFFs (commonly 128 or 1).
    const auto globs = file.OfType(ResourceType::Glob);
    if (!globs.empty()) try {
            return Glob::Read(file, *globs.front()).Name;
        } catch (const ResourceFormatException&) {
        }
    return std::nullopt;
}

constexpr std::uint32_t IndexMagic = 0x58444953;  // "SIDX"
constexpr std::uint32_t IndexVersion = 2;
const char* const IndexSuffix = ".idx";

CachedArchiveIff Describe(std::string itemName, std::shared_ptr<const IffFile> file) {
    CachedArchiveIff cached{std::move(itemName), file, ReadSemiGlobal(*file), {}};
    for (const auto* chunk : file->OfType(ResourceType::Objd))
        cached.Objds.push_back(CachedObjd{chunk, Objd::Read(*file, *chunk)});
    return cached;
}

// The archive as parsed, from its index; nothing when there is no index or it was made for another file.
std::optional<ParsedArchive> ReadArchiveIndex(const std::string& path, const std::shared_ptr<FarArchive>& archive) {
    const auto indexPath = path + IndexSuffix;
    if (!Base::FileExists(indexPath)) return std::nullopt;
    try {
        const Base::FileHandle handle(indexPath);
        Base::IndexReader in(handle);
        if (in.U32() != IndexMagic || in.U32() != IndexVersion || in.U64() != static_cast<std::uint64_t>(archive->Length()))
            return std::nullopt;
        auto files = std::make_shared<std::vector<CachedArchiveIff>>();
        ObjectRegistry::Errors bad;
        for (const auto& item : archive->Entries()) {
            if (!EndsWith(std::string(item.Name), ".iff")) continue;
            if (in.U32() != static_cast<std::uint32_t>(item.Offset) || in.U32() != static_cast<std::uint32_t>(item.Size))
                return std::nullopt;
            if (in.U8() == 0) {
                bad.emplace_back(item.Name, in.Text());
                continue;
            }
            const auto source = path + "::" + std::string(item.Name);
            auto file = std::make_shared<const IffFile>(IffFile::FromSkeleton(archive, item, source, in));
            files->push_back(Describe(std::string(item.Name), std::move(file)));
        }
        if (in.Position() != in.Length()) return std::nullopt;
        return ParsedArchive{files, bad};
    } catch (const Base::Exception&) {
        return std::nullopt;
    }
}

ParsedArchive GetOrParseArchiveIffs(const std::string& path, std::optional<std::string>& openError) {
    struct Cached {
        Base::FileStamp Stamp;
        std::weak_ptr<const std::vector<CachedArchiveIff>> Files;
        ObjectRegistry::Errors Unreadable;
    };
    static std::mutex lock;
    static std::map<std::string, Cached> cache;

    openError.reset();
    const auto fullPath = Base::GetFullPath(path);
    const auto stamp = Base::ReadFileStamp(fullPath);
    const bool exists = stamp.Length >= 0;
    if (exists) {
        const std::lock_guard guard(lock);
        if (const auto found = cache.find(fullPath); found != cache.end() && found->second.Stamp == stamp)
            if (auto files = found->second.Files.lock()) return {files, found->second.Unreadable};
    }

    std::shared_ptr<FarArchive> archive;
    try {
        archive = FarArchive::Open(path);
    } catch (const ResourceFormatException& error) {
        openError = error.what();
        return {std::make_shared<const std::vector<CachedArchiveIff>>(), {}};
    }

    if (auto indexed = ReadArchiveIndex(path, archive)) {
        if (exists) {
            const std::lock_guard guard(lock);
            cache[fullPath] = Cached{stamp, indexed->Files, indexed->Unreadable};
        }
        return std::move(*indexed);
    }

    auto files = std::make_shared<std::vector<CachedArchiveIff>>();
    ObjectRegistry::Errors bad;
    for (const auto& item : archive->Entries()) {
        if (!EndsWith(std::string(item.Name), ".iff")) continue;
        const auto source = path + "::" + std::string(item.Name);
        std::shared_ptr<const IffFile> file;
        try {
            file = std::make_shared<const IffFile>(archive->ReadIff(item, source));
        } catch (const ResourceFormatException& error) {
            bad.emplace_back(item.Name, error.what());
            continue;
        }
        files->push_back(Describe(std::string(item.Name), std::move(file)));
    }

    if (exists) {
        const std::lock_guard guard(lock);
        cache[fullPath] = Cached{stamp, files, bad};
    }
    return {files, bad};
}

struct InteractionTableCache {
    std::shared_ptr<const IffFile> SemiGlobal;
    std::uint8_t Language = 0;
    std::weak_ptr<const ObjectEntry> MasterFallback;
    bool HadMasterFallback = false;
    int OverrideVersion = 0;
    std::shared_ptr<const InteractionTable> Table;
};
std::mutex interactionLock;
}  // namespace

std::optional<std::string> ObjectEntry::CatalogString(int index, std::uint8_t language) const {
    const auto* chunk = File->Find(ResourceType::Ctss, Definition[ObjdField::CatalogStringsId]);
    if (!chunk) return std::nullopt;
    // Not CachedLanguage: that keeps every language of the table on the chunk for one or two strings.
    auto strings = StringTable::UncachedLanguage(*File, *chunk, language);
    if (index < 0 || index >= static_cast<int>(strings.size())) return std::nullopt;
    return std::move(strings[index]);
}

std::shared_ptr<const InteractionTable> ObjectEntry::FindInteractionTable(
    const BehaviorScope* scope, std::uint8_t language, const std::shared_ptr<const ObjectEntry>& masterFallback,
    bool keep) const {
    const auto overrideVersion = TuningOverrideImporter::Version();
    const auto semiGlobal = scope ? scope->SemiGlobal : nullptr;
    {
        const std::lock_guard lock(interactionLock);
        if (const auto* cached = static_cast<const InteractionTableCache*>(InteractionTables.get());
            cached && cached->SemiGlobal == semiGlobal && cached->Language == language &&
            cached->HadMasterFallback == (masterFallback != nullptr) && cached->MasterFallback.lock() == masterFallback &&
            cached->OverrideVersion == overrideVersion)
            return cached->Table;
    }
    auto table = ReadInteractionTable(scope, language, masterFallback.get(), keep);
    if (!keep) return table;
    const std::lock_guard lock(interactionLock);
    InteractionTables = std::make_shared<InteractionTableCache>(InteractionTableCache{
        semiGlobal, language, masterFallback, masterFallback != nullptr, overrideVersion, table});
    return table;
}

std::shared_ptr<const InteractionTable> ObjectEntry::ReadInteractionTable(const BehaviorScope* scope, std::uint8_t language,
                                                                          const ObjectEntry* masterFallback,
                                                                          bool keep) const {
    const auto rawTreeTableId = Definition[ObjdField::TreeTableId];
    std::uint16_t treeTableId;
    if (rawTreeTableId == 0xFFFF) {
        if (!masterFallback) return nullptr;
        treeTableId = masterFallback->Definition[ObjdField::TreeTableId];
    } else {
        treeTableId = rawTreeTableId;
    }
    if (treeTableId == 0 || treeTableId == 0xFFFF) return nullptr;
    std::vector<const IffFile*> files{File.get()};
    if (scope && scope->SemiGlobal && scope->SemiGlobal.get() != File.get()) files.push_back(scope->SemiGlobal.get());
    for (const auto* file : files) {
        const auto* chunk = file->Find(ResourceType::Ttab, treeTableId);
        if (!chunk) continue;
        const auto* namesChunk = file->Find(ResourceType::Ttas, treeTableId);
        const auto names = !namesChunk ? std::vector<std::string>{}
                           : keep      ? StringTable::Read(*file, *namesChunk).ForLanguage(language)
                                       : StringTable::UncachedLanguage(*file, *namesChunk, language);
        auto table = InteractionTable::Read(*file, *chunk).WithNames(
            [&](const Interaction& entry) -> std::optional<std::string> {
                if (entry.TtaIndex >= 0 && entry.TtaIndex < static_cast<int>(names.size()) && !names[entry.TtaIndex].empty())
                    return names[entry.TtaIndex];
                const auto* tree = file->Find(ResourceType::Bhav, entry.ActionTree);
                if (tree && !tree->Label.empty()) return tree->Label;
                return entry.Name;
            });
        if (rawTreeTableId == 0xFFFF && masterFallback)
            table = TuningOverrideImporter::ApplyGuidOverrides(masterFallback->Guid(), table);
        return std::make_shared<const InteractionTable>(TuningOverrideImporter::ApplyGuidOverrides(Guid(), table));
    }
    return nullptr;
}

Base::Bytes ObjectRegistry::ArchiveIndex(const std::string& path) {
    std::optional<std::string> openError;
    const auto parsed = GetOrParseArchiveIffs(path, openError);
    if (openError) throw ResourceFormatException(path, std::nullopt, 0, *openError);
    const auto archive = FarArchive::Open(path);
    Base::IndexWriter out;
    out.U32(IndexMagic);
    out.U32(IndexVersion);
    out.U64(static_cast<std::uint64_t>(archive->Length()));
    std::size_t next = 0, nextBad = 0;
    for (const auto& item : archive->Entries()) {
        if (!EndsWith(std::string(item.Name), ".iff")) continue;
        out.U32(static_cast<std::uint32_t>(item.Offset));
        out.U32(static_cast<std::uint32_t>(item.Size));
        if (next < parsed.Files->size() && (*parsed.Files)[next].ItemName == item.Name) {
            out.U8(1);
            (*parsed.Files)[next++].File->WriteSkeleton(out);
        } else {
            out.U8(0);
            out.Text(parsed.Unreadable.at(nextBad++).second);
        }
    }
    return std::move(out.Out);
}

std::shared_ptr<ObjectRegistry> ObjectRegistry::WithRefreshedPeople(const std::optional<std::string>& peopleFolder) const {
    if (!gameRoot_ || gameRoot_->empty()) return ScanPeopleOnly(gameRoot_.value_or(""), peopleFolder);

    std::vector<Entry> peopleEntries;
    const auto people = ScanCore(*gameRoot_, peopleFolder, false, true);  // must outlive the loop
    for (const auto& entry : people->entries_)
        if (entry->Scan == ObjectScan::People) peopleEntries.push_back(entry);
    auto registry = std::make_shared<ObjectRegistry>();
    auto& merged = registry->entries_;
    merged.reserve(entries_.size() + peopleEntries.size());
    registry->byGuid_ = byGuid_;
    registry->byGuid_.Clear();
    bool insertedPeople = false;

    const auto addMerged = [&](const Entry& item) {
        auto reindexed = item;
        if (item->Index != static_cast<int>(merged.size())) {
            auto copy = std::make_shared<ObjectEntry>(*item);
            copy->Index = static_cast<int>(merged.size());
            copy->InteractionTables.reset();
            reindexed = std::move(copy);
        }
        merged.push_back(reindexed);
        registry->byGuid_.Set(reindexed->Guid(), reindexed);
    };

    for (const auto& existing : entries_) {
        if (existing->Scan == ObjectScan::People) continue;
        if (!insertedPeople && existing->Scan > ObjectScan::People) {
            insertedPeople = true;
            for (const auto& person : peopleEntries) addMerged(person);
        }
        addMerged(existing);
    }
    if (!insertedPeople)
        for (const auto& person : peopleEntries) addMerged(person);

    for (const auto& item : folders_)
        if (item.first != ObjectScan::People) registry->folders_.push_back(item);
    if (peopleFolder && !peopleFolder->empty()) registry->folders_.emplace_back(ObjectScan::People, *peopleFolder);
    registry->archives_ = archives_;
    registry->archivesRead_ = archivesRead_;
    registry->unreadable_ = unreadable_;
    registry->gameEditionMask_ = gameEditionMask_;
    registry->uiText_ = uiText_;
    registry->gameRoot_ = gameRoot_;
    registry->archiveCachePin_ = archiveCachePin_;
    return registry;
}

std::optional<std::string> ObjectRegistry::UiTextString(std::uint16_t tableId, int index, std::uint8_t language) const {
    if (!uiText_) return std::nullopt;
    const auto* chunk = uiText_->Find(ResourceType::Str, tableId);
    if (!chunk) return std::nullopt;
    const auto strings = StringTable::Read(*uiText_, *chunk).ForLanguage(language);
    if (index < 0 || index >= static_cast<int>(strings.size()) || strings[index].empty()) return std::nullopt;
    return strings[index];
}

bool ObjectRegistry::Remove(std::uint32_t guid) {
    const auto entry = Find(guid);
    if (!entry) return false;
    DerivedCache.reset();
    byGuid_.Remove(guid);
    const auto found = std::find(entries_.begin(), entries_.end(), entry);
    if (found != entries_.end()) entries_.erase(found);
    return true;
}

void ObjectRegistry::RegisterFile(const std::shared_ptr<const IffFile>& file, const std::string& source, ObjectScan scan) {
    const auto semiGlobal = ReadSemiGlobal(*file);
    DerivedCache.reset();
    for (const auto* chunk : file->OfType(ResourceType::Objd)) {
        auto entry = std::make_shared<const ObjectEntry>(ObjectEntry{
            static_cast<int>(entries_.size()), scan, source, file, chunk, Objd::Read(*file, *chunk), semiGlobal, nullptr});
        entries_.push_back(entry);
        byGuid_.Set(entry->Guid(), entry);
    }
}

bool ObjectRegistry::ReplaceEntryFile(std::uint32_t guid, const std::shared_ptr<const IffFile>& file, bool markDirty) {
    const auto existing = Find(guid);
    if (!existing) return false;
    DerivedCache.reset();
    const auto* chunk = file->Find(ResourceType::Objd, existing->Chunk->Id);
    if (!chunk) {
        const auto chunks = file->OfType(ResourceType::Objd);
        chunk = chunks.empty() ? nullptr : chunks.front();
    }
    if (!chunk) return false;
    auto copy = std::make_shared<ObjectEntry>(*existing);
    copy->File = file;
    copy->Chunk = chunk;
    copy->Definition = Objd::Read(*file, *chunk);
    copy->InteractionTables.reset();
    const Entry updated = std::move(copy);
    byGuid_.Set(guid, updated);
    if (existing->Index >= 0 && existing->Index < static_cast<int>(entries_.size()) &&
        entries_[existing->Index]->Guid() == guid) {
        entries_[existing->Index] = updated;
    } else {
        for (auto& item : entries_)
            if (item->Guid() == guid) {
                item = updated;
                break;
            }
    }
    if (markDirty && existing->Scan == ObjectScan::People) DirtyPeopleGuids.Add(guid);
    return true;
}

ObjectRegistry::Entry ObjectRegistry::FindAlternativeType(const ObjectEntry& entry) const {
    const auto masterId = entry.Definition[ObjdField::MasterId];
    if (masterId == 0) return nullptr;
    const auto objectClass = LotObjects::ClassOf(entry.Definition);
    if (!objectClass) return nullptr;
    for (const auto& candidate : entries_)
        if (candidate->File == entry.File && LotObjects::ClassOf(candidate->Definition) == objectClass &&
            candidate->Definition[ObjdField::MasterId] == masterId &&
            candidate->Definition[ObjdField::SubIndex] == 0xFFFF)
            return candidate;
    return nullptr;
}

std::shared_ptr<ObjectRegistry> ObjectRegistry::ScanPeopleOnly(const std::string& game,
                                                               const std::optional<std::string>& people) {
    return ScanCore(game, people, false, true);
}

std::shared_ptr<ObjectRegistry> ObjectRegistry::Scan(const std::string& game, const std::optional<std::string>& people,
                                                     bool skipDisabled) {
    return ScanCore(game, people, skipDisabled, false);
}

std::shared_ptr<ObjectRegistry> ObjectRegistry::ScanCore(const std::string& game, const std::optional<std::string>& people,
                                                         bool skipDisabled, bool peopleOnly) {
    static const std::set<std::string, Base::OrdinalIgnoreCaseLess> flatInstallNonPackageDirectories = {
        "Animation", "Characters", "Downloads", "ExpansionShared", "Floors", "Global", "GFX", "Houses",
        "Lights", "Modes", "Objects", "Patch", "Readme", "Roofs", "Scripts", "Shared", "SimsResource",
        "Skins", "SkinsBuy", "Sound", "Stations", "TemplateNPCs", "TemplateUserData", "Textures", "TVStations",
        "UserObjects", "Walls", "Web Templates", "runtime",
    };

    auto registry = std::make_shared<ObjectRegistry>();
    auto& entries = registry->entries_;
    auto& byGuid = registry->byGuid_;
    auto& folders = registry->folders_;
    auto& archives = registry->archives_;
    auto& unreadable = registry->unreadable_;
    std::set<std::pair<std::string, std::uint16_t>> seen;
    std::unordered_set<std::uint32_t> overrideGuids;

    const auto addEntry = [&](ObjectScan scan, const std::string& source, const std::shared_ptr<const IffFile>& file,
                              const IffChunk* chunk, const Objd& definition, const std::optional<std::string>& semiGlobal) {
        auto entry = std::make_shared<const ObjectEntry>(ObjectEntry{
            static_cast<int>(entries.size()), scan, source, file, chunk, definition, semiGlobal, nullptr});
        entries.push_back(entry);
        return entry;
    };

    const auto registerFile = [&](ObjectScan scan, const std::string& source, const std::shared_ptr<const IffFile>& file,
                                  bool overridesArchives) {
        const auto semiGlobal = ReadSemiGlobal(*file);
        for (const auto* chunk : file->OfType(ResourceType::Objd)) {
            if (!seen.emplace(Base::ToUpperInvariant(source), chunk->Id).second) continue;
            const auto definition = Objd::Read(*file, *chunk);
            if (skipDisabled && definition[ObjdField::Disabled] != 0) continue;
            const auto entry = addEntry(scan, source, file, chunk, definition, semiGlobal);
            byGuid.Set(entry->Guid(), entry);
            if (overridesArchives) overrideGuids.insert(entry->Guid());
        }
    };

    const auto registerDiskIff = [&](ObjectScan scan, const std::string& path, bool overridesArchives) {
        std::shared_ptr<const IffFile> file;
        try {
            if (scan == ObjectScan::People) overridesArchives = false;
            file = std::make_shared<const IffFile>(IffFile::OpenLazyReadOnly(path));
        } catch (const ResourceFormatException& error) {
            unreadable.emplace_back(path, error.what());
            return;
        }
        registerFile(scan, path, file, overridesArchives);
    };

    const auto replayCachedArchive = [&](ObjectScan scan, const std::string& archivePath, const ParsedArchive& parsed) {
        registry->archiveCachePin_.push_back(parsed.Files);
        registry->archivesRead_.push_back(archivePath);
        for (const auto& [itemName, error] : parsed.Unreadable) unreadable.emplace_back(archivePath + "::" + itemName, error);
        for (const auto& cachedFile : *parsed.Files) {
            const auto source = archivePath + "::" + cachedFile.ItemName;
            const auto upperSource = Base::ToUpperInvariant(source);
            for (const auto& [chunk, definition] : cachedFile.Objds) {
                if (!seen.emplace(upperSource, chunk->Id).second) continue;
                if (skipDisabled && definition[ObjdField::Disabled] != 0) continue;
                const auto entry = addEntry(scan, source, cachedFile.File, chunk, definition, cachedFile.SemiGlobal);
                if (!overrideGuids.contains(entry->Guid())) byGuid.Set(entry->Guid(), entry);
            }
        }
    };

    std::optional<std::set<std::string, Base::OrdinalIgnoreCaseLess>> disabledDownloads;
    const auto disabledMarkerPath = Path::Combine(game, ".disabled-downloads.txt");
    if (Base::FileExists(disabledMarkerPath)) {
        try {
            disabledDownloads.emplace();
            for (const auto& line : Base::ReadAllLines(disabledMarkerPath))
                if (const auto trimmed = Base::Trim(line); !trimmed.empty()) disabledDownloads->emplace(trimmed);
        } catch (const std::exception&) {
            disabledDownloads.reset();
        }
    }
    if (const char* environment = std::getenv("SIMS_DISABLED_DOWNLOADS"); environment && *environment) {
        if (!disabledDownloads) disabledDownloads.emplace();
        std::string tokens = environment;
        for (auto& c : tokens)
            if (c == '\n' || c == '\r') c = ';';
        for (const auto part : Base::Split(tokens, ';'))
            if (const auto token = Base::Trim(part); !token.empty()) disabledDownloads->emplace(token);
    }

    const auto walk = [&](const auto& self, ObjectScan scan, const std::string& folder,
                          const std::optional<std::string>& downloadsTopRoot) -> void {
        const auto paths = Directory::Ordered(Directory::EnumerateFileSystemEntries(folder));
        const bool besideArchive = std::any_of(paths.begin(), paths.end(), [](const std::string& path) {
            return EndsWith(path, ".far") && Base::FileExists(path);
        });
        for (const auto& path : paths) {
            if (Directory::Exists(path)) {
                if (scan == ObjectScan::Downloads && downloadsTopRoot &&
                    Base::EqualsOrdinalIgnoreCase(folder, *downloadsTopRoot) && disabledDownloads &&
                    disabledDownloads->contains(Path::GetFileName(path)))
                    continue;
                self(self, scan, path, downloadsTopRoot);
                continue;
            }
            if (EndsWith(path, ".iff")) {
                registerDiskIff(scan, path, besideArchive);
            } else if (EndsWith(path, ".far")) {
                std::optional<std::string> openError;
                const auto parsed = GetOrParseArchiveIffs(path, openError);
                if (openError) {
                    unreadable.emplace_back(path, *openError);
                    continue;
                }
                replayCachedArchive(scan, path, parsed);
            }
        }
    };

    const auto scanArchive = [&](ObjectScan scan, const std::string& path) {
        std::optional<std::string> openError;
        const auto parsed = GetOrParseArchiveIffs(path, openError);
        if (openError) {
            unreadable.emplace_back(path, *openError);
            return;
        }
        archives.emplace_back(scan, path);
        replayCachedArchive(scan, path, parsed);
    };

    const auto resolveRootFile = [&](const std::string& fileName) -> std::optional<std::string> {
        if (!Directory::Exists(game)) return std::nullopt;
        for (const auto& path : Directory::Ordered(Directory::EnumerateFiles(game)))
            if (Base::EqualsOrdinalIgnoreCase(Path::GetFileName(path), fileName)) return path;
        return std::nullopt;
    };

    const auto scanPackage = [&](ObjectScan scan, const std::vector<std::string>& directoryNames,
                                 const std::vector<std::string>& archiveNames) {
        for (const auto& name : directoryNames)
            if (const auto folder = Resolve(game, name)) {
                folders.emplace_back(scan, *folder);
                walk(walk, scan, *folder, std::nullopt);
                return;
            }
        for (const auto& name : archiveNames) {
            if (const auto path = resolveRootFile(name)) {
                scanArchive(scan, *path);
                return;
            }
        }
    };

    const auto gameEditionMask = CharacterSearchPath::DetectEditionMask(game);
    constexpr int livinLargeAndHousePartyMask = 0x01 | 0x02;

    const auto scanPeople = [&] {
        if (people && Directory::Exists(*people)) {
            folders.emplace_back(ObjectScan::People, *people);
            walk(walk, ObjectScan::People, *people, std::nullopt);
        } else {
            scanPackage(ObjectScan::People, {"UserData\\Characters", "Characters"}, {"Characters.far"});
        }
    };

    if (peopleOnly) {
        scanPeople();
        if (gameEditionMask > livinLargeAndHousePartyMask)
            scanPackage(ObjectScan::NpcDate, {"TemplateNPCs"}, {"TemplateNPCs.far"});
    } else {
        scanPackage(ObjectScan::Objects, {"GameData\\Objects", "Objects"}, {"Objects.far"});
        scanPackage(ObjectScan::UserObjects, {"GameData\\UserObjects", "UserObjects"}, {"UserObjects.far"});
        scanPeople();
        if (const auto downloadFolder = Resolve(game, "Downloads")) {
            folders.emplace_back(ObjectScan::Downloads, *downloadFolder);
            walk(walk, ObjectScan::Downloads, *downloadFolder, downloadFolder);
        } else if (const auto downloadsFar = resolveRootFile("Downloads.far")) {
            scanArchive(ObjectScan::Downloads, *downloadsFar);
        } else if (Directory::Exists(game) && !Resolve(game, "GameData\\Objects") && Resolve(game, "Objects")) {
            for (const auto& folder : Directory::Ordered(Directory::EnumerateDirectories(game))) {
                const auto name = Path::GetFileName(folder);
                if (flatInstallNonPackageDirectories.contains(name) || IsExpansionFolder(name) ||
                    (name.size() >= 8 && Base::EqualsOrdinalIgnoreCase(std::string_view(name).substr(0, 8), "UserData")))
                    continue;
                folders.emplace_back(ObjectScan::Downloads, folder);
                walk(walk, ObjectScan::Downloads, folder, std::nullopt);
            }
        }
        if ((gameEditionMask & 0x01) != 0)
            scanPackage(ObjectScan::LivinLarge, {"ExpansionPack", "ExpansionPack1"}, {"ExpansionPack.far", "ExpansionPack1.far"});
        if ((gameEditionMask & 0x02) != 0) scanPackage(ObjectScan::HouseParty, {"ExpansionPack2"}, {"ExpansionPack2.far"});
        if ((gameEditionMask & 0x04) != 0) scanPackage(ObjectScan::HotDate, {"ExpansionPack3"}, {"ExpansionPack3.far"});
        if ((gameEditionMask & 0x08) != 0) scanPackage(ObjectScan::Vacation, {"ExpansionPack4"}, {"ExpansionPack4.far"});
        if ((gameEditionMask & 0x10) != 0)
            scanPackage(ObjectScan::Deluxe, {"ExpansionPackGOLD", "Deluxe"}, {"ExpansionPackGOLD.far", "Deluxe.far"});
        if ((gameEditionMask & 0x20) != 0) scanPackage(ObjectScan::Unleashed, {"ExpansionPack5"}, {"ExpansionPack5.far"});
        if ((gameEditionMask & 0x40) != 0) scanPackage(ObjectScan::Superstar, {"ExpansionPack6"}, {"ExpansionPack6.far"});
        if (gameEditionMask > livinLargeAndHousePartyMask) {
            scanPackage(ObjectScan::ExpansionShared, {"ExpansionShared"}, {"ExpansionShared.far"});
            scanPackage(ObjectScan::NpcDate, {"TemplateNPCs"}, {"TemplateNPCs.far"});
        }
        scanPackage(ObjectScan::Spellbound, {"ExpansionPack7"}, {"ExpansionPack7.far"});
        for (const auto& fanExpansion : FanExpansionFolders(game)) scanPackage(ObjectScan::FanExpansion, {fanExpansion}, {});
    }
    for (const auto& folder : {Resolve(game, "GameData"), std::optional<std::string>(game)}) {
        if (!folder || !Directory::Exists(*folder)) continue;
        std::optional<std::string> uiTextPath;
        for (const auto& path : Directory::EnumerateFiles(*folder))
            if (Base::EqualsOrdinalIgnoreCase(Path::GetFileName(path), "UIText.iff")) {
                uiTextPath = path;
                break;
            }
        if (!uiTextPath) continue;
        try {
            registry->uiText_ = std::make_shared<const IffFile>(IffFile::OpenLazyReadOnly(*uiTextPath));
        } catch (const ResourceFormatException& error) {
            unreadable.emplace_back(*uiTextPath, error.what());
        }
        break;
    }
    registry->gameEditionMask_ = gameEditionMask;
    registry->gameRoot_ = game;
    for (auto& issue : TuningOverrideImporter::Apply(game, *registry)) registry->TuningIssues.push_back(std::move(issue));
    return registry;
}

std::vector<std::string> ObjectRegistry::FanExpansionFolders(const std::string& game) {
    if (!Directory::Exists(game)) return {};
    constexpr std::string_view prefix = "ExpansionPack";
    std::vector<std::pair<int, std::string>> folders;
    for (const auto& folder : Directory::EnumerateDirectories(game)) {
        const auto name = Path::GetFileName(folder);
        if (name.size() <= prefix.size() || !Base::EqualsOrdinalIgnoreCase(std::string_view(name).substr(0, prefix.size()), prefix))
            continue;
        const auto digits = std::string_view(name).substr(prefix.size());
        if (!std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; })) continue;
        const auto number = Base::TryParseInt32(digits, false);
        if (number && *number >= 8) folders.emplace_back(*number, name);
    }
    std::stable_sort(folders.begin(), folders.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<std::string> names;
    for (auto& folder : folders) names.push_back(std::move(folder.second));
    return names;
}

bool ObjectRegistry::IsExpansionFolder(const std::string& name) {
    return Base::EqualsOrdinalIgnoreCase(name, "Deluxe") || Base::EqualsOrdinalIgnoreCase(name, "ExpansionPack") ||
           (name.size() >= 13 && Base::EqualsOrdinalIgnoreCase(std::string_view(name).substr(0, 13), "ExpansionPack"));
}

std::optional<std::string> ObjectRegistry::Resolve(const std::string& root, const std::string& windowsPath) {
    auto folder = root;
    for (const auto part : Base::Split(windowsPath, '\\')) {
        if (part.empty()) continue;
        std::optional<std::string> match;
        if (Directory::Exists(folder))
            for (const auto& path : Directory::EnumerateDirectories(folder))
                if (Base::EqualsOrdinalIgnoreCase(Path::GetFileName(path), part)) {
                    match = path;
                    break;
                }
        if (!match) return std::nullopt;
        folder = *match;
    }
    return folder;
}

}  // namespace SimsEngine::Content
