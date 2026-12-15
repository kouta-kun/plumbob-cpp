#pragma once

// ObjectCatalog.cs. This header grows as the catalog pages are ported; so far it holds the object rendering used for
// speech icons and wall-object art.
#include <optional>
#include <tuple>

#include "Base/Memory.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"

namespace SimsSimulation {

struct ObjectCatalog {
    using Image = std::tuple<int, int, Base::Bytes>;  // (Width, Height, Rgba or Canvas)

    static std::optional<Image> GenerateProductSpeechIcon(const SimsEngine::Content::ObjectEntry& item, int size = 16);
    static Image FitSpeechImage(int width, int height, const Base::Bytes& rgba, int size);
    static std::optional<Base::Bytes> RenderedIcon(const SimsEngine::Content::ObjectEntry& item);
    static std::optional<Base::Bytes> RenderedDialogPreview(const SimsEngine::Content::ObjectEntry& item);
    static std::optional<Image> RenderWallObject(const SimsEngine::Content::ObjectEntry& item);
};

}  // namespace SimsSimulation
