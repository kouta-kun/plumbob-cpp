#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Base/Collections.hpp"
#include "Base/Memory.hpp"
#include "Base/Path.hpp"
#include "Base/Text.hpp"

namespace SimsEngine::Content {

class ObjectRegistry;

struct CharacterFile {
    std::string Name;
    std::string Folder;
    std::string Source;
    std::function<Base::ReadOnlyMemory()> Read;

    std::string Extension() const { return Base::Path::GetExtension(Name); }
};

class CharacterSearchPath {
public:
    using Folder = std::pair<std::string, std::vector<std::string>>;  // (Folder, Sources)
    using Pointer = std::shared_ptr<const CharacterSearchPath>;

    CharacterSearchPath(const CharacterSearchPath&) = delete;  // the indexes point into files_
    CharacterSearchPath& operator=(const CharacterSearchPath&) = delete;

    const std::vector<Folder>& Folders() const { return folders_; }
    const std::vector<CharacterFile>& Files() const { return files_; }
    const std::vector<const CharacterFile*>& Shadowed() const { return shadowed_; }

    const CharacterFile* Find(const std::string& name) const { return byName_.GetValueOrDefault(name); }
    std::vector<const CharacterFile*> OfExtension(const std::string& extension) const;

    static Pointer Skins(const std::string& game, const ObjectRegistry* registry = nullptr);
    static Pointer Textures(const std::string& game, const ObjectRegistry* registry = nullptr);
    static Pointer Animation(const std::string& game, const ObjectRegistry* registry = nullptr);
    static std::uint8_t DetectEditionMask(const std::string& game) { return DetectGameEditionMask(game); }

private:
    class DiskStamp;
    using DownloadFolder = std::pair<std::string, std::optional<std::string>>;  // (Path, ArchivePrefix)

    CharacterSearchPath(std::vector<Folder> folders, std::vector<CharacterFile> files);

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

    Base::Dictionary<std::string, const CharacterFile*, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual> byName_;
    std::vector<Folder> folders_;
    std::vector<CharacterFile> files_;
    std::vector<const CharacterFile*> shadowed_;
};

}  // namespace SimsEngine::Content
