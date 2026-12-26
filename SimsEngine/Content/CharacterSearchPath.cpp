#include "SimsEngine/Content/CharacterSearchPath.hpp"

#include <algorithm>
#include <cstdlib>
#include <mutex>
#include <set>
#include <tuple>

#include "Base/File.hpp"
#include "Base/Number.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/FarArchive.hpp"

namespace SimsEngine::Content {

using Formats::FarArchive;
namespace Path = Base::Path;
namespace Directory = Base::Directory;

namespace {
using Names = std::set<std::string, Base::OrdinalIgnoreCaseLess>;
using Bucket = std::vector<std::uint32_t>;  // indices into the archive's entries
// Ordered by folder, which is the order the C# sorts it into wherever it enumerates it.
using ArchiveDirectory = std::map<std::string, Bucket, Base::OrdinalIgnoreCaseLess>;

const std::vector<std::pair<int, std::vector<std::string>>> Packs = {
    {0x80, {"ExpansionPack7"}},
    {0x40, {"ExpansionPack6"}},
    {0x20, {"ExpansionPack5"}},
    {0x10, {"Deluxe", "ExpansionPackGOLD"}},
    {0x08, {"ExpansionPack4"}},
    {0x04, {"ExpansionPack3"}},
    {0x02, {"ExpansionPack2"}},
};

const std::vector<std::string> LivinLarge = {"ExpansionPack", "ExpansionPack1"};

const ArchiveDirectory& DirectoryIndex(const FarArchive& far) {
    static std::mutex lock;
    const std::lock_guard guard(lock);
    if (!far.DirectoryIndexCache) {
        auto index = std::make_shared<ArchiveDirectory>();
        for (std::uint32_t at = 0; at < far.Entries().size(); at++) {
            const auto raw = far.Entries()[at].Name;
            const auto separator = raw.find_last_of("/\\");
            std::string folder(separator == std::string_view::npos ? std::string_view() : raw.substr(0, separator));
            std::replace(folder.begin(), folder.end(), '\\', '/');
            (*index)[folder].push_back(at);
        }
        far.DirectoryIndexCache = std::move(index);
    }
    return *static_cast<const ArchiveDirectory*>(far.DirectoryIndexCache.get());
}

bool IsFar(const std::string& path) {
    return path.size() >= 4 && Base::EqualsOrdinalIgnoreCase(std::string_view(path).substr(path.size() - 4), ".far");
}

// string.Split('\\')
std::vector<std::string> Parts(const std::string& windowsPath) {
    std::vector<std::string> parts;
    for (const auto part : Base::Split(windowsPath, '\\')) parts.emplace_back(part);
    return parts;
}

// Split('\\', RemoveEmptyEntries)
std::vector<std::string> NonEmptyParts(const std::string& windowsPath) {
    auto parts = Parts(windowsPath);
    std::erase(parts, std::string());
    return parts;
}

std::string JoinParts(const std::vector<std::string>& parts, std::size_t count) {
    std::string joined;
    for (std::size_t i = 0; i < count; i++) joined += (i ? "\\" : "") + parts[i];
    return joined;
}

std::string WindowsRelative(const std::string& game, const std::string& path) {
    auto relative = Path::GetRelativePath(game, path);
    std::replace(relative.begin(), relative.end(), '/', '\\');
    return relative;
}
}  // namespace

class CharacterSearchPath::DiskStamp {
public:
    void Directory(const std::optional<std::string>& path) {
        if (path && seen_.emplace(*path, true).second) Record(*path, true);
    }
    void File(const std::string& path) {
        if (seen_.emplace(path, false).second) Record(path, false);
    }
    void Chain(const std::string& game, const std::string& windowsFolder) {
        Directory(game);
        const auto parts = NonEmptyParts(windowsFolder);
        for (std::size_t depth = 1; depth < parts.size(); depth++) {
            const auto ancestor = ObjectRegistry::Resolve(game, JoinParts(parts, depth));
            if (!ancestor) return;
            Directory(ancestor);
        }
    }
    bool IsCurrent() const {
        if (unsettled_) return false;
        for (const auto& [path, directory, stamp] : entries_)
            if (Read(path, directory) != stamp) return false;
        return true;
    }

private:
    static constexpr std::int64_t SettleTicks = 2 * 10'000'000;

    void Record(const std::string& path, bool directory) {
        const auto stamp = Read(path, directory);
        // A missing path reads as tick 0, which is no time at all: the file clock's origin can lie ahead of now, so tick
        // 0 would look just written and nothing with a missing file would ever be cached.
        if (stamp != Base::FileStamp{} && Base::NowFileTicks() - stamp.Ticks < SettleTicks) unsettled_ = true;
        entries_.emplace_back(path, directory, stamp);
    }
    static Base::FileStamp Read(const std::string& path, bool directory) {
        return directory ? Base::ReadDirectoryStamp(path) : Base::ReadFileStamp(path);
    }

    std::vector<std::tuple<std::string, bool, Base::FileStamp>> entries_;
    std::set<std::pair<std::string, bool>> seen_;
    bool unsettled_ = false;
};

CharacterSearchPath::CharacterSearchPath(std::vector<Folder> folders, std::deque<CharacterContainer> containers,
                                         std::vector<CharacterFile> files)
    : containers_(std::move(containers)), folders_(std::move(folders)), files_(std::move(files)) {
    files_.shrink_to_fit();
    std::vector<std::uint32_t> order(files_.size());
    for (std::uint32_t i = 0; i < order.size(); i++) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [this](std::uint32_t a, std::uint32_t b) {
        return Base::CompareOrdinalIgnoreCase(files_[a].NameView(), files_[b].NameView()) < 0;
    });
    std::vector<std::uint32_t> later;
    for (const auto index : order) {
        if (!byName_.empty() && Base::EqualsOrdinalIgnoreCase(files_[byName_.back()].NameView(), files_[index].NameView()))
            later.push_back(index);
        else
            byName_.push_back(index);
    }
    byName_.shrink_to_fit();
    std::sort(later.begin(), later.end());
    shadowed_.reserve(later.size());
    for (const auto index : later) shadowed_.push_back(&files_[index]);
}

std::string_view CharacterFile::NameView() const {
    if (container_->Archive) {
        const auto name = ArchiveEntry().Name;
        const auto separator = name.find_last_of("/\\");
        return separator == std::string_view::npos ? name : name.substr(separator + 1);
    }
    const std::string_view path = DiskPath();
    return path.substr(path.size() - Path::GetFileName(DiskPath()).size());
}

std::string CharacterFile::Source() const {
    if (!container_->Archive) return DiskPath();
    return *container_->ArchivePath + "::" + std::string(ArchiveEntry().Name);
}

Base::ReadOnlyMemory CharacterFile::Read() const {
    if (!container_->Archive) return Base::ReadOnlyMemory(Base::ReadAllBytes(DiskPath()));
    return container_->Archive->Read(ArchiveEntry());
}

const CharacterFile* CharacterSearchPath::Find(const std::string& name) const {
    const auto found = std::lower_bound(byName_.begin(), byName_.end(), std::string_view(name),
                                        [this](std::uint32_t index, std::string_view wanted) {
                                            return Base::CompareOrdinalIgnoreCase(files_[index].NameView(), wanted) < 0;
                                        });
    if (found == byName_.end() || !Base::EqualsOrdinalIgnoreCase(files_[*found].NameView(), name)) return nullptr;
    return &files_[*found];
}

std::vector<const CharacterFile*> CharacterSearchPath::OfExtension(const std::string& extension) const {
    std::vector<const CharacterFile*> matches;
    auto shadowed = shadowed_.begin();
    for (const auto& file : files_) {
        if (shadowed != shadowed_.end() && *shadowed == &file) {
            ++shadowed;
            continue;
        }
        if (Base::EqualsOrdinalIgnoreCase(file.Extension(), extension)) matches.push_back(&file);
    }
    return matches;
}

CharacterSearchPath::Pointer CharacterSearchPath::Memoized(
    const std::string& kind, const std::string& game, const ObjectRegistry* registry, bool lastRegisteredFirst,
    const std::function<Pointer(std::uint8_t, DiskStamp&)>& build) {
    static std::mutex lock;
    static std::map<std::string, std::pair<std::shared_ptr<const DiskStamp>, Pointer>> memo;

    const auto gameEditionMask = registry ? registry->GameEditionMask() : DetectGameEditionMask(game);
    const char* disabled = std::getenv("SIMS_DISABLED_DOWNLOADS");
    std::string downloads = "-";
    if (registry) {
        downloads.clear();
        for (const auto& [path, prefix] : DownloadFolders(*registry, lastRegisteredFirst))
            downloads += (downloads.empty() ? "" : "\n") + path + "\x01" + prefix.value_or("");
    }
    std::string key;
    for (const auto& part : {kind, Base::GetFullPath(game), std::to_string(gameEditionMask),
                             std::string(disabled ? disabled : ""), downloads}) {
        if (!key.empty()) key += '\0';
        key += part;
    }
    {
        const std::lock_guard guard(lock);
        if (const auto cached = memo.find(key); cached != memo.end() && cached->second.first->IsCurrent())
            return cached->second.second;
    }
    auto stamp = std::make_shared<DiskStamp>();
    auto path = build(gameEditionMask, *stamp);
    const std::lock_guard guard(lock);
    memo[key] = {stamp, path};
    return path;
}

CharacterSearchPath::Pointer CharacterSearchPath::Skins(const std::string& game, const ObjectRegistry* registry) {
    return Memoized("skins", game, registry, true, [&](std::uint8_t gameEditionMask, DiskStamp& stamp) {
        return BuildSkins(game, registry, gameEditionMask, stamp);
    });
}

CharacterSearchPath::Pointer CharacterSearchPath::BuildSkins(const std::string& game, const ObjectRegistry* registry,
                                                             std::uint8_t gameEditionMask, DiskStamp& stamp) {
    std::vector<std::string> folders{"GameData\\Skins"};
    const auto add = [&](std::initializer_list<std::string> more) { folders.insert(folders.end(), more.begin(), more.end()); };
    folders.emplace_back("GameData\\cmx");
    for (int index = 2; index < 11; index++) folders.push_back("GameData\\cmx" + std::to_string(index));
    folders.emplace_back("GameData\\cmxpreview");
    add({"GameData\\People1", "GameData\\People2", "GameData\\Accessories1", "GameData\\Accessories2"});
    if (gameEditionMask > 3)
        add({"ExpansionShared\\Skins", "ExpansionShared\\SkinsBuy", "ExpansionShared\\Animations",
             "ExpansionShared\\Skeletons", "TemplateNPCs", "ExpansionShared\\Accessories"});
    for (const auto& [bit, roots] : Packs)
        if ((gameEditionMask & bit) != 0)
            if (const auto root = Root(game, roots))
                add({*root + "\\Skins", *root + "\\Animations", *root + "\\Accessories"});
    if ((gameEditionMask & 0x01) != 0)
        if (const auto livinLarge = Root(game, LivinLarge)) add({*livinLarge + "\\ExpansionPackAssets"});
    for (auto& folder : ObjectRegistry::FanExpansionFolders(game)) folders.push_back(std::move(folder));
    return Build(game, folders, registry, true, stamp);
}

CharacterSearchPath::Pointer CharacterSearchPath::Textures(const std::string& game, const ObjectRegistry* registry) {
    return Memoized("textures", game, registry, false, [&](std::uint8_t gameEditionMask, DiskStamp& stamp) {
        return BuildTextures(game, registry, gameEditionMask, stamp);
    });
}

CharacterSearchPath::Pointer CharacterSearchPath::BuildTextures(const std::string& game, const ObjectRegistry* registry,
                                                                std::uint8_t gameEditionMask, DiskStamp& stamp) {
    std::vector<std::string> folders;
    const auto add = [&](std::initializer_list<std::string> more) { folders.insert(folders.end(), more.begin(), more.end()); };
    if (gameEditionMask > 3)
        add({"ExpansionShared\\Accessories", "ExpansionShared\\Skins", "ExpansionShared\\SkinsBuy", "TemplateNPCs"});
    for (const auto& [bit, roots] : Packs)
        if ((gameEditionMask & bit) != 0)
            if (const auto root = Root(game, roots)) add({*root + "\\Accessories", *root + "\\Skins"});
    if ((gameEditionMask & 0x01) != 0)
        if (const auto livinLarge = Root(game, LivinLarge)) add({*livinLarge + "\\ExpansionPackAssets"});
    const auto fan = ObjectRegistry::FanExpansionFolders(game);
    folders.insert(folders.begin(), fan.begin(), fan.end());
    add({"GameData\\Skins", "GameData\\Textures2", "GameData\\Textures"});
    return Build(game, folders, registry, false, stamp);
}

CharacterSearchPath::Pointer CharacterSearchPath::Animation(const std::string& game, const ObjectRegistry* registry) {
    return Memoized("animation", game, registry, true, [&](std::uint8_t, DiskStamp& stamp) {
        return Build(game, {"GameData\\Animation"}, registry, true, stamp);
    });
}

std::optional<std::string> CharacterSearchPath::Root(const std::string& game, const std::vector<std::string>& names) {
    for (const auto& name : names)
        if (ObjectRegistry::Resolve(game, name)) return name;
    return std::nullopt;
}

std::uint8_t CharacterSearchPath::DetectGameEditionMask(const std::string& game) {
    const auto hasFile = [&](const std::string& windowsPath) {
        const auto parts = NonEmptyParts(windowsPath);
        if (parts.empty()) return false;
        const auto folder = parts.size() == 1 ? std::optional<std::string>(game)
                                              : ObjectRegistry::Resolve(game, JoinParts(parts, parts.size() - 1));
        if (!folder || !Directory::Exists(*folder)) return false;
        const auto files = Directory::EnumerateFiles(*folder);
        return std::any_of(files.begin(), files.end(), [&](const std::string& path) {
            return Base::EqualsOrdinalIgnoreCase(Path::GetFileName(path), parts.back());
        });
    };

    const auto hasPackage = [&](const std::vector<std::string>& dirNames, const std::vector<std::string>& rootArchives) {
        for (const auto& dirName : dirNames) {
            const auto folder = ObjectRegistry::Resolve(game, dirName);
            if (folder && Directory::Exists(*folder) && !Directory::EnumerateFileSystemEntries(*folder).empty()) return true;
        }
        if (!Directory::Exists(game)) return false;
        for (const auto& entry : Directory::EnumerateFiles(game)) {
            const auto fileName = Path::GetFileName(entry);
            for (const auto& archive : rootArchives)
                if (Base::EqualsOrdinalIgnoreCase(fileName, archive)) return true;
        }
        return false;
    };

    std::uint8_t mask = 0x80;
    const auto add = [&](int bit, const std::string& ranger, const std::vector<std::string>& dirNames,
                         const std::vector<std::string>& archives) {
        if (hasFile("GameData\\" + ranger) || hasFile(ranger) || hasPackage(dirNames, archives))
            mask = static_cast<std::uint8_t>(mask | bit);
    };
    add(0x01, "Ranger.iff", LivinLarge, {"ExpansionPack.far", "ExpansionPack1.far"});
    add(0x02, "Ranger2.iff", {"ExpansionPack2"}, {"ExpansionPack2.far"});
    add(0x04, "Ranger3.iff", {"ExpansionPack3"}, {"ExpansionPack3.far"});
    add(0x08, "Ranger4.iff", {"ExpansionPack4"}, {"ExpansionPack4.far"});
    add(0x10, "RangerD.iff", {"Deluxe", "ExpansionPackGOLD"}, {"Deluxe.far", "ExpansionPackGOLD.far"});
    add(0x20, "Ranger5.iff", {"ExpansionPack5"}, {"ExpansionPack5.far"});
    add(0x40, "Ranger6.iff", {"ExpansionPack6"}, {"ExpansionPack6.far"});
    return mask;
}

CharacterSearchPath::Pointer CharacterSearchPath::Build(const std::string& game, const std::vector<std::string>& windowsFolders,
                                                        const ObjectRegistry* registry, bool lastRegisteredFirst,
                                                        DiskStamp& stamp) {
    std::map<std::string, std::shared_ptr<FarArchive>> archives;
    const auto openArchive = [&](const std::string& path) {
        if (const auto found = archives.find(path); found != archives.end()) return found->second;
        stamp.File(path);
        return archives[path] = FarArchive::Open(path);
    };
    std::vector<Folder> folders;
    std::vector<CharacterFile> files;
    std::deque<CharacterContainer> containers;
    CharacterContainer* loose = nullptr;  // the last loose-file container, reused for files of the same folder

    const auto diskFile = [&](const std::string& folder, const std::string& path) {
        const auto* pooled = Base::StringPool::Intern(folder);
        if (!loose || loose->Folder != pooled) loose = &containers.emplace_back(CharacterContainer{pooled, nullptr, nullptr});
        return CharacterFile(*loose, Base::StringPool::Intern(path));
    };

    const auto append = [&](std::vector<CharacterFile>& found) {
        files.insert(files.end(), found.begin(), found.end());
    };
    const auto farFiles = [](const std::string& directory) {
        return Directory::Ordered(Directory::EnumerateFilesWithExtension(directory, ".far"));
    };
    const auto ordered = [](const std::string& directory) { return Directory::Ordered(Directory::EnumerateFiles(directory)); };
    const auto orderedDirectories = [](const std::string& directory) {
        return Directory::Ordered(Directory::EnumerateDirectories(directory));
    };
    const auto addBucket = [&](std::vector<CharacterFile>& found, const std::shared_ptr<FarArchive>& archive,
                               const std::string& path, const std::string& folder, const Bucket& bucket) {
        if (bucket.empty()) return;
        const auto& container = containers.emplace_back(
            CharacterContainer{Base::StringPool::Intern(folder), Base::StringPool::Intern(path), archive});
        for (const auto at : bucket) found.emplace_back(container, archive->Entries()[at]);
    };

    const auto add = [&](const std::string& windowsFolder, const std::optional<std::string>& folder) {
        std::vector<std::string> sources;
        std::vector<CharacterFile> found;
        stamp.Chain(game, windowsFolder);
        stamp.Directory(folder);
        if (folder) {
            sources.push_back(*folder);
            for (const auto& path : ordered(*folder))
                if (!IsFar(path))
                    found.push_back(diskFile(windowsFolder, path));
        }
        const auto parts = Parts(windowsFolder);
        const auto parent = parts.size() > 1 ? ObjectRegistry::Resolve(game, JoinParts(parts, parts.size() - 1))
                                             : std::nullopt;
        const std::pair<std::optional<std::string>, std::string> places[] = {{folder, ""}, {parent, parts.back()}};
        for (const auto& [directory, prefix] : places) {
            if (!directory) continue;
            stamp.Directory(directory);
            for (const auto& path : farFiles(*directory)) {
                const auto archive = openArchive(path);
                const auto& dirIndex = DirectoryIndex(*archive);
                const auto bucket = dirIndex.find(prefix);
                if (bucket == dirIndex.end()) continue;
                sources.push_back(prefix.empty() ? path : path + "::" + prefix + "/");
                addBucket(found, archive, path, windowsFolder, bucket->second);
            }
        }
        const auto& leaf = parts.back();
        if (folder && (Base::EqualsOrdinalIgnoreCase(leaf, "Skins") || Base::EqualsOrdinalIgnoreCase(leaf, "SkinsBuy") ||
                       Base::EqualsOrdinalIgnoreCase(leaf, "Accessories") || Base::EqualsOrdinalIgnoreCase(leaf, "Textures"))) {
            const auto walkSubdirs = [&](const auto& self, const std::string& subRoot) -> void {
                stamp.Directory(subRoot);
                for (const auto& subDir : orderedDirectories(subRoot)) {
                    stamp.Directory(subDir);
                    std::vector<CharacterFile> subFiles;
                    for (const auto& path : ordered(subDir))
                        if (!IsFar(path))
                            subFiles.push_back(diskFile(windowsFolder, path));
                    if (!subFiles.empty()) {
                        sources.push_back(subDir);
                        found.insert(found.end(), subFiles.begin(), subFiles.end());
                    }
                    for (const auto& farPath : farFiles(subDir)) {
                        const auto archive = openArchive(farPath);
                        for (const auto& [subPrefix, bucket] : DirectoryIndex(*archive)) {
                            if (bucket.empty()) continue;
                            sources.push_back(subPrefix.empty() ? farPath : farPath + "::" + subPrefix + "/");
                            addBucket(found, archive, farPath, windowsFolder, bucket);
                        }
                    }
                    self(self, subDir);
                }
            };
            walkSubdirs(walkSubdirs, *folder);
        }
        if (sources.empty()) return;
        folders.emplace_back(windowsFolder, std::move(sources));
        append(found);
    };

    Names seenDownloadDirs;
    Names seenArchivePrefixes;

    for (const auto& windowsFolder : windowsFolders) add(windowsFolder, ObjectRegistry::Resolve(game, windowsFolder));
    if (registry)
        for (const auto& [downloadPath, archivePrefix] : DownloadFolders(*registry, lastRegisteredFirst)) {
            if (!archivePrefix) {
                const auto fullDir = Base::GetFullPath(downloadPath);
                seenDownloadDirs.insert(fullDir);
                stamp.Directory(fullDir);
                if (Directory::Exists(fullDir))
                    for (const auto& farPath : farFiles(fullDir))
                        seenArchivePrefixes.insert(Base::GetFullPath(farPath) + std::string(1, '\0'));
                add(WindowsRelative(game, downloadPath), downloadPath);
                continue;
            }

            const auto archive = openArchive(downloadPath);
            auto prefixWindows = *archivePrefix;
            std::replace(prefixWindows.begin(), prefixWindows.end(), '/', '\\');
            const auto logicalFolder = WindowsRelative(game, downloadPath) + "\\" + prefixWindows;
            const auto& dirIndex = DirectoryIndex(*archive);
            auto normalizedPrefix = *archivePrefix;
            std::replace(normalizedPrefix.begin(), normalizedPrefix.end(), '\\', '/');
            seenArchivePrefixes.insert(Base::GetFullPath(downloadPath) + std::string(1, '\0') + normalizedPrefix);
            const auto bucket = dirIndex.find(normalizedPrefix);
            if (bucket != dirIndex.end() && !bucket->second.empty()) {
                std::vector<CharacterFile> found;
                addBucket(found, archive, downloadPath, logicalFolder, bucket->second);
                folders.emplace_back(logicalFolder, std::vector<std::string>{downloadPath + "::" + *archivePrefix + "/"});
                append(found);
            }
        }

    stamp.Directory(game);
    stamp.File(Path::Combine(game, ".disabled-downloads.txt"));
    const auto disabledList = LoadDisabledDownloads(game);
    std::optional<Names> disabledDownloads;
    if (disabledList) disabledDownloads.emplace(disabledList->begin(), disabledList->end());

    // Every archive member folder not yet listed, under the archive's logical folder.
    const auto addArchiveFolders = [&](const std::string& farPath, const std::string& logicalFolder, bool isRootArchive) {
        const auto archive = openArchive(farPath);
        const auto fullFar = Base::GetFullPath(farPath);
        for (const auto& [prefix, bucket] : DirectoryIndex(*archive)) {
            if (bucket.empty() || !seenArchivePrefixes.insert(fullFar + std::string(1, '\0') + prefix).second) continue;
            auto prefixWindows = prefix;
            std::replace(prefixWindows.begin(), prefixWindows.end(), '/', '\\');
            const auto archiveLogical = prefix.empty() ? logicalFolder
                                        : (isRootArchive ? std::string("Downloads") : logicalFolder) + "\\" + prefixWindows;
            const auto sourceLabel = prefix.empty() ? farPath : farPath + "::" + prefix + "/";
            std::vector<CharacterFile> found;
            addBucket(found, archive, farPath, archiveLogical, bucket);
            folders.emplace_back(archiveLogical, std::vector<std::string>{sourceLabel});
            append(found);
        }
    };

    if (const auto downloadRoot = ObjectRegistry::Resolve(game, "Downloads")) {
        const auto walkDownloads = [&](const auto& self, const std::string& dir) -> void {
            stamp.Directory(dir);
            const auto fullDir = Base::GetFullPath(dir);
            const auto logicalFolder = WindowsRelative(game, dir);
            if (seenDownloadDirs.insert(fullDir).second) {
                std::vector<CharacterFile> looseFound;
                for (const auto& path : ordered(dir))
                    if (!IsFar(path))
                        looseFound.push_back(diskFile(logicalFolder, path));
                if (!looseFound.empty()) {
                    folders.emplace_back(logicalFolder, std::vector<std::string>{dir});
                    append(looseFound);
                }
            }

            for (const auto& farPath : farFiles(dir)) addArchiveFolders(farPath, logicalFolder, false);

            const bool isTopLevel = Base::EqualsOrdinalIgnoreCase(fullDir, Base::GetFullPath(*downloadRoot));
            for (const auto& subDir : orderedDirectories(dir)) {
                if (isTopLevel && disabledDownloads && disabledDownloads->contains(Path::GetFileName(subDir))) continue;
                self(self, subDir);
            }
        };

        walkDownloads(walkDownloads, *downloadRoot);
    } else if (Directory::Exists(game)) {
        const auto matches = farFiles(game);
        for (const auto& farPath : matches)
            if (Base::EqualsOrdinalIgnoreCase(Path::GetFileName(farPath), "Downloads.far")) {
                addArchiveFolders(farPath, "Downloads", true);
                break;
            }
    }
    return Pointer(new CharacterSearchPath(std::move(folders), std::move(containers), std::move(files)));
}

std::optional<std::vector<std::string>> CharacterSearchPath::LoadDisabledDownloads(const std::string& game) {
    std::optional<std::vector<std::string>> disabledDownloads;
    const auto disabledMarkerPath = Path::Combine(game, ".disabled-downloads.txt");
    if (Base::FileExists(disabledMarkerPath)) {
        try {
            std::vector<std::string> lines;
            for (const auto& line : Base::ReadAllLines(disabledMarkerPath))
                if (const auto trimmed = Base::Trim(line); !trimmed.empty()) lines.emplace_back(trimmed);
            disabledDownloads = std::move(lines);
        } catch (const std::exception&) {
        }
    }
    if (const char* environment = std::getenv("SIMS_DISABLED_DOWNLOADS"); environment && *environment) {
        if (!disabledDownloads) disabledDownloads.emplace();
        std::string tokens = environment;
        for (auto& c : tokens)
            if (c == '\n' || c == '\r') c = ';';
        for (const auto part : Base::Split(tokens, ';'))
            if (const auto token = Base::Trim(part); !token.empty()) disabledDownloads->emplace_back(token);
    }
    return disabledDownloads;
}

std::vector<CharacterSearchPath::DownloadFolder> CharacterSearchPath::DownloadFolders(const ObjectRegistry& registry,
                                                                                      bool lastRegisteredFirst) {
    Names seen;
    auto entries = registry.Entries();
    if (lastRegisteredFirst) std::reverse(entries.begin(), entries.end());
    std::vector<DownloadFolder> folders;
    for (const auto& entry : entries) {
        if (entry->Scan != ObjectScan::Downloads) continue;
        const auto separator = entry->Source.find("::");
        if (separator != std::string::npos) {
            const auto archive = entry->Source.substr(0, separator);
            auto item = entry->Source.substr(separator + 2);
            std::replace(item.begin(), item.end(), '\\', '/');
            const auto slash = item.rfind('/');
            const auto prefix = slash == std::string::npos ? std::string() : item.substr(0, slash);
            if (seen.insert(archive + std::string(1, '\0') + prefix).second) folders.emplace_back(archive, prefix);
        } else if (const auto folder = Path::GetDirectoryName(entry->Source); folder && seen.insert(*folder).second) {
            folders.emplace_back(*folder, std::nullopt);
        }
    }
    return folders;
}

}  // namespace SimsEngine::Content
