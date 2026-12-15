#pragma once

#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Base/Collections.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Content/CharacterSearchPath.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/CharacterData.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"

namespace SimsSimulation {

// The animation catalog of the game: every BCF/CMX animation as a clip, plus the tables that map a (source, index)
// pair of the global file to a clip name. The C# keeps weak per-registry caches; the C++ keeps only the ones keyed
// by the contents of the search paths, which give the same results.
struct AvatarAnimations {
    using ClipPointer = std::shared_ptr<const SimsEngine::Simulation::AvatarAnimationClip>;
    using Catalog = Base::Dictionary<std::string, ClipPointer, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual>;
    using CatalogPointer = std::shared_ptr<const Catalog>;
    using CurveFiles = Base::Dictionary<std::string, std::vector<SimsEngine::Content::CharacterFile>,
                                        Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual>;

    struct ParsedCharacterFile {
        SimsEngine::Content::CharacterSearchPath::Pointer Path;
        SimsEngine::Content::CharacterFile File;
        SimsEngine::Formats::CharacterData Data;
    };

    class SharedCharacterIndex {
    public:
        SimsEngine::Content::CharacterSearchPath::Pointer Skins;
        SimsEngine::Content::CharacterSearchPath::Pointer Animation;
        std::vector<ParsedCharacterFile> ParsedFiles;
        std::shared_ptr<const CurveFiles> Curves;
        // Animation name (ignoring case) to every animation of that name, in file order.
        Base::Dictionary<std::string, std::vector<const SimsEngine::Formats::Animation*>, Base::OrdinalIgnoreCaseHash,
                         Base::OrdinalIgnoreCaseEqual>
            AnimationsByName;

        // The C# Lazy<CharacterSearchPath>.
        SimsEngine::Content::CharacterSearchPath::Pointer Textures() const;
        std::function<SimsEngine::Content::CharacterSearchPath::Pointer()> MakeTextures;

    private:
        mutable std::once_flag texturesOnce_;
        mutable SimsEngine::Content::CharacterSearchPath::Pointer textures_;
    };

    using IndexPointer = std::shared_ptr<const SharedCharacterIndex>;

    static IndexPointer GetSharedIndex(const std::string& gameRoot, const SimsEngine::Content::ObjectRegistry* registry);

    static std::pair<ClipPointer, ClipPointer> FindAdultWalkClips(const std::string& gameRoot,
                                                                 const SimsEngine::Content::ObjectRegistry* registry);

    static void Populate(SimsEngine::Simulation::SimulationWorld& world, const SimsEngine::Formats::IffFile* global,
                         const std::string& gameRoot, const std::optional<std::string>& userData = std::nullopt,
                         const SimsEngine::Content::ObjectRegistry* registry = nullptr);

    static bool DispatchTimeProperty(SimsEngine::Simulation::XPerson* person,
                                     SimsEngine::Simulation::AvatarAnimationPlayback& playback,
                                     const SimsEngine::Simulation::AvatarAnimationSoundEvent& prop);

    static std::pair<std::vector<SimsEngine::Simulation::AvatarAnimationEvent>,
                     std::vector<SimsEngine::Simulation::AvatarAnimationSoundEvent>>
    ExtractAnimationEvents(const SimsEngine::Formats::Animation& animation);

    static CatalogPointer ReadCatalog(const std::string& gameRoot, const SimsEngine::Content::ObjectRegistry* registry);
};

}  // namespace SimsSimulation
