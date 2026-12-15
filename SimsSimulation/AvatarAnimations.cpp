#include "SimsSimulation/AvatarAnimations.hpp"

#include <climits>
#include <map>
#include <set>
#include <tuple>

#include "Base/File.hpp"
#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "Base/Sha256.hpp"
#include "Base/Sort.hpp"
#include "SimsEngine/Formats/AnimationCurves.hpp"
#include "SimsEngine/Formats/StringTable.hpp"

namespace SimsSimulation {

using namespace SimsEngine;
using namespace SimsEngine::Simulation;
using Content::CharacterFile;
using Content::CharacterSearchPath;
using Formats::Animation;
using Formats::CharacterData;
using Formats::ResourceType;

namespace {

std::mutex CacheLock;
std::map<std::string, AvatarAnimations::IndexPointer> SharedIndicesByKey;
std::map<std::string, AvatarAnimations::CatalogPointer> CachedCatalogsByKey;

std::string BuildSearchPathCacheKey(const std::string& gameRoot, const CharacterSearchPath& skins,
                                    const CharacterSearchPath& animationPath) {
    Base::Sha256 hasher;
    const auto feed = [&](const std::string& value) {
        hasher.Append(std::string_view(value));
        hasher.Append(std::string_view("\0", 1));
    };
    feed(Base::GetFullPath(gameRoot));
    feed(std::to_string(skins.Files().size()));
    for (const auto& file : skins.Files()) {
        feed(file.Source);
        feed(file.Name);
    }
    feed(std::to_string(animationPath.Files().size()));
    for (const auto& file : animationPath.Files()) {
        feed(file.Source);
        feed(file.Name);
    }
    return Base::Sha256::ToHex(hasher.Finish());
}

bool IsAnimationExtension(const std::string& extension, const char* wanted) {
    return Base::EqualsOrdinalIgnoreCase(extension, wanted);
}

std::string LowerAscii(std::string text) {
    for (auto& c : text)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return text;
}

// bool.TryParse: white space around the word is allowed.
bool ParsesAsTrue(const std::optional<std::string>& text) {
    if (!text) return false;
    return Base::EqualsOrdinalIgnoreCase(Base::Trim(*text), "true");
}

int ToIntSaturating(float value) {
    if (value >= 2147483648.0f) return INT_MAX;
    if (value <= -2147483648.0f) return INT_MIN;
    if (value != value) return 0;
    return static_cast<int>(value);
}

}  // namespace

CharacterSearchPath::Pointer AvatarAnimations::SharedCharacterIndex::Textures() const {
    std::call_once(texturesOnce_, [this] { textures_ = MakeTextures(); });
    return textures_;
}

namespace {

using CurveKey = std::tuple<std::string, std::string, int, int>;

// The C# ConcurrentDictionary of decoded curve files, shared by every clip of one catalog.
struct DecodedCurves {
    std::mutex Lock;
    std::map<CurveKey, std::shared_ptr<const Formats::AnimationCurves>> Items;
};

RootMotion ReadStandardRootMotionSamples(int rootFrameCount, int rootFirstFrame, int translationCount, int rotationCount,
                                         const std::string& curveName, const AvatarAnimations::CurveFiles& curveFiles,
                                         DecodedCurves& decodedCurves) {
    // CFP/BCF root translations are Y-up (X lateral, Y vertical, Z forward).
    constexpr float LotUnitsPerSkillUnit = 16.0f / 3.0f;
    RootMotion result;
    result.Samples = std::make_shared<const std::vector<Base::Vector3>>();
    if (rootFrameCount <= 0 || rootFirstFrame < 0) return result;
    std::vector<CharacterFile> candidates;
    if (!curveFiles.TryGetValue(curveName + ".cfp", candidates)) return result;
    for (const auto& candidate : candidates) {
        try {
            const CurveKey key{candidate.Source, candidate.Name, translationCount, rotationCount};
            std::shared_ptr<const Formats::AnimationCurves> curves;
            {
                std::lock_guard guard(decodedCurves.Lock);
                auto found = decodedCurves.Items.find(key);
                if (found == decodedCurves.Items.end()) {
                    auto decoded = std::make_shared<const Formats::AnimationCurves>(Formats::AnimationCurveFile::Read(
                        candidate.Read(), candidate.Source + ":" + candidate.Name, translationCount, rotationCount));
                    found = decodedCurves.Items.emplace(key, std::move(decoded)).first;
                }
                curves = found->second;
            }
            const long long first = static_cast<long long>(rootFirstFrame) * 3;
            const long long end = first + static_cast<long long>(rootFrameCount) * 3;
            if (first < 0 || end > static_cast<long long>(curves->Translations.size())) {
                result.Offset = {};
                result.Samples = std::make_shared<const std::vector<Base::Vector3>>();
                return result;
            }
            std::vector<Base::Vector3> samples(static_cast<std::size_t>(rootFrameCount));
            Base::Vector3 offsetValue;
            for (std::size_t frame = 0; frame < samples.size(); frame++) {
                const std::size_t at = static_cast<std::size_t>(first) + frame * 3;
                const Base::Vector3 translation(curves->Translations[at], curves->Translations[at + 1],
                                                curves->Translations[at + 2]);
                if (frame == samples.size() - 1) offsetValue = translation;
                samples[frame] = Base::Vector3(translation.X, translation.Y, translation.Z) * LotUnitsPerSkillUnit;
            }
            result.Offset = offsetValue;
            result.Samples = std::make_shared<const std::vector<Base::Vector3>>(std::move(samples));
            return result;
        } catch (const Formats::ResourceFormatException&) {
        }
    }
    result.Offset = {};
    result.Samples = std::make_shared<const std::vector<Base::Vector3>>();
    return result;
}

std::optional<AvatarAnimationMarker> FindLocomotionMarker(const Animation& animation, const std::string& markerValue) {
    if (const auto tag = animation.FindTagTime("anchor", markerValue))
        return AvatarAnimationMarker{static_cast<float>(tag->first) / animation.Floats.at(0), tag->second};
    return AvatarAnimationMarker{-1.0f / animation.Floats.at(0), ""};
}

const Formats::Motion* FindRoot(const Animation& animation) {
    for (const auto& item : animation.Motions)
        if (Base::EqualsOrdinalIgnoreCase(item.Name, "ROOT")) return &item;
    return nullptr;
}

bool HasRootMotionCandidate(const Animation& animation, const AvatarAnimations::CurveFiles& curveFiles) {
    if (const auto* root = FindRoot(animation))
        return root->FrameCount > 0 && root->Integers.at(2) >= 0 && curveFiles.ContainsKey(animation.CurveName + ".cfp");
    return false;
}

AvatarAnimations::IndexPointer BuildSharedIndex(const std::string& gameRoot, const Content::ObjectRegistry* registry,
                                                bool tolerateUnreadable) {
    auto skins = CharacterSearchPath::Skins(gameRoot, registry);
    auto animationPath = CharacterSearchPath::Animation(gameRoot, registry);
    std::string cacheKey;
    if (tolerateUnreadable) {
        cacheKey = BuildSearchPathCacheKey(gameRoot, *skins, *animationPath);
        std::lock_guard guard(CacheLock);
        const auto found = SharedIndicesByKey.find(cacheKey);
        if (found != SharedIndicesByKey.end()) return found->second;
    }
    auto index = std::make_shared<AvatarAnimations::SharedCharacterIndex>();
    index->Skins = skins;
    index->Animation = animationPath;
    index->MakeTextures = [gameRoot, registry] { return CharacterSearchPath::Textures(gameRoot, registry); };

    std::set<std::pair<std::string, std::string>> seenFiles;
    std::vector<std::pair<CharacterSearchPath::Pointer, const CharacterFile*>> pending;
    for (const auto* path : {&skins, &animationPath}) {
        for (const auto& file : (*path)->Files()) {
            const auto extension = file.Extension();
            if (!IsAnimationExtension(extension, ".bcf") && !IsAnimationExtension(extension, ".cmx")) continue;
            if (!seenFiles.insert({file.Source, file.Name}).second) continue;
            pending.emplace_back(*path, &file);
        }
    }
    for (const auto& [path, file] : pending) {
        try {
            const auto bytes = file->Read();
            const std::string source = file->Source + ":" + file->Name;
            auto data = IsAnimationExtension(file->Extension(), ".cmx") ? CharacterData::ReadText(bytes, source)
                                                                         : CharacterData::ReadBinary(bytes, source);
            index->ParsedFiles.push_back({path, *file, std::move(data)});
        } catch (const Formats::ResourceFormatException&) {
            if (!tolerateUnreadable) throw;
        } catch (const Base::InvalidDataException&) {
            if (!tolerateUnreadable) throw;
        } catch (const Base::ArgumentException&) {
            if (!tolerateUnreadable) throw;
        }
    }
    for (const auto& parsed : index->ParsedFiles) {
        for (const auto& animation : parsed.Data.Animations) {
            std::vector<const Animation*> list;
            if (!index->AnimationsByName.TryGetValue(animation.Name, list)) list.reserve(1);
            list.push_back(&animation);
            index->AnimationsByName.Set(animation.Name, std::move(list));
        }
    }
    std::set<std::pair<std::string, std::string>> seenCurves;
    auto curves = std::make_shared<AvatarAnimations::CurveFiles>();
    for (const auto* path : {&skins, &animationPath}) {
        for (const auto& file : (*path)->Files()) {
            if (!IsAnimationExtension(file.Extension(), ".cfp")) continue;
            if (!seenCurves.insert({file.Source, file.Name}).second) continue;
            std::vector<CharacterFile> list;
            curves->TryGetValue(file.Name, list);
            list.push_back(file);
            curves->Set(file.Name, std::move(list));
        }
    }
    index->Curves = std::move(curves);
    if (tolerateUnreadable) {
        std::lock_guard guard(CacheLock);
        SharedIndicesByKey.emplace(cacheKey, index);
    }
    return index;
}

}  // namespace

AvatarAnimations::IndexPointer AvatarAnimations::GetSharedIndex(const std::string& gameRoot,
                                                               const Content::ObjectRegistry* registry) {
    return BuildSharedIndex(gameRoot, registry, registry != nullptr);
}

std::pair<std::vector<AvatarAnimationEvent>, std::vector<AvatarAnimationSoundEvent>>
AvatarAnimations::ExtractAnimationEvents(const Animation& animation) {
    const int durationLimit = animation.Floats.at(0) > 0.0f ? ToIntSaturating(animation.Floats[0]) : INT_MAX;
    std::vector<AvatarAnimationEvent> events;
    std::vector<AvatarAnimationSoundEvent> sounds;
    const auto isSoundName = [](const std::string& name) {
        for (const char* wanted : {"sound", "selectedsound", "deselectedsound", "footstep", "interruptable", "interruptible",
                                   "lefthand", "righthand", "censor", "dress", "undress", "anchor"})
            if (Base::EqualsOrdinalIgnoreCase(name, wanted)) return true;
        return false;
    };
    for (const auto& motion : animation.Motions) {
        for (const auto& item : motion.Events) {
            const int timeMs = item.Time;
            if (timeMs < 0 || timeMs > durationLimit) continue;
            std::optional<std::string> packAudio, packCue, packResource, packAudioLoop, packAudioStop;
            for (const auto& property : item.Properties) {
                const std::string& name = property.Name;
                if (Base::EqualsOrdinalIgnoreCase(name, "xevt")) {
                    const auto value = Base::TryParseInt32(property.Value);
                    if (value && *value >= -32768 && *value <= 32767)
                        events.push_back({timeMs, static_cast<std::int16_t>(*value)});
                } else if (Base::EqualsOrdinalIgnoreCase(name, "discontinuity")) {
                    sounds.push_back({timeMs, "", "discontinuity", std::string(Base::Trim(property.Value)), false, false,
                                      motion.Name});
                } else if (isSoundName(name)) {
                    const std::string cue(Base::Trim(property.Value));
                    if (!cue.empty()) sounds.push_back({timeMs, "", LowerAscii(name), cue, false, false, motion.Name});
                } else if (Base::EqualsOrdinalIgnoreCase(name, "packaudio")) {
                    packAudio = property.Value;
                } else if (Base::EqualsOrdinalIgnoreCase(name, "packcue")) {
                    packCue = property.Value;
                } else if (Base::EqualsOrdinalIgnoreCase(name, "packresource")) {
                    packResource = property.Value;
                } else if (Base::EqualsOrdinalIgnoreCase(name, "packaudioloop")) {
                    packAudioLoop = property.Value;
                } else if (Base::EqualsOrdinalIgnoreCase(name, "packaudiostop")) {
                    packAudioStop = property.Value;
                }
            }
            if (packAudio && packCue)
                sounds.push_back({timeMs, *packAudio, packResource.value_or(""), *packCue, ParsesAsTrue(packAudioLoop),
                                  ParsesAsTrue(packAudioStop), ""});
        }
    }
    // List.Sort is unstable, so the sort must be the .NET one.
    Base::DotNetSort(std::span<AvatarAnimationEvent>(events),
                     [](const AvatarAnimationEvent& a, const AvatarAnimationEvent& b) {
                         return a.TimeMilliseconds < b.TimeMilliseconds ? -1 : a.TimeMilliseconds > b.TimeMilliseconds ? 1 : 0;
                     });
    Base::DotNetSort(std::span<AvatarAnimationSoundEvent>(sounds),
                     [](const AvatarAnimationSoundEvent& a, const AvatarAnimationSoundEvent& b) {
                         return a.TimeMilliseconds < b.TimeMilliseconds ? -1 : a.TimeMilliseconds > b.TimeMilliseconds ? 1 : 0;
                     });
    return {std::move(events), std::move(sounds)};
}

AvatarAnimations::CatalogPointer AvatarAnimations::ReadCatalog(const std::string& gameRoot,
                                                              const Content::ObjectRegistry* registry) {
    const auto shared = GetSharedIndex(gameRoot, registry);
    std::string cacheKey;
    if (registry) {
        cacheKey = BuildSearchPathCacheKey(gameRoot, *shared->Skins, *shared->Animation);
        std::lock_guard guard(CacheLock);
        const auto found = CachedCatalogsByKey.find(cacheKey);
        if (found != CachedCatalogsByKey.end()) return found->second;
    }
    const auto decodedCurves = std::make_shared<DecodedCurves>();
    const auto curveFiles = shared->Curves;
    auto result = std::make_shared<Catalog>();
    Base::HashSet<std::string, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual> seenNames;
    std::vector<const Animation*> work;
    for (const auto& parsed : shared->ParsedFiles)
        for (const auto& animation : parsed.Data.Animations)
            if (seenNames.Add(animation.Name)) work.push_back(&animation);
    for (const Animation* animation : work) {
        const int frameCount = animation->PlaybackFrameCount();
        auto [events, sounds] = ExtractAnimationEvents(*animation);
        // BCF/CMX animation headers store duration (ms) in Floats[0] and translation distance in Floats[1].
        std::shared_ptr<LazyRootMotion> lazy;
        if (HasRootMotionCandidate(*animation, *curveFiles)) {
            const auto* root = FindRoot(*animation);
            const int rootFrames = root->FrameCount;
            const int rootFirst = root->Integers.at(2);
            const int translations = animation->TranslationCount;
            const int rotations = animation->RotationCount;
            const std::string curveName = animation->CurveName;
            lazy = std::make_shared<LazyRootMotion>([=] {
                return ReadStandardRootMotionSamples(rootFrames, rootFirst, translations, rotations, curveName, *curveFiles,
                                                     *decodedCurves);
            });
        }
        auto markerOne = FindLocomotionMarker(*animation, "1");
        auto markerTwo = FindLocomotionMarker(*animation, "2");
        RootMotionSamples samples = lazy ? nullptr : std::make_shared<const std::vector<Base::Vector3>>();
        result->Set(animation->Name, std::make_shared<const AvatarAnimationClip>(
            animation->Name, frameCount, std::move(events), std::optional<std::vector<AvatarAnimationSoundEvent>>(std::move(sounds)),
            animation->Floats.at(1), Base::Vector3{}, std::move(samples), animation->Floats[0], std::move(markerOne),
            std::move(markerTwo), std::move(lazy)));
    }
    if (registry) {
        std::lock_guard guard(CacheLock);
        CachedCatalogsByKey.emplace(cacheKey, result);
    }
    return result;
}

std::pair<AvatarAnimations::ClipPointer, AvatarAnimations::ClipPointer> AvatarAnimations::FindAdultWalkClips(
    const std::string& gameRoot, const Content::ObjectRegistry* registry) {
    const auto catalog = ReadCatalog(gameRoot, registry);
    const auto lookupTableWalk = [&](const Formats::IffFile& global, std::uint16_t tableId, int standardIndex = 20) -> ClipPointer {
        const auto* chunk = global.Find(ResourceType::Str, tableId);
        if (!chunk) return nullptr;
        const auto names = Formats::StringTable::Read(global, *chunk).ForLanguage(1);
        if (standardIndex >= 0 && static_cast<std::size_t>(standardIndex) < names.size()) {
            const std::string name(Base::Trim(names[static_cast<std::size_t>(standardIndex)]));
            ClipPointer clip;
            if (!name.empty() && catalog->TryGetValue(name, clip) && clip->FrameCount > 1) return clip;
        }
        return nullptr;
    };
    std::optional<Formats::IffFile> globalIff;
    try {
        const auto gameData = Content::ObjectRegistry::Resolve(gameRoot, "GameData");
        if (gameData && Base::Directory::Exists(*gameData)) {
            std::optional<std::string> globalDir;
            for (const auto& p : Base::Directory::EnumerateDirectories(*gameData))
                if (Base::EqualsOrdinalIgnoreCase(Base::Path::GetFileName(p), "Global")) {
                    globalDir = p;
                    break;
                }
            std::optional<std::string> path;
            if (globalDir && Base::Directory::Exists(*globalDir))
                for (const auto& p : Base::Directory::EnumerateFiles(*globalDir))
                    if (Base::EqualsOrdinalIgnoreCase(Base::Path::GetFileName(p), "Global.iff")) {
                        path = p;
                        break;
                    }
            if (path) globalIff = Formats::IffFile::Open(*path);
        }
    } catch (...) {
        globalIff.reset();
    }
    ClipPointer male, female;
    if (globalIff) {
        const auto def = lookupTableWalk(*globalIff, 150);
        male = lookupTableWalk(*globalIff, 152);
        if (!male) male = def;
        female = lookupTableWalk(*globalIff, 153);
        if (!female) female = def;
    }
    if (!male || !female) {
        ClipPointer fallback;
        for (const char* name : {"a2o-walk", "a2o-walk-loop", "a2o-walk-fast", "f2o-walk", "m2o-walk"}) {
            ClipPointer clip;
            if (catalog->TryGetValue(name, clip) && clip->FrameCount > 1) {
                fallback = clip;
                break;
            }
        }
        if (!male) male = fallback;
        if (!female) female = fallback;
    }
    return {male, female};
}

bool AvatarAnimations::DispatchTimeProperty(XPerson* person, AvatarAnimationPlayback& playback,
                                            const AvatarAnimationSoundEvent& prop) {
    return SimulationWorld::ApplyAnimationTimeProperty(person, playback, prop);
}

void AvatarAnimations::Populate(SimulationWorld& world, const Formats::IffFile* global, const std::string& gameRoot,
                                const std::optional<std::string>&, const Content::ObjectRegistry* registry) {
    if (!global) return;
    const auto catalog = ReadCatalog(gameRoot, registry);
    const auto tableNames = [&](std::uint16_t tableId) -> std::optional<std::vector<std::string>> {
        const auto* chunk = global->Find(ResourceType::Str, tableId);
        if (!chunk) return std::nullopt;
        return Formats::StringTable::Read(*global, *chunk).ForLanguage(1);
    };
    const auto lookup = [&](const std::string& name) -> ClipPointer {
        ClipPointer clip;
        return catalog->TryGetValue(name, clip) ? clip : nullptr;
    };
    const auto addTable = [&](std::uint8_t source, bool child, std::uint16_t tableId) {
        const auto names = tableNames(tableId);
        if (!names) return;
        for (std::size_t index = 0; index < names->size(); index++)
            if (const auto clip = lookup(std::string(Base::Trim((*names)[index]))))
                world.AvatarAnimationTable.Set(AvatarAnimationKey{source, child, static_cast<int>(index)}, clip);
    };
    const auto addStandardWalkFallbackTable = [&](std::uint16_t tableId) {
        const auto names = tableNames(tableId);
        if (!names) return;
        for (std::size_t index = 0; index < names->size(); index++) {
            const std::string name(Base::Trim((*names)[index]));
            if (!name.empty())
                if (const auto clip = lookup(name))
                    world.StandardWalkFallbackAnimationTable.Set(StandardWalkAnimationKey{tableId, static_cast<int>(index)}, clip);
        }
    };
    const auto addReachTable = [&](bool child, std::uint16_t tableId) {
        const auto names = tableNames(tableId);
        if (!names) return;
        for (std::size_t index = 0; index < names->size(); index++) {
            const std::string name(Base::Trim((*names)[index]));
            if (!name.empty())
                if (const auto clip = lookup(name)) world.ReachAvatarAnimationTable.Set(ReachAnimationKey{child, static_cast<int>(index)}, clip);
        }
    };
    addTable(1, false, 128);
    addTable(2, false, 130);
    addTable(3, false, 156);
    addTable(3, true, 157);
    for (const std::uint16_t id : {150, 151, 152, 153, 158, 159, 160}) addStandardWalkFallbackTable(id);
    addReachTable(false, 154);
    addReachTable(true, 155);
    if (registry) {
        // Selectors are read straight from each entry's file; the C# caches them per file and registry.
        for (const auto& entry : registry->Entries()) {
            if (const auto* walk = entry->File->Find(ResourceType::Str, 150)) {
                const auto names = Formats::StringTable::Read(*entry->File, *walk).ForLanguage(1);
                for (std::size_t standardIndex = 0; standardIndex < names.size(); standardIndex++) {
                    const std::string name(Base::Trim(names[standardIndex]));
                    if (name.empty()) continue;
                    // Every entry is read before any is applied in C#, but the dictionary only overwrites, so order is equal.
                    if (const auto clip = lookup(name))
                        world.CustomWalkAvatarAnimationTable.Set(CustomWalkAnimationKey{entry->Guid(), static_cast<int>(standardIndex)}, clip);
                }
            }
            const int guidKey = static_cast<int>(entry->Guid());
            for (const std::uint16_t tableId : {129, 130, 131, 132}) {
                const auto* chunk = entry->File->Find(ResourceType::Str, tableId);
                if (!chunk) continue;
                const auto names = Formats::StringTable::Read(*entry->File, *chunk).ForLanguage(1);
                for (std::size_t index = 0; index < names.size(); index++) {
                    const std::string name(Base::Trim(names[index]));
                    if (name.empty()) continue;
                    if (const auto clip = lookup(name))
                        world.ObjectAvatarAnimationTable.Set(ObjectAnimationKey{guidKey, tableId, static_cast<int>(index)}, clip);
                }
            }
        }
    }
}

}  // namespace SimsSimulation
