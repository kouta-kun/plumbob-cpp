#pragma once

#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Base/Collections.hpp"
#include "Base/File.hpp"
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
    using CurveFiles = Base::Dictionary<std::string, std::vector<const SimsEngine::Content::CharacterFile*>,
                                        Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual>;

    struct ParsedCharacterFile {
        SimsEngine::Content::CharacterSearchPath::Pointer Path;
        const SimsEngine::Content::CharacterFile* File;  // in Path's files, which Path keeps alive
        // Skeletons and appearances only. The animations are dropped after indexing (they were about half of the
        // parsed data) and parsed again by LoadFile when one is needed.
        SimsEngine::Formats::CharacterData Data;
        std::size_t AnimationCount = 0;
    };

    struct AnimationRef {
        std::size_t File;   // position in ParsedFiles
        std::size_t Index;  // position in that file's animations
        std::uint32_t Record = 0;  // of its clip in the animation index, plus 1; 0 for none
    };

    class SharedCharacterIndex {
    public:
        SimsEngine::Content::CharacterSearchPath::Pointer Skins;
        SimsEngine::Content::CharacterSearchPath::Pointer Animation;
        std::vector<ParsedCharacterFile> ParsedFiles;
        std::shared_ptr<const CurveFiles> Curves;
        // Animation name (ignoring case) to every animation of that name, in file order.
        Base::Dictionary<std::string, std::vector<AnimationRef>, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual>
            AnimationsByName;

        // The whole of one file, animations included, parsed from disk again. Files that are still held by a caller
        // are shared, not parsed twice. Null when the file cannot be read.
        std::shared_ptr<const SimsEngine::Formats::CharacterData> LoadFile(std::size_t file) const;

        // The C# Lazy<CharacterSearchPath>.
        // Built on first use from the caller's registry (the index outlives the registry it was made with).
        SimsEngine::Content::CharacterSearchPath::Pointer Textures(const SimsEngine::Content::ObjectRegistry* registry) const;
        std::string GameRoot;
        // The animation index this was read from (null when the files were scanned) and where its clip records start.
        std::unique_ptr<const Base::FileHandle> IndexFile;
        std::int64_t IndexRecords = 0;

    private:
        mutable std::mutex loadedLock_;
        mutable std::unordered_map<std::size_t, std::weak_ptr<const SimsEngine::Formats::CharacterData>> loaded_;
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
    // The same, but the per-object tables (custom walks, object animations) fill one object at a time when first asked for.
    // The world keeps the registry alive for that.
    static void Populate(SimsEngine::Simulation::SimulationWorld& world, const SimsEngine::Formats::IffFile* global,
                         const std::string& gameRoot, const std::optional<std::string>& userData,
                         std::shared_ptr<const SimsEngine::Content::ObjectRegistry> registry);
    static void PopulateCore(SimsEngine::Simulation::SimulationWorld& world, const SimsEngine::Formats::IffFile* global,
                             const std::string& gameRoot, const std::optional<std::string>& userData,
                             const SimsEngine::Content::ObjectRegistry* registry,
                             std::shared_ptr<const SimsEngine::Content::ObjectRegistry> lazyRegistry);

    static bool DispatchTimeProperty(SimsEngine::Simulation::XPerson* person,
                                     SimsEngine::Simulation::AvatarAnimationPlayback& playback,
                                     const SimsEngine::Simulation::AvatarAnimationSoundEvent& prop);

    static std::pair<std::vector<SimsEngine::Simulation::AvatarAnimationEvent>,
                     std::vector<SimsEngine::Simulation::AvatarAnimationSoundEvent>>
    ExtractAnimationEvents(const SimsEngine::Formats::Animation& animation);

    // The animation index of the installed files (ps2/make_iso.py puts it on the disc as <game>/animations.idx, so
    // that neither start-up nor the first use of a clip there parses animation files; no C# counterpart). An index made
    // for another set of files is ignored.
    static constexpr const char* IndexName = "animations.idx";
    static Base::Bytes Index(const std::string& gameRoot, const SimsEngine::Content::ObjectRegistry* registry);

    static CatalogPointer ReadCatalog(const std::string& gameRoot, const SimsEngine::Content::ObjectRegistry* registry);
};

}  // namespace SimsSimulation
