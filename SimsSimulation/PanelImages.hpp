#pragma once

// PanelImages.cs: the pictures of the control panel and dialogs, written into the scene directory.
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "Base/Json.hpp"
#include "Base/Memory.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/FarArchive.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"

namespace SimsSimulation {

// Every picture is returned as { file, columns, rows }, or null when there is none.
class PanelImages {
public:
    PanelImages(std::string directory, std::shared_ptr<const SimsEngine::Content::ObjectRegistry> registry)
        : directory_(std::move(directory)), registry_(std::move(registry)) {}
    void SetRegistry(std::shared_ptr<const SimsEngine::Content::ObjectRegistry> updated) { registry_ = std::move(updated); }

    Base::Json Portrait(SimsEngine::Simulation::SimulationWorld& world, SimsEngine::Simulation::XPerson* person);
    Base::Json Portrait(std::uint32_t guid);
    Base::Json NeighborPortrait(std::uint32_t guid);
    Base::Json Icon(SimsEngine::Simulation::SimulationWorld& world, SimsEngine::Simulation::XObject* owner);
    Base::Json TutorialIcon(SimsEngine::Simulation::SimulationWorld& world);
    Base::Json DialogImage(const SimsEngine::Simulation::SimulationDialogRecord& record);
    Base::Json ItemIcon(std::uint32_t guid);
    std::string ItemName(std::uint32_t guid, std::uint8_t language) const;
    std::string ItemDescription(std::uint32_t guid, std::uint8_t language) const;

    // (Columns, Rows)
    static std::pair<int, int> PersonFaceSheetGrid(int width, int height);
    // (Width, Height, Rgba)
    static std::tuple<int, int, Base::Bytes> CompositePersonDialogThumbnail(int width, int height, const Base::Bytes& rgba,
                                                                            const std::optional<Base::Bytes>& peopleTemplateBmp,
                                                                            bool keyCornerColor = false);

private:
    using FilePointer = std::shared_ptr<const SimsEngine::Formats::IffFile>;
    using Entry = SimsEngine::Content::ObjectRegistry::Entry;

    Base::Json ResolveDynamicSpecImage(const SimsEngine::Simulation::SimulationDialogRecord& record, const std::string& spec);
    Base::Json ResolveNeighborSpecImage(const std::string& neighborPayload);
    Base::Json ResolveObjectOrPersonDialogThumbnail(SimsEngine::Simulation::XObject* iconObj);
    Base::Json ResolveEntryDialogThumbnail(const Entry& entry);
    Base::Json ResolvePersonDialogThumbnail(const FilePointer& primaryFile, const FilePointer& secondaryFile);
    Base::Json StorePersonDialogThumbnail(const Base::Bytes& faceSheetData, bool keyCornerColor = false);
    // 133x103 magenta-colorkeyed slot matches Sims.exe cTSObjectPictureDialog (00523606 / kPictureDialogStub).
    Base::Json StoreObjectDialogBox(const Base::Bytes& bmpData, int frameIndex, int frameCount);
    Base::Json StoreCroppedHorizontalFrame(const Base::Bytes& bmpData, int frameIndex, int frameCount, bool compositeOnThumbTemplate);
    Base::Json StoreSpriteFrame(const FilePointer& file, std::uint16_t id);
    std::optional<Base::Bytes> ReadUiGraphicsBitmapById(std::uint16_t id);
    std::optional<Base::Bytes> ReadUiGraphicsFile(const std::string& relativePath);
    void EnsureUiGraphicsLoaded();
    Base::Json StoreUiBitmapById(std::uint16_t id, int columns, int rows);
    // columns == 0 auto-detects 2-frame sheets when bitmap width >= 46 (single-frame icons are <= 45px).
    Base::Json Store(const FilePointer& file, std::uint16_t id, int columns, int rows = 1);
    Base::Json StoreRawBmpBytes(const Base::Bytes& data, int columns, int rows);

    std::string directory_;
    std::shared_ptr<const SimsEngine::Content::ObjectRegistry> registry_;
    // Keyed by file and chunk id. The value holds the file so that its address is not reused.
    std::map<std::pair<const SimsEngine::Formats::IffFile*, std::uint16_t>, std::pair<FilePointer, Base::Json>> stored_;
    std::map<std::string, Base::Json> storedCustom_;
    bool uiGraphicsInitialized_ = false;
    std::optional<std::string> uiGraphicsRoot_;
    std::shared_ptr<SimsEngine::Formats::FarArchive> uiGraphicsFar_;
    std::optional<std::map<std::uint16_t, std::string>> uiGraphicsTable_;
};

}  // namespace SimsSimulation
