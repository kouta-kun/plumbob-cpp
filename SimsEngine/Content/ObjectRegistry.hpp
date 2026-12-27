#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Base/Collections.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/InteractionTable.hpp"
#include "SimsEngine/Formats/ObjectDefinition.hpp"

namespace SimsEngine::Content {

struct BehaviorScope;

enum class ObjectScan {
    Objects,
    UserObjects,
    People,
    Downloads,
    LivinLarge,
    HouseParty,
    HotDate,
    Vacation,
    Deluxe,
    Unleashed,
    Superstar,
    ExpansionShared,
    NpcDate,
    Spellbound,
    FanExpansion,
};

// Held by shared_ptr: the registry's list and index share entries, as the C# references do.
struct ObjectEntry {
    int Index = 0;
    ObjectScan Scan = ObjectScan::Objects;
    std::string Source;
    std::shared_ptr<const Formats::IffFile> File;
    const Formats::IffChunk* Chunk = nullptr;  // owned by File
    Formats::Objd Definition;
    std::optional<std::string> SemiGlobal;
    // The C# ConditionalWeakTable slot. Reset it in every copy that stands for a `with`.
    mutable std::shared_ptr<void> InteractionTables;

    std::uint32_t Guid() const { return Definition.Guid(); }
    bool HasNoMasterInteractionTable() const {
        return Definition[Formats::ObjdField::TreeTableId] == 0xFFFF && Definition[Formats::ObjdField::MasterId] == 0;
    }
    std::optional<std::string> CatalogString(int index, std::uint8_t language) const;
    std::vector<std::uint16_t> ActionFunctions() const {
        return Formats::Objf::ActionFunctions(*File, *Chunk, Definition);
    }
    std::vector<Formats::Objf::Function> FunctionEntries() const {
        return Formats::Objf::FunctionEntries(*File, *Chunk, Definition);
    }
    // With `keep` false nothing is added to what the entry and its chunks hold: for a look that will not be repeated,
    // such as the catalog's, where the cached table would also keep alive the semi-global file it was read with.
    std::shared_ptr<const Formats::InteractionTable> FindInteractionTable(
        const BehaviorScope* scope = nullptr, std::uint8_t language = 1,
        const std::shared_ptr<const ObjectEntry>& masterFallback = nullptr, bool keep = true) const;

private:
    std::shared_ptr<const Formats::InteractionTable> ReadInteractionTable(const BehaviorScope* scope, std::uint8_t language,
                                                                          const ObjectEntry* masterFallback,
                                                                          bool keep) const;
};

class ObjectRegistry {
public:
    using Entry = std::shared_ptr<const ObjectEntry>;
    using FolderList = std::vector<std::pair<ObjectScan, std::string>>;
    using Errors = std::vector<std::pair<std::string, std::string>>;  // (Source, Error)

    ObjectRegistry() = default;

    const std::vector<Entry>& Entries() const { return entries_; }
    const Base::Dictionary<std::uint32_t, Entry>& ByGuid() const { return byGuid_; }
    const FolderList& Folders() const { return folders_; }
    const FolderList& Archives() const { return archives_; }
    const Errors& Unreadable() const { return unreadable_; }
    // The object archives this scan read, and the index of one of them (ps2/make_iso.py puts it on the disc beside the
    // archive, as <archive>.idx, so that a scan there does not read every entry; no C# counterpart). An index that does
    // not fit its archive is ignored.
    const std::vector<std::string>& ArchivesRead() const { return archivesRead_; }
    static Base::Bytes ArchiveIndex(const std::string& path);
    std::vector<std::string> TuningIssues;
    std::uint8_t GameEditionMask() const { return gameEditionMask_; }
    const std::shared_ptr<const Formats::IffFile>& UiText() const { return uiText_; }
    const std::optional<std::string>& GameRoot() const { return gameRoot_; }
    Base::HashSet<std::uint32_t> DirtyPeopleGuids;

    // What the loader derives from all entries (the person-type records), built once per language and shared by
    // every person. Dropped whenever the entries change.
    mutable std::shared_ptr<const void> DerivedCache;
    mutable std::uint8_t DerivedCacheLanguage = 0;
    // What the simulation derives from one registry and drops with it (the C# ConditionalWeakTables): the parts of
    // multi-tile objects for the scene exporter, and the avatar geometry.
    mutable std::shared_ptr<const void> ShadowPartsCache;
    mutable std::shared_ptr<void> AvatarGeometryCache;

    Entry Find(std::uint32_t guid) const { return byGuid_.GetValueOrDefault(guid); }
    std::shared_ptr<ObjectRegistry> WithRefreshedPeople(const std::optional<std::string>& peopleFolder = std::nullopt) const;
    std::optional<std::string> UiTextString(std::uint16_t tableId, int index, std::uint8_t language) const;
    bool Remove(std::uint32_t guid);
    void RegisterFile(const std::shared_ptr<const Formats::IffFile>& file, const std::string& source,
                      ObjectScan scan = ObjectScan::People);
    bool ReplaceEntryFile(std::uint32_t guid, const std::shared_ptr<const Formats::IffFile>& file, bool markDirty = true);
    Entry FindAlternativeType(const ObjectEntry& entry) const;

    static std::shared_ptr<ObjectRegistry> ScanPeopleOnly(const std::string& game,
                                                          const std::optional<std::string>& people = std::nullopt);
    static std::shared_ptr<ObjectRegistry> Scan(const std::string& game,
                                                const std::optional<std::string>& people = std::nullopt,
                                                bool skipDisabled = false);
    static std::vector<std::string> FanExpansionFolders(const std::string& game);
    static std::optional<std::string> Resolve(const std::string& root, const std::string& windowsPath);

private:
    static std::shared_ptr<ObjectRegistry> ScanCore(const std::string& game, const std::optional<std::string>& people,
                                                    bool skipDisabled, bool peopleOnly);
    static bool IsExpansionFolder(const std::string& name);

    Base::Dictionary<std::uint32_t, Entry> byGuid_;
    std::vector<Entry> entries_;
    std::vector<std::shared_ptr<const void>> archiveCachePin_;
    FolderList folders_;
    FolderList archives_;
    std::vector<std::string> archivesRead_;
    Errors unreadable_;
    std::uint8_t gameEditionMask_ = 0;
    std::shared_ptr<const Formats::IffFile> uiText_;
    std::optional<std::string> gameRoot_;
};

}  // namespace SimsEngine::Content
