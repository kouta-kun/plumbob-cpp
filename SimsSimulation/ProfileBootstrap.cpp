#include "SimsSimulation/ProfileBootstrap.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <set>
#include <vector>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsSimulation/Neighborhoods.hpp"

namespace SimsSimulation {

using Base::Json;
using SimsEngine::Formats::IffChunk;
using SimsEngine::Formats::IffFile;
using SimsEngine::Formats::ResourceType;
namespace fs = std::filesystem;

namespace {

const char* const TemplateDirectories[] = {"TemplateCommunity", "TemplateDowntown", "TemplateVacation", "TemplateStudiotown",
                                           "TemplateMagicTown"};

struct ResourceChunk {
    std::uint16_t Id = 0;
    Base::Bytes Bytes;
};
struct UserDataSource {
    std::string Name;
    std::string Path;
};

bool Is(std::string_view a, std::string_view b) { return Base::EqualsOrdinalIgnoreCase(a, b); }
bool StartsWith(std::string_view value, std::string_view prefix) {
    return value.size() >= prefix.size() && Is(value.substr(0, prefix.size()), prefix);
}
bool EndsWith(std::string_view value, std::string_view suffix) {
    return value.size() >= suffix.size() && Is(value.substr(value.size() - suffix.size()), suffix);
}

std::string Join(const std::string& a, const std::string& b) { return Base::Path::Combine(a, b); }
std::string FileName(const std::string& path) { return Base::Path::GetFileName(path); }
bool DirectoryExists(const std::string& path) { return Base::Directory::Exists(path); }
bool Exists(const std::string& path) { return Base::FileExists(path) || DirectoryExists(path); }
bool IsLink(const std::string& path) {
    std::error_code error;
    return fs::is_symlink(path, error);
}

std::string TrimSeparators(std::string path) {
    while (!path.empty() && path.back() == '/') path.pop_back();
    return path;
}

void ClearReadOnlyAttribute(const std::string& path) {
    std::error_code error;
    fs::permissions(path, fs::perms::owner_write, fs::perm_options::add, error);
}

void CopyProfileFile(const std::string& source, const std::string& destination, bool overwrite = false) {
    if (Base::FileExists(destination)) {
        ClearReadOnlyAttribute(destination);
        if (!overwrite) Base::DeleteFile(destination);
    }
    std::error_code error;
    fs::copy_file(source, destination, overwrite ? fs::copy_options::overwrite_existing : fs::copy_options::none, error);
    if (error) throw Base::IOException("Could not copy '" + source + "' to '" + destination + "': " + error.message());
    // File.Copy keeps the modification time.
    const auto written = fs::last_write_time(source, error);
    if (!error) fs::last_write_time(destination, written, error);
    ClearReadOnlyAttribute(destination);
}

void MoveDirectory(const std::string& from, const std::string& to) {
    if (Exists(to)) throw Base::IOException("Cannot create '" + to + "' because it already exists.");
    std::error_code error;
    fs::rename(from, to, error);
    if (error) throw Base::IOException("Could not move '" + from + "': " + error.message());
}

void DeleteDirectorySafely(const std::string& directory) {
    if (!DirectoryExists(directory)) return;
    std::error_code error;
    fs::remove_all(directory, error);
    if (!error) return;
    for (fs::recursive_directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
        ClearReadOnlyAttribute(it->path().string());
    fs::remove_all(directory, error);
}

// Removes what it names when the scope is left, as the C#'s finally blocks do.
struct Discard {
    std::string Directory;
    std::string File;
    ~Discard() {
        try {
            if (!Directory.empty()) DeleteDirectorySafely(Directory);
            if (!File.empty() && Base::FileExists(File)) Base::DeleteFile(File);
        } catch (const std::exception&) {
        }
    }
};

bool IsUserDataDirectoryName(const std::string& name) {
    constexpr std::string_view prefix = "UserData";
    if (Is(name, prefix)) return true;
    if (!StartsWith(name, prefix)) return false;
    const auto suffix = std::string_view(name).substr(prefix.size());
    if (suffix.empty() || !std::all_of(suffix.begin(), suffix.end(), [](char c) { return c >= '0' && c <= '9'; })) return false;
    const auto index = Base::TryParseInt32(suffix);
    return index && *index >= 1 && *index <= Neighborhoods::Maximum;
}

int UserDataDirectoryIndex(const std::string& name) {
    if (Is(name, "UserData")) return 1;
    const auto index = name.size() > 8 ? Base::TryParseInt32(std::string_view(name).substr(8)) : std::nullopt;
    return index.value_or(0x7FFFFFFF);
}

std::vector<UserDataSource> FindUserDataDirectories(const std::string& root) {
    if (!DirectoryExists(root)) return {};
    std::vector<std::pair<int, std::string>> found;
    for (const auto& path : Base::Directory::EnumerateDirectories(root))
        if (IsUserDataDirectoryName(FileName(path))) found.emplace_back(UserDataDirectoryIndex(FileName(path)), path);
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<UserDataSource> sources;
    for (std::size_t i = 0; i < found.size(); i++) {
        const auto& [index, path] = found[i];
        if (i > 0 && found[i - 1].first == index)
            throw Base::InvalidDataException("The selected Sims installation has duplicate UserData directories.");
        sources.push_back({index == 1 ? "UserData" : "UserData" + std::to_string(index), path});
    }
    return sources;
}

bool IsExcludedNeighborhoodSubdirectory(const std::string& name) {
    return IsUserDataDirectoryName(name) || Is(name, "Web Templates") || Is(name, "Web_Templates") ||
           Is(name, "Other Web Templates") || Is(name, "Web Pages");
}

std::vector<std::string> EnumerateNeighborhoodFiles(const std::string& source) {
    std::vector<std::string> files;
    std::vector<std::string> pending = {source};
    while (!pending.empty()) {
        const auto directory = pending.back();
        pending.pop_back();
        const bool isRoot = directory == source;
        for (const auto& file : Base::Directory::EnumerateFiles(directory))
            if (!IsLink(file)) files.push_back(file);
        for (const auto& child : Base::Directory::EnumerateDirectories(directory)) {
            if (IsLink(child)) continue;
            if (isRoot && IsExcludedNeighborhoodSubdirectory(FileName(child))) continue;
            pending.push_back(child);
        }
    }
    return files;
}

// Copies the files under source into target, refusing a path that would leave it.
void CopyInto(const std::vector<std::string>& files, const std::string& source, const std::string& target, const char* escape) {
    for (const auto& file : files) {
        const auto destination = Base::GetFullPath(Join(target, Base::Path::GetRelativePath(source, file)));
        if (!destination.starts_with(TrimSeparators(target) + "/")) throw Base::InvalidDataException(escape);
        Base::CreateDirectory(Base::Path::GetDirectoryName(destination).value_or(target));
        CopyProfileFile(file, destination);
    }
}

std::optional<std::string> FindSubdirectoryIgnoreCase(const std::string& parent, const std::string& name) {
    const auto direct = Join(parent, name);
    if (DirectoryExists(direct)) return direct;
    if (!DirectoryExists(parent)) return std::nullopt;
    for (const auto& directory : Base::Directory::EnumerateDirectories(parent))
        if (Is(FileName(directory), name)) return directory;
    return std::nullopt;
}

// EnumerateFiles with a case-insensitive pattern; such an enumeration passes over hidden files.
std::vector<std::string> MatchingFiles(const std::string& directory, std::string_view prefix, std::string_view suffix) {
    std::vector<std::string> files;
    for (const auto& file : Base::Directory::EnumerateFiles(directory)) {
        const auto name = FileName(file);
        if (!name.starts_with('.') && StartsWith(name, prefix) && EndsWith(name, suffix)) files.push_back(file);
    }
    return files;
}

std::uint32_t ChunkSize(const Base::Bytes& data, std::size_t offset) {
    return Base::BinaryPrimitives::ReadUInt32BigEndian(Base::ByteSpan(data).subspan(offset + 4, 4));
}
std::uint16_t ChunkId(const Base::Bytes& data, std::size_t offset) {
    return Base::BinaryPrimitives::ReadUInt16BigEndian(Base::ByteSpan(data).subspan(offset + 8, 2));
}
bool IsStringChunk(const Base::Bytes& data, std::size_t offset) {
    return std::equal(data.begin() + static_cast<std::ptrdiff_t>(offset), data.begin() + static_cast<std::ptrdiff_t>(offset) + 4, "STR#");
}

std::vector<ResourceChunk> ReadResourceStringChunks(const Base::Bytes& data) {
    constexpr std::string_view signature = "IFF FILE 2.";
    if (data.size() < 64 || !std::equal(signature.begin(), signature.end(), data.begin()))
        throw Base::InvalidDataException("Invalid IFF resource while merging neighborhood routes");
    std::vector<ResourceChunk> chunks;
    std::size_t offset = 64;
    while (offset < data.size()) {
        if (data.size() - offset < 76) throw Base::InvalidDataException("Truncated IFF resource while merging neighborhood routes");
        const auto size = ChunkSize(data, offset);
        if (size < 76 || size > data.size() - offset)
            throw Base::InvalidDataException("Invalid IFF resource chunk while merging neighborhood routes");
        if (IsStringChunk(data, offset))
            chunks.push_back({ChunkId(data, offset), Base::Bytes(data.begin() + static_cast<std::ptrdiff_t>(offset),
                                                                 data.begin() + static_cast<std::ptrdiff_t>(offset + size))});
        offset += size;
    }
    return chunks;
}

std::optional<ResourceChunk> ReadStringChunk(const std::string& path, std::uint16_t id) {
    if (!Base::FileExists(path)) return std::nullopt;
    for (auto& chunk : ReadResourceStringChunks(Base::ReadAllBytes(path)))
        if (chunk.Id == id) return std::move(chunk);
    return std::nullopt;
}

// Writes the new content beside the file and renames it into place.
void Replace(const std::string& destination, const std::string& temporary, const Base::Bytes& content) {
    Discard discard{"", temporary};
    Base::WriteAllBytes(temporary, content);
    ClearReadOnlyAttribute(destination);
    Base::MoveFile(temporary, destination, true);
}

void MergeMissingStringChunks(const std::string& destination, const std::string& source) {
    auto content = Base::ReadAllBytes(destination);
    std::set<std::uint16_t> existing;
    for (const auto& chunk : ReadResourceStringChunks(content)) existing.insert(chunk.Id);
    bool added = false;
    for (const auto& chunk : ReadResourceStringChunks(Base::ReadAllBytes(source))) {
        if (!existing.insert(chunk.Id).second) continue;
        content.insert(content.end(), chunk.Bytes.begin(), chunk.Bytes.end());
        added = true;
    }
    if (added) Replace(destination, destination + ".merge-" + Base::NewGuidN(), content);
}

std::size_t TableLength(const std::string& path, std::uint16_t id) {
    try {
        const auto chunk = ReadStringChunk(path, id);
        return chunk ? chunk->Bytes.size() : 0;
    } catch (const Base::InvalidDataException&) {
        return 0;
    }
}

// The template whose table is longer than the profile's, if any.
std::optional<std::string> LongestTemplate(const std::string& gameDirectory, const std::string& file, std::uint16_t id,
                                           std::size_t length) {
    std::optional<std::string> best;
    for (const auto* name : TemplateDirectories) {
        const auto templateDir = FindSubdirectoryIgnoreCase(gameDirectory, name);
        if (!templateDir) continue;
        const auto source = Join(*templateDir, file);
        const auto candidate = TableLength(source, id);
        if (candidate > length) {
            best = source;
            length = candidate;
        }
    }
    return best;
}

void UseLongestStreetNames(const std::string& gameDirectory, const std::string& userData) {
    const auto destination = Join(userData, "StreetNames.iff");
    if (const auto best = LongestTemplate(gameDirectory, "StreetNames.iff", 2001, TableLength(destination, 2001)))
        CopyProfileFile(*best, destination, true);
}

void UseLongestLotZoning(const std::string& gameDirectory, const std::string& userData) {
    const auto destination = Join(userData, "LotZoning.iff");
    const auto initialLength = TableLength(destination, 1);
    const auto best = LongestTemplate(gameDirectory, "LotZoning.iff", 1, initialLength);
    if (best && initialLength == 0) CopyProfileFile(*best, destination, true);
}

void UpgradeBaseNeighborhoodLayout(const std::string& gameDirectory, const std::string& userData) {
    const auto destination = Join(userData, "LotLocations.iff");
    const auto baseline = ReadStringChunk(Join(Join(gameDirectory, "GameData"), "LotLocations.iff"), 1);
    const auto current = ReadStringChunk(destination, 1);
    if (!baseline || !current || current->Bytes != baseline->Bytes) return;

    std::optional<ResourceChunk> replacement;
    for (const std::string source : {"UserData/LotLocations.iff", "TemplateUserData/LotLocations.iff"}) {
        auto candidate = ReadStringChunk(Join(gameDirectory, source), 1);
        if (candidate && candidate->Bytes != baseline->Bytes) {
            replacement = std::move(candidate);
            break;
        }
    }
    if (!replacement) return;

    const auto original = Base::ReadAllBytes(destination);
    Base::Bytes output(original.begin(), original.begin() + std::min<std::size_t>(64, original.size()));
    std::size_t offset = 64;
    bool replaced = false;
    while (offset < original.size()) {
        if (original.size() - offset < 76)
            throw Base::InvalidDataException("Truncated neighborhood resource while updating its base lot layout");
        const auto size = ChunkSize(original, offset);
        if (size < 76 || size > original.size() - offset)
            throw Base::InvalidDataException("Invalid neighborhood resource while updating its base lot layout");
        if (!replaced && IsStringChunk(original, offset) && ChunkId(original, offset) == 1) {
            output.insert(output.end(), replacement->Bytes.begin(), replacement->Bytes.end());
            replaced = true;
        } else {
            output.insert(output.end(), original.begin() + static_cast<std::ptrdiff_t>(offset),
                          original.begin() + static_cast<std::ptrdiff_t>(offset + size));
        }
        offset += size;
    }
    if (!replaced) throw Base::InvalidDataException("Neighborhood resource has no base lot layout to update");
    Replace(destination, destination + ".layout-" + Base::NewGuidN(), output);
}

void UpdateTables(const std::string& gameDirectory, const std::string& userData) {
    UseLongestStreetNames(gameDirectory, userData);
    UseLongestLotZoning(gameDirectory, userData);
    UpgradeBaseNeighborhoodLayout(gameDirectory, userData);
}

void MergeNeighborhoodTemplates(const std::string& gameDirectory, const std::string& userData) {
    Base::CreateDirectory(Join(userData, "Houses"));
    for (const auto* name : TemplateDirectories) {
        const auto templateDirectory = FindSubdirectoryIgnoreCase(gameDirectory, name);
        if (!templateDirectory) continue;
        for (const auto& file : MatchingFiles(*templateDirectory, "", ".iff")) {
            const auto filename = FileName(file);
            // The C# set of neighborhood files is case sensitive.
            const bool neighborhoodFile =
                filename == "LotLocations.iff" || filename == "LotZoning.iff" || filename == "StreetNames.iff";
            const auto target = Join(neighborhoodFile ? userData : Join(userData, "Houses"), filename);
            if (!Base::FileExists(target))
                CopyProfileFile(file, target);
            else if (Is(filename, "LotLocations.iff"))
                MergeMissingStringChunks(target, file);
        }
    }
    UpdateTables(gameDirectory, userData);
}

void OfferUnleashedFamilies(const std::string& gameDirectory, const std::string& userData) {
    const auto templates = Join(gameDirectory, "TemplateFamilyUnleashed");
    if (!DirectoryExists(Join(gameDirectory, "ExpansionPack5")) || !DirectoryExists(templates)) return;
    const auto house = [](const IffChunk& family) {
        const auto data = family.Data();
        return data.Length() >= 16 ? Base::BinaryPrimitives::ReadInt32LittleEndian(data.Span().subspan(12)) : 0;
    };
    const auto famiType = ResourceType::Parse("FAMI");
    const auto neighborhood = Join(userData, "Neighborhood.iff");
    std::set<int> occupied;
    if (Base::FileExists(neighborhood)) {
        const auto iff = IffFile::Open(neighborhood);
        for (const auto* family : iff.OfType(famiType))
            if (const int number = house(*family); number > 0) occupied.insert(number);
    }
    const auto import = Join(userData, "Import");
    for (const auto& file : MatchingFiles(templates, "", ".FAM")) {
        try {
            const auto iff = IffFile::Open(file);
            const auto families = iff.OfType(famiType);
            if (families.empty() || house(*families.front()) <= 0 || occupied.contains(house(*families.front()))) continue;
            Base::CreateDirectory(import);
            const auto target = Join(import, FileName(file));
            if (!Base::FileExists(target)) CopyProfileFile(file, target);
        } catch (const Base::Exception& error) {
            std::fprintf(stderr, "SimsSimulation: skipped %s: %s\n", FileName(file).c_str(), error.what());
        }
    }
}

void EnsureNeighborhoodRoutes(const std::string& gameDirectory, const std::string& userData) {
    const auto destination = Join(userData, "LotLocations.iff");
    Base::CreateDirectory(Join(userData, "Houses"));
    for (const auto* name : TemplateDirectories) {
        const auto templateDir = FindSubdirectoryIgnoreCase(gameDirectory, name);
        if (!templateDir) continue;
        for (const auto& file : MatchingFiles(*templateDir, "House", ".iff")) {
            const auto houseDest = Join(Join(userData, "Houses"), FileName(file));
            if (!Base::FileExists(houseDest)) CopyProfileFile(file, houseDest);
        }
        const auto source = Join(*templateDir, "LotLocations.iff");
        if (!Base::FileExists(source)) continue;
        if (!Base::FileExists(destination))
            CopyProfileFile(source, destination);
        else
            MergeMissingStringChunks(destination, source);
    }
    UpdateTables(gameDirectory, userData);
}

bool Import(const std::string& gameDirectory, const std::string& profileDirectory, const std::optional<std::string>& onlySource) {
    const auto game = Base::GetFullPath(gameDirectory);
    const auto profile = Base::GetFullPath(profileDirectory);
    const auto allSources = FindUserDataDirectories(game);
    if (allSources.empty()) throw Base::IOException("The selected Sims installation has no UserData directories.");

    if (onlySource) {
        auto existingDestination = Join(profile, *onlySource);
        if (!DirectoryExists(existingDestination) && Is(*onlySource, "UserData")) {
            const auto numberedBase = Join(profile, "UserData1");
            if (DirectoryExists(numberedBase)) existingDestination = numberedBase;
        }
        if (DirectoryExists(existingDestination)) {
            EnsureNeighborhoodRoutes(game, existingDestination);
            return false;
        }
    }

    std::vector<UserDataSource> sources;
    for (const auto& source : allSources)
        if (!onlySource || Is(source.Name, *onlySource)) sources.push_back(source);
    if (sources.empty()) return false;

    Base::CreateDirectory(profile);
    bool imported = false;
    for (const auto& source : sources) {
        const auto destination = Join(profile, source.Name);
        if (DirectoryExists(destination)) {
            EnsureNeighborhoodRoutes(game, destination);
            continue;
        }
        if (Base::FileExists(destination))
            throw Base::InvalidDataException("The native profile " + source.Name + " path is a file, not a directory.");

        const auto sourceFiles = EnumerateNeighborhoodFiles(source.Path);
        if (sourceFiles.empty())
            throw Base::InvalidDataException("The selected Sims installation has an empty " + source.Name + " directory.");

        const auto staging = Join(profile, source.Name + ".importing-" + Base::NewGuidN());
        Base::CreateDirectory(staging);
        Discard discard{staging, ""};
        CopyInto(sourceFiles, source.Path, staging, "An imported path escapes the native profile.");

        MergeNeighborhoodTemplates(game, staging);
        if (source.Name == "UserData") OfferUnleashedFamilies(game, staging);

        try {
            MoveDirectory(staging, destination);
            const auto importedNgh = Join(destination, "Neighborhood.iff");
            if (Base::FileExists(importedNgh)) {
                std::error_code error;
                fs::last_write_time(importedNgh, fs::file_time_type::clock::now(), error);
            }
            imported = true;
        } catch (const Base::IOException&) {
            if (!DirectoryExists(destination)) throw;
            EnsureNeighborhoodRoutes(game, destination);
        }
    }
    return imported;
}

void ValidateOriginalIFF(const std::string& path) {
    try {
        const auto iff = IffFile::Open(path);
        if (iff.Chunks().empty()) throw Base::InvalidDataException("The resource contains no IFF chunks.");
    } catch (const std::exception&) {
        throw Base::InvalidDataException("The selected original save contains an invalid IFF file: " + FileName(path) + ".");
    }
}

bool HasNeighborhoodIff(const std::optional<std::string>& directory) {
    if (!directory || !DirectoryExists(*directory)) return false;
    const auto files = Base::Directory::EnumerateFiles(*directory);
    return std::any_of(files.begin(), files.end(), [](const std::string& f) { return Is(FileName(f), "Neighborhood.iff"); });
}

bool HasStartingFamilies(const std::optional<std::string>& directory) {
    if (!directory || !DirectoryExists(*directory)) return false;
    if (const auto characters = FindSubdirectoryIgnoreCase(*directory, "Characters")) {
        for (const auto& file : Base::Directory::EnumerateFiles(*characters))
            if (FileName(file).ends_with(".iff")) return true;
    }
    for (const auto& file : Base::Directory::EnumerateFiles(*directory)) {
        if (!Is(FileName(file), "Neighborhood.iff")) continue;
        try {
            const auto iff = IffFile::Open(file);
            const auto families = iff.OfType(ResourceType::Parse("FAMI"));
            return std::any_of(families.begin(), families.end(), [](const IffChunk* c) { return c->Id != 0; });
        } catch (const std::exception&) {
            return false;
        }
    }
    return false;
}

std::optional<std::string> ResolveFactoryNeighborhoodSource(const std::string& game, int neighborhood,
                                                            std::optional<bool> includeStartingFamilies = std::nullopt) {
    const auto numberedName = "UserData" + std::to_string(neighborhood);
    if (!includeStartingFamilies && neighborhood >= 2) {
        const auto exactNumbered = FindSubdirectoryIgnoreCase(game, numberedName);
        if (HasNeighborhoodIff(exactNumbered)) return exactNumbered;
    }

    const bool withFamilies = includeStartingFamilies.value_or(neighborhood == 1);
    const auto templateRoot = FindSubdirectoryIgnoreCase(game, "TemplateUserData");
    if (withFamilies) {
        if (neighborhood >= 2) {
            const auto numberedWithFamilies = FindSubdirectoryIgnoreCase(game, numberedName);
            if (HasNeighborhoodIff(numberedWithFamilies) && HasStartingFamilies(numberedWithFamilies)) return numberedWithFamilies;
        }

        const auto factoryUser1 = templateRoot ? FindSubdirectoryIgnoreCase(*templateRoot, "UserData") : std::nullopt;
        if (HasNeighborhoodIff(factoryUser1)) return factoryUser1;
        const auto baseUser = FindSubdirectoryIgnoreCase(game, "UserData");
        if (HasNeighborhoodIff(baseUser)) return baseUser;
        if (HasNeighborhoodIff(templateRoot)) return templateRoot;
        return std::nullopt;
    }

    if (HasNeighborhoodIff(templateRoot)) return templateRoot;
    const auto numbered = FindSubdirectoryIgnoreCase(game, "UserData" + std::to_string(std::max(2, neighborhood)));
    if (HasNeighborhoodIff(numbered)) return numbered;
    const auto anyNumbered = FindSubdirectoryIgnoreCase(game, "UserData2");
    if (HasNeighborhoodIff(anyNumbered)) return anyNumbered;
    const auto fallbackBase = FindSubdirectoryIgnoreCase(game, "UserData");
    return HasNeighborhoodIff(fallbackBase) ? fallbackBase : std::nullopt;
}

void StageNeighborhoodDirectory(const std::string& game, const std::string& sourcePath, const std::string& staging,
                                bool seedUnleashedFamilies) {
    const auto sourceFiles = EnumerateNeighborhoodFiles(sourcePath);
    if (sourceFiles.empty()) throw Base::InvalidDataException("Factory source '" + sourcePath + "' has no files.");
    Base::CreateDirectory(staging);
    CopyInto(sourceFiles, sourcePath, staging, "A factory neighborhood path escapes staging.");
    MergeNeighborhoodTemplates(game, staging);
    if (seedUnleashedFamilies) OfferUnleashedFamilies(game, staging);
}

bool IsTransientStagingName(const std::string& name) {
    for (const char* marker :
         {".importing-", ".resetting-", ".creating-", ".restoring-", ".staging-", ".old-", ".deleting-"})
        if (name.find(marker) != std::string::npos) return true;
    return false;
}

bool BelongsToNeighborhood(const std::string& fileName, int targetNeighborhood) {
    constexpr std::string_view prefix = "neighborhood";
    if (StartsWith(fileName, prefix)) {
        const auto rest = std::string_view(fileName).substr(prefix.size());
        std::size_t digits = 0;
        while (digits < rest.size() && rest[digits] >= '0' && rest[digits] <= '9') digits++;
        if (digits > 0 && digits < rest.size() && rest[digits] == '-') {
            if (const auto parsed = Base::TryParseInt32(rest.substr(0, digits))) return *parsed == targetNeighborhood;
        }
    }
    return targetNeighborhood == 1;
}

}  // namespace

bool ProfileBootstrap::EnsureImported(const std::string& gameDirectory, const std::string& profileDirectory) {
    return Import(gameDirectory, profileDirectory, std::nullopt);
}

bool ProfileBootstrap::EnsureNeighborhoodImported(const std::string& gameDirectory, const std::string& profileDirectory,
                                                  int neighborhood) {
    if (neighborhood < 1 || neighborhood > Neighborhoods::Maximum) throw Base::ArgumentOutOfRangeException("neighborhood");
    return Import(gameDirectory, profileDirectory, neighborhood == 1 ? "UserData" : "UserData" + std::to_string(neighborhood));
}

Json ProfileBootstrap::ImportOriginalUserData(const std::string& gameDirectory, const std::string& dataRootDirectory,
                                              const std::string& sourceDirectory, const std::string& profileId) {
    ValidateProfileId(profileId);

    const auto game = Base::GetFullPath(gameDirectory);
    const auto dataRoot = Base::GetFullPath(dataRootDirectory);
    const auto selectedSource = TrimSeparators(Base::GetFullPath(sourceDirectory));
    if (!DirectoryExists(selectedSource)) throw Base::IOException("The selected original save folder does not exist.");
    const auto sourceRoot = IsUserDataDirectoryName(FileName(selectedSource))
                                ? Base::Path::GetDirectoryName(selectedSource).value_or(selectedSource)
                                : selectedSource;
    auto userDataSources = FindUserDataDirectories(sourceRoot);
    if (userDataSources.empty() && Base::FileExists(Join(selectedSource, "Neighborhood.iff")))
        userDataSources = {{"UserData", selectedSource}};
    if (std::none_of(userDataSources.begin(), userDataSources.end(), [](const auto& s) { return Is(s.Name, "UserData"); }))
        throw Base::InvalidDataException("The selected original save folder has no base UserData neighborhood.");

    std::vector<std::pair<UserDataSource, std::vector<std::string>>> sourcesWithFiles;
    int importedHouseCount = 0;
    int importedFileCount = 0;
    for (const auto& source : userDataSources) {
        const auto sourceFiles = EnumerateNeighborhoodFiles(source.Path);
        const auto neighborhoodFile = std::find_if(sourceFiles.begin(), sourceFiles.end(), [&](const std::string& file) {
            return Is(Base::Path::GetRelativePath(source.Path, file), "Neighborhood.iff");
        });
        if (neighborhoodFile == sourceFiles.end())
            throw Base::InvalidDataException("The selected original save's " + source.Name + " directory has no Neighborhood.iff.");
        ValidateOriginalIFF(*neighborhoodFile);
        std::vector<std::string> importedHouses;
        for (const auto& file : sourceFiles) {
            const auto relative = Base::Path::GetRelativePath(source.Path, file);
            if (Is(Base::Path::GetDirectoryName(relative).value_or(""), "Houses") && StartsWith(FileName(relative), "House") &&
                Is(Base::Path::GetExtension(relative), ".iff"))
                importedHouses.push_back(file);
        }
        if (importedHouses.empty())
            throw Base::InvalidDataException("The selected original save's " + source.Name +
                                             " directory has no household lots under Houses/.");
        for (const auto& house : importedHouses) ValidateOriginalIFF(house);
        importedHouseCount += static_cast<int>(importedHouses.size());
        importedFileCount += static_cast<int>(sourceFiles.size());
        sourcesWithFiles.emplace_back(source, sourceFiles);
    }

    const auto profileDirectory = Join(Join(Join(dataRoot, "runtime"), "profiles"), profileId);
    if (Exists(profileDirectory))
        throw Base::IOException("Profile '" + profileId + "' already exists; the importer never overwrites profiles.");
    const auto staging = profileDirectory + ".importing-" + Base::NewGuidN();
    Base::CreateDirectory(staging);
    Discard discard{staging, ""};
    for (const auto& [source, sourceFiles] : sourcesWithFiles) {
        const auto stagingUserData = Join(staging, source.Name);
        Base::CreateDirectory(stagingUserData);
        CopyInto(sourceFiles, source.Path, stagingUserData, "An imported path escapes the profile.");
        MergeNeighborhoodTemplates(game, stagingUserData);
    }

    MoveDirectory(staging, profileDirectory);
    return Json::Object({{"result", "imported"},
                         {"profileId", profileId},
                         {"sourceName", FileName(sourceRoot)},
                         {"importedFiles", importedFileCount},
                         {"importedHouseholds", importedHouseCount},
                         {"importedNeighborhoods", static_cast<int>(userDataSources.size())}});
}

void ProfileBootstrap::ValidateProfileId(const std::string& profileId) {
    const bool safe = std::all_of(profileId.begin(), profileId.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
    });
    if (profileId.empty() || profileId.size() > 64 || !safe)
        throw Base::ArgumentException("The profile ID may contain only ASCII letters, digits, hyphens and underscores.");
}

void ProfileBootstrap::CreateFreshProfile(const std::string& gameDirectory, const std::string& profileDirectory) {
    const auto game = Base::GetFullPath(gameDirectory);
    const auto profile = TrimSeparators(Base::GetFullPath(profileDirectory));
    if (Exists(profile)) throw Base::IOException("Profile '" + FileName(profile) + "' already exists.");

    std::set<int> discoveredIndices;
    for (const auto& source : FindUserDataDirectories(game)) {
        const int index = UserDataDirectoryIndex(source.Name);
        if (index >= 1 && index <= Neighborhoods::Maximum) discoveredIndices.insert(index);
    }
    if (discoveredIndices.empty()) {
        if (!ResolveFactoryNeighborhoodSource(game, 1))
            throw Base::IOException("The selected Sims installation has no UserData directories.");
        discoveredIndices = {1};
    }

    Base::CreateDirectory(Base::Path::GetDirectoryName(profile).value_or("."));
    const auto staging = profile + ".creating-" + Base::NewGuidN();
    Base::CreateDirectory(staging);
    Discard discard{staging, ""};
    for (const int index : discoveredIndices) {
        const auto targetName = Neighborhoods::DirectoryName(index);
        const auto sourcePath = ResolveFactoryNeighborhoodSource(game, index);
        if (!sourcePath) throw Base::IOException("Could not locate factory template for " + targetName + ".");
        StageNeighborhoodDirectory(game, *sourcePath, Join(staging, targetName), index == 1);
    }
    MoveDirectory(staging, profile);
}

void ProfileBootstrap::ResetNeighborhoodToFactory(const std::string& gameDirectory, const std::string& profileDirectory,
                                                  int neighborhood, std::optional<bool> includeStartingFamilies) {
    if (neighborhood < 1 || neighborhood > Neighborhoods::Maximum) throw Base::ArgumentOutOfRangeException("neighborhood");

    const bool withFamilies = includeStartingFamilies.value_or(neighborhood == 1);
    const auto game = Base::GetFullPath(gameDirectory);
    const auto profile = Base::GetFullPath(profileDirectory);
    const auto targetName = Neighborhoods::DirectoryName(neighborhood);
    const auto sourcePath = ResolveFactoryNeighborhoodSource(game, neighborhood, includeStartingFamilies);
    if (!sourcePath) throw Base::IOException("Could not locate factory template for " + targetName + ".");
    const bool seedUnleashed = withFamilies && (neighborhood == 1 || !Is(FileName(*sourcePath), targetName));

    Base::CreateDirectory(profile);
    const auto destination = Join(profile, targetName);
    std::optional<Base::Bytes> preservedTownJson;
    if (DirectoryExists(destination)) {
        for (const auto& file : Base::Directory::EnumerateFiles(destination)) {
            if (!Is(FileName(file), "Town.json")) continue;
            try {
                preservedTownJson = Base::ReadAllBytes(file);
            } catch (const std::exception&) {
            }
            break;
        }
    }

    const auto staging = Join(profile, targetName + ".resetting-" + Base::NewGuidN());
    const auto backupOld = Join(profile, targetName + ".old-" + Base::NewGuidN());
    // Declared first so that the staging directory goes before the old neighborhood.
    Discard discardOld{backupOld, ""};
    Discard discardStaging{staging, ""};
    StageNeighborhoodDirectory(game, *sourcePath, staging, seedUnleashed);
    if (preservedTownJson) Base::WriteAllBytes(Join(staging, "Town.json"), *preservedTownJson);
    if (DirectoryExists(destination)) MoveDirectory(destination, backupOld);
    try {
        MoveDirectory(staging, destination);
    } catch (...) {
        if (!DirectoryExists(destination) && DirectoryExists(backupOld)) {
            try {
                MoveDirectory(backupOld, destination);
            } catch (const std::exception&) {
                discardOld.Directory.clear();
            }
        }
        throw;
    }

    if (neighborhood == 1) DeleteDirectorySafely(Join(profile, "UserData1"));
    ClearNeighborhoodSaveEnvelopes(profile, neighborhood);
}

void ProfileBootstrap::CloneDirectoryContents(const std::string& sourceDirectory, const std::string& destinationDirectory,
                                              const std::function<bool(const std::string&)>& includeTopLevelEntry) {
    const auto source = TrimSeparators(Base::GetFullPath(sourceDirectory));
    const auto destination = TrimSeparators(Base::GetFullPath(destinationDirectory));
    if (!DirectoryExists(source)) throw Base::IOException("Source directory '" + source + "' does not exist.");

    Base::CreateDirectory(destination);
    const auto destPrefix = destination + "/";
    const auto target = [&](const std::string& path, const char* escape) {
        const auto result = Base::GetFullPath(Join(destination, Base::Path::GetRelativePath(source, path)));
        if (!result.starts_with(destPrefix)) throw Base::InvalidDataException(escape);
        return result;
    };

    std::vector<std::string> pending = {source};
    while (!pending.empty()) {
        const auto current = pending.back();
        pending.pop_back();
        const bool isRoot = current == source;
        for (const auto& file : Base::Directory::EnumerateFiles(current)) {
            const auto name = FileName(file);
            if (IsTransientStagingName(name)) continue;
            if (isRoot && includeTopLevelEntry && !includeTopLevelEntry(name)) continue;
            if (IsLink(file)) continue;
            const auto to = target(file, "A cloned path escapes its destination directory.");
            Base::CreateDirectory(Base::Path::GetDirectoryName(to).value_or(destination));
            CopyProfileFile(file, to);
        }
        for (const auto& child : Base::Directory::EnumerateDirectories(current)) {
            const auto name = FileName(child);
            if (IsTransientStagingName(name)) continue;
            if (isRoot && IsExcludedNeighborhoodSubdirectory(name)) continue;
            if (isRoot && includeTopLevelEntry && !includeTopLevelEntry(name)) continue;
            if (IsLink(child)) continue;
            Base::CreateDirectory(target(child, "A cloned directory escapes its destination directory."));
            pending.push_back(child);
        }
    }
}

void ProfileBootstrap::DeleteProfileDirectory(const std::string& directory) { DeleteDirectorySafely(directory); }

void ProfileBootstrap::ClearNeighborhoodSaveEnvelopes(const std::string& profileDirectory, int neighborhood) {
    const auto saves = Join(profileDirectory, "Saves");
    for (const auto& subDir : {saves, Join(saves, "backups"), Join(profileDirectory, "native-saves")}) {
        if (!DirectoryExists(subDir)) continue;
        for (const auto& file : Base::Directory::EnumerateFiles(subDir)) {
            if (!BelongsToNeighborhood(FileName(file), neighborhood)) continue;
            try {
                ClearReadOnlyAttribute(file);
                Base::DeleteFile(file);
            } catch (const std::exception&) {
            }
        }
    }
}

}  // namespace SimsSimulation
