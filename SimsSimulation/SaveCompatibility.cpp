#include "SimsSimulation/SaveCompatibility.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>

#include "Base/File.hpp"
#include "Base/Path.hpp"

namespace SimsSimulation {
namespace {

// No optional feature packs exist today (the C# set is empty).
bool IsOptionalFeaturePack(const std::string&) { return false; }

std::string MissingMessage(const std::vector<std::string>& packs) {
    std::string joined;
    for (const auto& pack : packs) joined += (joined.empty() ? "" : ", ") + pack;
    return "This save requires " + joined + ", which " + (packs.size() == 1 ? "is" : "are") +
           " not enabled; load it with removePacks to remove that content";
}

// DateTime.UtcNow in 100 ns ticks since 1970.
std::string Stamp(std::int64_t ticks) {
    using namespace std::chrono;
    const std::int64_t perSecond = 10'000'000;
    const sys_seconds whole{seconds{ticks / perSecond}};
    const auto day = floor<days>(whole);
    const year_month_day date{day};
    const hh_mm_ss time{whole - day};
    char text[64];
    std::snprintf(text, sizeof text, "%04d%02u%02uT%02d%02d%02d%07lld", static_cast<int>(date.year()),
                  static_cast<unsigned>(date.month()), static_cast<unsigned>(date.day()),
                  static_cast<int>(time.hours().count()), static_cast<int>(time.minutes().count()),
                  static_cast<int>(time.seconds().count()), static_cast<long long>(ticks % perSecond));
    return text;
}

bool IsBackupOf(const std::string& name, const std::string& slot) {
    if (!name.starts_with(slot + "-")) return false;
    const auto stamp = std::string_view(name).substr(slot.size() + 1);
    return stamp.size() >= 22 && stamp[0] >= '0' && stamp[0] <= '9' && stamp[8] == 'T';
}

}  // namespace

SaveCompatibility::MissingPacksException::MissingPacksException(std::vector<std::string> packs)
    : Base::Exception(MissingMessage(packs)), Packs(std::move(packs)) {}

SaveCompatibility::Result SaveCompatibility::Check(const std::string& savedFingerprint,
                                                   const std::optional<std::vector<PackRecord>>& savedPacks,
                                                   const std::string& currentFingerprint,
                                                   const std::vector<PluginHost::PackDescriptor>& currentPacks,
                                                   bool removeMissing,
                                                   const std::optional<std::string>& savedCoreFingerprint,
                                                   const std::optional<std::string>& currentCoreFingerprint) {
    if (savedFingerprint == currentFingerprint) return {};
    if (!savedPacks) throw Base::InvalidDataException("Save requires the same engine and content pack stack");
    Base::Dictionary<std::string, const PluginHost::PackDescriptor*> current;
    for (const auto& pack : currentPacks) current.Add(pack.Id, &pack);
    Result result;
    auto optionalChanged = false;
    auto savedHasOptional = false;
    auto savedNonOptionalCount = 0;
    for (const auto& saved : *savedPacks) {
        if (IsOptionalFeaturePack(saved.Id)) {
            savedHasOptional = true;
            const auto* optionalPack = current.Find(saved.Id);
            if (optionalPack == nullptr || (*optionalPack)->Version != saved.Version) optionalChanged = true;
            continue;
        }
        savedNonOptionalCount++;
        const auto* found = current.Find(saved.Id);
        if (found == nullptr) {
            result.Removed.push_back(saved.Id + "@" + saved.Version);
            continue;
        }
        const auto& pack = **found;
        if (pack.Version == saved.Version) continue;
        if (std::find(pack.MigratesFrom.begin(), pack.MigratesFrom.end(), saved.Version) == pack.MigratesFrom.end())
            throw Base::InvalidDataException("Pack " + saved.Id + " " + pack.Version +
                                             " does not declare a save migration from version " + saved.Version);
        result.Upgraded.push_back(saved.Id + "@" + saved.Version + "->" + pack.Version);
        for (const auto& migration : pack.Objects) result.Objects.TryAdd(migration.From, migration.To);
    }
    if (!result.Removed.empty() && !removeMissing) throw MissingPacksException(result.Removed);
    const auto isSaved = [&](const std::string& id) {
        return std::any_of(savedPacks->begin(), savedPacks->end(), [&](const auto& pack) { return pack.Id == id; });
    };
    auto currentHasOptional = false;
    auto currentNonOptionalCount = 0;
    for (const auto& pack : currentPacks) {
        if (IsOptionalFeaturePack(pack.Id)) {
            currentHasOptional = true;
            if (!isSaved(pack.Id)) optionalChanged = true;
        } else {
            currentNonOptionalCount++;
            if (!isSaved(pack.Id)) result.Added.push_back(pack.Id + "@" + pack.Version);
        }
    }
    if (result.Upgraded.empty() && result.Added.empty() && result.Removed.empty()) {
        const auto effectiveSavedCore = savedCoreFingerprint
            ? savedCoreFingerprint
            : savedHasOptional ? std::nullopt : std::optional<std::string>(savedFingerprint);
        const auto effectiveCurrentCore = currentCoreFingerprint
            ? currentCoreFingerprint
            : currentHasOptional ? std::nullopt : std::optional<std::string>(currentFingerprint);
        const auto coreMatches = (savedNonOptionalCount == 0 && currentNonOptionalCount == 0) || !effectiveSavedCore ||
                                 !effectiveCurrentCore || *effectiveSavedCore == *effectiveCurrentCore;
        if (optionalChanged && coreMatches) return {};
        throw Base::InvalidDataException(
            "Pack contents changed without a version change; this save cannot be loaded safely");
    }
    result.Migrated = true;
    return result;
}

std::string SaveCompatibility::BackupDirectory(const std::string& profile) {
    return Base::Path::Combine(Base::Path::Combine(profile, "Saves"), "backups");
}

std::optional<std::string> SaveCompatibility::Backup(const std::string& profile, const std::string& slot,
                                                     const std::string& slotPath) {
    if (!Base::FileExists(slotPath)) return std::nullopt;
    const auto directory = BackupDirectory(profile);
    Base::CreateDirectory(directory);
    using Ticks = std::chrono::duration<std::int64_t, std::ratio<1, 10'000'000>>;
    auto stamp = std::chrono::duration_cast<Ticks>(std::chrono::system_clock::now().time_since_epoch()).count();
    std::string destination;
    do {
        destination = Base::Path::Combine(directory, slot + "-" + Stamp(stamp) + ".json");
        stamp++;
    } while (Base::FileExists(destination));
    Base::WriteAllBytes(destination, Base::ReadAllBytes(slotPath));
    const auto backups = List(profile, slot);
    for (std::size_t index = MaxBackupsPerSlot; index < backups.size(); index++)
        Base::DeleteFile(Base::Path::Combine(directory, backups[index]));
    return Base::Path::GetFileName(destination);
}

std::vector<std::string> SaveCompatibility::List(const std::string& profile, const std::string& slot) {
    const auto directory = BackupDirectory(profile);
    std::vector<std::string> names;
    if (!Base::Directory::Exists(directory)) return names;
    for (const auto& path : Base::Directory::EnumerateFilesWithExtension(directory, ".json")) {
        auto name = Base::Path::GetFileName(path);
        if (IsBackupOf(name, slot)) names.push_back(std::move(name));
    }
    std::sort(names.begin(), names.end(), std::greater<>());
    return names;
}

Base::Json SaveCompatibility::Restore(const std::string& profile, const std::string& slot, const std::string& slotPath,
                                      const std::string& backup) {
    const auto backups = List(profile, slot);
    if (std::find(backups.begin(), backups.end(), backup) == backups.end())
        throw Base::ArgumentException("Unknown backup for this save slot");
    const auto contents = Base::ReadAllBytes(Base::Path::Combine(BackupDirectory(profile), backup));
    const auto previous = Backup(profile, slot, slotPath);
    const auto temporary = slotPath + ".restore";
    try {
        Base::WriteAllBytes(temporary, contents);
        Base::MoveFile(temporary, slotPath, true);
    } catch (...) {
        if (Base::FileExists(temporary)) Base::DeleteFile(temporary);
        throw;
    }
    return Base::Json::Object(
        {{"slot", slot}, {"restored", backup}, {"previous", previous ? Base::Json(*previous) : Base::Json()}});
}

}  // namespace SimsSimulation
