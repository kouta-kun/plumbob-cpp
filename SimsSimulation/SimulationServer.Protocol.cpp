#include "SimsSimulation/SimulationServer.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iostream>
#include <set>

#include "Base/Base64.hpp"
#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Path.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Simulation/FanSeasons.hpp"
#include "SimsEngine/Simulation/FanSeasonsCalendar.hpp"
#include "SimsEngine/Simulation/InteractionMenus.hpp"
#include "SimsEngine/Simulation/Labels.hpp"
#include "SimsEngine/Simulation/TreeRunner.hpp"
#include "SimsEngine/World/RoomMap.hpp"
#include "SimsSimulation/AvatarAnimations.hpp"
#include "SimsSimulation/AvatarSceneGeometry.hpp"
#include "SimsSimulation/FloorCatalogPage.hpp"
#include "SimsSimulation/HouseholdAppearance.hpp"
#include "SimsSimulation/HouseholdAppearancePreview.hpp"
#include "SimsSimulation/InMemorySessionAssets.hpp"
#include "SimsSimulation/LotCamera.hpp"
#include "SimsSimulation/NeighborhoodEdits.hpp"
#include "SimsSimulation/NeighborhoodExport.hpp"
#include "SimsSimulation/Neighborhoods.hpp"
#include "SimsSimulation/ObjectCatalog.hpp"
#include "SimsSimulation/ProfileBootstrap.hpp"
#include "SimsSimulation/SceneExporter.hpp"
#include "SimsSimulation/ServerRequest.hpp"
#include "SimsSimulation/SimOutfits.hpp"
#include "SimsSimulation/SimPortrait.hpp"
#include "SimsSimulation/SpecialBuildCatalogPage.hpp"
#include "SimsSimulation/TravelFilter.hpp"
#include "SimsSimulation/WallCatalogPage.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using SimsEngine::World::RoomMap;
using Base::Json;
namespace Path = Base::Path;

namespace {

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
    return text;
}

std::string Trim(const std::string& text) {
    const auto first = text.find_first_not_of(" \t\r\n\f\v");
    if (first == std::string::npos) return "";
    return text.substr(first, text.find_last_not_of(" \t\r\n\f\v") - first + 1);
}

// string.Split with RemoveEmptyEntries.
std::vector<std::string> Split(const std::string& text, char separator) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= text.size()) {
        auto end = text.find(separator, start);
        if (end == std::string::npos) end = text.size();
        if (end > start) parts.push_back(text.substr(start, end - start));
        start = end + 1;
    }
    return parts;
}

std::optional<int> ParseInt(const std::string& text) {
    auto trimmed = Trim(text);
    if (trimmed.size() > 1 && trimmed[0] == '+' && trimmed[1] != '-') trimmed.erase(0, 1);
    int value = 0;
    const auto result = std::from_chars(trimmed.data(), trimmed.data() + trimmed.size(), value);
    if (trimmed.empty() || result.ec != std::errc{} || result.ptr != trimmed.data() + trimmed.size()) return std::nullopt;
    return value;
}

std::vector<XPerson*> People(const std::vector<XObject*>& walkOrder) {
    std::vector<XPerson*> people;
    for (auto* item : walkOrder)
        if (auto* person = dynamic_cast<XPerson*>(item)) people.push_back(person);
    return people;
}

// The TryGetProperty-and-read shapes the commands use. Reading a property of the wrong kind throws, as JsonElement does.
bool IsBool(const Json* value) {
    return value != nullptr && (value->kind() == Json::Kind::True || value->kind() == Json::Kind::False);
}
bool IsTrue(const Json& request, const char* name) {
    const auto* value = request.Find(name);
    return value != nullptr && value->kind() == Json::Kind::True;
}
std::optional<bool> Bool(const Json& request, const char* name) {
    const auto* value = request.Find(name);
    if (!IsBool(value)) return std::nullopt;
    return value->kind() == Json::Kind::True;
}
std::optional<std::string> Text(const Json& request, const char* name) {
    const auto* value = request.Find(name);
    return value != nullptr && value->IsString() ? std::optional<std::string>(value->GetString()) : std::nullopt;
}
const Json* Number(const Json& request, const char* name) {
    const auto* value = request.Find(name);
    if (value != nullptr && !value->IsNumber())
        throw Base::InvalidOperationException("The requested operation requires an element of type 'Number'.");
    return value;
}
std::optional<int> Int(const Json& request, const char* name) {
    const auto* value = Number(request, name);
    return value != nullptr ? value->TryInt32() : std::nullopt;
}
std::optional<std::int16_t> Short(const Json& request, const char* name) {
    const auto* value = Number(request, name);
    return value != nullptr ? value->TryInt16() : std::nullopt;
}
std::optional<std::uint8_t> Byte(const Json& request, const char* name) {
    const auto value = Int(request, name);
    if (!value || *value < 0 || *value > 255) return std::nullopt;
    return static_cast<std::uint8_t>(*value);
}
std::optional<float> Float(const Json& request, const char* name) {
    const auto* value = Number(request, name);
    return value != nullptr ? value->TrySingle() : std::nullopt;
}
// GetProperty(name).GetString()
std::string Str(const Json& request, const char* name) {
    const auto& value = Request::Required(request, name);
    return value.IsNull() ? std::string() : value.GetString();
}

template <typename Values>
Json ArrayOf(const Values& values) {
    auto array = Json::Array();
    for (const auto& value : values) array.Add(value);
    return array;
}

Json Choices(const std::vector<AppearanceChoice>& choices) {
    auto array = Json::Array();
    for (const auto& c : choices)
        array.Add(Json::Object(
            {{"id", c.Id}, {"texture", c.Texture}, {"bodyType", c.BodyType}, {"replacement", c.Replacement}}));
    return array;
}

std::optional<Motive> ParseMotive(const std::string& name) {
    static constexpr std::pair<const char*, Motive> names[] = {
        {"mood", Motive::Mood},       {"energy", Motive::Energy},         {"comfort", Motive::Comfort},
        {"hunger", Motive::Hunger},   {"hygiene", Motive::Hygiene},       {"bladder", Motive::Bladder},
        {"sleepstate", Motive::SleepState}, {"room", Motive::Room},       {"social", Motive::Social},
        {"fun", Motive::Fun}};
    const auto wanted = Lower(Trim(name));
    for (const auto& [label, motive] : names)
        if (wanted == label) return motive;
    if (const auto number = ParseInt(wanted)) return static_cast<Motive>(*number);
    return std::nullopt;
}

bool ResultIsTrue(const Json& result, const char* name) {
    const auto* value = result.Find(name);
    return value != nullptr && value->kind() == Json::Kind::True;
}

bool ParseBoolText(const Json& value) {
    if (value.kind() == Json::Kind::True) return true;
    return value.IsString() && Lower(Trim(value.GetString())) == "true";
}

std::uint32_t ParseHexGuid(const std::string& value) {
    std::uint32_t parsed = 0;
    if (value.size() > 2 && Lower(value.substr(0, 2)) == "0x") {
        const auto result = std::from_chars(value.data() + 2, value.data() + value.size(), parsed, 16);
        if (result.ec == std::errc{} && result.ptr == value.data() + value.size()) return parsed;
    }
    parsed = 0;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), parsed);
    return result.ec == std::errc{} && result.ptr == value.data() + value.size() ? parsed : 0;
}

constexpr const char* NoPlugins = "No pack plugins are loaded.";
constexpr const char* NoRegistry = "There is no loaded native object catalog.";
constexpr const char* NoLot = "There is no loaded native lot.";

}  // namespace

bool SimulationServer::HandleCore(const Json& request, const std::string& id, const std::string& op) {
    Json result;
    std::optional<std::string> error;

    const auto needRegistry = [this]() {
        if (!registry) throw Base::InvalidOperationException(NoRegistry);
    };
    const auto maskMatches = [this](bool raiseHoveredWalls) {
        return SceneExporter::CutawayMaskMatches(*world, animationState, revision, viewLevel, wallMode,
                                                 cameraOrientation, cutawayTile, &cutawayRooms, CutawaySimTile(),
                                                 cutawayZoom, raiseHoveredWalls);
    };
    const auto cutawayStale = [&](bool raiseHoveredWalls) {
        return wallMode == "cutaway" && world != nullptr && lot && !maskMatches(raiseHoveredWalls);
    };
    const auto ok = [](const char* name, Json value) { return Json::Object({{name, std::move(value)}}); };

    if (op == "state") {
        result = State();
    } else if (op == "cursorObjectCreated") {
        const auto* dirtyValue = request.Find("dirty");
        if (dirtyValue == nullptr || dirtyValue->kind() != Json::Kind::False) saveDirty = true;
        XObject* cursorObject = nullptr;
        std::int16_t cursorObjectId = 0;
        if (world != nullptr) {
            if (const auto value = Short(request, "objectID")) {
                cursorObjectId = *value;
                cursorObject = world->ObjectById(cursorObjectId);
            }
        }
        if (cursorObject != nullptr) {
            result = Json::Object({{"dirty", saveDirty},
                                   {"objectID", static_cast<int>(cursorObjectId)},
                                   {"preview", ObjectDisposePreview(*world, *cursorObject)}});
        } else {
            result = ok("dirty", saveDirty);
        }
    } else if (op == "tutorialResetState") {
        result = ok("requiresSave", saveDirty && house != 0);
    } else if (op == "blockSimulator") {
        simulatorBlocked = IsTrue(request, "blocked");
        result = ok("blocked", simulatorBlocked);
    } else if (op == "tutorialInfo") {
        auto* owner = world != nullptr ? world->TutorialOwner : nullptr;
        if (owner != nullptr && owner->TypeRecord) {
            const auto scope = std::dynamic_pointer_cast<const SimsEngine::Content::BehaviorScope>(
                owner->TypeRecord->BehaviorScope);
            if (scope) {
                const auto tree = scope->FindNamedTree("show situation info");
                if (tree != 0) TreeRunner::RunWithParameters(*world, owner, scope, tree, 0, {});
            }
        }
        result = State();
    } else if (op == "uiButton") {
        lastButtonImage = Int(request, "image");
        lastButtonPerson = Short(request, "objectID").value_or(0);
        if (world != nullptr)
            (*world)[SimulationGlobal::LastGZButtonID] = static_cast<std::int16_t>(lastButtonImage.value_or(0));
        result = ok("recorded", true);
    } else if (op == "relationshipPopup") {
        if (world == nullptr) throw Base::InvalidOperationException("No lot is loaded");
        const auto neighborId = Request::Int16(Request::Required(request, "neighborID"));
        const auto* found = world->Neighbors.Find(neighborId);
        if (found == nullptr) throw Base::ArgumentException("Unknown neighbor");
        const auto neighbor = *found;
        XPerson* selected = nullptr;
        for (auto* person : People(world->WalkOrder))
            if (person->Id == selectedSim) {
                selected = person;
                break;
            }
        const std::shared_ptr<NeighborState>* owner =
            selected != nullptr ? world->Neighbors.Find((*selected)[PersonData::NeighborId]) : nullptr;
        if (owner == nullptr || !(*owner)->Relationships.Snapshot().ContainsKey(neighborId))
            throw Base::ArgumentException("Neighbor is not in the selected Sim's relationships");
        const auto selector =
            registry ? registry->Find(static_cast<std::uint32_t>(neighbor->TypeRecordKey)) : nullptr;
        XPerson* liveTarget = nullptr;
        for (auto* person : People(world->WalkOrder))
            if ((*person)[PersonData::NeighborId] == neighbor->Id) {
                liveTarget = person;
                break;
            }
        std::string name;
        if (liveTarget != nullptr && liveTarget->Name && !Trim(*liveTarget->Name).empty()) {
            name = *liveTarget->Name;
        } else if (!IsInternalUserLabel(neighbor->Name.value_or(""))) {
            name = neighbor->Name.value_or("");
        } else {
            const auto catalog = selector ? selector->CatalogString(0, language) : std::nullopt;
            name = catalog ? *catalog : neighbor->Name.value_or("");
        }
        const auto zodiac = world->InitializeRelationshipZodiac(
            *neighbor, !name.empty(), [](const std::vector<std::int16_t>& data) {
                return static_cast<std::int16_t>(Neighborhoods::ComputeExportZodiac(&data).value_or(0));
            });
        result = ok("zodiac", static_cast<int>(zodiac));
    } else if (op == "mode") {
        const auto prevStoriesBeforeMode = Stories();
        const auto mode = Str(request, "mode");
        if (mode == "live") viewerMode = 0;
        else if (mode == "build") viewerMode = 1;
        else if (mode == "buy") viewerMode = 2;
        else if (mode == "options" || mode == "camera") viewerMode = 3;
        else throw Base::ArgumentException("mode must be live, build, buy, options or camera");
        if ((IsVisitingAwayLot() || IsEmergencyBuyBuildLocked()) && (viewerMode == 1 || viewerMode == 2)) viewerMode = 0;
        if (world != nullptr && (*world)[SimulationGlobal::SimlessBuildMode] != 0 && viewerMode == 0) viewerMode = 2;
        if (world != nullptr) (*world)[SimulationGlobal::Mode] = viewerMode;
        if (viewerMode != 1) roofSelection.reset();
        if (viewerMode != 2) RemoveTileCursor();
        const auto nextStoriesAfterMode = Stories();
        if (!LevelExists(viewLevel, nextStoriesAfterMode)) {
            viewLevel = FallbackViewLevel(nextStoriesAfterMode);
            ClearCutaway();
        }
        if (streaming && revision > 0 && nextStoriesAfterMode != prevStoriesBeforeMode) Export();
        result = ok("mode", static_cast<int>(viewerMode));
    } else if (op == "zoom") {
        const auto scale = Short(request, "scale");
        if (!scale || *scale < 1 || *scale > 3) throw Base::ArgumentException("scale must be 1, 2 or 3");
        viewerScale = *scale;
        if (world != nullptr) (*world)[SimulationGlobal::ZoomLevelSML] = viewerScale;
        result = ok("scale", static_cast<int>(viewerScale));
    } else if (op == "viewScrolling") {
        const auto value = Bool(request, "value");
        if (!value) throw Base::ArgumentException("view scrolling state (value) must be a boolean");
        result = ok("scrolling", *value);
    } else if (op == "tutorialPanelCheck") {
        TutorialUiState ui;
        ui.Live = IsTrue(request, "live");
        ui.Popup = Text(request, "popup");
        ui.LastButtonImage = lastButtonImage;
        ui.LastButtonPerson = lastButtonPerson;
        ui.Scrolls = Int(request, "scrolls").value_or(0);
        ui.Rotation = Int(request, "rotation").value_or(cameraOrientation);
        if (const auto* buttons = request.Find("setButtons"); buttons != nullptr && buttons->IsArray()) {
            for (const auto& item : buttons->Items())
                if (item.IsNumber()) ui.SetButtons.push_back(Request::Int32(item));
        }
        const auto delivered = world != nullptr && tutorialEvents.Check(*world, ui);
        result = delivered ? State() : ok("delivered", false);
    } else if (op == "speed") {
        const auto* speedValue = request.Find("value");
        auto requestedSpeed =
            speedValue != nullptr && speedValue->IsNumber() ? speedValue->TryInt32().value_or(0) : 0;
        if (!testFixtureEnabled && (world == nullptr || (*world)[SimulationGlobal::SimlessBuildMode] != 0) &&
            requestedSpeed > 0)
            requestedSpeed = 0;
        if (autoSpeedSaved > -1) autoSpeedSaved = requestedSpeed > 0 ? requestedSpeed : -1;
        if (HasBlockingDialog(world)) {
            dialogResumeSpeed = std::clamp(requestedSpeed, 0, 1000);
            if (dialogResumeSpeed > 0) lastRunningSpeed = dialogResumeSpeed;
            SetSimulationSpeed(0, true);
        } else {
            SetSimulationSpeed(requestedSpeed);
            dialogResumeSpeed = 0;
            if (speed > 0) lastRunningSpeed = speed;
        }
        result = State();
    } else if (op == "step") {
        const auto count = Int(request, "count").value_or(1);
        if (count < 1 || count > 10000) throw Base::ArgumentException("Step count must be 1..10000");
        const auto previous = speed;
        const auto restore = [&] {
            if (previous == 0) {
                SetSimulationSpeed(0);
                dialogResumeSpeed = 0;
            }
        };
        try {
            if (previous == 0) SetSimulationSpeed(1);
            for (auto i = 0; i < count; i++) {
                if (world != nullptr && AdvanceOneTick(previous > 0)) {
                    updates++;
                    if (audio) {
                        if (world != nullptr) audio->Tick(*world);
                        else audio->Tick();
                    }
                }
                if (HasBlockingDialog(world)) break;
            }
        } catch (...) {
            restore();
            throw;
        }
        restore();
        Export();
        result = State();
    } else if (op == "stream") {
        const auto* value = request.Find("enabled");
        if (value == nullptr) value = request.Find("value");
        streaming = value != nullptr && value->kind() == Json::Kind::True;
        nextAnimation = 0;
        result = Json::Object({{"enabled", streaming}, {"framesPerSecond", 120}});
        if (streaming && world != nullptr) Write(Json::Object({{"type", "state"}, {"state", State()}}));
    } else if (op == "scene") {
        const auto exportedPath = Export();
        result = IsExplicitNativeEnv() ? ok("revision", revision) : Json(exportedPath);
    } else if (op == "pieHeadPreview") {
        const auto yaw = Float(request, "yaw").value_or(0.0f);
        const auto pitch = Float(request, "pitch").value_or(0.0f);
        auto& person = SelectedPerson();
        needRegistry();
        const auto avatarGeometry = AvatarSceneGeometry::For(game, registry.get());
        if (!pieHead || pieHead->Sim != person.Id || pieHead->Tick != updates) {
            auto built = avatarGeometry->BuildHeadMeshes(&person, viewLevel, cameraOrientation,
                                                         [](float, float) { return 0.0f; },
                                                         LotCamera(cameraOrientation, LotWidth(), LotHeight()));
            pieHead = PieHead{person.Id, updates, std::move(built)};
        }
        constexpr int pieHeadHiDpi = 2;
        const auto rgba = SimPortrait::PieHeadPreview(pieHead->Meshes, yaw, pitch, pieHeadHiDpi);
        result = Json::Object({{"width", SimPortrait::PieHeadWidth * pieHeadHiDpi},
                               {"height", SimPortrait::PieHeadHeight * pieHeadHiDpi},
                               {"pixels", Base::ToBase64(rgba)}});
    } else if (op == "sceneAck") {
        const auto acknowledged = Request::Int64(Request::Required(request, "revision"));
        if (acknowledged < 1 || acknowledged > revision) throw Base::ArgumentException("Invalid scene acknowledgement");
#ifdef _EE
        InMemorySessionAssets::PruneOldScenes(SceneDirectory(), acknowledged);  // a scene is a megabyte or more
#else
        InMemorySessionAssets::PruneOldScenes(SceneDirectory(), acknowledged - 1);
#endif
        if (Base::Directory::Exists(SceneDirectory())) {
            for (const auto& path : Base::Directory::EnumerateFiles(SceneDirectory())) {
                const auto name = Path::GetFileName(path);
                if (!name.starts_with("scene-") || !name.ends_with(".json")) continue;
                const auto digits = name.substr(6, name.size() - 11);
                long long number = 0;
                const auto parsed = std::from_chars(digits.data(), digits.data() + digits.size(), number);
                if (!digits.empty() && parsed.ec == std::errc{} && parsed.ptr == digits.data() + digits.size() &&
                    number < acknowledged - 1)
                    Base::DeleteFile(path);
            }
        }
        result = ok("ack", true);
    } else if (op == "level") {
        const auto previousViewLevel = viewLevel;
        const auto previousLevelRoofs = roofsVisible;
        const auto previousLevelDw = doorWindowBuildToolActive;
        const auto previousLevelWallMode = wallMode;
        const auto* levelValue = request.Find("value");
        const auto requestedLevel =
            levelValue != nullptr && levelValue->IsNumber() ? levelValue->TryInt32() : std::nullopt;
        viewLevel = !requestedLevel ? 1
            : LevelExists(*requestedLevel, Stories()) ? *requestedLevel
            : std::clamp(*requestedLevel, 1, Stories());
        if (viewLevel != previousViewLevel) ClearCutaway();
        if (const auto roofs = Bool(request, "roofs")) roofsVisible = *roofs;
        else if (!IsExplicitNativeEnv()) roofsVisible = false;
        if (previousLevelRoofs && !roofsVisible) RestoreWallModeAfterRoofs();
        if (const auto value = Bool(request, "doorWindowTool")) doorWindowBuildToolActive = editingView && *value;
        if (const auto value = Bool(request, "wallpaperTool")) wallpaperBuildToolActive = editingView && *value;
        const auto levelChanged = viewLevel != previousViewLevel || roofsVisible != previousLevelRoofs ||
                                  doorWindowBuildToolActive != previousLevelDw || wallMode != previousLevelWallMode;
        if (!streaming || revision == 0 || levelChanged || cutawayStale(wallpaperBuildToolActive)) Export();
        result = State();
    } else if (op == "view") {
        const auto editing = Bool(request, "editing");
        if (!editing) throw Base::ArgumentException("editing must be a boolean");
        auto requestedEditingView = *editing;
        auto requestedDoorWindowView =
            requestedEditingView && Bool(request, "doorWindowTool").value_or(doorWindowBuildToolActive);
        auto requestedWallpaperView =
            requestedEditingView && Bool(request, "wallpaperTool").value_or(wallpaperBuildToolActive);
        if (IsVisitingAwayLot() || IsEmergencyBuyBuildLocked()) {
            requestedEditingView = false;
            requestedDoorWindowView = false;
            requestedWallpaperView = false;
        }
        const auto viewChanged =
            editingView != requestedEditingView || doorWindowBuildToolActive != requestedDoorWindowView;
        const auto wallpaperViewChanged = wallpaperBuildToolActive != requestedWallpaperView;
        if (viewChanged || wallpaperViewChanged) {
            const auto previousStories = Stories();
            const auto previousDoorWindow = doorWindowBuildToolActive;
            editingView = requestedEditingView;
            doorWindowBuildToolActive = requestedDoorWindowView;
            wallpaperBuildToolActive = requestedWallpaperView;
            if (!LevelExists(viewLevel, Stories())) {
                viewLevel = FallbackViewLevel(Stories());
                ClearCutaway();
            }
            // Only when the scene would differ (the C# exports on every change of view): the view is in the scene through
            // the floors it has, the walls the door and window tool shows and the cutaway, and a scene made twice is held
            // twice while the client takes the new one.
            if (!streaming || revision == 0 || previousStories != Stories() || previousDoorWindow != doorWindowBuildToolActive ||
                cutawayStale(wallpaperBuildToolActive))
                Export();
        }
        result = State();
    } else if (op == "walls") {
        const auto previousWallMode = wallMode;
        const auto previousWallsRoofs = roofsVisible;
        const auto previousWallsDw = doorWindowBuildToolActive;
        if (const auto mode = Text(request, "mode")) {
            if (*mode != "up" && *mode != "down" && *mode != "cutaway")
                throw Base::ArgumentException("Wall mode must be up, down, or cutaway.");
            wallMode = *mode;
        } else if (const auto up = Bool(request, "up")) {
            wallMode = *up ? "up" : "down";
        } else {
            throw Base::ArgumentException("Wall mode is required.");
        }
        roofsVisible = false;
        wallModeBeforeRoofs.reset();
        if (wallMode != "cutaway") ClearCutaway();
        else if (request.Find("x") != nullptr && request.Find("y") != nullptr) ApplyCutawayTarget(request);
        if (const auto value = Bool(request, "doorWindowTool")) doorWindowBuildToolActive = editingView && *value;
        if (const auto value = Bool(request, "wallpaperTool")) wallpaperBuildToolActive = editingView && *value;
        const auto wallsChanged = wallMode != previousWallMode || roofsVisible != previousWallsRoofs ||
                                  doorWindowBuildToolActive != previousWallsDw;
        if (!streaming || revision == 0 || wallsChanged || cutawayStale(wallpaperBuildToolActive)) Export();
        result = State();
    } else if (op == "roofs") {
        const auto previousRoofsVisible = roofsVisible;
        const auto previousRoofsWallMode = wallMode;
        const auto previousRoofsLevel = viewLevel;
        const auto previousRoofsDw = doorWindowBuildToolActive;
        const auto visible = Bool(request, "visible");
        if (!visible) throw Base::ArgumentException("Roof visibility (visible) is required.");
        roofsVisible = *visible;
        if (!roofsVisible) roofSelection.reset();
        if (previousRoofsVisible && !roofsVisible) RestoreWallModeAfterRoofs();
        if (roofsVisible) {
            if (!previousRoofsVisible) wallModeBeforeRoofs = wallMode;
            wallMode = "up";
            const auto* levelValue = request.Find("level");
            const auto requestedLevel =
                levelValue != nullptr && levelValue->IsNumber() ? levelValue->TryInt32() : std::nullopt;
            if (requestedLevel) viewLevel = std::clamp(*requestedLevel, 1, BuiltStories());
            else if (!IsExplicitNativeEnv()) viewLevel = BuiltStories();
            ClearCutaway();
        }
        if (const auto value = Bool(request, "doorWindowTool")) doorWindowBuildToolActive = editingView && *value;
        if (const auto value = Bool(request, "wallpaperTool")) wallpaperBuildToolActive = editingView && *value;
        const auto roofsChanged = roofsVisible != previousRoofsVisible || wallMode != previousRoofsWallMode ||
                                  viewLevel != previousRoofsLevel || doorWindowBuildToolActive != previousRoofsDw;
        if (!streaming || revision == 0 || roofsChanged || cutawayStale(wallpaperBuildToolActive)) Export();
        result = State();
    } else if (op == "cutaway") {
        if (wallMode != "cutaway") {
            result = ok("ignored", true);
        } else {
            ApplyCutawayTarget(request);
            if (world == nullptr || !lot || !maskMatches(wallpaperBuildToolActive)) ExportCutawayChange(!streaming);
            result = streaming ? ok("applied", true) : State(true, true);
        }
    } else if (op == "cameraOrientation") {
        const auto previousCameraOrientation = cameraOrientation;
        const auto orientation = Int(request, "value");
        if (!orientation) throw Base::ArgumentException("Camera orientation must be an integer.");
        cameraOrientation = ((*orientation % 4) + 4) % 4;
        if (!streaming || revision == 0 || cameraOrientation != previousCameraOrientation) Export();
        result = State();
    } else if (op == "selectSim") {
        const auto* value = request.Find("objectID");
        const auto requestedSim = value != nullptr && value->IsNumber() ? value->TryInt16() : std::nullopt;
        if (!requestedSim) throw Base::ArgumentException("objectID must be a person object ID.");
        const auto* requestedPerson =
            world != nullptr ? dynamic_cast<XPerson*>(world->ObjectById(*requestedSim)) : nullptr;
        if (requestedPerson == nullptr || !IsHouseholdPerson(*requestedPerson))
            throw Base::ArgumentException("Select a Sim in the active household");
        const auto selectionChanged = selectedSim != *requestedSim;
        selectedSim = *requestedSim;
        if (world != nullptr) SyncSelectedSimFlags(*world, selectedSim);
        if (selectionChanged) {
            if (world != nullptr) world->DispatchNotice(0xe4, *requestedSim);
            RefreshDynamicOrExport();
        }
        result = State();
    } else if (op == "setMotive") {
        XPerson* actor = nullptr;
        if (const auto objectId = Short(request, "objectID"); objectId && world != nullptr)
            actor = dynamic_cast<XPerson*>(world->ObjectById(*objectId));
        if (actor == nullptr) actor = &SelectedPerson();
        const auto motiveName = Text(request, "motive");
        if (!motiveName) throw Base::ArgumentException("motive name required.");
        const auto motiveValue = Float(request, "value");
        if (!motiveValue) throw Base::ArgumentException("motive value required.");
        const auto motive = ParseMotive(*motiveName);
        if (!motive) throw Base::ArgumentException("Unknown motive: " + *motiveName);
        (*actor)[*motive] = std::clamp(*motiveValue, -100.0f, 100.0f);
        if (*motive == Motive::Mood && speed == 0) RefreshDynamicOrExport();
        result = State();
    } else if (op == "setTestPersonTile") {
        if (!testFixtureEnabled)
            throw Base::InvalidOperationException(
                "setTestPersonTile is available only in SIMS_NATIVE_TEST_FIXTURE=1 sessions");
        if (testFixtureStartPositionUsed)
            throw Base::InvalidOperationException(
                "The native test fixture start position can be set only once per session");
        if (speed != 0) throw Base::InvalidOperationException("The native test fixture requires speed 0");
        auto& actor = SelectedPerson();
        if (static_cast<XObject*>(&actor) != &RequestObject(request, "objectID"))
            throw Base::ArgumentException("Test fixture placement must name the selected Sim");
        const auto queuedCount = actor.ActionQueueEnd - actor.ActionQueueCurrent;
        if ((actor.CurrentActionRecord && actor.CurrentActionRecord->Owner != nullptr) || queuedCount != 0 ||
            std::any_of(actor.ActionQueue.begin(), actor.ActionQueue.end(),
                        [](const auto& action) { return action->Owner != nullptr; }))
            throw Base::InvalidOperationException("The native test fixture requires no started or queued action");
        if ((actor[ObjectData::ParentId] != 0 && actor[ObjectData::SlotHierNumber] > 0) ||
            actor[ObjectData::ContainerId] != 0)
            throw Base::InvalidOperationException(
                "The native test fixture cannot reposition a parented or contained Sim");
        const auto tileX = Int(request, "tileX");
        if (!tileX) throw Base::ArgumentException("tileX must be an integer lot tile");
        const auto tileY = Int(request, "tileY");
        if (!tileY) throw Base::ArgumentException("tileY must be an integer lot tile");
        const auto height = Byte(request, "height");
        if (!height) throw Base::ArgumentException("height must be a lot level byte");
        if (*tileX < 0 || *tileX >= LotWidth() || *tileY < 0 || *tileY >= LotHeight())
            throw Base::ArgumentException("Test fixture start tile is outside the lot");
        const ObjectPosition destination{*tileX * 16 + 8, *tileY * 16 + 8, *height};
        if (world == nullptr) throw Base::InvalidOperationException("There is no loaded native lot");
        if (!world->CanPlaceObject(&actor, destination))
            throw Base::InvalidOperationException("Native placement rejected test fixture start tile; error=" +
                                                  std::to_string(world->LastPlacementFailureCode));
        world->PlaceObject(&actor, destination);
        testFixtureStartPositionUsed = true;
        Export();
        result = Json::Object({{"objectID", static_cast<int>(actor.Id)},
                               {"tileX", *tileX},
                               {"tileY", *tileY},
                               {"height", static_cast<int>(*height)},
                               {"x", actor.Position.X},
                               {"y", actor.Position.Y},
                               {"room", static_cast<int>(actor.RoomWord84())},
                               {"actions", queuedCount}});
    } else if (op == "testTileContents") {
        if (!testFixtureEnabled)
            throw Base::InvalidOperationException(
                "testTileContents is available only in SIMS_NATIVE_TEST_FIXTURE=1 sessions");
        const auto tileX = Int(request, "tileX");
        if (!tileX) throw Base::ArgumentException("tileX must be an integer lot tile");
        const auto tileY = Int(request, "tileY");
        if (!tileY) throw Base::ArgumentException("tileY must be an integer lot tile");
        const auto level = Int(request, "level");
        if (!level) throw Base::ArgumentException("level must be an integer lot level");
        if (*tileX < 0 || *tileX >= LotWidth() || *tileY < 0 || *tileY >= LotHeight() || !LevelExists(*level, Stories()))
            throw Base::ArgumentException("Tile coordinates or level are outside the active lot");
        if (world == nullptr) throw Base::InvalidOperationException("There is no loaded native lot");
        auto ids = Json::Array();
        for (const auto* item : world->ObjectsAtTile(*tileX, *tileY, *level)) ids.Add(static_cast<int>(item->Id));
        result = Json::Object({{"tileX", *tileX}, {"tileY", *tileY}, {"level", *level}, {"objectIDs", ids}});
    } else if (op == "menu" || op == "groundMenu") {
        auto& actor = SelectedPerson();
        const auto ground = op == "groundMenu";
        XObject* target = nullptr;
        XObject* clicked = nullptr;
        auto offLot = false;
        if (ground) {
            target = GroundPreview(request, false).second;
            clicked = target;
        } else {
            clicked = &RequestObject(request, "objectID");
            auto* menuTarget = InteractionMenus::Target(*world, clicked);
            offLot = world->OffLotTransit.IsEntityOutsideLotBounds(*world, clicked->Id) ||
                     world->OffLotTransit.IsEntityOutsideLotBounds(*world, menuTarget->Id);
        }
        const auto removeGround = [&] {
            if (ground) world->Remove(target->Id);
        };
        try {
            auto entries = Json::Array();
            if (!offLot) {
                for (const auto& choice : InteractionMenus::Read(*world, &actor, clicked)) {
                    if (!choice->ActionText)
                        throw Base::NotSupportedException("Native interaction name is unavailable.");
                    entries.Add(Json::Object(
                        {{"name", *choice->ActionText},
                         {"interaction", static_cast<int>(MenuIndex(*choice))},
                         {"param0", static_cast<int>(choice->Parameters[0])},
                         {"global", false},
                         {"objectID", choice->Owner != nullptr ? Json(static_cast<int>(choice->Owner->Id)) : Json()}}));
                }
            }
            result = std::move(entries);
        } catch (...) {
            removeGround();
            throw;
        }
        removeGround();
    } else if (op == "groundInteract") {
        auto& actor = SelectedPerson();
        if (Text(request, "plugin")) {
            if (!IsHouseholdPerson(actor))
                throw Base::InvalidOperationException("Plugin menu entries are for household Sims");
            throw Base::InvalidOperationException(NoPlugins);
        }
        auto* target = GroundPreview(request, true).second;
        auto retained = false;
        try {
            const auto interactionId = Byte(request, "interaction");
            if (!interactionId) throw Base::ArgumentException("Interaction must be an unsigned 8-bit index.");
            const auto param0 = Short(request, "param0").value_or(0);
            std::shared_ptr<ActionQueueSlot> choice;
            for (const auto& candidate : InteractionMenus::Read(*world, &actor, target)) {
                if (MenuIndex(*candidate) == *interactionId && candidate->Parameters[0] == param0) {
                    choice = candidate;
                    break;
                }
            }
            if (!choice) throw Base::ArgumentException("Ground interaction is not currently available.");
            if (world->IsImmediateMenuInteraction(*choice)) world->RunImmediateMenuInteraction(&actor, choice);
            else if (!world->EnqueueInteractionAction(&actor, choice))
                throw Base::InvalidOperationException("Native action queue rejected the ground interaction.");
            retained = true;
            result = Json::Object({{"queued", true}, {"state", State()}});
        } catch (...) {
            if (!retained) world->Remove(target->Id);
            throw;
        }
    } else if (op == "interact") {
        auto& actor = SelectedPerson();
        auto& clicked = RequestObject(request, "objectID");
        auto* target = InteractionMenus::Target(*world, &clicked);
        if (world->OffLotTransit.IsEntityOutsideLotBounds(*world, clicked.Id) ||
            world->OffLotTransit.IsEntityOutsideLotBounds(*world, target->Id))
            throw Base::ArgumentException("Target is outside playable lot boundaries.");
        if (request.Find("plugin") != nullptr) {
            if (!IsHouseholdPerson(actor))
                throw Base::InvalidOperationException("Plugin menu entries are for household Sims");
            throw Base::InvalidOperationException(NoPlugins);
        }
        const auto interactionId = Byte(request, "interaction");
        if (!interactionId) throw Base::ArgumentException("Interaction must be an unsigned 8-bit index.");
        const auto param0 = Short(request, "param0").value_or(0);
        if (IsTrue(request, "global"))
            throw Base::NotSupportedException(
                "Global interaction choices are not yet represented by the native menu engine.");
        std::shared_ptr<ActionQueueSlot> choice;
        for (const auto& candidate : InteractionMenus::Read(*world, &actor, &clicked)) {
            if (MenuIndex(*candidate) == *interactionId && candidate->Parameters[0] == param0) {
                choice = candidate;
                break;
            }
        }
        if (!choice) throw Base::ArgumentException("Interaction is not currently available");
        if (world->IsImmediateMenuInteraction(*choice)) world->RunImmediateMenuInteraction(&actor, choice);
        else if (!world->EnqueueInteractionAction(&actor, choice))
            throw Base::InvalidOperationException("Native action queue is full or rejected the interaction.");
        result = State();
    } else if (op == "catalog") {
        needRegistry();
        result = Json::Object({{"floors", FloorCatalogPage::All(game, language)},
                               {"walls", WallCatalogPage::All(game, language)},
                               {"objects", ObjectCatalog::All(*registry, language)}});
    } else if (op == "buyCatalogViews") {
        needRegistry();
        result = ok("views", Json::Array());  // views come from pack plugins
    } else if (op == "catalogPage") {
        needRegistry();
        const auto offset = Int(request, "offset");
        if (!offset) throw Base::ArgumentException("offset must be an integer");
        const auto count = Int(request, "count");
        if (!count) throw Base::ArgumentException("count must be an integer");
        const auto pluginPackId = Text(request, "pluginPackId").value_or("");
        const auto pluginTabId = Text(request, "pluginTabId").value_or("");
        const auto pluginCollectionId = Text(request, "pluginCollectionId").value_or("");
        if (!pluginPackId.empty() && !pluginTabId.empty() && !pluginCollectionId.empty()) {
            result = ObjectCatalog::PageByGuids(*registry, language, {}, *offset, *count, SceneDirectory(), game,
                                                CurrentCatalogLotType());
            const auto previousPluginWt = wallpaperBuildToolActive;
            wallpaperBuildToolActive = false;
            if (doorWindowBuildToolActive) {
                doorWindowBuildToolActive = false;
                Export();
            } else if (previousPluginWt && cutawayStale(false)) {
                Export();
            }
        } else {
            const auto category = Int(request, "category");
            if (!category) throw Base::ArgumentException("category must be an integer from 0 through 12");
            const auto room = Int(request, "room");
            std::optional<int> subsort;
            if (request.Find("subsort") != nullptr) {
                subsort = Int(request, "subsort");
                if (!subsort) throw Base::ArgumentException("subsort must be an integer from 0 through 7");
            }
            result = ObjectCatalog::Page(*registry, language, *category, *offset, *count, SceneDirectory(), room,
                                         subsort, game, CurrentCatalogLotType());
            const auto requestedDoorWindowTool = editingView && (*category == 8 || *category == 9);
            const auto previousBuyWt = wallpaperBuildToolActive;
            wallpaperBuildToolActive = false;
            if (doorWindowBuildToolActive != requestedDoorWindowTool) {
                doorWindowBuildToolActive = requestedDoorWindowTool;
                Export();
            } else if (previousBuyWt && cutawayStale(false)) {
                Export();
            }
        }
    } else if (op == "buildCatalogPage") {
        const auto* kindValue = request.Find("kind");
        const auto kind = kindValue != nullptr && !kindValue->IsNull() ? kindValue->GetString() : std::string();
        if (kind != "floor" && kind != "wall" && kind != "wallStyle" && kind != "roof" && kind != "water" &&
            kind != "foundation")
            throw Base::NotSupportedException("The native build catalog does not support '" + kind + "' patterns");
        const auto requestedWallpaperTool = editingView && kind == "wall";
        const auto wallpaperToolChanged = wallpaperBuildToolActive != requestedWallpaperTool;
        wallpaperBuildToolActive = requestedWallpaperTool;
        if (doorWindowBuildToolActive) {
            doorWindowBuildToolActive = false;
            Export();
        } else if (wallpaperToolChanged && cutawayStale(wallpaperBuildToolActive)) {
            Export();
        }
        const auto offset = Int(request, "offset");
        if (!offset) throw Base::ArgumentException("offset must be an integer");
        const auto count = Int(request, "count");
        if (!count) throw Base::ArgumentException("count must be an integer");
        if (kind == "floor") {
            result = FloorCatalogPage::Page(game, language, *offset, *count, SceneDirectory());
        } else if (kind == "water") {
            needRegistry();
            result = FloorCatalogPage::WaterPage(game, *registry, language, *offset, *count, SceneDirectory());
        } else if (kind == "wallStyle") {
            needRegistry();
            result = SpecialBuildCatalogPage::WallStyles(game, *registry, language, *offset, *count, SceneDirectory());
        } else if (kind == "roof") {
            result = SpecialBuildCatalogPage::Roofs(game, *offset, *count, SceneDirectory());
        } else {
            result = WallCatalogPage::Page(game, language, *offset, *count, SceneDirectory(), kind == "foundation");
        }
    } else if (op == "previewObject") {
        result = PreviewObject(request);
    } else if (op == "buildCursor") {
        result = PreviewObject(request, true);
    } else if (op == "buyObject") {
        EnsureLotEditingAllowed();
        RemoveTileCursor();
        int boughtPrice = 0;
        auto* item = BuyObject(request, boughtPrice);
        const auto objectId = static_cast<int>(item->Id);
        const auto guid = static_cast<std::uint32_t>(item->TypeRecord ? item->TypeRecord->Key : 0);
        saveDirty = true;
        Export();
        result = Json::Object({{"bought", true},
                               {"objectID", objectId},
                               {"guid", guid},
                               {"price", boughtPrice},
                               {"budget", world->FamilyBudget->ReadFamilyBudget()}});
    } else if (op == "sellObject") {
        EnsureLotEditingAllowed();
        result = SellObject(request);
        MarkSaveDirtyIfChanged(result);
        Export();
    } else if (op == "moveObject") {
        EnsureLotEditingAllowed();
        result = MoveObject(request);
        MarkSaveDirtyIfChanged(result);
        Export();
    } else if (op == "architecture") {
        EnsureLotEditingAllowed();
        wallPreview.reset();
        result = ArchitectureCommand(request);
        MarkSaveDirtyIfChanged(result);
        const auto command = Text(request, "command").value_or("");
        const auto* changed = result.Find("changed");
        const auto skipNoOpPatternExport =
            streaming && (command == "PATTERN_DOT" || command == "PATTERN_ERASE" || command == "PATTERN_FILL" ||
                          command == "PATTERN_FILL_ERASE") &&
            changed != nullptr && changed->IsNumber() && changed->TryInt32() == 0;
        if (!skipNoOpPatternExport) Export();
    } else if (op == "architectureBatch") {
        EnsureLotEditingAllowed();
        result = ArchitectureBatch(request);
        MarkSaveDirtyIfChanged(result);
        Export();
    } else if (op == "foundationPreview") {
        EnsureLotEditingAllowed();
        result = FoundationPreview(request);
    } else if (op == "wallPreview") {
        EnsureLotEditingAllowed();
        result = WallPreview(request);
        if (ResultIsTrue(result, "previewChanged")) Export();
    } else if (op == "roof") {
        EnsureLotEditingAllowed();
        result = RoofSettings(request);
        MarkSaveDirtyIfChanged(result);
        if (ResultIsTrue(result, "changed") || ResultIsTrue(result, "previewChanged") ||
            request.Find("preview") == nullptr)
            Export();
    } else if (op == "undo" || op == "redo") {
        EnsureLotEditingAllowed();
        result = ArchitectureHistory(Str(request, "op") == "undo");
        MarkSaveDirtyIfChanged(result);
        Export();
    } else if (op == "cancelAction") {
        auto& actor = SelectedPerson();
        if (static_cast<XObject*>(&actor) != &RequestObject(request, "objectID"))
            throw Base::ArgumentException("Action belongs to another Sim");
        const auto token = Text(request, "token");
        const auto prefix = "native-" + std::to_string(actor.Id) + "-";
        const auto sequence = token && token->starts_with(prefix) ? ParseInt(token->substr(prefix.size())) : std::nullopt;
        if (!sequence) throw Base::ArgumentException("Action is no longer cancellable");
        if (!world->CancelInteractionAction(&actor, *sequence))
            throw Base::ArgumentException("Action is no longer cancellable");
        result = State();
    } else if (op == "dialogResponse") {
        if (world == nullptr) throw Base::InvalidOperationException(NoLot);
        const auto token = Text(request, "token");
        const auto code = Byte(request, "code");
        if (!code) throw Base::ArgumentException("Dialog response code must be a byte.");
        std::optional<std::string> responseText;
        if (const auto* value = request.Find("text")) {
            if (!value->IsString()) throw Base::ArgumentException("Dialog response text must be a string.");
            responseText = value->GetString();
        }
        if (!token) throw Base::ArgumentException("Dialog response token is required.");
        world->RespondMessageDialog(*token, *code, responseText);
        if (HasBlockingDialog(world)) {
            SetSimulationSpeed(0, true);
        } else {
            if (dialogResumeSpeed > 0) SetSimulationSpeed(dialogResumeSpeed);
            dialogResumeSpeed = 0;
        }
        result = State();
        RefreshDynamicOrExport();
    } else if (op == "genericSimsCallPersonPicker") {
        if (world == nullptr) throw Base::InvalidOperationException(NoLot);
        if (const auto* requestIdValue = request.Find("requestID")) {
            const auto requestId = requestIdValue->IsNumber() ? requestIdValue->TryInt64() : std::nullopt;
            if (!requestId) throw Base::ArgumentException("GenericSimsCall requestID must be an integer.");
            const auto rowIndex = Int(request, "personRecordIndex");
            if (!rowIndex) throw Base::ArgumentException("personRecordIndex must be an integer.");
            const auto accepted = world->TryChooseGenericSimsCallPerson(*requestId, *rowIndex);
            result = Json::Object({{"accepted", accepted}, {"state", State()}});
        } else {
            const auto pendingRequests = world->GenericSimsCallRequests.Snapshot();
            const GenericSimsCallPendingRequest* pending = nullptr;
            for (const auto& candidate : pendingRequests) {
                if (candidate.Status != 0 || candidate.Kind != GenericSimsCallRequestKind::Second) continue;
                const auto first = std::find_if(pendingRequests.begin(), pendingRequests.end(), [&](const auto& other) {
                    return other.PersonKey == candidate.PersonKey;
                });
                if (first->Id == candidate.Id) {
                    pending = &candidate;
                    break;
                }
            }
            XPerson* owner = nullptr;
            if (pending != nullptr && pending->Id != 0) {
                for (auto* person : People(world->WalkOrder))
                    if (person->StackObjectKey() == pending->Temporary0) {
                        owner = person;
                        break;
                    }
            }
            if (owner != nullptr) {
                const auto viewerCenterX = Int(request, "centerX");
                const auto viewerCenterY = Int(request, "centerY");
                if (viewerCenterX.has_value() != viewerCenterY.has_value())
                    throw Base::ArgumentException("GenericSimsCall chooser viewer center requires both coordinates.");
                const auto personCountBefore = People(world->WalkOrder).size();
                const auto candidates = world->GenericSimsCallChooserCandidates(owner, viewerCenterX, viewerCenterY);
                const auto requestId = static_cast<long long>(pending->Id);
                const int personKey = pending->PersonKey;
                const int requestTarget = pending->Temporary0;
                if (People(world->WalkOrder).size() != personCountBefore) Export();
                auto list = Json::Array();
                for (const auto& c : candidates) {
                    list.Add(Json::Object(
                        {{"registryIndex", c.RegistryIndex},
                         {"personTypeRecordIndex", static_cast<int>(c.PersonTypeRecordIndex)},
                         {"typeRecordKey", c.TypeRecordKey},
                         {"personRecordIndex", c.PersonRecordIndex},
                         {"livePersonId", c.LivePersonId ? Json(static_cast<int>(*c.LivePersonId)) : Json()},
                         {"neighborName", c.NeighborName ? Json(*c.NeighborName) : Json()},
                         {"personData", c.PersonData ? ArrayOf(*c.PersonData) : Json()},
                         {"catalogName", c.CatalogName ? Json(*c.CatalogName) : Json()},
                         {"typeName", c.TypeName}}));
                }
                result = Json::Object({{"requestID", requestId},
                                       {"personKey", personKey},
                                       {"requestTarget", requestTarget},
                                       {"candidates", list}});
            }
        }
    } else if (op == "appearanceCatalog") {
        EnsureRegistry();
        const auto catalog = HouseholdAppearance::Catalog(game, registry.get(), Str(request, "gender"),
                                                          Str(request, "age"), Str(request, "skin"));
        result = Json::Object({{"gender", catalog.Gender},
                               {"age", catalog.Age},
                               {"skin", catalog.Skin},
                               {"heads", Choices(catalog.Heads)},
                               {"bodies", Choices(catalog.Bodies)}});
    } else if (op == "appearancePreview") {
        EnsureRegistry();
        const auto gender = Str(request, "gender");
        const auto age = Str(request, "age");
        const auto skin = Str(request, "skin");
        const auto headChoice = Str(request, "headChoice");
        const auto bodyChoice = Str(request, "bodyChoice");
        result = HouseholdAppearancePreview::Export(session, game, registry.get(), gender, age, skin, headChoice,
                                                    bodyChoice, IsTrue(request, "portrait"));
    } else if (op == "createHousehold") {
        result = CreateHousehold(request);
    } else if (op == "moveInFamily") {
        result = MoveInFamily(request);
    } else if (op == "warmup") {
        EnsureRegistry();
        WorldBootstrap::GetOrLoadGlobalLibrary(game);
        WorldBootstrap::GetOrLoadCareers(game);
        AvatarAnimations::GetSharedIndex(game, registry.get());
        AvatarSceneGeometry::For(game, registry.get());
        result = Json::Object({{"warmed", true}, {"entries", static_cast<int>(registry->Entries().size())}});
    } else if (op == "openLot") {
        const auto requestedHouse = Short(request, "house");
        if (!requestedHouse || *requestedHouse <= 0) throw Base::ArgumentException("house must be a positive integer");
        const auto family = [&](const char* name) -> std::optional<std::uint16_t> {
            const auto* value = request.Find(name);
            if (value == nullptr || value->IsNull()) return std::nullopt;
            const auto parsed = Int(request, name);
            if (!parsed || *parsed < 0 || *parsed > UINT16_MAX)
                throw Base::ArgumentException(std::string(name) + " must be an unsigned 16-bit family id");
            return static_cast<std::uint16_t>(*parsed);
        };
        const auto moveInFamily = family("moveInFamily");
        const auto activeFamilyOverride = family("activeFamily");
        const auto centerX = Int(request, "centerX");
        const auto centerY = Int(request, "centerY");
        result = OpenLotInternal(*requestedHouse, moveInFamily, activeFamilyOverride, SpawnCenter{centerX, centerY});
    } else if (op == "closeLot") {
        result = CloseLotInternal(IsTrue(request, "save"));
        Write(Json::Object({{"type", "state"}, {"state", State()}}));
    } else if (op == "neighborhood") {
        const auto* modeValue = request.Find("mode");
        const auto neighborhoodMode = modeValue != nullptr ? Request::Int32(*modeValue) : 1;
        const auto forceReload = IsTrue(request, "forceReload");
        const auto* neighborhoodValue = request.Find("neighborhood");
        const auto requestedNeighborhood = neighborhoodValue != nullptr && neighborhoodValue->IsNumber()
            ? neighborhoodValue->TryInt32()
            : std::nullopt;
        const auto refreshPeople = [&](const std::string& directory) {
            if (registry) registry = registry->WithRefreshedPeople(Path::Combine(directory, "Characters"));
        };
        if (requestedNeighborhood) {
            if (*requestedNeighborhood < 1 || *requestedNeighborhood > Neighborhoods::Maximum)
                throw Base::ArgumentException("neighborhood must be a neighborhood number from 1 through 99");
            if (*requestedNeighborhood != Neighborhoods::Current() || forceReload) {
                Neighborhoods::SetCurrent(*requestedNeighborhood);
                const auto folderName = Neighborhoods::DirectoryName(*requestedNeighborhood);
                const auto installRoot = ResolveInstallRoot();
                if (!Base::Directory::Exists(Path::Combine(profile, folderName)) ||
                    Base::Directory::Exists(Path::Combine(installRoot, folderName)))
                    ProfileBootstrap::EnsureNeighborhoodImported(installRoot, profile, Neighborhoods::Current());
                const auto nghDir = Neighborhoods::UserData(profile);
                if (!Base::FileExists(Path::Combine(nghDir, "Neighborhood.iff")))
                    throw Base::InvalidOperationException("Neighborhood " + std::to_string(Neighborhoods::Current()) +
                                                          " is not installed in this profile");
                neighborhood = nullptr;
                neighborhoodPath.reset();
                if (world != nullptr) world->ClearAllRemovedNeighbors();
                refreshPeople(nghDir);
            }
        }
        if (const auto editSpec = Text(request, "edit"); editSpec && !editSpec->empty()) {
            const auto installRoot = ResolveInstallRoot();
            for (const auto& part : Split(*editSpec, ';')) {
                const auto singleEdit = Trim(part);
                if (!singleEdit.empty())
                    NeighborhoodEdits::Apply(singleEdit, installRoot, profile, language, neighborhoodMode);
            }
            if (world != nullptr) world->ClearAllRemovedNeighbors();
            const auto nghDiskPath = Path::Combine(Neighborhoods::UserData(profile), "Neighborhood.iff");
            if (world == nullptr) {
                neighborhood = nullptr;
                neighborhoodPath.reset();
            } else if (Base::FileExists(nghDiskPath)) {
                neighborhoodPath = nghDiskPath;
                neighborhood = std::make_shared<IffFile>(IffFile::Open(nghDiskPath));
            }
            refreshPeople(Neighborhoods::UserData(profile));
        }
        const auto customDirectory = Text(request, "outputDirectory");
        const auto outputDirectory = customDirectory && !customDirectory->empty()
            ? Base::GetFullPath(*customDirectory)
            : session;
        Base::CreateDirectory(outputDirectory);
        const auto webScenes = IsTrue(request, "webScenes");
        const auto exportInstallRoot = ResolveInstallRoot();
        NeighborhoodExport::SetGameRoot(game);
        const auto travelMode = neighborhoodMode == 2 || neighborhoodMode == 3 || neighborhoodMode == 4 ||
                                neighborhoodMode == 5 || neighborhoodMode == 7;
        if (travelMode) lastTravelNeighborhoodMode = neighborhoodMode;
        result = NeighborhoodExport::Export(outputDirectory, neighborhoodMode, profile, language, exportInstallRoot,
                                            webScenes, registry);
        if (travelMode && neighborhoodMode != 4) {
            const auto manifestPath = Path::Combine(outputDirectory, "neighborhood.json");
            const auto slot = TravelFilterSlotForMode(neighborhoodMode);
            const auto fallback = neighborhoodMode == 5 || neighborhoodMode == 7 ? 0x400 : 2;
            const auto filter = TravelFilter::Load(Neighborhoods::UserData(profile), slot, language, fallback);
            if (Base::FileExists(manifestPath)) {
                const auto bytes = Base::ReadAllBytes(manifestPath);
                auto manifest = Json::Parse(std::string(bytes.begin(), bytes.end()));
                if (manifest.IsObject()) {
                    manifest.Set("travelFilter", filter);
                    const auto* entries = manifest.Find("entries");
                    if (neighborhoodMode != 7 && entries != nullptr && entries->IsArray()) {
                        auto rewritten = Json::Array();
                        for (auto entry : entries->Items()) {
                            if (entry.IsObject()) {
                                const auto* houseValue = entry.Find("house");
                                const auto entryHouse = houseValue != nullptr ? Request::Int32(*houseValue) : 0;
                                const auto residential = IsTrue(entry, "residential");
                                const auto isExpansionCommunity =
                                    !residential &&
                                    ((neighborhoodMode == 2 && entryHouse >= 21 && entryHouse <= 30) ||
                                     (neighborhoodMode == 3 && entryHouse >= 40 && entryHouse <= 49) ||
                                     (neighborhoodMode == 5 && entryHouse >= 81 && entryHouse <= 89));
                                if (isExpansionCommunity && !IsTrue(entry, "community")) entry.Set("community", true);
                            }
                            rewritten.Add(std::move(entry));
                        }
                        manifest.Set("entries", std::move(rewritten));
                    }
                    const auto text = manifest.ToString();
                    WriteReplace(manifestPath, Base::ByteSpan(reinterpret_cast<const std::uint8_t*>(text.data()),
                                                              text.size()));
                    result = std::move(manifest);
                }
            }
        }
    } else if (op == "saveBackups") {
        const auto backupSlot = Slot(request);
        result = Json::Object(
            {{"slot", backupSlot},
             {"backups", ArrayOf(SaveCompatibility::List(
                             profile, Neighborhoods::StorageSlot(backupSlot, Neighborhoods::Current())))}});
    } else if (op == "restoreBackup") {
        const auto restoreSlot = Slot(request);
        const auto storageSlot = Neighborhoods::StorageSlot(restoreSlot, Neighborhoods::Current());
        const auto envelopePath = SaveEnvelopePath(restoreSlot);
        const auto backup = Str(request, "backup");
        auto restored = SaveCompatibility::Restore(profile, storageSlot, envelopePath, backup);
        if (Base::FileExists(envelopePath)) {
            const auto bytes = Base::ReadAllBytes(envelopePath);
            const auto json = Json::Parse(std::string(bytes.begin(), bytes.end()));
            if (!json.IsNull()) {
                const auto envelope = SaveEnvelope::FromJson(json);
                if (!envelope.State.empty()) {
                    Base::CreateDirectory(Saves());
                    WriteReplace(SavePath(restoreSlot), Base::FromBase64(envelope.State));
                    if (envelope.Runtime) {
                        const auto text = envelope.Runtime->ToJson().ToString();
                        WriteReplace(SaveRuntimePath(restoreSlot),
                                     Base::ByteSpan(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
                    }
                    if (envelope.NeighborhoodState && !envelope.NeighborhoodState->empty())
                        WriteReplace(SaveNeighborhoodPath(restoreSlot), Base::FromBase64(*envelope.NeighborhoodState));
                }
            }
        }
        result = std::move(restored);
    } else if (op == "outfitChoices" || op == "outfitPreview") {
        if (world == nullptr) throw Base::InvalidOperationException("No lot is loaded.");
        const auto index = op == "outfitPreview" ? Request::Int32(Request::Required(request, "index")) : 0;
        if (!engineOutfits) {
            needRegistry();
            engineOutfits = std::make_unique<SimOutfits>(game, registry, language);
        }
        const auto context = engineOutfits->Find(*world);
        if (op == "outfitPreview") {
            result = engineOutfits->Preview(session, context, index);
        } else {
            const auto choices = engineOutfits->Choices(context);
            auto list = Json::Array();
            for (const auto& c : choices) list.Add(Json::Object({{"name", c.Appearance}, {"value", c.Value}}));
            result = Json::Object({{"pet", context.Pet},
                                   {"start", engineOutfits->StartIndex(context, choices)},
                                   {"choices", list}});
        }
    } else if (op == "freeWill") {
        const auto enabled = Bool(request, "enabled");
        if (!enabled) throw Base::ArgumentException("Free Will requires a boolean enabled value.");
        if (world != nullptr) world->SetAutonomyForced(*enabled);
        if (world != nullptr && world->AutonomyForced() == false && simulationError &&
            simulationError->find("opcode 0x3") != std::string::npos)
            simulationError.reset();
        result = State();
    } else if (op == "fanSeasonsOptions") {
        FanSeasonsOptions options;
        options.Seasons = Request::Required(request, "seasons").GetBoolean();
        options.Weather = Request::Required(request, "weather").GetBoolean();
        options.SeasonLength =
            FanSeasonsOptions::SnapSeasonLength(Request::Int32(Request::Required(request, "seasonLength")));
        options.Holidays = Request::Required(request, "holidays").GetBoolean();
        FanSeasonsOptions::Current() = options;
        if (world != nullptr && world->FanSeasons) {
            world->FanSeasons->Options = options;
            world->FanSeasons->Update(*world);
        }
        result = ok("seasonLength", options.SeasonLength);
    } else if (op == "fanSeasonsCalendar") {
        if (world != nullptr && world->FanSeasons && !world->HasVisibleDialog()) {
            if (auto* owner = dynamic_cast<XPerson*>(world->ObjectById(selectedSim)))
                world->CreateMessageDialog(owner, nullptr, "Calendar",
                                           FanSeasonsCalendar::Read(*world, world->FanSeasons->Options).Describe(),
                                           "OK", std::nullopt, std::nullopt, false, false);
        }
        result = State();
    } else if (op == "cheat") {
        result = Cheat(request);
    } else if (op == "pictureInPicture") {
        const auto live = Bool(request, "live");
        if (!live) throw Base::ArgumentException("Picture-in-picture requires a boolean live value.");
        pictureInPicture.Live = *live;
        if (world != nullptr && world->PictureInPicture) world->PictureInPicture->Live = *live;
        result = State();
    } else if (op == "voxelMap") {
        const auto enabled = Bool(request, "enabled");
        if (!enabled) throw Base::ArgumentException("voxelMap requires a boolean enabled value.");
        const auto wasEnabled = voxelMapEnabled;
        voxelMapEnabled = *enabled;
        if (*enabled && !wasEnabled && world != nullptr && lot && revision > 0) Export(false);
        result = ok("enabled", voxelMapEnabled);
    } else if (op == "audio") {
        audio->Enable(Request::Required(request, "enabled").GetBoolean());
        if (house > 0 && world != nullptr) audio->PlayLotAmbience(house);
        result = ok("enabled", audio->Enabled());
    } else if (op == "audioEvent") {
        if (!audio->Enabled()) {
            result = ok("played", false);
        } else {
            const auto name = Str(request, "name");
            std::optional<int> owner;
            if (const auto* value = request.Find("ownerID")) owner = Request::Int32(*value);
            result = ok("played", audio->Play(name, owner));
        }
    } else if (op == "audioStopOwner") {
        audio->RemoveOwner(Request::Int32(Request::Required(request, "ownerID")));
        result = ok("removed", true);
    } else if (op == "modeMusic") {
        const auto mode = Str(request, "mode");
        audio->StopModeMusic();
        audio->SetMusicModeActive(Lower(mode) != "live");
        const auto track = ModeMusic(mode);
        const auto played = !track.empty() && audio->Play(track, -1);
        result = Json::Object({{"name", track}, {"played", played}});
    } else if (op == "audioEnded") {
        audio->End(Request::Int64(Request::Required(request, "voice")));
        result = ok("accepted", true);
    } else if (op == "audioVolume") {
        const auto group = Str(request, "group");
        audio->SetVolume(group, Request::Single(Request::Required(request, "volume")));
        result = audio->State();
    } else if (op == "audioState") {
        result = audio->State();
    } else if (op == "save") {
        const auto slot = Slot(request);
        const auto* canonical = request.Find("canonical");
        const auto isCanonical = Lower(slot) == "canonical" || (canonical != nullptr && ParseBoolText(*canonical));
        const auto* lotProperty = request.Find("lot");
        const auto saveLot = isCanonical || (lotProperty != nullptr && ParseBoolText(*lotProperty));
        result = SaveLotToSlot(slot, isCanonical, saveLot);
    } else if (op == "load") {
        result = LoadSlot(request);
    } else if (op == "travelFilter") {
        const auto* modeValue = request.Find("mode");
        const auto filterMode = modeValue != nullptr && modeValue->IsNumber() ? Request::Int32(*modeValue)
                                                                              : lastTravelNeighborhoodMode.value_or(4);
        const auto slot = TravelFilterSlotForMode(filterMode);
        TravelFilter::Save(Neighborhoods::UserData(profile), slot, Request::Int32(Request::Required(request, "filter")),
                           language);
        result = Json::Object({{"saved", true}, {"mode", filterMode}, {"slot", slot}});
    } else if (op == "plugins") {
        result = Json::Object({{"plugins", plugins->Statuses()}, {"panels", plugins->Panels()}});
    } else if (op == "pluginPanels") {
        result = ok("panels", Json::Array());
    } else if (op == "pluginClientStates") {
        result = plugins->ClientStateSnapshot();
    } else if (op == "pluginAction" || op == "pluginClientCommand") {
        throw Base::InvalidOperationException(NoPlugins);
    } else if (op == "quit") {
        ReconcileCommittedVacationFieldOnDisk();
        running = false;
        result = ok("quit", true);
    } else {
        error = "native engine does not implement '" + op + "'";
    }

    if (error)
        Write(Json::Object({{"type", "response"}, {"id", id}, {"operation", op}, {"ok", false}, {"error", *error}}));
    else
        Write(Json::Object({{"type", "response"}, {"id", id}, {"operation", op}, {"ok", true}, {"result", result}}));
    return running;
}

Json SimulationServer::Cheat(const Json& request) {
    const auto code = Text(request, "code");
    const auto rawCode = code ? Trim(*code) : std::string();
    const auto nothing = Json::Object({{"applied", false}, {"code", ""}});
    if (rawCode.empty()) return nothing;

    static constexpr const char* knownCheats[] = {"rosebud",  "klapaucius",   "motherlode", "move_objects",
                                                  "autonomy", "set_hour",     "water_tool", "map_edit",
                                                  "magic_tokens", "nessie",   "cars",       "help"};

    std::vector<std::string> rawSegments;
    for (const auto& part : Split(rawCode, ';'))
        if (const auto trimmed = Trim(part); !trimmed.empty()) rawSegments.push_back(trimmed);
    if (rawSegments.empty()) return nothing;

    Json lastResult;
    for (const auto& rawSegment : rawSegments) {
        auto tokens = Split(rawSegment, ' ');
        if (tokens[0] == "!") {
            if (!lastCheatCommand || lastCheatCommand->empty())
                throw Base::ArgumentException("Sorry: No previous cheat.");
            auto previous = Split(*lastCheatCommand, ' ');
            if (tokens.size() == 1) {
                tokens = std::move(previous);
            } else {
                tokens[0] = previous[0];
            }
        }

        std::string segment;
        for (const auto& token : tokens) segment += (segment.empty() ? "" : " ") + token;
        const auto cmd = Lower(tokens[0]);
        const auto applied = [](const std::string& applyCode) {
            return Json::Object({{"applied", true}, {"code", applyCode}});
        };
        const auto onOff = [&](const char* usage) {
            const auto value = tokens.size() == 2 ? Lower(tokens[1]) : std::string();
            if (value != "on" && value != "off") throw Base::ArgumentException(usage);
            return value == "on";
        };

        if (cmd == "rosebud" || cmd == "klapaucius" || cmd == "motherlode") {
            auto* budget = world != nullptr ? dynamic_cast<FamilyBudget*>(world->FamilyBudget) : nullptr;
            if (budget == nullptr || !budget->ActiveFamily())
                throw Base::InvalidOperationException(cmd == "motherlode"
                                                          ? "Motherlode requires an active family on a lot."
                                                          : "Rosebud requires an active family on a lot.");
            const auto amount = cmd == "motherlode" ? 100000 : 1000;
            budget->AlterFamilyBudget(0, -amount);
            Export();
            lastResult = applied(cmd);
            lastResult.Set("amount", amount);
            lastResult.Set("budget", budget->ReadFamilyBudget());
        } else if (cmd == "move_objects") {
            const auto enabled = onOff("Cheat Error: Usage: move_objects <on|off>");
            if (world == nullptr) throw Base::InvalidOperationException(NoLot);
            world->FindLocationWaterOverride = enabled;
            Export();
            lastResult = applied(enabled ? "move_objects on" : "move_objects off");
            lastResult.Set("moveObjects", enabled);
        } else if (cmd == "autonomy") {
            const auto level = tokens.size() == 2 ? ParseInt(tokens[1]) : std::nullopt;
            if (!level || *level < 0 || *level > 100)
                throw Base::ArgumentException("Cheat Error: Usage: autonomy <0-100>");
            if (world == nullptr) throw Base::InvalidOperationException(NoLot);
            world->SetAutonomyForced(*level > 0);
            Export();
            lastResult = applied("autonomy " + std::to_string(*level));
            lastResult.Set("autonomy", *level);
            lastResult.Set("freeWill", *level > 0);
        } else if (cmd == "set_hour") {
            constexpr const char* usage = "Cheat Error: Usage: set_hour <1-24> [0-59]";
            const auto hour = tokens.size() == 2 || tokens.size() == 3 ? ParseInt(tokens[1]) : std::nullopt;
            if (!hour || *hour < 1 || *hour > 24) throw Base::ArgumentException(usage);
            std::optional<int> minute;
            if (tokens.size() == 3) {
                minute = ParseInt(tokens[2]);
                if (!minute || *minute < 0 || *minute > 59) throw Base::ArgumentException(usage);
            }
            if (world == nullptr) throw Base::InvalidOperationException(NoLot);
            auto& target = *world;
            const int prevTimeOfDay = target.Clock.TimeOfDay();
            target.Clock.Restore(*hour == 24 ? 0 : *hour, minute.value_or(target.Clock.Minute),
                                 minute ? 0 : target.Clock.Second);
            target[SimulationGlobal::Hour] = static_cast<std::int16_t>(target.Clock.Hour);
            target[SimulationGlobal::Minute] = static_cast<std::int16_t>(target.Clock.Minute);
            target[SimulationGlobal::Second] = static_cast<std::int16_t>(target.Clock.Second);
            target[SimulationGlobal::TimeOfDay] = static_cast<std::int16_t>(target.Clock.TimeOfDay());
            if (target.RoomManagerRecordsLoaded) {
                std::vector<std::uint16_t> roomIds;
                for (const auto& [roomId, room] : target.PersonRoomMotiveEntries) roomIds.push_back(roomId);
                for (const auto roomId : roomIds) target.RefreshRoomRecord(roomId);
                target.RefreshDirtyRoomRecords();
            }
            if (!minute || target.Clock.TimeOfDay() != prevTimeOfDay) Export();
            Write(Json::Object({{"type", "state"}, {"state", State()}}));
            lastResult = applied(segment);
            lastResult.Set("hour", static_cast<int>(target.Clock.Hour));
            lastResult.Set("minute", static_cast<int>(target.Clock.Minute));
        } else if (cmd == "water_tool") {
            if (tokens.size() > 1) throw Base::ArgumentException("Cheat Error: Usage: water_tool");
            lastResult = applied("water_tool");
        } else if (cmd == "map_edit") {
            const auto enabled = onOff("Cheat Error: Usage: map_edit <on|off>");
            lastResult = applied(enabled ? "map_edit on" : "map_edit off");
            lastResult.Set("mapEdit", enabled);
        } else if (cmd == "magic_tokens") {
            constexpr const char* usage = "Cheat Error: Usage: magic_tokens [0-10000]";
            if (tokens.size() > 2) throw Base::ArgumentException(usage);
            auto amount = 1000;
            if (tokens.size() == 2) {
                const auto parsed = ParseInt(tokens[1]);
                if (!parsed || *parsed < 0 || *parsed > 10000) throw Base::ArgumentException(usage);
                amount = *parsed;
            }
            auto& targetPerson = SelectedPerson();
            const auto neighborId = targetPerson[PersonData::NeighborId];
            world->NeighborInventory(neighborId)->Add(7, static_cast<int>(NeighborhoodExport::MagiCoinTokenGuid),
                                                      static_cast<std::int16_t>(amount));
            Export();
            lastResult = applied("magic_tokens");
            lastResult.Set("amount", amount);
            lastResult.Set("neighborId", static_cast<int>(neighborId));
        } else if (cmd == "nessie") {
            Write(Json::Object({{"type", "neighborhoodCheat"}, {"code", "nessie"}}));
            lastResult = applied("nessie");
        } else if (cmd == "cars") {
            auto carSpeed = 1;
            auto carCount = 1;
            if (tokens.size() >= 2) {
                if (const auto parsed = ParseInt(tokens[1]); parsed && *parsed >= 1 && *parsed <= 2) carSpeed = *parsed;
            }
            if (tokens.size() >= 3) {
                if (const auto parsed = ParseInt(tokens[2]); parsed && *parsed > 0) carCount = std::min(*parsed, 40);
            }
            Write(Json::Object(
                {{"type", "neighborhoodCheat"}, {"code", "cars"}, {"speed", carSpeed}, {"count", carCount}}));
            lastResult = applied("cars");
            lastResult.Set("speed", carSpeed);
            lastResult.Set("count", carCount);
        } else if (cmd == "help") {
            if (tokens.size() > 2) throw Base::ArgumentException("Cheat Error: Usage: help [search]");
            const auto filter = tokens.size() == 2 ? Lower(tokens[1]) : std::string();
            auto matches = Json::Array();
            std::string joined;
            for (const std::string name : knownCheats) {
                if (!filter.empty() && name.find(filter) == std::string::npos) continue;
                matches.Add(name);
                joined += (joined.empty() ? "" : ", ") + name;
            }
            lastResult = applied(segment);
            lastResult.Set("cheats", matches);
            lastResult.Set("message", joined.empty() ? std::string("Sorry, no cheats match the search string.") : joined);
        } else {
            throw Base::ArgumentException("Sorry: No such cheat.");
        }
        lastCheatCommand = segment;
    }
    return lastResult;
}

Json SimulationServer::LoadSlot(const Json& request) {
    const auto slot = Slot(request);
    const auto storageSlot = Neighborhoods::StorageSlot(slot, Neighborhoods::Current());
    const auto envelopePath = SaveEnvelopePath(slot);
    auto path = SavePath(slot);
    // Without slot copies the slot is the house as the game last saved it.
    const bool fromHouse = !SlotCopies && house > 0 && !Base::FileExists(envelopePath) && !Base::FileExists(path);
    if (fromHouse) {
        char name[32];
        std::snprintf(name, sizeof name, "House%02d.iff", house);
        path = Path::Combine(Path::Combine(Neighborhoods::UserData(profile), "Houses"), name);
    }
    if (!Base::FileExists(envelopePath) && !Base::FileExists(path))
        throw Base::InvalidOperationException("No native save '" + slot + "' exists.");
    EnsureRegistry();
    std::optional<SaveEnvelope> envelope;
    std::optional<SaveCompatibility::Result> compatibility;
    std::optional<std::string> migrationBackup;
    if (Base::FileExists(envelopePath)) {
        const auto bytes = Base::ReadAllBytes(envelopePath);
        const auto json = Json::Parse(std::string(bytes.begin(), bytes.end()));
        if (json.IsNull()) throw Base::InvalidDataException("Save file is empty.");
        envelope = SaveEnvelope::FromJson(json);
        if (envelope->House > 0) house = envelope->House;
        compatibility = SaveCompatibility::Check(envelope->PackFingerprint, envelope->Packs, packFingerprint,
                                                 plugins->MigratedPacks(), IsTrue(request, "removePacks"),
                                                 envelope->CorePackFingerprint, corePackFingerprint);
        // There is no plugin host: a save that carries plugin state cannot be loaded.
        std::set<std::string> removedPackIds;
        for (const auto& item : compatibility->Removed) removedPackIds.insert(Lower(item.substr(0, item.find('@'))));
        if (envelope->Plugins && envelope->Plugins->IsObject()) {
            auto savedPlugins = Json::Object();
            for (const auto& [key, value] : envelope->Plugins->Members())
                if (!removedPackIds.contains(Lower(key))) savedPlugins.Set(key, value);
            plugins->ValidateSaved(&savedPlugins);
        }
        if (compatibility->Migrated) migrationBackup = SaveCompatibility::Backup(profile, storageSlot, envelopePath);
    }
    const auto userData = Neighborhoods::UserData(profile);
    const auto snapshotNghPath = SaveNeighborhoodPath(slot);
    const auto targetNghPath = neighborhoodPath ? *neighborhoodPath : Path::Combine(userData, "Neighborhood.iff");
    if (envelope && envelope->NeighborhoodState && !envelope->NeighborhoodState->empty())
        WriteReplace(targetNghPath, Base::FromBase64(*envelope->NeighborhoodState));
    else if (Base::FileExists(snapshotNghPath))
        WriteReplace(targetNghPath, Base::ReadAllBytes(snapshotNghPath));
    const auto lotBytes =
        envelope && !envelope->State.empty() ? Base::FromBase64(envelope->State) : Base::ReadAllBytes(path);
    const auto runtime = envelope && envelope->Runtime ? *envelope->Runtime
                                                       : ReadSavedRuntimeMetadata(fromHouse ? CanonicalRuntimePath(path)
                                                                                            : SaveRuntimePath(slot),
                                                                                  lotBytes);
    char houseName[32];
    std::snprintf(houseName, sizeof houseName, "House%02d.iff", house);
    const auto lotSourcePath =
        Base::FileExists(path) ? path : Path::Combine(Path::Combine(userData, "Houses"), houseName);
    registry = registry->WithRefreshedPeople(Path::Combine(userData, "Characters"));
    WorldBootstrap::Options options;
    options.Language = language;
    options.IsPaused = [this] { return speed == 0; };
    options.LotKey = house;
    options.UserDataPath = userData;
    if (envelope && envelope->SuspendedHome && envelope->SuspendedHome->HomeFamilyChunkId)
        options.ActiveFamilyChunkId = envelope->SuspendedHome->HomeFamilyChunkId;
    else if (runtime.SuspendedHome)
        options.ActiveFamilyChunkId = runtime.SuspendedHome->HomeFamilyChunkId;
    options.PreloadedLot = std::make_shared<IffFile>(Base::ReadOnlyMemory(lotBytes), lotSourcePath);
    if (compatibility) options.ObjectMigrations = &compatibility->Objects;
    options.StripMissingObjects = compatibility && compatibility->Migrated;
    options.ExistingRegistry = registry;
    auto setup = std::make_unique<WorldBootstrap>(WorldBootstrap::Load(game, lotSourcePath, options));
    refreshedPersonFiles.Clear();
    setup->World->SetAutonomyForced(world != nullptr ? world->AutonomyForced() : std::nullopt);
    ResetAppearanceTransitions();
    lot = setup->Lot;
    ClearBuildHistory();
    const auto migration = setup->LotMigration;
    const auto setupNeighborhoodPath = setup->NeighborhoodPath;
    const auto setupNeighborhood = setup->Neighborhood;
    const auto setupFamilyChunkId = setup->ActiveFamilyChunkId;
    const auto setupFamily = setup->ActiveFamily;
    AdoptSetup(std::move(setup));
    auto& loaded = *world;
    if (envelope) updates = envelope->Updates;
    ResetLotValuationBaseline();
    const auto migrationRefund = migration ? migration->Refund : 0;
    if (runtime.Budget) {
        auto* restoredBudget = dynamic_cast<FamilyBudget*>(loaded.FamilyBudget);
        if (restoredBudget != nullptr && restoredBudget->ActiveFamily()) {
            const auto total = static_cast<long long>(*runtime.Budget) + migrationRefund;
            if (total < INT32_MIN || total > INT32_MAX)
                throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
            const auto effectiveBudget = static_cast<int>(total);
            restoredBudget->SetActiveFamily(restoredBudget->ActiveFamily()->WithBudget(effectiveBudget));
            loaded[SimulationGlobal::BudgetMod10000] = static_cast<std::int16_t>(effectiveBudget % 10000);
            loaded[SimulationGlobal::BudgetDiv10000] = static_cast<std::int16_t>(effectiveBudget / 10000);
        }
    }
    if (runtime.PersonAnimations) {
        std::vector<PersonAnimationRuntimeSnapshot> animations;
        for (const auto& state : *runtime.PersonAnimations)
            if (!migration || !migration->ResetEntityIds.Contains(state.PersonId)) animations.push_back(state);
        RestorePersonAnimationRuntime(loaded, &animations);
    }
    RestoreDialogRecords(loaded, runtime.Dialogs ? &*runtime.Dialogs : nullptr);
    if (runtime.ClockTicks) loaded.Clock.RestoreProgress(*runtime.ClockTicks, runtime.ClockDay.value_or(0));
    if (viewerScale != 0) loaded[SimulationGlobal::ZoomLevelSML] = viewerScale;
    viewerMode = 0;
    tileCursor = nullptr;
    loaded[SimulationGlobal::Mode] = viewerMode;
    InitializeFameCallbackTarget(loaded);
    neighborhoodPath = setupNeighborhoodPath;
    neighborhood = setupNeighborhood;
    activeFamilyChunkId = setupFamilyChunkId;
    if (!activeFamilyChunkId && !WorldBootstrap::HasResidentHouseholdSim(loaded))
        loaded[SimulationGlobal::SimlessBuildMode] = 1;
    else if (activeFamilyChunkId)
        loaded[SimulationGlobal::SimlessBuildMode] = 0;
    RestoreTravelRuntimeState(loaded, userData, house, activeFamilyChunkId, setupFamily ? &*setupFamily : nullptr,
                              runtime, envelope ? &*envelope : nullptr);
    HydrateTypeAttributesFromNeighborhood(loaded, lot, neighborhood);
    if (registry && !loaded.UiTextFile) loaded.UiTextFile = registry->UiText();
    AttachTutorialFlash(loaded);
    ClampAwayLotEditingState();
    if (!IsValidSelectedSim(world, selectedSim)) selectedSim = DefaultSelectedSimId();
    SyncSelectedSimFlags(loaded, selectedSim);
    simulationError.reset();
    saveDirty = false;
    viewLevel = 1;
    autoSpeedSaved = -1;
    SetSimulationSpeed(0);
    lastRunningSpeed = runtime.Speed;
    dialogResumeSpeed = HasBlockingDialog(world) && runtime.Speed > 0 ? runtime.Speed : 0;
    AttachNoticeListener(loaded);
    AttachAutonomyHost(loaded, house);
    if (audio) {
        audio->Reset();
        if (audio->Enabled()) audio->PlayLotAmbience(house);
    }
    Export();
    if (compatibility && compatibility->Migrated && migration) {
        auto removedObjects = Json::Array();
        for (const auto& item : migration->RemovedObjects)
            removedObjects.Add(Json::Object({{"guid", ParseHexGuid(item.Guid)},
                                             {"objectId", static_cast<int>(item.ObjectId)},
                                             {"name", item.Name},
                                             {"refund", item.Refund}}));
        auto migratedObjects = Json::Array();
        for (const auto& item : migration->MigratedObjects)
            migratedObjects.Add(Json::Object({{"from", ParseHexGuid(item.From)},
                                              {"to", ParseHexGuid(item.To)},
                                              {"objectId", static_cast<int>(item.ObjectId)}}));
        Write(Json::Object({{"type", "saveMigrated"},
                            {"slot", slot},
                            {"upgraded", ArrayOf(compatibility->Upgraded)},
                            {"added", ArrayOf(compatibility->Added)},
                            {"removed", ArrayOf(compatibility->Removed)},
                            {"removedObjects", removedObjects},
                            {"migratedObjects", migratedObjects},
                            {"refund", migration->Refund},
                            {"resetObjects", static_cast<int>(migration->ResetEntityIds.Count())},
                            {"backup", migrationBackup ? Json(*migrationBackup) : Json()}}));
    }
    return State();
}

}  // namespace SimsSimulation
