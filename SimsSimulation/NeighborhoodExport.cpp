#include "Base/FloatClass.hpp"
#include "SimsSimulation/NeighborhoodExport.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <set>

#include "Base/Base64.hpp"
#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Formats/HouseLayoutHistory.hpp"
#include "SimsEngine/Formats/SimulationState.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/Simulation/SavedLotObjectLoader.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/World/RoomMap.hpp"
#include "SimsSimulation/AtomicSaveCommitter.hpp"
#include "SimsSimulation/NeighborhoodEdits.hpp"
#include "SimsSimulation/Neighborhoods.hpp"
#include "SimsSimulation/SceneExporter.hpp"
#include "SimsSimulation/TravelFilter.hpp"
#include "SimsSimulation/WorldBootstrap.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using SimsEngine::Content::GlobalLibrary;
using SimsEngine::Content::ObjectRegistry;
using Base::Json;

namespace {

struct AnimationLayer {
    float PositionX = 0, PositionY = 0;
    std::vector<std::string> FrameResources;
};
struct Mode {
    std::string BackgroundResource;
    float Scale = 1;
    bool Pulsate = false;
    int FrameDuration = 15;
    std::optional<std::string> Music, AmbientSound;
    std::vector<AnimationLayer> AnimationLayers;
};

AnimationLayer LayerAt(float x, float y, std::vector<std::string> frames) {
    for (auto& frame : frames) frame = "UIGraphics/" + frame;
    return {x, y, std::move(frames)};
}
AnimationLayer Layer(std::vector<std::string> frames) { return LayerAt(0, 0, std::move(frames)); }

std::vector<std::string> Numbered(const std::string& stem, int count) {
    std::vector<std::string> frames;
    for (int i = 1; i <= count; i++) frames.push_back(stem + std::to_string(i) + ".bmp");
    return frames;
}

const std::map<int, Mode>& Modes() {
    static const std::map<int, Mode> modes = {
        {1, {"UIGraphics/Nbhd/NScreen.BMP", 1, true, 15, "bkground_nhood1", std::nullopt,
             {Layer({"Nbhd/DiffN1-N2_8.bmp", "Nbhd/DiffN1-N3_8.bmp", "Nbhd/DiffN1-N4_8.bmp"})}}},
        {2, {"UIGraphics/Downtown/DScreen.bmp", 1, true, 15, "station_dtnhood", "setambience_downtown",
             {Layer({"Downtown/dscreen00.bmp", "Downtown/dscreen01.bmp", "Downtown/dscreen02.bmp", "Downtown/dscreen03.bmp",
                     "Downtown/dscreen04.bmp"})}}},
        {3, {"UIGraphics/VIsland/visland.bmp", 1, true, 15, "station_vacation", "setambience_beach",
             {Layer(Numbered("VIsland/visland_waves00", 5)), Layer({"VIsland/visland_port.bmp"}), Layer({"VIsland/visland_trees.bmp"})}}},
        {4, {"UIGraphics/Community/NScreen_unleashed.bmp", 2, false, 15, "station_unleashed", "river_loop",
             {Layer(Numbered("Community/NScreen_unleashed_waves00", 6))}}},
        {5, {"UIGraphics/Studiotown/DScreen.bmp", 1, true, 15, "station_superstar", std::nullopt,
             {Layer({"Studiotown/DScreen_top_layer.bmp"})}}},
        {7, {"UIGraphics/Magicland/DScreen.bmp", 1, false, 15, "music_magictown", "mt_river_loop",
             {LayerAt(0, 62, Numbered("Magicland/DScreen_waves", 6))}}}};
    return modes;
}

std::mutex gameRootLock;
std::optional<std::string> fallbackGameRoot;
thread_local std::optional<std::string> threadGameRoot;

Mode Configure(int mode, std::string& variant) {
    const auto found = Modes().find(mode);
    if (found == Modes().end()) throw Base::ArgumentOutOfRangeException("Unsupported neighborhood mode (Parameter 'mode')");
    variant = "base";
    if (mode == 1 && NeighborhoodExport::UnleashedInstalled()) {
        variant = "unleashed";
        auto main = Modes().at(4);
        main.Music = "bkground_nhood1";
        return main;
    }
    return found->second;
}

std::optional<std::pair<int, int>> TownRange(int mode) {
    switch (mode) {
        case 2: return {{21, 30}};
        case 3: return {{40, 49}};
        case 5: return {{81, 89}};
        case 7: return {{90, 98}};
        default: return std::nullopt;
    }
}

std::shared_ptr<const IffFile> Open(const std::string& path) { return std::make_shared<const IffFile>(IffFile::Open(path)); }

std::shared_ptr<const IffFile> OpenCachedDescIff(const std::string& path, NeighborhoodExport::IffCache* cache) {
    if (cache != nullptr) {
        if (const auto* cached = cache->Find(path)) return *cached;
    }
    std::shared_ptr<const IffFile> opened;
    try {
        if (Base::FileExists(path)) opened = Open(path);
    } catch (const std::exception&) {
    }
    if (cache != nullptr) cache->Set(path, opened);
    return opened;
}

int RoundEven(double value) { return static_cast<int>(std::nearbyint(value)); }

int HouseSizeScore(int squareFeet, int householdSize) {
    if (householdSize <= 0) return 0;
    const double area = static_cast<double>(squareFeet) / householdSize;
    if (area <= 0) return 0;
    if (area >= 1200) return 100;
    double start = 600, end = 1200, base = 75;
    if (area < 150) start = 0, end = 150, base = 0;
    else if (area < 300) start = 150, end = 300, base = 25;
    else if (area < 600) start = 300, end = 600, base = 50;
    return RoundEven(base + (area - start) / (end - start) * 25.0);
}

std::optional<int> HouseFurnishingsScore(const SimulationState* saved, const IffFile* global, std::uint8_t language) {
    if (saved == nullptr || saved->Version() < 0x25 || global == nullptr) return std::nullopt;
    const auto* chunk = global->Find(ResourceType::Str, 505);
    if (chunk == nullptr) return std::nullopt;
    const auto curves = StringTable::Read(*global, *chunk).ForLanguage(language);
    if (curves.size() < 2) return std::nullopt;
    std::vector<std::pair<float, float>> points;
    for (const auto token : Base::Split(curves[1], ' ')) {
        if (token.empty()) continue;
        std::string_view text = token;
        while (!text.empty() && (text.front() == '(' || text.front() == ')')) text.remove_prefix(1);
        while (!text.empty() && (text.back() == '(' || text.back() == ')')) text.remove_suffix(1);
        const auto pair = Base::Split(text, ';');
        if (pair.size() != 2) return std::nullopt;
        const auto x = Base::TryParseSingle(pair[0]);
        const auto y = Base::TryParseSingle(pair[1]);
        if (!x || !y) return std::nullopt;
        points.emplace_back(*x, *y);
    }
    std::stable_sort(points.begin(), points.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    if (points.empty()) return std::nullopt;
    const float ratio = saved->Field0xA0() == 0 ? 100.0f : static_cast<float>(saved->Field0xA4()) / saved->Field0xA0();
    const auto score = [](float value) { return RoundEven(std::clamp(value, 0.0f, 100.0f)); };
    if (ratio < points.front().first) return score(points.front().second);
    if (ratio >= points.back().first) return score(points.back().second);
    for (int index = static_cast<int>(points.size()) - 2; index >= 0; index--) {
        const auto start = points[index];
        const auto end = points[index + 1];
        if (ratio < start.first) continue;
        const float fraction = (ratio - start.first) / (end.first - start.first);
        return score((1 - fraction) * start.second + fraction * end.second);
    }
    return score(points.front().second);
}

struct HouseRoomStats {
    int SquareFeet = 0, Bathrooms = 0, Bedrooms = 0, Floors = 0, SizeRating = 0;
    std::optional<int> FurnishingsRating, YardRating, UpkeepRating, LayoutRating, DaysRunning;
};

HouseRoomStats ReadHouseRoomStats(const IffFile& lot, SimulationWorld& world, GlobalLibrary& library, int familyMembers,
                                  std::uint8_t language) {
    HouseRoomStats stats;
    for (const auto& [level, roomMap] : world.LotRoomMaps) {
        for (const auto roomId : roomMap->RoomIds) {
            if (roomMap->IsOutside(roomId)) continue;
            stats.SquareFeet += roomMap->RoomHalfArea(roomId, false) * 9;
            const auto* room = world.PersonRoomMotiveEntries.Find(roomId);
            if (room == nullptr) continue;
            if (room->HouseCategory5To7ObjectCount5c > 0) stats.Bathrooms++;
            if (room->HouseCategory4ObjectCount58 > 0) stats.Bedrooms++;
        }
    }
    stats.SizeRating = HouseSizeScore(stats.SquareFeet, familyMembers);
    const auto global = library.Global();
    stats.FurnishingsRating = HouseFurnishingsScore(world.SavedSimulationState.get(), global.get(), language);
    bool settled = world.LotRoomMaps.Count() != 0;
    for (const auto& [id, room] : world.PersonRoomMotiveEntries) settled = settled && !room.NeedsRefresh;
    for (const auto& [level, roomMap] : world.LotRoomMaps) settled = settled && roomMap->HasAuthoritativeOutsideRooms;
    if (settled) {
        float sum = 0;
        double total = 0;  // Enumerable.Sum over floats accumulates in double
        for (const auto& [id, room] : world.PersonRoomMotiveEntries)
            if (room.IsOutside) total += room.InteriorValue;
        sum = static_cast<float>(total);
        const float rawYard = sum * world.HouseYardScoreMultiplier;
        if (Base::IsFinite(rawYard)) stats.YardRating = static_cast<int>(std::clamp(rawYard, 0.0f, 100.0f));
    }

    int upkeepCount = 0, upkeepPenalty = 0;
    for (XObject* item : world.WalkOrder) {
        const auto& d = item->Definition;
        if (d.at(static_cast<std::size_t>(ObjdField::RoomSort)) == 0 && d.at(static_cast<std::size_t>(ObjdField::FunctionSort)) == 0 &&
            d.at(static_cast<std::size_t>(ObjdField::BuildModeType)) == 0)
            continue;
        upkeepCount++;
        if ((*item)[ObjectData::RepairState] != 0) upkeepPenalty += world.HouseUpkeepPenaltyPerBrokenObject;
        else if ((*item)[ObjectData::DirtyLevel] > 0) upkeepPenalty += world.HouseUpkeepPenaltyPerDirtyObject;
    }
    stats.UpkeepRating =
        upkeepCount == 0 ? 0
                         : static_cast<int>(std::clamp((upkeepCount - upkeepPenalty) / static_cast<float>(upkeepCount), 0.0f, 1.0f) * 100.0f);
    if (const auto history = HouseLayoutHistory::Read(lot, world.HouseLayoutHistoryFillValue)) stats.LayoutRating = history->Score();
    const auto& saved = world.SavedSimulationState;
    if (saved && saved->Globals().size() > static_cast<std::size_t>(SimulationGlobal::DaysRunning))
        stats.DaysRunning = saved->Globals()[static_cast<std::size_t>(SimulationGlobal::DaysRunning)];
    stats.Floors = world.LotRoomMaps.Count();
    return stats;
}

Json ExportHouseRenderScenes(const std::shared_ptr<const IffFile>& lot, SimulationWorld& world, const ObjectRegistry& registry,
                             const std::string& gameRoot, const std::string& session, std::int16_t house) {
    char number[8];
    std::snprintf(number, sizeof number, "%02d", house);
    const auto directory = Base::Path::Combine(session, Base::Path::Combine("neighborhood", std::string("house") + number + "-web-scenes"));
    Base::CreateDirectory(directory);
    const auto scene = [&](const std::string& name, int level, bool roof) {
        const auto path = SceneExporter::Export(lot, world, registry, gameRoot, Base::Path::Combine(directory, name), house, 0, level,
                                                "down", 0, std::nullopt, roof, nullptr, nullptr, std::nullopt, 0, 0, {});
        return Json(Base::Path::GetRelativePath(session, path));
    };
    const int stories = SceneExporter::Stories(*lot);
    const auto thumbnail = scene("thumbnail", stories, true);
    const auto exterior = scene("exterior", stories, false);
    const auto floor1 = scene("floor1", 1, false);
    const auto floor2 = stories > 1 ? scene("floor2", 2, false) : Json();
    return Json::Object({{"thumbnail", thumbnail}, {"exterior", exterior}, {"floor1", floor1}, {"floor2", floor2}});
}

bool HasSuperstarPack(const std::string& gamePath) {
    const auto folder = Base::Path::Combine(gamePath, "ExpansionPack6");
    return Base::Directory::Exists(folder) || Base::FileExists(folder + ".far");
}

NeighborhoodExport::MemberProfile MakeMemberProfile(std::string name, const std::vector<std::int16_t>* data, std::uint8_t language,
                                                    const ObjectRegistry* registry, const CareerCatalog* careers,
                                                    const std::optional<std::string>& gameRoot, std::uint32_t guid) {
    const int count = data == nullptr ? 0 : static_cast<int>(data->size());
    const auto rating = [&](int index) -> std::optional<int> {
        return index < count ? std::optional<int>((*data)[index] / 100) : std::nullopt;
    };
    NeighborhoodExport::MemberProfile p;
    p.Name = std::move(name);
    if (count > 65) {
        const int flags = (*data)[65];
        p.Gender = (flags & 1) == 0 ? "Male" : "Female";
        p.Species = (flags & 2) != 0 ? "dog" : (flags & 4) != 0 ? "cat" : "human";
    }
    if (count > 58) p.Age = (*data)[58] == 18 ? "Adult" : "Child";
    const bool female = count > 65 && ((*data)[65] & 1) != 0;
    if (count > 57 && (*data)[56] > 0 && careers != nullptr && careers->CareerExists((*data)[56])) {
        const auto jobType = (*data)[56];
        const int maxLevels = careers->JobData(jobType, 0, 0).value_or(1);
        const auto level = static_cast<std::int16_t>(std::clamp(static_cast<int>((*data)[57]), 0, std::max(0, maxLevels - 1)));
        p.Career = careers->TrackName(jobType);
        p.Job = careers->JobText(jobType, level, JobTextKind::Title, female, language);
        if (!p.Job) p.Job = careers->JobTitle(jobType, level);
        if (const auto salary = careers->JobData(jobType, level, 1)) p.Salary = *salary;
    } else if (count > 81 && (*data)[58] == 18 && (*data)[80] > 0 && gameRoot && HasSuperstarPack(*gameRoot)) {
        const auto famePath = Base::Path::Combine(Base::Path::Combine(*gameRoot, "GameData"), "fame.iff");
        if (Base::FileExists(famePath)) {
            const IffFile fame(Base::ReadOnlyMemory(Base::ReadAllBytes(famePath)), famePath);
            if (const auto* titlesChunk = fame.Find(ResourceType::Str, 1)) {
                const auto titles = StringTable::Read(fame, *titlesChunk).ForLanguage(language);
                p.Career = titles.size() > 11 ? titles[11] : "Superstar";
                const int level = std::clamp(static_cast<int>((*data)[81]), 0, 10);
                p.Job = level < static_cast<int>(titles.size()) ? titles[level] : "?";
                p.Salary = 0;
                if (careers != nullptr) p.PerformanceLabel = careers->GradeString((*data)[63], language);
                if (!p.PerformanceLabel) p.PerformanceLabel = "?";
            }
        }
    }
    if (registry != nullptr) {
        if (const auto entry = registry->Find(guid)) p.Description = entry->CatalogString(1, language);
    }
    if (p.Description && p.Description->empty()) p.Description.reset();
    p.Neat = rating(7);
    p.Outgoing = rating(6);
    p.Active = rating(3);
    p.Playful = rating(5);
    p.Nice = rating(2);
    p.Cooking = rating(10);
    p.Mechanical = rating(12);
    p.Charisma = rating(11);
    p.Body = rating(17);
    p.Logic = rating(18);
    p.Creativity = rating(15);
    if (count > 63) p.Performance = (*data)[63];
    p.Zodiac = Neighborhoods::ComputeExportZodiac(data);
    return p;
}

template <typename T>
Json Nullable(const std::optional<T>& value) {
    return value ? Json(*value) : Json();
}

Json Strings(const std::vector<std::string>& values) {
    auto array = Json::Array();
    for (const auto& value : values) array.Add(value);
    return array;
}

int TrailingNumber(const std::string& value) {
    std::size_t start = value.size();
    while (start > 0 && value[start - 1] >= '0' && value[start - 1] <= '9') start--;
    if (start == value.size()) return -1;
    return Base::TryParseInt32(std::string_view(value).substr(start), false).value_or(-1);
}

bool IsLink(const std::string& path) {
    std::error_code error;
    return std::filesystem::is_symlink(path, error);
}

bool EndsWithIgnoreCase(const std::string& value, std::string_view suffix) {
    return value.size() >= suffix.size() &&
           Base::EqualsOrdinalIgnoreCase(std::string_view(value).substr(value.size() - suffix.size()), suffix);
}

// MatchCasing.CaseInsensitive "*suffix" in one folder, skipping links.
std::vector<std::string> FilesEndingWith(const std::string& directory, std::string_view suffix) {
    std::vector<std::string> files;
    for (const auto& path : Base::Directory::EnumerateFiles(directory))
        if (EndsWithIgnoreCase(path, suffix) && !IsLink(path)) files.push_back(path);
    return files;
}

std::string TruncateScrapbookCaption(const std::string& value) {
    const bool truncated = Base::Utf16Length(value) > 50;
    const int length = truncated ? 47 : 50;
    std::string result;
    std::size_t at = 0;
    for (int index = 0; index < length && at < value.size(); index++) {
        const auto code = Base::NextCodePoint(value, at);
        if (code == '\n') result += ' ';
        else if (code == '"') result += "&quot;";
        else Base::AppendUtf8(result, code);
    }
    if (truncated) result += "...";
    return result;
}

Json CopyScrapbookPhotos(const std::string& userPath, const std::string& familyName, int familyNumber, int house,
                         const std::string& outputDirectory) {
    auto result = Json::Array();
    const auto albumRoot = Base::GetFullPath(Base::Path::Combine(userPath, "PhotoAlbum"));
    const auto source = Base::GetFullPath(Base::Path::Combine(albumRoot, familyName + std::to_string(familyNumber)));
    const auto prefix = albumRoot + "/";
    if (source.size() < prefix.size() || !Base::EqualsOrdinalIgnoreCase(std::string_view(source).substr(0, prefix.size()), prefix))
        return result;
    if (!Base::Directory::Exists(source)) return result;
    Base::Dictionary<int, std::string> captions;
    for (const auto& path : FilesEndingWith(source, ".txt")) {
        const int number = TrailingNumber(Base::Path::GetFileNameWithoutExtension(path));
        if (number >= 0 && !captions.ContainsKey(number)) captions.Set(number, path);
    }
    struct Image {
        std::string Path, Stem;
        int Number;
    };
    std::vector<Image> images;
    for (const auto& path : FilesEndingWith(source, ".jpg")) {
        const auto stem = Base::Path::GetFileNameWithoutExtension(path);
        if (EndsWithIgnoreCase(stem, "_thumb")) continue;
        const int number = TrailingNumber(stem);
        if (number >= 0 && captions.ContainsKey(number)) images.push_back({path, stem, number});
    }
    std::stable_sort(images.begin(), images.end(), [](const Image& a, const Image& b) {
        return a.Number != b.Number ? a.Number < b.Number : Base::CompareOrdinalIgnoreCase(a.Stem, b.Stem) < 0;
    });
    for (std::size_t index = 0; index < images.size(); index++) {
        const auto& image = images[index];
        const auto thumbnailPath = Base::Path::Combine(source, image.Stem + "_thumb.jpg");
        const auto captionPath = *captions.Find(image.Number);
        if (!Base::FileExists(captionPath) || IsLink(captionPath)) continue;
        char number[8];
        std::snprintf(number, sizeof number, "%02d", house);
        const auto stem = std::string("house") + number + "-scrapbook" + std::to_string(index + 1);
        Base::WriteAllBytes(Base::Path::Combine(outputDirectory, stem + ".jpg"), Base::ReadAllBytes(image.Path));
        Json thumbnail;
        if (Base::FileExists(thumbnailPath) && !IsLink(thumbnailPath)) {
            Base::WriteAllBytes(Base::Path::Combine(outputDirectory, stem + "_thumb.jpg"), Base::ReadAllBytes(thumbnailPath));
            thumbnail = Base::Path::Combine("neighborhood", stem + "_thumb.jpg");
        }
        const auto caption = TruncateScrapbookCaption(Base::Encoding::Latin1().GetString(Base::ReadAllBytes(captionPath)));
        result.Add(Json::Object({{"image", Base::Path::Combine("neighborhood", stem + ".jpg")},
                                 {"thumbnail", thumbnail},
                                 {"caption", caption}}));
    }
    return result;
}

std::optional<std::string> PackStreetTemplate(const std::string& userPath, int house, std::uint8_t language) {
    const std::string name = house <= 31 ? "Downtown.iff" : "Vacation.iff";
    std::optional<std::string> file;
    if (Base::Directory::Exists(userPath)) {
        for (const auto& candidate : Base::Directory::EnumerateFiles(userPath)) {
            if (Base::EqualsOrdinalIgnoreCase(Base::Path::GetFileName(candidate), name)) {
                file = candidate;
                break;
            }
        }
    }
    if (!file || Base::ReadFileStamp(*file).Length > 4 * 1024 * 1024) return std::nullopt;
    try {
        const auto iff = IffFile::Open(*file);
        const auto* chunk = iff.Find(ResourceType::Str, 128);
        if (chunk == nullptr) return std::nullopt;
        const auto strings = StringTable::Read(iff, *chunk).ForLanguage(language);
        const int index = house <= 23 || (house >= 40 && house <= 42) ? 0 : 1;
        if (index >= static_cast<int>(strings.size()) || strings[index].empty()) return std::nullopt;
        return "%s " + strings[index];
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::optional<std::string> FindTownJson(const std::string& directory) {
    for (const auto& file : Base::Directory::EnumerateFiles(directory))
        if (Base::EqualsOrdinalIgnoreCase(Base::Path::GetFileName(file), "Town.json")) return file;
    return std::nullopt;
}

Json ReadJsonFile(const std::string& path) {
    const auto bytes = Base::ReadAllBytes(path);
    return Json::Parse(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
}

Json TownNames(const std::string& profile, const std::string& gameRoot) {
    auto names = Json::Object();
    for (const int number : Neighborhoods::Visible(profile, gameRoot)) {
        const auto dirName = Neighborhoods::DirectoryName(number);
        auto directory = Base::Path::Combine(profile, dirName);
        if (!Base::Directory::Exists(directory)) directory = Base::Path::Combine(gameRoot, dirName);
        if (!Base::Directory::Exists(directory)) continue;
        const auto file = FindTownJson(directory);
        if (!file) continue;
        try {
            const auto town = ReadJsonFile(*file);
            const auto* name = town.Find("name");
            if (name == nullptr || !name->IsString()) continue;
            const auto& text = name->GetString();
            const auto length = Base::Utf16Length(text);
            std::size_t at = 0;
            bool control = false;
            while (at < text.size()) {
                const auto code = Base::NextCodePoint(text, at);
                control = control || code < 0x20 || (code >= 0x7F && code <= 0x9F);
            }
            if (length > 0 && length <= 40 && !control) names.Set(std::to_string(number), text);
        } catch (const Base::JsonException&) {
        }
    }
    return names;
}

std::pair<int, int> ReadBitmapDimensions(Base::ByteSpan data, const std::string& filename, int chunkId) {
    const auto where = filename + " BMP chunk " + std::to_string(chunkId);
    if (data.size() < 26 || data[0] != 'B' || data[1] != 'M') throw Base::InvalidDataException(where + " has an invalid bitmap header");
    const auto headerSize = Base::BinaryPrimitives::ReadUInt32LittleEndian(data.subspan(14));
    int width = 0, height = 0;
    if (headerSize == 12) {
        width = Base::BinaryPrimitives::ReadUInt16LittleEndian(data.subspan(18));
        height = Base::BinaryPrimitives::ReadUInt16LittleEndian(data.subspan(20));
    } else if (headerSize >= 40 && headerSize <= data.size() - 14) {
        width = Base::BinaryPrimitives::ReadInt32LittleEndian(data.subspan(18));
        const auto signedHeight = std::abs(static_cast<long long>(Base::BinaryPrimitives::ReadInt32LittleEndian(data.subspan(22))));
        if (signedHeight > 0x7FFFFFFF) throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
        height = static_cast<int>(signedHeight);
    } else {
        throw Base::InvalidDataException(where + " has an unsupported bitmap header");
    }
    if (width <= 0 || height <= 0) throw Base::InvalidDataException(where + " has invalid dimensions");
    return {width, height};
}

struct FamilyRecords {
    std::vector<std::pair<std::uint16_t, Family>> Families;
    std::vector<Neighbor> Neighbors_;
    NeighborhoodExport::NeighborsByGuid ByGuid;
    std::optional<NeighborhoodData> Data;
};

FamilyRecords ReadFamilyRecords(const IffFile& ngh) {
    FamilyRecords records;
    for (const auto* chunk : ngh.OfType(ResourceType::Parse("FAMI")))
        if (chunk->Id != 0) records.Families.emplace_back(chunk->Id, Family::Read(ngh, *chunk));
    const auto nbrs = ngh.OfType(ResourceType::Parse("NBRS"));
    if (!nbrs.empty()) records.Neighbors_ = Neighbors::ReadRecoveringSupportedPrefix(ngh, *nbrs.front()).Entries();
    for (const auto& n : records.Neighbors_)
        if (!records.ByGuid.ContainsKey(n.Guid)) records.ByGuid.Set(n.Guid, n);
    if (const auto* chunk = ngh.Find(ResourceType::Parse("NGBH"), 1)) records.Data = NeighborhoodData::Read(ngh, *chunk);
    return records;
}

const std::vector<std::int16_t>* PersonDataOf(const Neighbor* neighbor) {
    return neighbor != nullptr && neighbor->PersonData ? &*neighbor->PersonData : nullptr;
}

std::string MemberName(const ObjectRegistry& registry, const Neighbor* neighbor, std::uint32_t guid, std::uint8_t language) {
    if (const auto entry = registry.Find(guid)) {
        const auto name = entry->CatalogString(0, language);
        if (name && !name->empty()) return *name;
    }
    return neighbor != nullptr ? neighbor->Name.value_or("") : "";
}

const IffChunk* MemberThumbnail(const ObjectRegistry::Entry& entry) {
    if (!entry) return nullptr;
    const auto* chunk = entry->File->Find(ResourceType::Parse("BMP_"), 2004);
    return chunk != nullptr ? chunk : entry->File->Find(ResourceType::Parse("BMP "), 2004);
}

}  // namespace

Json NeighborhoodExport::MemberProfile::ToJson() const {
    return Json::Object({{"name", Name},
                         {"gender", Nullable(Gender)},
                         {"species", Nullable(Species)},
                         {"age", Nullable(Age)},
                         {"neat", Nullable(Neat)},
                         {"outgoing", Nullable(Outgoing)},
                         {"active", Nullable(Active)},
                         {"playful", Nullable(Playful)},
                         {"nice", Nullable(Nice)},
                         {"cooking", Nullable(Cooking)},
                         {"mechanical", Nullable(Mechanical)},
                         {"charisma", Nullable(Charisma)},
                         {"body", Nullable(Body)},
                         {"logic", Nullable(Logic)},
                         {"creativity", Nullable(Creativity)},
                         {"career", Nullable(Career)},
                         {"job", Nullable(Job)},
                         {"performance", Nullable(Performance)},
                         {"salary", Nullable(Salary)},
                         {"zodiac", Nullable(Zodiac)},
                         {"description", Nullable(Description)},
                         {"performanceLabel", Nullable(PerformanceLabel)}});
}

Json NeighborhoodExport::FamilyChoice::ToJson() const {
    auto profiles = Json::Array();
    for (const auto& profile : MemberProfiles) profiles.Add(profile.ToJson());
    auto thumbnails = Json::Array();
    for (const auto& thumbnail : MemberThumbnails)
        thumbnails.Add(thumbnail ? Json::RawString(Base::ToBase64(*thumbnail)) : Json());
    return Json::Object({{"id", Id},
                         {"name", Name},
                         {"budget", Budget},
                         {"netWorth", NetWorth},
                         {"friends", Friends},
                         {"members", Strings(Members)},
                         {"memberProfiles", profiles},
                         {"memberThumbnails", thumbnails},
                         {"magiCoins", MagiCoins}});
}

std::optional<std::string> NeighborhoodExport::GameRoot() {
    if (threadGameRoot) return threadGameRoot;
    const std::lock_guard lock(gameRootLock);
    return fallbackGameRoot;
}

void NeighborhoodExport::SetGameRoot(const std::optional<std::string>& value) {
    threadGameRoot = value;
    const std::lock_guard lock(gameRootLock);
    fallbackGameRoot = value;
}

bool NeighborhoodExport::UnleashedInstalled() {
    const auto root = GameRoot();
    return root && Base::Directory::Exists(Base::Path::Combine(*root, "ExpansionPack5"));
}

std::optional<std::string> NeighborhoodExport::ResolveUserFile(const std::string& userPath, const std::optional<std::string>& gameRoot,
                                                               const std::string& relativePath) {
    auto path = Base::Path::Combine(userPath, relativePath);
    if (Base::FileExists(path)) return path;
    path = Base::Path::Combine(Base::Path::Combine(userPath, "UserData"), relativePath);
    if (Base::FileExists(path)) return path;
    if (gameRoot) {
        path = Base::Path::Combine(Base::Path::Combine(*gameRoot, "UserData"), relativePath);
        if (Base::FileExists(path)) return path;
        path = Base::Path::Combine(Base::Path::Combine(Base::Path::Combine(*gameRoot, "TemplateUserData"), "UserData"), relativePath);
        if (Base::FileExists(path)) return path;
    }
    return std::nullopt;
}

std::optional<std::string> NeighborhoodExport::ResolveHouseDescriptionFile(const std::string& userPath,
                                                                           const std::optional<std::string>& gameRoot, int house,
                                                                           IffCache* iffCache) {
    const std::string primary = house >= 21 && house <= 31   ? "DTDesc.iff"
                                : house >= 40 && house <= 49 ? "VIDesc.iff"
                                : house >= 81 && house <= 89 ? "STDesc.iff"
                                : house >= 90 && house <= 99 ? "MTDesc.iff"
                                                             : "Desc.iff";
    const auto candidates = primary == "Desc.iff" ? std::vector<std::string>{"NeighborhoodDesc.iff", "Desc.iff"}
                                                  : std::vector<std::string>{primary, "NeighborhoodDesc.iff", "Desc.iff"};
    const auto chunkId = static_cast<std::uint16_t>(house + 2000);
    for (const auto& file : candidates) {
        for (const auto& relative : {Base::Path::Combine("Houses", file), file}) {
            if (const auto resolved = ResolveUserFile(userPath, gameRoot, relative)) {
                const auto iff = OpenCachedDescIff(*resolved, iffCache);
                if (iff && iff->Find(ResourceType::Str, chunkId) != nullptr) return resolved;
            }
        }
    }
    for (const auto& file : {primary, std::string("NeighborhoodDesc.iff"), std::string("Desc.iff")})
        if (auto resolved = ResolveUserFile(userPath, gameRoot, Base::Path::Combine("Houses", file))) return resolved;
    return std::nullopt;
}

std::optional<std::vector<std::string>> NeighborhoodExport::ReadHouseDescriptionStrings(const std::string& userPath,
                                                                                       const std::optional<std::string>& gameRoot,
                                                                                       int house, std::uint8_t language,
                                                                                       IffCache* iffCache) {
    const auto path = ResolveHouseDescriptionFile(userPath, gameRoot, house, iffCache);
    if (!path) return std::nullopt;
    try {
        const auto iff = OpenCachedDescIff(*path, iffCache);
        if (iff) {
            if (const auto* chunk = iff->Find(ResourceType::Str, static_cast<std::uint16_t>(house + 2000)))
                return StringTable::Read(*iff, *chunk).ForLanguage(language);
        }
    } catch (const std::exception&) {
    }
    return std::nullopt;
}

Base::Dictionary<std::int16_t, std::int16_t> NeighborhoodExport::ReadZoningDictionary(const std::string& userPath,
                                                                                      const std::optional<std::string>& gameRoot) {
    Base::Dictionary<std::int16_t, std::int16_t> result;
    const auto path = ResolveUserFile(userPath, gameRoot, "LotZoning.iff");
    if (!path) return result;
    const auto file = IffFile::Open(*path);
    const auto* chunk = file.Find(ResourceType::Str, 1);
    if (chunk == nullptr) return result;
    for (const auto& entry : StringTable::Read(file, *chunk).ForLanguage(1)) {
        const auto comma = entry.find(',');
        if (comma == std::string::npos) continue;
        const auto house = Base::TryParseInt32(Base::Trim(std::string_view(entry).substr(0, comma)));
        if (!house || *house < -32768 || *house > 32767) continue;
        const auto zoning = Base::Trim(std::string_view(entry).substr(comma + 1));
        if (Base::EqualsOrdinalIgnoreCase(zoning, "community")) result.Set(static_cast<std::int16_t>(*house), 1);
        else if (Base::EqualsOrdinalIgnoreCase(zoning, "residential")) result.Set(static_cast<std::int16_t>(*house), 0);
    }
    return result;
}

int NeighborhoodExport::RecountFamilyFriends(const Family& family, const std::vector<Neighbor>& neighbors, int threshold) {
    const std::set<std::uint32_t> memberGuids(family.Members().begin(), family.Members().end());
    const auto isPet = [](const Neighbor& n) { return n.PersonData && n.PersonData->size() > 65 && ((*n.PersonData)[65] & 6) != 0; };
    Base::Dictionary<std::int16_t, const Neighbor*> byId;
    for (const auto& n : neighbors)
        if (!byId.ContainsKey(n.NeighborId)) byId.Set(n.NeighborId, &n);
    std::set<std::int16_t> friends;
    for (const auto& member : neighbors) {
        if (!memberGuids.contains(member.Guid) || isPet(member)) continue;
        for (const auto& [targetKey, values] : member.Relationships) {
            if (targetKey <= 0 || targetKey > 32767 || values.empty()) continue;
            const auto targetId = static_cast<std::int16_t>(targetKey);
            const auto* found = byId.Find(targetId);
            if (found == nullptr || memberGuids.contains((*found)->Guid) || isPet(**found)) continue;
            const auto* reverse = (*found)->Relationships.Find(member.NeighborId);
            if (values[0] >= threshold && reverse != nullptr && !reverse->empty() && (*reverse)[0] >= threshold) friends.insert(targetId);
        }
    }
    return static_cast<int>(friends.size());
}

bool NeighborhoodExport::IsMagiCoinItem(const NeighborhoodData::InventoryItem& item) {
    return (item.Type == 7 && item.GUID == MagiCoinTokenGuid) || item.Type == 5;
}

int NeighborhoodExport::GetMagicoinsForFamily(const Family& family, const std::vector<Neighbor>& neighbors,
                                              const NeighborhoodData* ngbhData) {
    if (ngbhData == nullptr) return 0;
    NeighborsByGuid byGuid;
    for (const auto& n : neighbors)
        if (!byGuid.ContainsKey(n.Guid)) byGuid.Set(n.Guid, n);
    return SumFamilyMagiCoins(family, byGuid, ngbhData);
}

bool NeighborhoodExport::IsPetsOnly(const Family& family, const NeighborsByGuid& neighborsByGuid) {
    if (family.Members().empty()) return false;
    return std::all_of(family.Members().begin(), family.Members().end(), [&](std::uint32_t guid) {
        const auto* n = neighborsByGuid.Find(guid);
        return n != nullptr && n->PersonData && n->PersonData->size() > 65 && ((*n->PersonData)[65] & 6) != 0;
    });
}

Json NeighborhoodExport::Export(const std::string& session, int mode, const std::string& profile, std::uint8_t language,
                                std::optional<std::string> gameRootArgument, bool includeRenderScenes,
                                const std::shared_ptr<ObjectRegistry>& existingRegistry) {
    if (!gameRootArgument) gameRootArgument = GameRoot();
    if (!gameRootArgument) gameRootArgument = Base::GetFullPath(Base::Directory::Exists("The Sims 1") ? "The Sims 1" : ".");
    const std::string gameRoot = *gameRootArgument;
    SetGameRoot(gameRoot);
    const auto userPath = Neighborhoods::UserData(profile);
    auto seededRegistry = existingRegistry;
    NeighborhoodEdits::ImportTutorialIfPresent(userPath, gameRoot, seededRegistry, language);
    NeighborhoodEdits::SeedStraysIfNeeded(userPath, gameRoot, seededRegistry, language);
    std::string variant;
    auto config = Configure(mode, variant);
    if (mode == 1 && Neighborhoods::Current() > 1) {
        bool art = false;
        const std::function<void(const std::string&)> findArt = [&](const std::string& directory) {
            if (art) return;
            for (const auto& file : Base::Directory::EnumerateFiles(directory)) {
                auto relative = Base::Path::GetRelativePath(userPath, file);
                std::replace(relative.begin(), relative.end(), '\\', '/');
                art = art || Base::EqualsOrdinalIgnoreCase(relative, "Map/NScreen.bmp");
            }
            for (const auto& child : Base::Directory::EnumerateDirectories(directory)) findArt(child);
        };
        if (Base::Directory::Exists(userPath)) findArt(userPath);
        if (art) {
            config.BackgroundResource = Neighborhoods::DirectoryName(Neighborhoods::Current()) + "/Map/NScreen.bmp";
            config.AnimationLayers.clear();
        }
        const auto townFile = Base::Directory::Exists(userPath) ? FindTownJson(userPath) : std::nullopt;
        if (townFile) {
            const auto town = ReadJsonFile(*townFile);
            const auto* music = town.Find("music");
            if (music != nullptr && music->IsString()) {
                const auto& name = music->GetString();
                const bool plain = std::all_of(name.begin(), name.end(), [](unsigned char c) {
                    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
                });
                if (!name.empty() && name.size() <= 64 && plain) config.Music = name;
            }
        }
    }

    AtomicSaveCommitter::RecoverIfNeeded(profile);
    const auto locationsId = static_cast<std::uint16_t>(variant == "unleashed" ? 4 : mode);
    const auto locationsPath = ResolveUserFile(userPath, gameRoot, "LotLocations.iff");
    if (!locationsPath) throw Base::FileNotFoundException("LotLocations.iff not found in " + userPath);
    const auto locationsFile = IffFile::Open(*locationsPath);
    const auto* locationsChunk = locationsFile.Find(ResourceType::Str, locationsId);
    if (locationsChunk == nullptr)
        throw Base::InvalidDataException("LotLocations.iff has no STR chunk " + std::to_string(locationsId));
    const auto locations = StringTable::Read(locationsFile, *locationsChunk).ForLanguage(1);

    const auto nghPath = ResolveUserFile(userPath, gameRoot, "Neighborhood.iff");
    if (!nghPath) throw Base::FileNotFoundException("Neighborhood.iff not found in " + userPath);
    const auto nghFile = IffFile::Open(*nghPath);
    const auto records = ReadFamilyRecords(nghFile);
    const auto familyStrings = ReadFamilyStrings(nghFile, language);
    const NeighborhoodData* ngbhData = records.Data ? &*records.Data : nullptr;

    const auto zoning = ReadZoningDictionary(userPath, gameRoot);
    const auto streetNamesPath = ResolveUserFile(userPath, gameRoot, "StreetNames.iff");
    const auto streetNamesFile = streetNamesPath ? Open(*streetNamesPath) : nullptr;
    const auto streets = [&](std::uint16_t id, std::uint8_t forLanguage) -> std::optional<std::vector<std::string>> {
        const auto* chunk = streetNamesFile ? streetNamesFile->Find(ResourceType::Str, id) : nullptr;
        if (chunk == nullptr) return std::nullopt;
        return StringTable::Read(*streetNamesFile, *chunk).ForLanguage(forLanguage);
    };
    const auto streets2001 = streets(2001, 1);
    const auto streets2000 = streets(2000, language);

    const auto outputDirectory = Base::Path::Combine(Base::GetFullPath(session), "neighborhood");
    Base::CreateDirectory(outputDirectory);
    auto entries = Json::Array();
    const auto charactersPath = Base::Path::Combine(userPath, "Characters");
    const auto registry = seededRegistry
                              ? (seededRegistry == existingRegistry ? existingRegistry->WithRefreshedPeople(charactersPath) : seededRegistry)
                          : includeRenderScenes ? ObjectRegistry::Scan(gameRoot, charactersPath)
                                                : ObjectRegistry::ScanPeopleOnly(gameRoot, charactersPath);
    const auto library = includeRenderScenes ? WorldBootstrap::GetOrLoadGlobalLibrary(gameRoot) : nullptr;
    const auto careers = WorldBootstrap::GetOrLoadCareers(gameRoot);
    IffCache descCache;

    for (std::size_t index = 0; index < locations.size(); index++) {
        const auto fields = Base::Split(locations[index], ',');
        std::optional<int> houseField, xField, yField;
        if (fields.size() >= 3) {
            houseField = Base::TryParseInt32(Base::Trim(fields[0]));
            xField = Base::TryParseInt32(Base::Trim(fields[1]));
            yField = Base::TryParseInt32(Base::Trim(fields[2]));
        }
        if (!houseField || !xField || !yField) {
            if (index > 0) break;
            throw Base::InvalidDataException("Invalid LotLocations entry " + std::to_string(index) + " in STR " +
                                             std::to_string(locationsId));
        }
        const int house = *houseField, x = *xField, y = *yField;
        const auto range = TownRange(mode);
        if (house == 99 || (range && (house < range->first || house > range->second))) continue;

        char number[16];
        std::snprintf(number, sizeof number, "%02d", house);
        const std::string prefix = std::string("house") + number;
        const std::string houseName = std::string("House") + number + ".iff";
        const auto roomPath = ResolveUserFile(userPath, gameRoot, Base::Path::Combine("Houses", houseName));
        if (!roomPath) throw Base::FileNotFoundException("Missing " + houseName + " in " + userPath);
        const auto houseFile = Open(*roomPath);
        const std::pair<std::uint16_t, Family>* record = nullptr;
        for (const auto& f : records.Families) {
            if (f.second.HouseNumber() == house && (f.second.Flags() & 1) != 0) {
                record = &f;
                break;
            }
        }
        if (record == nullptr) {
            for (const auto& f : records.Families) {
                if (f.second.HouseNumber() == house) {
                    record = &f;
                    break;
                }
            }
        }
        const Family* family = record ? &record->second : nullptr;
        const bool occupied = family != nullptr;
        const auto* zone = zoning.Find(static_cast<std::int16_t>(house));
        const bool residential = zone != nullptr && *zone == 0;
        const auto loadedHouseWorld = includeRenderScenes && occupied && residential && library
                                          ? SavedLotObjectLoader::Load(*houseFile, registry, *library, language)
                                          : nullptr;
        std::optional<HouseRoomStats> stats;
        if (loadedHouseWorld)
            stats = ReadHouseRoomStats(*houseFile, *loadedHouseWorld, *library, static_cast<int>(family->Members().size()), language);

        const auto bitmap = [&](int id) {
            const auto* chunk = houseFile->Find(ResourceType::Parse("BMP_"), static_cast<std::uint16_t>(id));
            if (chunk == nullptr) chunk = houseFile->Find(ResourceType::Parse("BMP "), static_cast<std::uint16_t>(id));
            if (chunk == nullptr) throw Base::InvalidDataException(houseName + " is missing BMP chunk " + std::to_string(id));
            return chunk;
        };
        const auto* closedChunk = bitmap(513);
        const auto* openChunk = bitmap(512);
        const auto* thmbChunk = houseFile->Find(ResourceType::Parse("THMB"), 512);
        if (thmbChunk == nullptr) throw Base::InvalidDataException(houseName + " is missing THMB chunk 512");
        const auto thmbData = thmbChunk->Data();
        const auto thmb = thmbData.Span();
        if (thmb.size() < 20)
            throw Base::InvalidDataException(houseName + " THMB chunk 512 is truncated (" + std::to_string(thmb.size()) + " bytes)");
        const int thumbWidth = Base::BinaryPrimitives::ReadInt32LittleEndian(thmb.subspan(0));
        const int thumbHeight = Base::BinaryPrimitives::ReadInt32LittleEndian(thmb.subspan(4));
        const int baseYOff = Base::BinaryPrimitives::ReadInt32LittleEndian(thmb.subspan(8));
        const int xOff = Base::BinaryPrimitives::ReadInt32LittleEndian(thmb.subspan(12));
        const int addYOff = Base::BinaryPrimitives::ReadInt32LittleEndian(thmb.subspan(16));

        std::optional<std::string> familyName;
        if (record) {
            if (const auto* name = familyStrings.Find(record->first)) familyName = *name;
        }
        const auto description = ReadHouseDescriptionStrings(userPath, gameRoot, house, language, &descCache);
        const bool hasName = description && !description->empty();
        const bool hasText = description && description->size() > 1;
        const auto trimmed = [](const std::string& text) -> Json {
            const auto value = Base::Trim(text);
            return value.empty() ? Json() : Json(std::string(value));
        };

        std::optional<int> street;
        if (streets2001 && house - 1 >= 0 && house - 1 < static_cast<int>(streets2001->size()))
            street = Base::TryParseInt32(Base::Trim((*streets2001)[house - 1]));
        std::optional<std::string> streetTemplate;
        if ((house >= 21 && house <= 31) || (house >= 40 && house <= 49))
            streetTemplate = PackStreetTemplate(userPath, house, language);
        else if (street && streets2000 && *street >= 1 && *street <= static_cast<int>(streets2000->size()))
            streetTemplate = (*streets2000)[*street - 1];

        int price = 0, filterFlags = 0;
        bool tutorialHouse = false, lotHasHouse = false;
        std::optional<int> daysRunning;
        if (const auto* simiChunk = houseFile->Find(ResourceType::Parse("SIMI"), 1)) {
            const auto simi = SimulationState::Read(*houseFile, *simiChunk);
            price = std::max(0, simi.Field0x9C() + simi.Field0xA0() + static_cast<int>(simi.Field0xA4() * 0.7f));
            const auto& globals = simi.Globals();
            const auto global = [&](SimulationGlobal g) -> std::int16_t {
                return globals.size() > static_cast<std::size_t>(g) ? globals[static_cast<std::size_t>(g)] : std::int16_t{0};
            };
            filterFlags = global(SimulationGlobal::FilterFlagsForTransitScreen);
            tutorialHouse = global(SimulationGlobal::IsTutorialHouseNoYes) != 0;
            lotHasHouse = global(SimulationGlobal::LotHasHouse) != 0;
            if (globals.size() > static_cast<std::size_t>(SimulationGlobal::DaysRunning))
                daysRunning = global(SimulationGlobal::DaysRunning);
        }

        const auto closedData = closedChunk->Data();
        const auto openData = openChunk->Data();
        const auto closedSize = ReadBitmapDimensions(closedData.Span(), houseName, 513);
        const auto openSize = ReadBitmapDimensions(openData.Span(), houseName, 512);
        const auto closedName = prefix + "-closed.bmp";
        const auto openName = prefix + "-open.bmp";
        Base::WriteAllBytes(Base::Path::Combine(outputDirectory, closedName), closedData.Span());
        Base::WriteAllBytes(Base::Path::Combine(outputDirectory, openName), openData.Span());
        const auto source = "UserData/Houses/" + houseName;

        auto memberImages = Json::Array(), memberNames = Json::Array(), memberProfiles = Json::Array();
        if (family != nullptr) {
            const auto& members = family->Members();
            for (std::size_t member = 0; member < members.size(); member++) {
                const auto guid = members[member];
                const auto entry = registry->Find(guid);
                const auto* thumbChunk = MemberThumbnail(entry);
                const auto thumbnail = thumbChunk ? thumbChunk->Data() : Base::ReadOnlyMemory();
                const auto bytes = thumbnail.Span();
                if (bytes.size() < 26 || bytes[0] != 'B' || bytes[1] != 'M') {
                    memberImages.Add(Json());
                } else {
                    const auto filename = prefix + "-member" + std::to_string(member) + ".bmp";
                    Base::WriteAllBytes(Base::Path::Combine(outputDirectory, filename), bytes);
                    memberImages.Add(Base::Path::Combine("neighborhood", filename));
                }
                const auto* neighbor = records.ByGuid.Find(guid);
                memberNames.Add(MemberName(*registry, neighbor, guid, language));
                memberProfiles.Add(MakeMemberProfile(MemberName(*registry, neighbor, guid, language), PersonDataOf(neighbor), language,
                                                     registry.get(), careers.get(), gameRoot, guid)
                                       .ToJson());
            }
        }

        const auto photos = family != nullptr && familyName
                                ? CopyScrapbookPhotos(userPath, *familyName, family->FamilyNumber(), house, outputDirectory)
                                : Json::Array();
        const auto renderScenes = loadedHouseWorld ? ExportHouseRenderScenes(houseFile, *loadedHouseWorld, *registry, gameRoot, session,
                                                                             static_cast<std::int16_t>(house))
                                                   : Json();
        const bool community = (zone != nullptr && *zone == 1) ||
                               (!residential && ((mode == 2 && house >= 21 && house <= 30) || (mode == 3 && house >= 40 && house <= 49) ||
                                                 (mode == 5 && house >= 81 && house <= 89)));
        const auto stat = [&](auto member) -> Json {
            return stats ? Json((*stats).*member) : Json();
        };
        const auto optionalStat = [&](std::optional<int> HouseRoomStats::* member) -> Json {
            return stats ? Nullable((*stats).*member) : Json();
        };
        const bool onVacation =
            (family != nullptr && family->Field0x13C() != 0) ||
            (mode == 3 && std::any_of(records.Families.begin(), records.Families.end(), [&](const auto& other) {
                 return other.second.HouseNumber() == house || other.second.Field0x13C() == house;
             }));
        const auto ifFamily = [&](auto value) -> Json { return family != nullptr ? Json(value()) : Json(); };
        const Json days = family == nullptr                  ? Json()
                          : stats && stats->DaysRunning      ? Json(*stats->DaysRunning)
                                                             : Nullable(daysRunning);
        const Json name = hasName ? trimmed((*description)[0]) : Json();
        const Json text = hasText ? trimmed((*description)[1]) : Json();
        const bool bulldozed = !occupied && NeighborhoodEdits::IsBulldozed(userPath, house, gameRoot);

        auto item = Json::Object();
        item.Set("ordinal", static_cast<int>(index));
        item.Set("house", house);
        item.Set("x", x);
        item.Set("y", y);
        item.Set("closedImagePath", Base::Path::Combine("neighborhood", closedName));
        item.Set("openImagePath", Base::Path::Combine("neighborhood", openName));
        item.Set("closedImageWidth", closedSize.first);
        item.Set("closedImageHeight", closedSize.second);
        item.Set("openImageWidth", openSize.first);
        item.Set("openImageHeight", openSize.second);
        item.Set("thumbWidth", thumbWidth);
        item.Set("thumbHeight", thumbHeight);
        item.Set("xOff", xOff);
        item.Set("baseYOff", baseYOff);
        item.Set("addYOff", addYOff);
        item.Set("closedImageSource", source + "#BMP:513");
        item.Set("openImageSource", source + "#BMP:512");
        item.Set("offsetsSource", source + "#THMB:512");
        item.Set("occupied", occupied);
        item.Set("residential", residential);
        item.Set("availableForCreation",
                 !occupied && residential && !(house >= 90 && house <= 92) && price >= 0 && price <= 20000);
        item.Set("price", price);
        item.Set("community", community);
        item.Set("filterFlags", filterFlags);
        item.Set("houseName", name);
        item.Set("houseDescription", text);
        item.Set("street", Nullable(street));
        item.Set("streetTemplate", streetTemplate && !streetTemplate->empty() ? Json(*streetTemplate) : Json());
        item.Set("familyName", Nullable(familyName));
        item.Set("familyNetWorth", ifFamily([&] { return family->Budget() + family->Value(); }));
        item.Set("familyCashBalance", ifFamily([&] { return GetMagicoinsForFamily(*family, records.Neighbors_, ngbhData); }));
        item.Set("familyFriends", ifFamily([&] { return RecountFamilyFriends(*family, records.Neighbors_); }));
        item.Set("familyDaysExist", days);
        item.Set("bulldozed", bulldozed);
        item.Set("memberImages", std::move(memberImages));
        item.Set("memberNames", std::move(memberNames));
        item.Set("memberProfiles", std::move(memberProfiles));
        item.Set("houseSquareFeet", stat(&HouseRoomStats::SquareFeet));
        item.Set("houseBathrooms", stat(&HouseRoomStats::Bathrooms));
        item.Set("houseBedrooms", stat(&HouseRoomStats::Bedrooms));
        item.Set("houseFloors", stat(&HouseRoomStats::Floors));
        item.Set("houseValue", ifFamily([&] { return family->Value(); }));
        item.Set("houseSizeRating", stat(&HouseRoomStats::SizeRating));
        item.Set("houseFurnishingsRating", optionalStat(&HouseRoomStats::FurnishingsRating));
        item.Set("houseYardRating", optionalStat(&HouseRoomStats::YardRating));
        item.Set("houseUpkeepRating", optionalStat(&HouseRoomStats::UpkeepRating));
        item.Set("houseLayoutRating", optionalStat(&HouseRoomStats::LayoutRating));
        item.Set("scrapbookPhotos", photos);
        item.Set("renderScenes", renderScenes);
        item.Set("onVacation", onVacation);
        item.Set("tutorialHouse", tutorialHouse);
        item.Set("lotHasHouse", lotHasHouse);
        item.Set("popupName", hasName ? Json((*description)[0]) : Json());
        item.Set("popupDescription", hasText ? Json((*description)[1]) : Json());
        entries.Add(std::move(item));
    }

    const auto [candidates, importEnabled] = NeighborhoodEdits::EnumerateImportCandidates(userPath, profile, gameRoot, language);
    auto imports = Json::Array();
    for (const auto& c : candidates)
        imports.Add(Json::Object({{"file", c.File}, {"familyName", c.FamilyName}, {"house", c.House}, {"members", Strings(c.Members)}}));
    auto visible = Json::Array();
    for (const int value : Neighborhoods::Visible(profile, gameRoot)) visible.Add(value);
    auto layers = Json::Array();
    for (const auto& layer : config.AnimationLayers)
        layers.Add(Json::Object({{"positionX", layer.PositionX},
                                 {"positionY", layer.PositionY},
                                 {"frameResources", Strings(layer.FrameResources)}}));
    auto families = Json::Array();
    if (mode == 1 || mode == 7) {
        for (const auto& choice : UnhousedFamilies(userPath, gameRoot, language, registry, careers)) families.Add(choice.ToJson());
    }
    const std::string& background = config.BackgroundResource;
    const std::string uiGraphics = "UIGraphics/";

    auto manifest = Json::Object();
    manifest.Set("schemaVersion", 2);
    manifest.Set("mode", mode);
    manifest.Set("variant", variant);
    manifest.Set("neighborhood", Neighborhoods::Current());
    manifest.Set("neighborhoods", std::move(visible));
    manifest.Set("neighborhoodNames", TownNames(profile, gameRoot));
    manifest.Set("backgroundResource", background);
    manifest.Set("backgroundSource", background.starts_with(uiGraphics)
                                         ? "UIGraphics/UIGraphics.far#" + background.substr(uiGraphics.size())
                                         : background);
    manifest.Set("canvasWidth", 800);
    manifest.Set("canvasHeight", 600);
    manifest.Set("scale", config.Scale);
    manifest.Set("pulsate", config.Pulsate);
    manifest.Set("frameDuration", config.FrameDuration);
    manifest.Set("music", Nullable(config.Music));
    manifest.Set("ambientSound", Nullable(config.AmbientSound));
    manifest.Set("animationLayers", std::move(layers));
    manifest.Set("locationsSource", "UserData/LotLocations.iff#STR:" + std::to_string(locationsId));
    manifest.Set("travelFilter", mode == 2 || mode == 3 || mode == 4 || mode == 5 || mode == 7
                                     ? Json(LoadTravelFilterForMode(userPath, mode, language))
                                     : Json());
    manifest.Set("entries", std::move(entries));
    manifest.Set("families", std::move(families));
    manifest.Set("imports", std::move(imports));
    manifest.Set("importEnabled", importEnabled);
    manifest.Set("backgroundImagePath", Json());
    manifest.Set("environment", Json());
    const auto written = manifest.ToString(true);
    Base::WriteAllBytes(Base::Path::Combine(Base::GetFullPath(session), "neighborhood.json"),
                        Base::Encoding::UTF8().GetBytes(written));
    return manifest;
}

int NeighborhoodExport::SlotForMode(int mode) {
    switch (mode) {
        case 2: return 1;
        case 3: return 2;
        case 4: return 3;
        case 5: return 4;
        case 7: return 5;
        default: return TravelFilter::Unleashed;
    }
}

int NeighborhoodExport::DefaultFallbackForMode(int mode) { return mode == 5 || mode == 7 ? 0x400 : 2; }

int NeighborhoodExport::LoadTravelFilterForMode(const std::string& userPath, int mode, std::uint8_t language) {
    const int fallback = DefaultFallbackForMode(mode);
    const int loaded = TravelFilter::Load(userPath, SlotForMode(mode), language, fallback);
    return loaded != 0 ? loaded : fallback;
}

int NeighborhoodExport::SumFamilyMagiCoins(const Family& family, const NeighborsByGuid& neighborsByGuid,
                                           const NeighborhoodData* ngbhData) {
    if (ngbhData == nullptr) return 0;
    int total = 0;
    for (const auto guid : family.Members()) {
        const auto* neighbor = neighborsByGuid.Find(guid);
        if (neighbor == nullptr) continue;
        const auto* items = ngbhData->Inventories().Find(neighbor->NeighborId);
        if (items == nullptr) continue;
        for (const auto& item : *items)
            if (IsMagiCoinItem(item)) total += item.Count;
    }
    return total;
}

Base::Dictionary<std::uint16_t, std::string> NeighborhoodExport::ReadFamilyStrings(const IffFile& nghFile, std::uint8_t language) {
    Base::Dictionary<std::uint16_t, std::string> result;
    for (const auto* chunk : nghFile.OfType(ResourceType::Parse("FAMs"))) {
        const auto name = StringTable::Read(nghFile, *chunk).GetString(0, language);
        const auto* existing = result.Find(chunk->Id);
        if (existing == nullptr || Base::Trim(*existing).empty()) result.Set(chunk->Id, name);
    }
    return result;
}

std::vector<NeighborhoodExport::FamilyChoice> NeighborhoodExport::UnhousedFamilies(const std::string& userPath,
                                                                                  const std::string& gameRoot, std::uint8_t language,
                                                                                  std::shared_ptr<ObjectRegistry> existingRegistry,
                                                                                  std::shared_ptr<CareerCatalog> existingCareers) {
    std::vector<FamilyChoice> result;
    const auto nghPath = ResolveUserFile(userPath, gameRoot, "Neighborhood.iff");
    if (!nghPath) return result;
    const auto nghFile = IffFile::Open(*nghPath);
    auto records = ReadFamilyRecords(nghFile);
    const auto familyStrings = ReadFamilyStrings(nghFile, language);
    const auto registry =
        existingRegistry ? existingRegistry : ObjectRegistry::ScanPeopleOnly(gameRoot, Base::Path::Combine(userPath, "Characters"));
    const auto careers = existingCareers ? existingCareers : WorldBootstrap::GetOrLoadCareers(gameRoot);
    std::stable_sort(records.Families.begin(), records.Families.end(),
                     [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [chunkId, family] : records.Families) {
        // FAMI Flags & 0x18 (0x10 | 0x08) marks hidden/stray families excluded from the household bin.
        if (family.HouseNumber() != 0 || family.Members().empty() || (family.Flags() & 0x18) == 0x18 ||
            IsPetsOnly(family, records.ByGuid))
            continue;
        FamilyChoice choice;
        choice.Id = chunkId;
        if (const auto* name = familyStrings.Find(chunkId)) choice.Name = *name;
        choice.Budget = family.Budget();
        choice.NetWorth = family.Flags() == 0 && family.Value() == family.Budget() ? family.Budget() : family.Budget() + family.Value();
        choice.Friends = RecountFamilyFriends(family, records.Neighbors_);
        for (const auto guid : family.Members()) {
            const auto* neighbor = records.ByGuid.Find(guid);
            const auto name = MemberName(*registry, neighbor, guid, language);
            choice.Members.push_back(name);
            choice.MemberProfiles.push_back(
                MakeMemberProfile(name, PersonDataOf(neighbor), language, registry.get(), careers.get(), gameRoot, guid));
            const auto* bmp = MemberThumbnail(registry->Find(guid));
            if (bmp == nullptr) {
                choice.MemberThumbnails.emplace_back(std::nullopt);
            } else {
                const auto data = bmp->Data();
                choice.MemberThumbnails.emplace_back(Base::Bytes(data.Span().begin(), data.Span().end()));
            }
        }
        choice.MagiCoins = SumFamilyMagiCoins(family, records.ByGuid, records.Data ? &*records.Data : nullptr);
        result.push_back(std::move(choice));
    }
    return result;
}

int NeighborhoodExport::RolloverStatusCode(const RolloverHouseInfo& house, int mode, int familyBudget, int familyMagiCoins) {
    return RolloverStatusCode(mode, house.IsCommunity ? 2 : 1, house.TutorialHouse, house.FamilyId, house.LotHasHouse, house.Price,
                              familyBudget, house.HouseNumber, familyMagiCoins);
}

int NeighborhoodExport::RolloverStatusCode(int mode, int zoning, bool tutorialHouse, int familyId, bool lotHasHouse, int price,
                                           int familyBudget, int houseNumber, int familyMagiCoins) {
    const bool community = zoning == 2;
    if (mode == 4) {
        if (community) return 21;
        return familyId < 0 ? 20 : 0;
    }
    if (tutorialHouse) return mode == 1 ? 8 : mode == 2 ? 9 : 6;
    if (familyId < 0) {
        switch (mode) {
            case 1: {
                if (community) return 18;
                bool canAfford = familyBudget >= price;
                if (canAfford && houseNumber >= 90 && houseNumber <= 92)
                    canAfford = familyMagiCoins >= (houseNumber == 91 ? 150 : 100);
                if (!lotHasHouse) return canAfford ? 5 : 4;
                return canAfford ? 3 : 2;
            }
            case 2: return lotHasHouse ? 10 : 11;
            case 3: return 19;
            default: return zoning == 1 ? 1 : 17;
        }
    }
    if (mode == 2 || mode == 3) return 9;
    return 0;
}

}  // namespace SimsSimulation
