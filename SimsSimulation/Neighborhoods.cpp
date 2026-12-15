#include "SimsSimulation/Neighborhoods.hpp"

#include <algorithm>
#include <atomic>
#include <limits>
#include <mutex>

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Json.hpp"
#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Formats/Neighbors.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Formats;
using SimsEngine::Simulation::StateClassEntry;

namespace {

std::atomic<int> FallbackCurrent{1};
thread_local std::optional<int> CurrentOverride;

struct ZoningSnapshot {
    std::string Path;
    Base::FileStamp Stamp;
    std::vector<StateClassEntry> Entries;
};
std::mutex ZoningLock;
std::unordered_map<std::string, ZoningSnapshot>& ZoningCache() {
    static std::unordered_map<std::string, ZoningSnapshot> cache;
    return cache;
}

bool IsAsciiDigit(char c) { return c >= '0' && c <= '9'; }

bool StartsWithIgnoreCase(const std::string& text, const char* prefix) {
    const std::size_t length = std::char_traits<char>::length(prefix);
    return text.size() >= length && Base::EqualsOrdinalIgnoreCase(std::string_view(text).substr(0, length), prefix);
}

std::vector<StateClassEntry> ReadStateClasses(const std::string& path) {
    const IffFile file = IffFile::Open(path);
    const IffChunk* zoningChunk = file.Find(ResourceType::Str, 1);
    if (!zoningChunk) throw Base::InvalidDataException(path + " has no STR# 1 zoning table.");
    const auto zoning = StringTable::Read(file, *zoningChunk).ForLanguage(1);
    std::vector<StateClassEntry> result;
    for (const auto& line : zoning) {
        const auto comma = line.find(',');
        if (comma == std::string::npos) continue;
        const auto state = Base::TryParseInt32(Base::Trim(std::string_view(line).substr(0, comma)));
        if (!state) continue;
        const std::string zoningType(Base::Trim(std::string_view(line).substr(comma + 1)));
        if (Base::EqualsOrdinalIgnoreCase(zoningType, "community")) result.push_back({*state, 2});
        else if (Base::EqualsOrdinalIgnoreCase(zoningType, "residential")) result.push_back({*state, 1});
    }
    return result;
}

constexpr float ZodiacPersonalityProfiles[12][5] = {
    {8, 3, 3, 5, 6}, {5, 4, 8, 5, 3}, {7, 3, 3, 4, 8}, {3, 6, 4, 6, 6}, {10, 3, 4, 4, 4}, {2, 5, 3, 9, 6},
    {8, 7, 6, 2, 2}, {5, 3, 3, 6, 8}, {3, 4, 7, 2, 9}, {4, 5, 8, 7, 1}, {4, 6, 7, 4, 4}, {3, 7, 3, 5, 7}};

}  // namespace

int Neighborhoods::Current() { return CurrentOverride.value_or(FallbackCurrent.load()); }

void Neighborhoods::SetCurrent(int value) {
    CurrentOverride = value;
    FallbackCurrent = value;
}

std::string Neighborhoods::DirectoryName(int number) {
    if (number < 1 || number > Maximum) throw Base::ArgumentOutOfRangeException("Neighborhood numbers run from 1 through 99");
    return number == 1 ? "UserData" : "UserData" + std::to_string(number);
}

std::string Neighborhoods::UserData(const std::string& profile) {
    const std::string canonical = Base::Path::Combine(profile, DirectoryName(Current()));
    const std::string numberedBase = Base::Path::Combine(profile, "UserData1");
    return Current() == 1 && !Base::Directory::Exists(canonical) && Base::Directory::Exists(numberedBase) ? numberedBase : canonical;
}

void Neighborhoods::LoadScriptVariables(SimsEngine::Simulation::SimulationWorld& world,
                                        const std::optional<std::string>& neighborhoodPath) {
    LoadScriptVariables(world, nullptr, neighborhoodPath);
}

void Neighborhoods::LoadScriptVariables(SimsEngine::Simulation::SimulationWorld& world, const IffFile* loadedNeighborhood,
                                        const std::optional<std::string>& neighborhoodPath) {
    std::optional<IffFile> opened;
    const IffFile* file = loadedNeighborhood;
    if (!file) {
        if (!neighborhoodPath || !Base::FileExists(*neighborhoodPath)) return;
        opened = IffFile::Open(*neighborhoodPath);
        file = &*opened;
    }
    const IffChunk* chunk = file->Find(ResourceType::Parse("NGBH"), 1);
    if (!chunk) throw Base::InvalidDataException(neighborhoodPath.value_or("Neighborhood.iff") + " has no NGBH #1 resource.");
    world.LoadNeighborhoodData(NeighborhoodData::Read(*file, *chunk));
}

std::string Neighborhoods::StorageSlot(const std::string& slot, int number) {
    if (IsReservedSlot(slot)) throw Base::ArgumentException("Save slot names starting with \"neighborhood<number>-\" are reserved");
    DirectoryName(number);
    return number == 1 ? slot : "neighborhood" + std::to_string(number) + "-" + slot;
}

bool Neighborhoods::IsReservedSlot(const std::string& slot) {
    if (!StartsWithIgnoreCase(slot, "neighborhood")) return false;
    const std::string rest = slot.substr(std::char_traits<char>::length("neighborhood"));
    std::size_t digits = 0;
    while (digits < rest.size() && IsAsciiDigit(rest[digits])) digits++;
    return digits > 0 && rest.size() > digits && rest[digits] == '-';
}

std::vector<int> Neighborhoods::Installed(const std::string& profile) {
    std::vector<int> numbers;
    if (!Base::Directory::Exists(profile)) return numbers;
    for (const auto& path : Base::Directory::EnumerateDirectories(profile))
        if (const auto number = Number(Base::Path::GetFileName(path))) numbers.push_back(*number);
    std::sort(numbers.begin(), numbers.end());
    numbers.erase(std::unique(numbers.begin(), numbers.end()), numbers.end());
    return numbers;
}

Base::HashSet<int> Neighborhoods::ReadDeleted(const std::string& profile) {
    Base::HashSet<int> result;
    if (Base::Trim(profile).empty()) return result;
    const std::string path = Base::Path::Combine(Base::Path::Combine(profile, "Settings"), "deleted-neighborhoods.json");
    if (!Base::FileExists(path)) return result;
    try {
        const auto bytes = Base::ReadAllBytes(path);
        const Base::Json doc = Base::Json::Parse(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        if (!doc.IsArray()) return result;
        for (const auto& item : doc.Items()) {
            if (!item.IsNumber()) continue;
            const auto number = item.TryInt32();
            if (number && *number >= 1 && *number <= Maximum) result.Add(*number);
        }
    } catch (...) {
    }
    return result;
}

void Neighborhoods::WriteDeleted(const std::string& profile, const std::vector<int>& deleted) {
    if (Base::Trim(profile).empty()) return;
    const std::string settingsDir = Base::Path::Combine(profile, "Settings");
    const std::string path = Base::Path::Combine(settingsDir, "deleted-neighborhoods.json");
    std::vector<int> normalized;
    for (const int number : deleted)
        if (number >= 1 && number <= Maximum) normalized.push_back(number);
    std::sort(normalized.begin(), normalized.end());
    normalized.erase(std::unique(normalized.begin(), normalized.end()), normalized.end());
    if (normalized.empty()) {
        if (Base::FileExists(path)) {
            try { Base::DeleteFile(path); } catch (...) {}
        }
        return;
    }
    Base::CreateDirectory(settingsDir);
    const std::string temp = Base::Path::Combine(settingsDir, ".deleted-neighborhoods." + Base::NewGuidN() + ".tmp");
    struct Cleanup {
        const std::string& Temp;
        ~Cleanup() {
            if (Base::FileExists(Temp)) {
                try { Base::DeleteFile(Temp); } catch (...) {}
            }
        }
    } cleanup{temp};
    Base::Json array = Base::Json::Array();
    for (const int number : normalized) array.Add(number);
    const std::string text = array.ToString();
    Base::WriteAllBytes(temp, Base::ByteSpan(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
    Base::MoveFile(temp, path, true);
}

std::vector<int> Neighborhoods::Visible(const std::string& profile, const std::optional<std::string>& gameRoot) {
    const auto hasNeighborhoodIff = [](const std::string& root, int number) {
        if (Base::FileExists(Base::Path::Combine(Base::Path::Combine(root, DirectoryName(number)), "Neighborhood.iff"))) return true;
        return number == 1 && Base::FileExists(Base::Path::Combine(Base::Path::Combine(root, "UserData1"), "Neighborhood.iff"));
    };
    std::vector<int> visible;
    if (!Base::Trim(profile).empty() && Base::Directory::Exists(profile))
        for (const int n : Installed(profile))
            if (hasNeighborhoodIff(profile, n)) visible.push_back(n);
    if (gameRoot && !Base::Trim(*gameRoot).empty() && Base::Directory::Exists(*gameRoot)) {
        const auto deleted = ReadDeleted(profile);
        for (const int n : Installed(*gameRoot))
            if (!deleted.Contains(n) && hasNeighborhoodIff(*gameRoot, n)) visible.push_back(n);
    }
    std::sort(visible.begin(), visible.end());
    visible.erase(std::unique(visible.begin(), visible.end()), visible.end());
    return visible;
}

std::optional<int> Neighborhoods::Number(const std::optional<std::string>& name) {
    if (!name || !StartsWithIgnoreCase(*name, "UserData")) return std::nullopt;
    const std::string suffix = name->substr(std::char_traits<char>::length("UserData"));
    if (suffix.empty()) return 1;
    if (!std::all_of(suffix.begin(), suffix.end(), IsAsciiDigit)) return std::nullopt;
    const auto number = Base::TryParseInt32(suffix, false);
    if (number && *number >= 1 && *number <= Maximum) return number;
    return std::nullopt;
}

void Neighborhoods::ForgetZoning() {
    std::lock_guard lock(ZoningLock);
    ZoningCache().clear();
}

std::vector<StateClassEntry> Neighborhoods::StateClasses(const std::string& userData) {
    std::string path = Base::GetFullPath(Base::Path::Combine(userData, "LotZoning.iff"));
    Base::FileStamp stamp = Base::ReadFileStamp(path);
    if (stamp.Length < 0) {
        path = Base::GetFullPath(Base::Path::Combine(Base::Path::Combine(userData, "UserData"), "LotZoning.iff"));
        stamp = Base::ReadFileStamp(path);
        if (stamp.Length < 0) return {};
    }
    {
        std::lock_guard lock(ZoningLock);
        const auto found = ZoningCache().find(userData);
        if (found != ZoningCache().end() && found->second.Path == path && found->second.Stamp == stamp) return found->second.Entries;
    }
    auto entries = ReadStateClasses(path);
    std::lock_guard lock(ZoningLock);
    ZoningCache()[userData] = ZoningSnapshot{path, stamp, entries};
    return entries;
}

bool Neighborhoods::IsCommunityLot(const std::string& userData, std::int16_t house) {
    for (const auto& entry : StateClasses(userData))
        if (entry.State == house && entry.Class == 2) return true;
    return false;
}

std::optional<int> Neighborhoods::ComputeExportZodiac(const std::vector<std::int16_t>* data) {
    if (!data || data->size() <= 7) return std::nullopt;
    constexpr int traitIndices[5] = {6, 2, 5, 7, 3};
    float traits[5];
    for (int i = 0; i < 5; i++) traits[i] = static_cast<float>((*data)[static_cast<std::size_t>(traitIndices[i])]) * 0.01f;
    int bestSign = 1;
    float bestDistance = std::numeric_limits<float>::infinity();
    for (int sign = 0; sign < 12; sign++) {
        float distance = 0.0f;
        for (int trait = 0; trait < 5; trait++) {
            const float delta = traits[trait] - ZodiacPersonalityProfiles[sign][trait];
            distance += delta * delta;
        }
        if (distance < bestDistance) {
            bestDistance = distance;
            bestSign = sign + 1;
        }
    }
    return bestSign;
}

}  // namespace SimsSimulation
