#pragma once

// Packs.cs: so far the parts of GameContent that read the installed game. Mod packs are not ported.
#include <memory>
#include <optional>
#include <string>

#include "Base/Memory.hpp"
#include "SimsEngine/Formats/FarArchive.hpp"
#include "SimsSDL/Core/InstalledGameLanguage.hpp"

namespace SimsSDL {

struct PackContentPaths {
    // Forward slashes, lower case; throws ContentError for a path that could leave its root.
    static std::string ResourceKey(const std::string& path);
};

class GameContent {
public:
    explicit GameContent(const std::string& root);

    const std::string& Root() const { return root_; }
    const InstalledGameLanguage& Language() const { return language_; }
    const SimsEngine::Formats::FarArchive& UI() const { return *ui_; }

    // A loose file under the root (in any case), else for "UIGraphics/..." an entry of UIGraphics.far.
    // Throws ContentError when there is neither.
    Base::Bytes Read(const std::string& path) const;

private:
    std::optional<std::string> DiskPath(const std::string& resourcePath) const;

    std::string root_;
    InstalledGameLanguage language_;
    std::shared_ptr<SimsEngine::Formats::FarArchive> ui_;
};

}  // namespace SimsSDL
