#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Base/Memory.hpp"
#include "Base/Path.hpp"
#include "Base/StringPool.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Formats/FarArchive.hpp"

namespace SimsEngine::Content {

class ObjectRegistry;

// What a run of files shares: the logical folder they are listed under and, for archive members, their archive.
struct CharacterContainer {
    const std::string* Folder;       // pooled
    const std::string* ArchivePath;  // pooled, as the path named it; null for loose files
    std::shared_ptr<Formats::FarArchive> Archive;
};

// A file in the search path, two pointers: there are tens of thousands. Its names are cut from the archive entry or
// the disk path when asked for.
class CharacterFile {
public:
    CharacterFile(const CharacterContainer& container, const Formats::FarArchive::Entry& entry)
        : container_(&container), item_(&entry) {}
    CharacterFile(const CharacterContainer& container, const std::string* pooledDiskPath)
        : container_(&container), item_(pooledDiskPath) {}

    std::string_view NameView() const;
    std::string Name() const { return std::string(NameView()); }
    const std::string& Folder() const { return *container_->Folder; }
    // The disk path, or "archive::entry".
    std::string Source() const;
    std::string Extension() const { return Base::Path::GetExtension(Name()); }
    Base::ReadOnlyMemory Read() const;
    // Of an archive member; -1 for a loose file.
    int Size() const { return container_->Archive ? ArchiveEntry().Size : -1; }

private:
    const Formats::FarArchive::Entry& ArchiveEntry() const { return *static_cast<const Formats::FarArchive::Entry*>(item_); }
    const std::string& DiskPath() const { return *static_cast<const std::string*>(item_); }

    const CharacterContainer* container_;
    const void* item_;  // an entry of container_->Archive, or a pooled disk path
};

class CharacterSearchPath {
public:
    using Folder = std::pair<std::string, std::vector<std::string>>;  // (Folder, Sources)
    using Pointer = std::shared_ptr<const CharacterSearchPath>;

    CharacterSearchPath(const CharacterSearchPath&) = delete;  // files_ points into containers_
    CharacterSearchPath& operator=(const CharacterSearchPath&) = delete;

    const std::vector<Folder>& Folders() const { return folders_; }
    const std::vector<CharacterFile>& Files() const { return files_; }
    const std::vector<const CharacterFile*>& Shadowed() const { return shadowed_; }

    const CharacterFile* Find(const std::string& name) const;
    std::vector<const CharacterFile*> OfExtension(const std::string& extension) const;

    static Pointer Skins(const std::string& game, const ObjectRegistry* registry = nullptr);
    static Pointer Textures(const std::string& game, const ObjectRegistry* registry = nullptr);
    static Pointer Animation(const std::string& game, const ObjectRegistry* registry = nullptr);
    static std::uint8_t DetectEditionMask(const std::string& game) { return DetectGameEditionMask(game); }

private:
    class DiskStamp;
    using DownloadFolder = std::pair<std::string, std::optional<std::string>>;  // (Path, ArchivePrefix)

    CharacterSearchPath(std::vector<Folder> folders, std::deque<CharacterContainer> containers,
                        std::vector<CharacterFile> files);

    static Pointer Memoized(const std::string& kind, const std::string& game, const ObjectRegistry* registry,
                            bool lastRegisteredFirst, const std::function<Pointer(std::uint8_t, DiskStamp&)>& build);
    static Pointer BuildSkins(const std::string& game, const ObjectRegistry* registry, std::uint8_t gameEditionMask,
                              DiskStamp& stamp);
    static Pointer BuildTextures(const std::string& game, const ObjectRegistry* registry, std::uint8_t gameEditionMask,
                                 DiskStamp& stamp);
    static std::optional<std::string> Root(const std::string& game, const std::vector<std::string>& names);
    static std::uint8_t DetectGameEditionMask(const std::string& game);
    static Pointer Build(const std::string& game, const std::vector<std::string>& windowsFolders,
                         const ObjectRegistry* registry, bool lastRegisteredFirst, DiskStamp& stamp);
    static std::optional<std::vector<std::string>> LoadDisabledDownloads(const std::string& game);
    static std::vector<DownloadFolder> DownloadFolders(const ObjectRegistry& registry, bool lastRegisteredFirst);

    // The first file of each name, as indices into files_ ordered by name ignoring case.
    std::vector<std::uint32_t> byName_;
    std::deque<CharacterContainer> containers_;
    std::vector<Folder> folders_;
    std::vector<CharacterFile> files_;
    std::vector<const CharacterFile*> shadowed_;
};

}  // namespace SimsEngine::Content
