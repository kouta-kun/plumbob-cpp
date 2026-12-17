#include "SimsSDL/Client/SaveManager.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <set>
#include <unordered_map>
#include <unordered_set>

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Json.hpp"
#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Formats/Family.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"
#include "SimsSimulation/Neighborhoods.hpp"
#include "SimsSimulation/ProfileBootstrap.hpp"

namespace SimsSDL {

namespace {

using namespace SimsEngine::Formats;
using SimsSimulation::Neighborhoods;
using SimsSimulation::ProfileBootstrap;
namespace Path = Base::Path;
namespace fs = std::filesystem;
using Summary = SaveManager::NeighborhoodSummary;
using Time = std::chrono::system_clock::time_point;

bool IsBlank(const std::string& text) { return Base::Trim(text).empty(); }

fs::path Native(const std::string& path) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(path.data()), path.size()));
}

std::string ReadText(const std::string& path) {
    const auto bytes = Base::ReadAllBytes(path);
    std::string text(bytes.begin(), bytes.end());
    if (text.starts_with("\xEF\xBB\xBF")) text.erase(0, 3);
    return text;
}

std::optional<Time> LastWriteTime(const std::string& path) {
    std::error_code error;
    const auto time = fs::last_write_time(Native(path), error);
    if (error) return std::nullopt;
    return std::chrono::time_point_cast<Time::duration>(std::chrono::file_clock::to_sys(time));
}

bool Contains(const std::vector<int>& numbers, int number) {
    return std::find(numbers.begin(), numbers.end(), number) != numbers.end();
}

void WriteBytesAtomically(const std::string& path, const std::string& text) {
    const auto directory = Path::GetDirectoryName(path).value_or(std::string());
    Base::CreateDirectory(directory);
    const auto temp = Path::Combine(directory, "." + Path::GetFileName(path) + "." + Base::NewGuidN() + ".tmp");
    struct Cleanup {
        const std::string& Temp;
        ~Cleanup() {
            if (Base::FileExists(Temp)) {
                try { Base::DeleteFile(Temp); } catch (...) {}
            }
        }
    } cleanup{temp};
    Base::WriteAllBytes(temp, Base::ByteSpan(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
    Base::MoveFile(temp, path, true);
}

void WriteStoredNeighborhood(const std::string& profileDir, int neighborhood) {
    WriteBytesAtomically(Path::Combine(Path::Combine(profileDir, "Settings"), "current-neighborhood.txt"),
                         std::to_string(neighborhood));
}

void TouchNeighborhoodFilesUtcNow(const std::string& directory) {
    if (!Base::Directory::Exists(directory)) return;
    const auto file = Path::Combine(directory, "Neighborhood.iff");
    std::error_code ignored;
    if (Base::FileExists(file)) fs::last_write_time(Native(file), fs::file_time_type::clock::now(), ignored);
}

std::optional<std::string> ResolveExistingUserDataDirectory(const std::string& root, int neighborhood) {
    if (IsBlank(root) || !Base::Directory::Exists(root)) return std::nullopt;
    const auto canonical = Path::Combine(root, Neighborhoods::DirectoryName(neighborhood));
    if (Base::FileExists(Path::Combine(canonical, "Neighborhood.iff"))) return canonical;
    if (neighborhood == 1) {
        const auto numberedBase = Path::Combine(root, "UserData1");
        if (Base::FileExists(Path::Combine(numberedBase, "Neighborhood.iff"))) return numberedBase;
    }
    return std::nullopt;
}

void WriteDeleted(const std::string& profileDir, const Base::HashSet<int>& deleted) {
    std::vector<int> numbers;
    for (const int number : deleted) numbers.push_back(number);
    Neighborhoods::WriteDeleted(profileDir, numbers);
}

void MarkDeletedNeighborhood(const std::string& profileDir, int neighborhood) {
    auto deleted = Neighborhoods::ReadDeleted(profileDir);
    if (deleted.Add(neighborhood)) WriteDeleted(profileDir, deleted);
}

void UnmarkDeletedNeighborhood(const std::string& profileDir, int neighborhood) {
    auto deleted = Neighborhoods::ReadDeleted(profileDir);
    if (deleted.Remove(neighborhood)) WriteDeleted(profileDir, deleted);
}

int AllocateNextNeighborhoodNumber(const std::string& gameRoot, const std::string& profileDir) {
    const auto used = Neighborhoods::Visible(profileDir, gameRoot);
    for (int n = 1; n <= Neighborhoods::Maximum; n++)
        if (!Contains(used, n)) return n;
    throw Base::InvalidOperationException("Maximum of " + std::to_string(Neighborhoods::Maximum) +
                                          " neighborhoods reached.");
}

// The Town.json of a neighborhood, whatever case its name has.
std::optional<std::string> FindTownFile(const std::string& userDir) {
    for (const auto& file : Base::Directory::EnumerateFiles(userDir))
        if (Base::EqualsOrdinalIgnoreCase(Path::GetFileName(file), "Town.json")) return file;
    return std::nullopt;
}

std::optional<std::string> ReadTownName(const std::string& userDir) {
    if (!Base::Directory::Exists(userDir)) return std::nullopt;
    const auto file = FindTownFile(userDir);
    if (!file) return std::nullopt;
    try {
        const auto doc = Base::Json::Parse(ReadText(*file));
        const auto* name = doc.Find("name");
        if (name && name->IsString() && !name->GetString().empty()) {
            auto clean = SaveManager::SanitizeDisplayName(name->GetString(), std::string());
            if (!clean.empty()) return clean;
        }
    } catch (const std::exception&) {
    }
    return std::nullopt;
}

void WriteTownName(const std::string& userDir, const std::string& name) {
    Base::CreateDirectory(userDir);
    const auto existing = FindTownFile(userDir);
    const auto target = existing.value_or(Path::Combine(userDir, "Town.json"));
    auto root = Base::Json::Object();
    if (existing) {
        try {
            auto parsed = Base::Json::Parse(ReadText(*existing));
            if (parsed.IsObject()) root = std::move(parsed);
        } catch (const std::exception&) {
        }
    }
    root.Set("name", name);
    WriteBytesAtomically(target, root.ToString(true));
}

struct Stats {
    int FamilyCount = 0, HousedCount = 0, SimCount = 0;
    bool HasSavedLots = false;
    std::vector<std::string> FamilyNames;
    std::optional<Time> LastWriteUtc;
};

bool InUse(const Family& family) { return !family.Members().empty() && (family.Flags() & 0x18) != 0x18; }

Stats InspectNeighborhoodStats(const std::string& userPath, std::uint8_t language) {
    Stats stats;
    const auto nghPath = Path::Combine(userPath, "Neighborhood.iff");
    if (!Base::FileExists(nghPath)) {
        stats.LastWriteUtc = std::chrono::system_clock::now();
        return stats;
    }
    std::unordered_set<std::uint32_t> uniqueMembers;
    std::vector<std::string> housedNames, binNames;
    stats.LastWriteUtc = LastWriteTime(nghPath);
    try {
        const auto housesDir = Path::Combine(userPath, "Houses");
        if (Base::Directory::Exists(housesDir)) {
            for (const auto& file : Base::Directory::EnumerateFiles(housesDir)) {
                const auto name = Path::GetFileName(file);
                if (name.ends_with(".runtime.json")) stats.HasSavedLots = true;
                if (!name.starts_with("House") || !name.ends_with(".iff")) continue;
                const auto written = LastWriteTime(file);
                if (written && (!stats.LastWriteUtc || *written > *stats.LastWriteUtc)) stats.LastWriteUtc = written;
            }
        }
    } catch (const std::exception&) {
    }

    try {
        const auto ngh = IffFile::Open(nghPath);
        std::unordered_map<std::uint16_t, std::string> namesById;
        for (const auto* chunk : ngh.OfType(ResourceType::Parse("FAMs"))) {
            try {
                auto name = StringTable::Read(ngh, *chunk).GetString(0, language);
                if (IsBlank(name) && language != 1) name = StringTable::Read(ngh, *chunk).GetString(0, 1);
                if (!IsBlank(name)) namesById[chunk->Id] = std::string(Base::Trim(name));
            } catch (const std::exception&) {
            }
        }
        for (const auto* chunk : ngh.OfType(ResourceType::Parse("FAMI"))) {
            if (chunk->Id == 0) continue;
            try {
                const auto family = Family::Read(ngh, *chunk);
                if (!InUse(family)) continue;
                stats.FamilyCount++;
                uniqueMembers.insert(family.Members().begin(), family.Members().end());
                const bool housed = family.HouseNumber() > 0;
                if (housed) stats.HousedCount++;
                if (const auto found = namesById.find(chunk->Id); found != namesById.end())
                    (housed ? housedNames : binNames).push_back(found->second);
            } catch (const std::exception&) {
            }
        }
    } catch (const std::exception&) {
    }

    for (const auto* names : {&housedNames, &binNames})
        for (const auto& name : *names)
            if (std::none_of(stats.FamilyNames.begin(), stats.FamilyNames.end(),
                             [&](const auto& kept) { return Base::EqualsOrdinalIgnoreCase(kept, name); }))
                stats.FamilyNames.push_back(name);
    stats.SimCount = static_cast<int>(uniqueMembers.size());
    return stats;
}

void PruneSafetySnapshots(const std::string& backupsRoot) {
    if (!Base::Directory::Exists(backupsRoot)) return;
    std::vector<std::pair<std::optional<Time>, std::string>> snapshots;  // when, name
    for (const auto& path : Base::Directory::EnumerateDirectories(backupsRoot)) {
        const auto name = Path::GetFileName(path);
        if (name.starts_with('.') || name.find(".staging-") != std::string::npos) continue;
        snapshots.emplace_back(LastWriteTime(path), name);
    }
    std::sort(snapshots.begin(), snapshots.end(), [](const auto& a, const auto& b) { return b < a; });
    for (std::size_t i = SaveManager::MaxAutomaticBackups; i < snapshots.size(); i++)
        ProfileBootstrap::DeleteProfileDirectory(Path::Combine(backupsRoot, snapshots[i].second));
}

// A snapshot that cannot be taken does not stop the reset or the delete, as in the C#.
void CreateSafetySnapshot(const std::string& dataRoot, const std::string& profileId, int neighborhood,
                          const std::string& userDir, const std::string& reason) {
    try {
        const auto root = SaveManager::BackupsRoot(dataRoot, profileId);
        fs::create_directories(Native(root));

        const auto now = std::chrono::system_clock::now();
        const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
        std::tm utc{};
#ifdef _WIN32
        gmtime_s(&utc, &seconds);
#else
        gmtime_r(&seconds, &utc);
#endif
        char stamp[32], createdAt[64];
        std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &utc);
        std::strftime(createdAt, sizeof createdAt, "%Y-%m-%dT%H:%M:%S", &utc);
        const auto ticks = std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count() /
                           100 % 10000000;
        char fraction[16];
        std::snprintf(fraction, sizeof fraction, ".%07lldZ", static_cast<long long>(ticks));

        const auto id = std::string(stamp) + "-n" + std::to_string(neighborhood) + "-" +
                        Base::NewGuidN().substr(0, 6);
        const auto targetDir = Path::Combine(root, id);
        const auto staging = targetDir + ".staging-" + Base::NewGuidN();
        struct Cleanup {
            const std::string& Staging;
            ~Cleanup() {
                try { ProfileBootstrap::DeleteProfileDirectory(Staging); } catch (...) {}
            }
        } cleanup{staging};
        Base::CreateDirectory(staging);
        ProfileBootstrap::CloneDirectoryContents(
            userDir, Path::Combine(staging, Neighborhoods::DirectoryName(neighborhood)));
        const auto name = ReadTownName(userDir).value_or(SaveManager::DefaultNeighborhoodName(neighborhood));
        const auto meta = Base::Json::Object({{"schemaVersion", 1},
                                              {"snapshotId", id},
                                              {"neighborhood", neighborhood},
                                              {"name", name},
                                              {"reason", reason},
                                              {"createdAtUtc", std::string(createdAt) + fraction}});
        WriteBytesAtomically(Path::Combine(staging, "snapshot-meta.json"), meta.ToString(true));
        Base::MoveFile(staging, targetDir, false);

        PruneSafetySnapshots(root);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Safety snapshot: %s\n", error.what());
    }
}

std::optional<std::string> ResolveNeighborhoodFile(const std::string& userDataDir, const std::string& gameRoot,
                                                   const std::string& relativePath) {
    const auto direct = Path::Combine(userDataDir, relativePath);
    if (Base::FileExists(direct)) return direct;
    if (relativePath.starts_with("Houses")) {
        const auto community =
            Path::Combine(Path::Combine(gameRoot, "TemplateCommunity"), Path::GetFileName(relativePath));
        if (Base::FileExists(community)) return community;
    }
    const auto fallback = Path::Combine(Path::Combine(gameRoot, "UserData"), relativePath);
    if (Base::FileExists(fallback)) return fallback;
    return std::nullopt;
}

int Round(double value) { return static_cast<int>(std::nearbyint(value)); }  // ties to even, as Math.Round

void BlitMagentaKeyedScaled(Base::Bytes& dst, int dstW, int dstH, const Base::Bytes& src, int srcW, int srcH,
                            double dstX, double dstY, double drawW, double drawH) {
    const int x0 = std::max(0, static_cast<int>(std::floor(dstX)));
    const int y0 = std::max(0, static_cast<int>(std::floor(dstY)));
    const int x1 = std::min(dstW, static_cast<int>(std::ceil(dstX + drawW)));
    const int y1 = std::min(dstH, static_cast<int>(std::ceil(dstY + drawH)));
    if (x1 <= x0 || y1 <= y0 || drawW <= 0.001 || drawH <= 0.001) return;

    for (int py = y0; py < y1; py++) {
        const int sy = std::clamp(static_cast<int>((py + 0.5 - dstY) / drawH * srcH), 0, srcH - 1);
        for (int px = x0; px < x1; px++) {
            const int sx = std::clamp(static_cast<int>((px + 0.5 - dstX) / drawW * srcW), 0, srcW - 1);
            const std::size_t s = static_cast<std::size_t>(sy * srcW + sx) * 4;
            const auto r = src[s], g = src[s + 1], b = src[s + 2];
            if (r >= 180 && g <= 70 && b >= 180) continue;
            const std::size_t d = static_cast<std::size_t>(py * dstW + px) * 4;
            dst[d] = r;
            dst[d + 1] = g;
            dst[d + 2] = b;
            dst[d + 3] = 255;
        }
    }
}

Base::Bytes DownsampleBoxFilter(const Base::Bytes& src, int srcW, int srcH, int cropX, int cropY, int cropW, int cropH,
                                int outW, int outH) {
    Base::Bytes dst(static_cast<std::size_t>(outW) * outH * 4);
    const double scaleX = static_cast<double>(cropW) / outW;
    const double scaleY = static_cast<double>(cropH) / outH;

    for (int oy = 0; oy < outH; oy++) {
        const double sy0 = cropY + oy * scaleY;
        const double sy1 = sy0 + scaleY;
        const int iy0 = std::clamp(static_cast<int>(std::floor(sy0)), 0, srcH - 1);
        const int iy1 = std::clamp(static_cast<int>(std::ceil(sy1)), iy0 + 1, srcH);
        for (int ox = 0; ox < outW; ox++) {
            const double sx0 = cropX + ox * scaleX;
            const double sx1 = sx0 + scaleX;
            const int ix0 = std::clamp(static_cast<int>(std::floor(sx0)), 0, srcW - 1);
            const int ix1 = std::clamp(static_cast<int>(std::ceil(sx1)), ix0 + 1, srcW);

            int sumR = 0, sumG = 0, sumB = 0, count = 0;
            for (int iy = iy0; iy < iy1; iy++) {
                for (int ix = ix0; ix < ix1; ix++) {
                    const std::size_t i = static_cast<std::size_t>(iy * srcW + ix) * 4;
                    sumR += src[i];
                    sumG += src[i + 1];
                    sumB += src[i + 2];
                    count++;
                }
            }
            const std::size_t d = static_cast<std::size_t>(oy * outW + ox) * 4;
            if (count > 0) {
                dst[d] = static_cast<std::uint8_t>((sumR + count / 2) / count);
                dst[d + 1] = static_cast<std::uint8_t>((sumG + count / 2) / count);
                dst[d + 2] = static_cast<std::uint8_t>((sumB + count / 2) / count);
            }
            dst[d + 3] = 255;
        }
    }
    return dst;
}

// The first `units` UTF-16 units of a string, without cutting a character in half.
std::string Prefix(const std::string& text, std::size_t units) {
    std::size_t end = 0;
    while (end < text.size()) {
        std::size_t next = end + 1;
        while (next < text.size() && (static_cast<unsigned char>(text[next]) & 0xC0) == 0x80) next++;
        if (Base::Utf16Length(std::string_view(text).substr(0, next)) > units) break;
        end = next;
    }
    return text.substr(0, end);
}

std::string NextCopyDisplayName(const std::vector<std::string>& existing, const std::string& sourceName) {
    const auto taken = [&](const std::string& name) {
        return std::any_of(existing.begin(), existing.end(),
                           [&](const auto& other) { return Base::EqualsOrdinalIgnoreCase(other, name); });
    };
    std::string baseName = sourceName;
    if (Base::Utf16Length(sourceName) > 26) {
        const auto cut = Prefix(sourceName, 26);
        const auto trimmed = Base::Trim(cut);
        baseName = cut.substr(0, static_cast<std::size_t>(trimmed.data() + trimmed.size() - cut.data()));
    }
    const auto first = baseName + " Copy";
    if (!taken(first)) return SaveManager::SanitizeDisplayName(first, "Neighborhood Copy");
    for (int n = 2; n <= 99; n++) {
        const auto candidate = baseName + " Copy " + std::to_string(n);
        if (!taken(candidate)) return SaveManager::SanitizeDisplayName(candidate, "Neighborhood Copy");
    }
    return SaveManager::SanitizeDisplayName(first, "Neighborhood Copy");
}

void CheckNumber(int neighborhood) {
    if (neighborhood < 1 || neighborhood > Neighborhoods::Maximum)
        throw Base::ArgumentOutOfRangeException("neighborhood");
}

Summary Find(const std::vector<Summary>& list, int number) {
    for (const auto& summary : list)
        if (summary.Number == number) return summary;
    throw Base::InvalidOperationException("Sequence contains no matching element");
}

}  // namespace

std::string SaveManager::ProfilesRoot(const std::string& dataRoot) {
    return Path::Combine(Path::Combine(dataRoot, "runtime"), "profiles");
}

std::string SaveManager::ProfileDirectory(const std::string& dataRoot, const std::string& profileId) {
    ProfileBootstrap::ValidateProfileId(profileId);
    return Path::Combine(ProfilesRoot(dataRoot), profileId);
}

std::string SaveManager::BackupsRoot(const std::string& dataRoot, const std::string& profileId) {
    ProfileBootstrap::ValidateProfileId(profileId);
    return Path::Combine(Path::Combine(Path::Combine(dataRoot, "runtime"), "save-backups"), profileId);
}

int SaveManager::ResolveStoredNeighborhood(const std::string& dataRoot, const std::string& profileId,
                                           int fallbackNeighborhood, const std::string& gameRoot) {
    try {
        const auto profileDir = ProfileDirectory(dataRoot, profileId);
        const auto visible = !IsBlank(gameRoot) ? Neighborhoods::Visible(profileDir, gameRoot)
                                                : Neighborhoods::Installed(profileDir);
        const auto path = Path::Combine(Path::Combine(profileDir, "Settings"), "current-neighborhood.txt");
        if (Base::FileExists(path)) {
            const auto number = Base::TryParseInt32(Base::Trim(ReadText(path)));
            if (number && *number >= 1 && *number <= Neighborhoods::Maximum) {
                const auto userDataDir = Path::Combine(profileDir, Neighborhoods::DirectoryName(*number));
                if (Contains(visible, *number) || Base::Directory::Exists(userDataDir) || visible.empty())
                    return *number;
            }
        }
        if (!visible.empty() && !Contains(visible, fallbackNeighborhood)) return visible[0];
    } catch (const std::exception&) {
    }
    return fallbackNeighborhood;
}

void SaveManager::StoreActiveNeighborhood(const std::string& dataRoot, const std::string& profileId,
                                          int neighborhood) {
    if (neighborhood < 1 || neighborhood > Neighborhoods::Maximum) return;
    try {
        WriteStoredNeighborhood(ProfileDirectory(dataRoot, profileId), neighborhood);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Current neighborhood: %s\n", error.what());
    }
}

std::vector<Summary> SaveManager::DiscoverNeighborhoods(const std::string& gameRoot, const std::string& dataRoot,
                                                        const std::string& profileId, int activeNeighborhood,
                                                        std::uint8_t language) {
    const auto profileDir = ProfileDirectory(dataRoot, profileId);
    const int seedNumber = std::clamp(activeNeighborhood, 1, Neighborhoods::Maximum);
    const auto deleted = Neighborhoods::ReadDeleted(profileDir);
    const auto seedFolder = Neighborhoods::DirectoryName(seedNumber);
    if (!Base::Directory::Exists(Path::Combine(profileDir, seedFolder)) &&
        !(seedNumber == 1 && Base::Directory::Exists(Path::Combine(profileDir, "UserData1"))) &&
        !deleted.Contains(seedNumber) && !IsBlank(gameRoot) &&
        Base::Directory::Exists(Path::Combine(gameRoot, seedFolder)))
        ProfileBootstrap::EnsureNeighborhoodImported(gameRoot, profileDir, seedNumber);

    auto visible = Neighborhoods::Visible(profileDir, gameRoot);
    if (visible.empty()) {
        UnmarkDeletedNeighborhood(profileDir, seedNumber);
        ProfileBootstrap::EnsureNeighborhoodImported(gameRoot, profileDir, seedNumber);
        visible = Neighborhoods::Visible(profileDir, gameRoot);
    }

    std::vector<Summary> list;
    for (const int number : visible) {  // Visible is sorted
        const auto profileUserDir = ResolveExistingUserDataDirectory(profileDir, number);
        const bool isImported = profileUserDir.has_value();
        const auto userDir = profileUserDir ? profileUserDir : ResolveExistingUserDataDirectory(gameRoot, number);
        if (!userDir) continue;

        const auto name = ReadTownName(*userDir).value_or(DefaultNeighborhoodName(number));
        auto stats = InspectNeighborhoodStats(*userDir, language);
        list.push_back({number, name, number == activeNeighborhood, isImported && stats.HasSavedLots,
                        stats.FamilyCount, stats.HousedCount, stats.SimCount, std::move(stats.FamilyNames),
                        isImported ? stats.LastWriteUtc : std::nullopt, *userDir});
    }
    return list;
}

Summary SaveManager::CreateNeighborhood(const std::string& gameRoot, const std::string& dataRoot,
                                        const std::string& profileId, int activeNeighborhood,
                                        bool includeStartingFamilies, const std::string& requestedName,
                                        std::uint8_t language) {
    const auto profileDir = ProfileDirectory(dataRoot, profileId);
    fs::create_directories(Native(profileDir));
    const int targetNumber = AllocateNextNeighborhoodNumber(gameRoot, profileDir);
    UnmarkDeletedNeighborhood(profileDir, targetNumber);

    ProfileBootstrap::ResetNeighborhoodToFactory(gameRoot, profileDir, targetNumber, includeStartingFamilies);

    const auto userDir = Path::Combine(profileDir, Neighborhoods::DirectoryName(targetNumber));
    if (!IsBlank(requestedName))
        WriteTownName(userDir, SanitizeDisplayName(requestedName, DefaultNeighborhoodName(targetNumber)));

    TouchNeighborhoodFilesUtcNow(userDir);
    return Find(DiscoverNeighborhoods(gameRoot, dataRoot, profileId, activeNeighborhood, language), targetNumber);
}

Summary SaveManager::DuplicateNeighborhood(const std::string& gameRoot, const std::string& dataRoot,
                                           const std::string& profileId, int sourceNeighborhood,
                                           int activeNeighborhood, std::uint8_t language) {
    CheckNumber(sourceNeighborhood);
    const auto profileDir = ProfileDirectory(dataRoot, profileId);
    auto sourceDir = ResolveExistingUserDataDirectory(profileDir, sourceNeighborhood);
    if (!sourceDir && !IsBlank(gameRoot) && ResolveExistingUserDataDirectory(gameRoot, sourceNeighborhood)) {
        ProfileBootstrap::EnsureNeighborhoodImported(gameRoot, profileDir, sourceNeighborhood);
        sourceDir = ResolveExistingUserDataDirectory(profileDir, sourceNeighborhood);
    }
    if (!sourceDir)
        throw Base::DirectoryNotFoundException("Neighborhood " + std::to_string(sourceNeighborhood) +
                                               " does not exist.");

    const auto existing = DiscoverNeighborhoods(gameRoot, dataRoot, profileId, activeNeighborhood, language);
    std::string sourceName = DefaultNeighborhoodName(sourceNeighborhood);
    std::vector<std::string> names;
    for (const auto& summary : existing) {
        names.push_back(summary.Name);
        if (summary.Number == sourceNeighborhood) sourceName = summary.Name;
    }
    const auto copyName = NextCopyDisplayName(names, sourceName);

    const int targetNumber = AllocateNextNeighborhoodNumber(gameRoot, profileDir);
    UnmarkDeletedNeighborhood(profileDir, targetNumber);
    const auto targetFolder = Neighborhoods::DirectoryName(targetNumber);
    const auto targetDir = Path::Combine(profileDir, targetFolder);
    const auto staging = Path::Combine(profileDir, targetFolder + ".creating-" + Base::NewGuidN());
    {
        struct Cleanup {
            const std::string& Staging;
            ~Cleanup() {
                try { ProfileBootstrap::DeleteProfileDirectory(Staging); } catch (...) {}
            }
        } cleanup{staging};
        ProfileBootstrap::CloneDirectoryContents(*sourceDir, staging);
        WriteTownName(staging, copyName);
        Base::MoveFile(staging, targetDir, false);
    }

    TouchNeighborhoodFilesUtcNow(targetDir);
    return Find(DiscoverNeighborhoods(gameRoot, dataRoot, profileId, activeNeighborhood, language), targetNumber);
}

std::string SaveManager::RenameNeighborhood(const std::string& gameRoot, const std::string& dataRoot,
                                            const std::string& profileId, int neighborhood,
                                            const std::string& newName) {
    CheckNumber(neighborhood);
    const auto profileDir = ProfileDirectory(dataRoot, profileId);
    auto userDir = ResolveExistingUserDataDirectory(profileDir, neighborhood);
    if (!userDir && !IsBlank(gameRoot) && ResolveExistingUserDataDirectory(gameRoot, neighborhood)) {
        ProfileBootstrap::EnsureNeighborhoodImported(gameRoot, profileDir, neighborhood);
        userDir = ResolveExistingUserDataDirectory(profileDir, neighborhood);
    }
    if (!userDir)
        throw Base::DirectoryNotFoundException("Neighborhood " + std::to_string(neighborhood) + " does not exist.");

    const auto fallback = ReadTownName(*userDir).value_or(DefaultNeighborhoodName(neighborhood));
    auto cleaned = SanitizeDisplayName(newName, fallback);
    WriteTownName(*userDir, cleaned);
    return cleaned;
}

void SaveManager::ResetNeighborhood(const std::string& gameRoot, const std::string& dataRoot,
                                    const std::string& profileId, int neighborhood, bool includeStartingFamilies,
                                    std::uint8_t) {
    CheckNumber(neighborhood);
    const auto profileDir = ProfileDirectory(dataRoot, profileId);
    UnmarkDeletedNeighborhood(profileDir, neighborhood);
    const auto userDir = Path::Combine(profileDir, Neighborhoods::DirectoryName(neighborhood));
    if (Base::Directory::Exists(userDir) && Base::FileExists(Path::Combine(userDir, "Neighborhood.iff")))
        CreateSafetySnapshot(dataRoot, profileId, neighborhood, userDir, "before-reset");

    ProfileBootstrap::ResetNeighborhoodToFactory(gameRoot, profileDir, neighborhood, includeStartingFamilies);
    TouchNeighborhoodFilesUtcNow(userDir);
}

int SaveManager::DeleteNeighborhood(const std::string& gameRoot, const std::string& dataRoot,
                                    const std::string& profileId, int neighborhood, int activeNeighborhood) {
    CheckNumber(neighborhood);
    const auto profileDir = ProfileDirectory(dataRoot, profileId);
    const auto visible = Neighborhoods::Visible(profileDir, gameRoot);
    if (visible.size() <= 1 && Contains(visible, neighborhood))
        throw Base::InvalidOperationException("Cannot delete the last remaining neighborhood. Use Reset instead.");

    const auto userDir = Path::Combine(profileDir, Neighborhoods::DirectoryName(neighborhood));
    if (Base::Directory::Exists(userDir)) {
        CreateSafetySnapshot(dataRoot, profileId, neighborhood, userDir, "before-delete");
        const auto deleting = Path::Combine(
            profileDir, ".deleting-userdata-" + std::to_string(neighborhood) + "-" + Base::NewGuidN());
        Base::MoveFile(userDir, deleting, false);
        ProfileBootstrap::DeleteProfileDirectory(deleting);  // the C# does this aside for bloated old profiles
    }

    if (neighborhood == 1) {
        const auto alt = Path::Combine(profileDir, "UserData1");
        if (Base::Directory::Exists(alt)) ProfileBootstrap::DeleteProfileDirectory(alt);
    }

    if (!IsBlank(gameRoot) && Contains(Neighborhoods::Installed(gameRoot), neighborhood))
        MarkDeletedNeighborhood(profileDir, neighborhood);

    ProfileBootstrap::ClearNeighborhoodSaveEnvelopes(profileDir, neighborhood);

    const auto remaining = Neighborhoods::Visible(profileDir, gameRoot);
    if (remaining.empty()) {
        UnmarkDeletedNeighborhood(profileDir, 1);
        ProfileBootstrap::ResetNeighborhoodToFactory(gameRoot, profileDir, 1, true);
        WriteStoredNeighborhood(profileDir, 1);
        return 1;
    }

    if (neighborhood != activeNeighborhood && Contains(remaining, activeNeighborhood)) return activeNeighborhood;

    int nextActive = 0;
    for (const int n : remaining)
        if (n < neighborhood) nextActive = n;
    if (nextActive <= 0) nextActive = remaining[0];
    WriteStoredNeighborhood(profileDir, nextActive);
    return nextActive;
}

std::optional<SaveManager::Preview> SaveManager::RenderNeighborhoodPreview(const GameContent& content,
                                                                          const std::string& gameRoot,
                                                                          const std::string& userDataDir,
                                                                          int targetWidth, int targetHeight) {
    if (!Base::Directory::Exists(userDataDir) || targetWidth <= 0 || targetHeight <= 0) return std::nullopt;
    try {
        const bool unleashed = Base::Directory::Exists(Path::Combine(gameRoot, "ExpansionPack5"));
        const float houseScale = unleashed ? 2.0f : 1.0f;
        const std::uint16_t locationsId = unleashed ? 4 : 1;

        std::optional<SimsBitmap> mapBmp;
        for (const auto& directory : Base::Directory::EnumerateDirectories(userDataDir)) {
            if (!Base::EqualsOrdinalIgnoreCase(Path::GetFileName(directory), "Map")) continue;
            for (const auto& file : Base::Directory::EnumerateFiles(directory)) {
                if (!Base::EqualsOrdinalIgnoreCase(Path::GetFileName(file), "NScreen.bmp")) continue;
                try { mapBmp.emplace(Base::ReadAllBytes(file)); } catch (const std::exception&) {}
                break;
            }
            break;
        }
        if (!mapBmp)
            mapBmp.emplace(content.Read(unleashed ? "UIGraphics/Community/NScreen_unleashed.bmp"
                                                  : "UIGraphics/Nbhd/NScreen.BMP"));

        const int canvasW = mapBmp->Width(), canvasH = mapBmp->Height();
        if (canvasW < 64 || canvasH < 64) return std::nullopt;

        Base::Bytes canvas = mapBmp->Rgba();
        for (std::size_t i = 3; i < canvas.size(); i += 4) canvas[i] = 255;

        std::unordered_set<int> occupiedHouses;
        const auto nghFilePath = Path::Combine(userDataDir, "Neighborhood.iff");
        if (Base::FileExists(nghFilePath)) {
            try {
                const auto ngh = IffFile::Open(nghFilePath);
                for (const auto* chunk : ngh.OfType(ResourceType::Parse("FAMI"))) {
                    if (chunk->Id == 0) continue;
                    try {
                        const auto family = Family::Read(ngh, *chunk);
                        if (InUse(family) && family.HouseNumber() > 0) occupiedHouses.insert(family.HouseNumber());
                    } catch (const std::exception&) {
                    }
                }
            } catch (const std::exception&) {
            }
        }

        struct Point { int X, Y; };
        std::vector<Point> focusPoints;
        const auto locationsPath = ResolveNeighborhoodFile(userDataDir, gameRoot, "LotLocations.iff");
        if (locationsPath) {
            auto locFile = IffFile::Open(*locationsPath);
            const auto* locChunk = locFile.Find(ResourceType::Str, locationsId);
            if (!locChunk && unleashed) {
                const auto community =
                    Path::Combine(Path::Combine(gameRoot, "TemplateCommunity"), "LotLocations.iff");
                if (Base::FileExists(community)) {
                    locFile = IffFile::Open(community);
                    locChunk = locFile.Find(ResourceType::Str, locationsId);
                }
            }
            if (!locChunk) locChunk = locFile.Find(ResourceType::Str, 1);
            if (locChunk) {
                const auto rows = StringTable::Read(locFile, *locChunk).ForLanguage(1);
                struct Lot { int House, X, Y; };
                std::vector<Lot> lots;
                for (std::size_t i = 0; i < rows.size(); i++) {
                    std::vector<std::string_view> fields;
                    std::string_view rest = rows[i];
                    for (std::size_t comma; (comma = rest.find(',')) != std::string_view::npos;) {
                        fields.push_back(rest.substr(0, comma));
                        rest.remove_prefix(comma + 1);
                    }
                    fields.push_back(rest);
                    std::optional<std::int32_t> house, x, y;
                    if (fields.size() >= 3) {
                        house = Base::TryParseInt32(Base::Trim(fields[0]));
                        x = Base::TryParseInt32(Base::Trim(fields[1]));
                        y = Base::TryParseInt32(Base::Trim(fields[2]));
                    }
                    if (!house || !x || !y) {
                        if (i > 0) break;
                        continue;
                    }
                    const int number = *house;
                    if ((number >= 21 && number <= 31) || (number >= 40 && number <= 49) ||
                        (number >= 81 && number <= 99))
                        continue;
                    lots.push_back({number, *x, *y});
                    if (occupiedHouses.contains(number)) focusPoints.push_back({*x, *y});
                }

                std::stable_sort(lots.begin(), lots.end(), [](const Lot& a, const Lot& b) {
                    return a.Y != b.Y ? a.Y < b.Y : a.X < b.X;
                });

                const double invScale = 1.0 / houseScale;
                for (const auto& [house, lx, ly] : lots) {
                    char name[32];
                    std::snprintf(name, sizeof name, "House%02d.iff", house);
                    const auto housePath = ResolveNeighborhoodFile(userDataDir, gameRoot, Path::Combine("Houses", name));
                    if (!housePath) continue;
                    try {
                        const auto houseIff = IffFile::Open(*housePath);
                        const auto* closed = houseIff.Find(ResourceType::Parse("BMP_"), 513);
                        if (!closed) closed = houseIff.Find(ResourceType::Parse("BMP "), 513);
                        const auto* thumb = houseIff.Find(ResourceType::Parse("THMB"), 512);
                        if (!closed || !thumb || thumb->Data().Length() < 20) continue;

                        const auto offsets = thumb->Data();
                        const auto word = [&](int at) {
                            std::uint32_t value = 0;
                            for (int b = 3; b >= 0; b--) value = value << 8 | offsets.Span()[static_cast<std::size_t>(at + b)];
                            return static_cast<std::int32_t>(value);
                        };
                        const int baseYOff = word(8), xOff = word(12);

                        const SimsBitmap sprite(closed->Data().Span());
                        if (sprite.Width() <= 0 || sprite.Height() <= 0) continue;
                        const double drawW = sprite.Width() * invScale, drawH = sprite.Height() * invScale;
                        const double drawX = lx + (xOff * 0.5 - sprite.Width() * 0.5) * invScale;
                        const double drawY = ly + (baseYOff * 0.5 - sprite.Height() * 0.5) * invScale;
                        BlitMagentaKeyedScaled(canvas, canvasW, canvasH, sprite.Rgba(), sprite.Width(),
                                               sprite.Height(), drawX, drawY, drawW, drawH);
                    } catch (const std::exception&) {
                    }
                }
            }
        }

        int cropX, cropY, cropW, cropH;
        const double aspect = targetWidth / static_cast<double>(std::max(1, targetHeight));
        if (unleashed && canvasW >= 800 && canvasH >= 600) {
            const double minW = 396.0, minH = minW / aspect;
            double cx, cy, reqW = minW, reqH = minH;
            const bool allInSimLane =
                !focusPoints.empty() && std::all_of(focusPoints.begin(), focusPoints.end(),
                                                    [](const Point& p) { return p.X >= 440 && p.Y <= 320; });
            if (focusPoints.empty() || allInSimLane) {
                cx = 594.0;
                cy = 196.0;
            } else {
                int minX = focusPoints[0].X, maxX = minX, minY = focusPoints[0].Y, maxY = minY;
                for (const auto& p : focusPoints) {
                    minX = std::min(minX, p.X);
                    maxX = std::max(maxX, p.X);
                    minY = std::min(minY, p.Y);
                    maxY = std::max(maxY, p.Y);
                }
                cx = (minX + maxX) * 0.5;
                cy = (minY + maxY) * 0.5 - 6.0;
                reqW = std::max(minW, (maxX - minX) + 160.0);
                reqH = std::max(minH, (maxY - minY) + 140.0);
            }
            if (reqW / reqH < aspect)
                reqW = reqH * aspect;
            else
                reqH = reqW / aspect;
            if (reqW > canvasW) {
                reqW = canvasW;
                reqH = reqW / aspect;
            }
            if (reqH > canvasH - 44) {
                reqH = canvasH - 44;
                reqW = reqH * aspect;
            }
            cropW = std::clamp(Round(reqW), 64, canvasW);
            cropH = std::clamp(Round(reqH), 64, canvasH);
            cropX = std::clamp(Round(cx - cropW * 0.5), 0, canvasW - cropW);
            cropY = std::clamp(Round(cy - cropH * 0.5), 36, std::max(36, canvasH - cropH));
        } else {
            cropX = std::clamp(Round(canvasW * 0.03), 0, canvasW - 1);
            cropY = std::clamp(Round(canvasH * 0.07), 0, canvasH - 1);
            cropW = std::max(1, canvasW - cropX * 2);
            cropH = std::max(1, canvasH - cropY - Round(canvasH * 0.04));
        }

        return Preview{targetWidth, targetHeight,
                       DownsampleBoxFilter(canvas, canvasW, canvasH, cropX, cropY, cropW, cropH, targetWidth,
                                           targetHeight)};
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::vector<Base::Bytes> SaveManager::ReadNeighborhoodPortraits(const std::string& userDataDir, int maxPortraits) {
    if (!Base::Directory::Exists(userDataDir) || maxPortraits <= 0) return {};
    const auto nghPath = Path::Combine(userDataDir, "Neighborhood.iff");
    const auto charsDir = Path::Combine(userDataDir, "Characters");
    if (!Base::FileExists(nghPath) || !Base::Directory::Exists(charsDir)) return {};

    try {
        const auto ngh = IffFile::Open(nghPath);
        std::vector<std::uint32_t> orderedGuids;
        std::vector<Family> housed, unhoused;
        for (const auto* chunk : ngh.OfType(ResourceType::Parse("FAMI"))) {
            if (chunk->Id == 0) continue;
            try {
                auto family = Family::Read(ngh, *chunk);
                if (!InUse(family)) continue;
                (family.HouseNumber() > 0 ? housed : unhoused).push_back(std::move(family));
            } catch (const std::exception&) {
            }
        }
        std::stable_sort(housed.begin(), housed.end(),
                         [](const Family& a, const Family& b) { return a.HouseNumber() < b.HouseNumber(); });
        std::unordered_set<std::uint32_t> wanted;
        for (const auto* families : {&housed, &unhoused})
            for (const auto& family : *families)
                for (const auto guid : family.Members())
                    if (wanted.insert(guid).second) orderedGuids.push_back(guid);
        if (orderedGuids.empty()) return {};

        std::unordered_map<std::uint32_t, Base::Bytes> portraits;
        for (const auto& file : Base::Directory::EnumerateFiles(charsDir)) {
            if (portraits.size() >= wanted.size()) break;
            if (!Path::GetFileName(file).ends_with(".iff")) continue;
            try {
                const auto iff = IffFile::Open(file);
                const auto definitions = iff.OfType(ResourceType::Parse("OBJD"));
                if (definitions.empty()) continue;
                const auto guid = Objd::Read(iff, *definitions.front()).Guid();
                if (!wanted.contains(guid)) continue;
                const auto* thumb = iff.Find(ResourceType::Parse("BMP_"), 2004);
                if (!thumb) thumb = iff.Find(ResourceType::Parse("BMP "), 2004);
                if (!thumb || thumb->Data().Length() < 26) continue;
                const auto data = thumb->Data();
                const auto raw = data.Span();
                if (raw[0] == 'B' && raw[1] == 'M') portraits[guid] = Base::Bytes(raw.begin(), raw.end());
            } catch (const std::exception&) {
            }
        }

        std::vector<Base::Bytes> result;
        for (const auto guid : orderedGuids) {
            if (const auto found = portraits.find(guid); found != portraits.end()) {
                result.push_back(found->second);
                if (static_cast<int>(result.size()) >= maxPortraits) break;
            }
        }
        return result;
    } catch (const std::exception&) {
        return {};
    }
}

std::string SaveManager::DefaultNeighborhoodName(int number) { return "Neighborhood " + std::to_string(number); }

std::string SaveManager::SanitizeDisplayName(const std::string& input, const std::string& fallback) {
    if (IsBlank(input)) return fallback;
    const auto trimmed = Base::Trim(input);
    std::string cleaned;
    int units = 0;
    for (std::size_t i = 0; i < trimmed.size();) {
        std::size_t next = i + 1;
        while (next < trimmed.size() && (static_cast<unsigned char>(trimmed[next]) & 0xC0) == 0x80) next++;
        const auto character = trimmed.substr(i, next - i);
        i = next;
        // char.IsControl: U+0000 to U+001F and U+007F to U+009F.
        const auto first = static_cast<unsigned char>(character[0]);
        const bool control = first < 0x20 || first == 0x7F ||
                             (first == 0xC2 && character.size() > 1 && static_cast<unsigned char>(character[1]) < 0xA0);
        if (!control) {
            const int length = static_cast<int>(Base::Utf16Length(character));
            if (units + length > MaxDisplayNameLength) break;
            cleaned += character;
            units += length;
        }
        if (units >= MaxDisplayNameLength) break;
    }
    const auto result = Base::Trim(cleaned);
    return result.empty() ? fallback : std::string(result);
}

}  // namespace SimsSDL
