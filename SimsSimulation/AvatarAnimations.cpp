#include "SimsSimulation/AvatarAnimations.hpp"
#include "Base/MemMark.hpp"

#include <climits>
#include <map>
#include <set>
#include <tuple>

#include "Base/File.hpp"
#include "Base/IndexStream.hpp"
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
        feed(file.Source());
        feed(file.Name());
    }
    feed(std::to_string(animationPath.Files().size()));
    for (const auto& file : animationPath.Files()) {
        feed(file.Source());
        feed(file.Name());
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

CharacterSearchPath::Pointer AvatarAnimations::SharedCharacterIndex::Textures(const Content::ObjectRegistry* registry) const {
    std::call_once(texturesOnce_, [this, registry] { textures_ = CharacterSearchPath::Textures(GameRoot, registry); });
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
    std::vector<const CharacterFile*> candidates;
    if (!curveFiles.TryGetValue(curveName + ".cfp", candidates)) return result;
    for (const auto* candidate : candidates) {
        try {
            const CurveKey key{candidate->Source(), candidate->Name(), translationCount, rotationCount};
            std::shared_ptr<const Formats::AnimationCurves> curves;
            {
                std::lock_guard guard(decodedCurves.Lock);
                auto found = decodedCurves.Items.find(key);
                if (found == decodedCurves.Items.end()) {
                    auto decoded = std::make_shared<const Formats::AnimationCurves>(Formats::AnimationCurveFile::Read(
                        candidate->Read(), candidate->Source() + ":" + candidate->Name(), translationCount, rotationCount));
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

// What a clip is made of: the animation index keeps these, so that a clip needs no animation file.
struct ClipParts {
    struct Root {
        int Frames, First, Translations, Rotations;
        std::string CurveName;
    };
    std::string Name;
    int FrameCount = 0;
    std::vector<AvatarAnimationEvent> Events;
    std::vector<AvatarAnimationSoundEvent> Sounds;
    float Distance = 0, Duration = 0;
    std::optional<AvatarAnimationMarker> MarkerOne, MarkerTwo;
    std::optional<Root> Motion;  // root motion, when the animation has any; its curve file may still be missing
};

ClipParts DescribeClip(const Animation& animation) {
    ClipParts parts;
    parts.Name = animation.Name;
    parts.FrameCount = animation.PlaybackFrameCount();
    auto [events, sounds] = AvatarAnimations::ExtractAnimationEvents(animation);
    parts.Events = std::move(events);
    parts.Sounds = std::move(sounds);
    if (const auto* root = FindRoot(animation); root && root->FrameCount > 0 && root->Integers.at(2) >= 0)
        parts.Motion = ClipParts::Root{root->FrameCount, root->Integers.at(2), animation.TranslationCount,
                                       animation.RotationCount, animation.CurveName};
    parts.MarkerOne = FindLocomotionMarker(animation, "1");
    parts.MarkerTwo = FindLocomotionMarker(animation, "2");
    // BCF/CMX animation headers store duration (ms) in Floats[0] and translation distance in Floats[1].
    parts.Distance = animation.Floats.at(1);
    parts.Duration = animation.Floats[0];
    return parts;
}

AvatarAnimations::ClipPointer MakeClip(ClipParts parts, const std::shared_ptr<const AvatarAnimations::CurveFiles>& curveFiles,
                                      const std::shared_ptr<DecodedCurves>& decodedCurves) {
    std::shared_ptr<LazyRootMotion> lazy;
    if (parts.Motion && curveFiles->ContainsKey(parts.Motion->CurveName + ".cfp")) {
        lazy = std::make_shared<LazyRootMotion>([root = std::move(*parts.Motion), curveFiles, decodedCurves] {
            return ReadStandardRootMotionSamples(root.Frames, root.First, root.Translations, root.Rotations, root.CurveName,
                                                 *curveFiles, *decodedCurves);
        });
    }
    RootMotionSamples samples = lazy ? nullptr : std::make_shared<const std::vector<Base::Vector3>>();
    return std::make_shared<const AvatarAnimationClip>(
        parts.Name, parts.FrameCount, std::move(parts.Events),
        std::optional<std::vector<AvatarAnimationSoundEvent>>(std::move(parts.Sounds)), parts.Distance, Base::Vector3{},
        std::move(samples), parts.Duration, std::move(parts.MarkerOne), std::move(parts.MarkerTwo), std::move(lazy));
}

constexpr std::uint32_t IndexMagic = 0x494e4153;  // "SANI"
constexpr std::uint32_t IndexVersion = 1;

void WriteClip(Base::IndexWriter& out, const ClipParts& parts) {
    out.Text(parts.Name);
    out.U32(static_cast<std::uint32_t>(parts.FrameCount));
    out.F32(parts.Distance);
    out.F32(parts.Duration);
    out.U32(static_cast<std::uint32_t>(parts.Events.size()));
    for (const auto& event : parts.Events) {
        out.U32(static_cast<std::uint32_t>(event.TimeMilliseconds));
        out.U16(static_cast<std::uint16_t>(event.Value));
    }
    out.U32(static_cast<std::uint32_t>(parts.Sounds.size()));
    for (const auto& sound : parts.Sounds) {
        out.U32(static_cast<std::uint32_t>(sound.TimeMilliseconds));
        out.U8(static_cast<std::uint8_t>((sound.Loop ? 1 : 0) | (sound.Stop ? 2 : 0)));
        for (const auto* text : {&sound.PackId, &sound.Resource, &sound.Cue, &sound.BoneName}) out.Text(*text);
    }
    for (const auto* marker : {&parts.MarkerOne, &parts.MarkerTwo}) {
        out.U8(*marker ? 1 : 0);
        if (!*marker) continue;
        out.F32((*marker)->NormalizedTime);
        out.Text((*marker)->Bone);
    }
    out.U8(parts.Motion ? 1 : 0);
    if (!parts.Motion) return;
    for (const int value : {parts.Motion->Frames, parts.Motion->First, parts.Motion->Translations, parts.Motion->Rotations})
        out.U32(static_cast<std::uint32_t>(value));
    out.Text(parts.Motion->CurveName);
}

ClipParts ReadClipParts(Base::IndexReader& in) {
    const auto Int = [&] { return static_cast<int>(in.U32()); };
    ClipParts parts;
    parts.Name = in.Text();
    parts.FrameCount = Int();
    parts.Distance = in.F32();
    parts.Duration = in.F32();
    parts.Events.resize(in.Count(6));
    for (auto& event : parts.Events) {
        event.TimeMilliseconds = Int();
        event.Value = static_cast<std::int16_t>(in.U16());
    }
    parts.Sounds.resize(in.Count(21));
    for (auto& sound : parts.Sounds) {
        sound.TimeMilliseconds = Int();
        const auto flags = in.U8();
        sound.Loop = (flags & 1) != 0;
        sound.Stop = (flags & 2) != 0;
        for (auto* text : {&sound.PackId, &sound.Resource, &sound.Cue, &sound.BoneName}) *text = in.Text();
    }
    for (auto* marker : {&parts.MarkerOne, &parts.MarkerTwo}) {
        if (in.U8() == 0) continue;
        const float time = in.F32();
        *marker = AvatarAnimationMarker{time, in.Text()};
    }
    if (in.U8() != 0) {
        const int frames = Int(), first = Int(), translations = Int(), rotations = Int();
        parts.Motion = ClipParts::Root{frames, first, translations, rotations, in.Text()};
    }
    return parts;
}

// The record at `record - 1` of the index's clip records, or null if it cannot be read.
AvatarAnimations::ClipPointer ReadClip(const AvatarAnimations::SharedCharacterIndex& index, std::uint32_t record,
                                      const std::shared_ptr<DecodedCurves>& decodedCurves) {
    if (record == 0 || !index.IndexFile) return nullptr;
    try {
        Base::IndexReader in(*index.IndexFile, index.IndexRecords + record - 1, 256);
        return MakeClip(ReadClipParts(in), index.Curves, decodedCurves);
    } catch (const Base::Exception&) {
        return nullptr;
    }
}

// Which files an index is about: their places below the game folder, names and, in archives, sizes.
std::uint64_t IndexKey(const std::string& gameRoot,
                       const std::vector<std::pair<CharacterSearchPath::Pointer, const CharacterFile*>>& files) {
    const std::string full = Base::GetFullPath(gameRoot);
    std::uint64_t hash = 14695981039346656037ull;
    const auto feed = [&](std::string_view text) {
        for (const char c : text) hash = (hash ^ static_cast<std::uint8_t>(c)) * 1099511628211ull;
        hash = (hash ^ 0) * 1099511628211ull;
    };
    for (const auto& [path, file] : files) {
        const auto source = file->Source();
        std::string_view below = source;
        for (const auto* root : {&gameRoot, &full})
            if (below.starts_with(*root)) {
                below.remove_prefix(root->size());
                break;
            }
        while (below.starts_with('/')) below.remove_prefix(1);
        feed(below);
        feed(file->Name());
        feed(std::to_string(file->Size()));
    }
    return hash;
}

CharacterData ReadCharacterFile(const CharacterFile& file, const Base::ReadOnlyMemory& bytes) {
    const std::string source = file.Source() + ":" + file.Name();
    return IsAnimationExtension(file.Extension(), ".cmx") ? CharacterData::ReadText(bytes, source)
                                                          : CharacterData::ReadBinary(bytes, source);
}

void AddName(AvatarAnimations::SharedCharacterIndex& index, const std::string& name, AvatarAnimations::AnimationRef ref) {
    std::vector<AvatarAnimations::AnimationRef> list;
    if (!index.AnimationsByName.TryGetValue(name, list)) list.reserve(1);
    list.push_back(ref);
    index.AnimationsByName.Set(name, std::move(list));
}

// Every animation file of the two search paths, once, in order.
std::vector<std::pair<CharacterSearchPath::Pointer, const CharacterFile*>> AnimationFiles(
    const CharacterSearchPath::Pointer& skins, const CharacterSearchPath::Pointer& animationPath) {
    std::set<std::pair<std::string, std::string>> seenFiles;
    std::vector<std::pair<CharacterSearchPath::Pointer, const CharacterFile*>> files;
    for (const auto* path : {&skins, &animationPath}) {
        for (const auto& file : (*path)->Files()) {
            const auto extension = file.Extension();
            if (!IsAnimationExtension(extension, ".bcf") && !IsAnimationExtension(extension, ".cmx")) continue;
            if (!seenFiles.insert({file.Source(), file.Name()}).second) continue;
            files.emplace_back(*path, &file);
        }
    }
    return files;
}

// Fills the index from <game>/animations.idx, reading no animation file. False, with nothing changed, when there is no
// index or it is not about these files.
bool ReadIndexFile(AvatarAnimations::SharedCharacterIndex& index,
                   const std::vector<std::pair<CharacterSearchPath::Pointer, const CharacterFile*>>& pending,
                   bool tolerateUnreadable) {
    const auto path = Base::Path::Combine(index.GameRoot, AvatarAnimations::IndexName);
    if (!Base::FileExists(path)) return false;
    try {
        auto handle = std::make_unique<const Base::FileHandle>(path);
        Base::IndexReader in(*handle);
        if (in.U32() != IndexMagic || in.U32() != IndexVersion || in.U64() != IndexKey(index.GameRoot, pending)) return false;
        const auto records = in.U32();
        index.ParsedFiles.reserve(pending.size());
        for (const auto& [searchPath, file] : pending) {
            if (in.U8() == 0) {
                if (tolerateUnreadable) continue;
                throw Base::InvalidDataException("unreadable file in the index");  // scanning reports it
            }
            CharacterData data;
            if (in.U8() != 0) {
                Base::Bytes bytes(in.Count());
                in.Raw(bytes);
                data = ReadCharacterFile(*file, Base::ReadOnlyMemory(std::move(bytes)));
                std::vector<Animation>().swap(data.Animations);
            }
            const std::size_t position = index.ParsedFiles.size();
            const auto count = in.Count(8);
            for (std::size_t at = 0; at < count; at++) {
                const auto name = in.Text();
                const auto record = in.U32();
                AddName(index, name, {position, at, record});
            }
            index.ParsedFiles.push_back({searchPath, file, std::move(data), count});
        }
        index.IndexRecords = records;
        index.IndexFile = std::move(handle);
        return true;
    } catch (const Base::Exception&) {
        index.ParsedFiles.clear();
        index.AnimationsByName.Clear();
        return false;
    }
}

AvatarAnimations::IndexPointer BuildSharedIndex(const std::string& gameRoot, const Content::ObjectRegistry* registry,
                                                bool tolerateUnreadable) {
    auto skins = CharacterSearchPath::Skins(gameRoot, registry);
    Base::MemMark("index: skins path");
    auto animationPath = CharacterSearchPath::Animation(gameRoot, registry);
    Base::MemMark("index: animation path");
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
    index->GameRoot = gameRoot;

    const auto pending = AnimationFiles(skins, animationPath);
    const bool indexed = ReadIndexFile(*index, pending, tolerateUnreadable);
    for (const auto& [path, file] : pending) {
        if (indexed) break;
        try {
            auto data = ReadCharacterFile(*file, file->Read());
            index->ParsedFiles.push_back({path, file, std::move(data), 0});
            // Only the names are kept; the animations of one file at a time are in memory (LoadFile parses them again).
            auto& parsed = index->ParsedFiles.back();
            const std::size_t position = index->ParsedFiles.size() - 1;
            for (std::size_t at = 0; at < parsed.Data.Animations.size(); at++)
                AddName(*index, parsed.Data.Animations[at].Name, {position, at});
            parsed.AnimationCount = parsed.Data.Animations.size();
            std::vector<Animation>().swap(parsed.Data.Animations);
        } catch (const Formats::ResourceFormatException&) {
            if (!tolerateUnreadable) throw;
        } catch (const Base::InvalidDataException&) {
            if (!tolerateUnreadable) throw;
        } catch (const Base::ArgumentException&) {
            if (!tolerateUnreadable) throw;
        }
    }
    Base::MemMark("index: parsed files (with animations)");
    Base::MemMark("index: names built, animations dropped");
    std::set<std::pair<std::string, std::string>> seenCurves;
    auto curves = std::make_shared<AvatarAnimations::CurveFiles>();
    for (const auto* path : {&skins, &animationPath}) {
        for (const auto& file : (*path)->Files()) {
            if (!IsAnimationExtension(file.Extension(), ".cfp")) continue;
            if (!seenCurves.insert({file.Source(), file.Name()}).second) continue;
            std::vector<const CharacterFile*> list;
            curves->TryGetValue(file.Name(), list);
            list.push_back(&file);
            curves->Set(file.Name(), std::move(list));
        }
    }
    index->Curves = std::move(curves);
    Base::MemMark("index: curves");
    if (tolerateUnreadable) {
        std::lock_guard guard(CacheLock);
        SharedIndicesByKey.emplace(cacheKey, index);
    }
    return index;
}

// ReadCatalog, one name at a time: a clip is made when it is first asked for, from the first animation of that name
// (in file order) whose file can be read. A few parsed files are kept, as one table names many clips of one file.
class LazyCatalog {
public:
    explicit LazyCatalog(AvatarAnimations::IndexPointer index) : index_(std::move(index)) {}

    AvatarAnimations::ClipPointer Find(const std::string& name) {
        const std::lock_guard guard(lock_);
        AvatarAnimations::ClipPointer clip;
        if (clips_.TryGetValue(name, clip)) return clip;
        const auto* refs = index_->AnimationsByName.Find(name);
        if (!refs) return nullptr;
        for (const auto& ref : *refs) {
            if ((clip = ReadClip(*index_, ref.Record, decodedCurves_))) break;
            const auto data = Load(ref.File);
            if (!data || ref.Index >= data->Animations.size()) continue;
            clip = MakeClip(DescribeClip(data->Animations[ref.Index]), index_->Curves, decodedCurves_);
            break;
        }
        clips_.Set(name, clip);
        return clip;
    }

    // Lets go of the parsed files.
    void Trim() {
        const std::lock_guard guard(lock_);
        recent_.clear();
    }

private:
    std::shared_ptr<const CharacterData> Load(std::size_t file) {
        for (const auto& [at, data] : recent_)
            if (at == file) return data;
        auto data = index_->LoadFile(file);
        if (recent_.size() == KeptFiles) recent_.erase(recent_.begin());
        recent_.emplace_back(file, data);
        return data;
    }

    static constexpr std::size_t KeptFiles = 4;
    AvatarAnimations::IndexPointer index_;
    std::shared_ptr<DecodedCurves> decodedCurves_ = std::make_shared<DecodedCurves>();
    std::mutex lock_;
    AvatarAnimations::Catalog clips_;
    std::vector<std::pair<std::size_t, std::shared_ptr<const CharacterData>>> recent_;
};

// One per index, so a second lot load finds the clips of the first.
std::shared_ptr<LazyCatalog> SharedLazyCatalog(const AvatarAnimations::IndexPointer& index) {
    static std::mutex lock;
    static std::map<const AvatarAnimations::SharedCharacterIndex*, std::shared_ptr<LazyCatalog>> catalogs;
    const std::lock_guard guard(lock);
    auto& slot = catalogs[index.get()];  // the catalog holds the index, so the address stays taken
    if (!slot) slot = std::make_shared<LazyCatalog>(index);
    return slot;
}

}  // namespace

std::shared_ptr<const CharacterData> AvatarAnimations::SharedCharacterIndex::LoadFile(std::size_t file) const {
    {
        const std::lock_guard guard(loadedLock_);
        if (const auto found = loaded_.find(file); found != loaded_.end())
            if (auto alive = found->second.lock()) return alive;
    }
    const auto& parsed = ParsedFiles.at(file);
    try {
        auto data = std::make_shared<const CharacterData>(ReadCharacterFile(*parsed.File, parsed.File->Read()));
        const std::lock_guard guard(loadedLock_);
        loaded_[file] = data;
        return data;
    } catch (const Formats::ResourceFormatException&) {
    } catch (const Base::InvalidDataException&) {
    } catch (const Base::ArgumentException&) {
    }
    return nullptr;
}

Base::Bytes AvatarAnimations::Index(const std::string& gameRoot, const Content::ObjectRegistry* registry) {
    const auto shared = GetSharedIndex(gameRoot, registry);
    // The files a scan would list, unreadable ones included: the same walk as BuildSharedIndex's.
    const auto pending = AnimationFiles(shared->Skins, shared->Animation);
    Base::IndexWriter files, records;
    Base::HashSet<std::string, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual> recorded;
    std::size_t next = 0;  // in shared->ParsedFiles, which has the readable files in the same order
    for (const auto& [path, file] : pending) {
        const bool readable = next < shared->ParsedFiles.size() && shared->ParsedFiles[next].File->Source() == file->Source() &&
                              shared->ParsedFiles[next].File->Name() == file->Name();
        files.U8(readable ? 1 : 0);
        if (!readable) continue;
        const auto& parsed = shared->ParsedFiles[next];
        const bool hasData = !parsed.Data.Skeletons.empty() || !parsed.Data.Appearances.empty();
        files.U8(hasData ? 1 : 0);
        if (hasData) {
            const auto bytes = file->Read();
            files.U32(static_cast<std::uint32_t>(bytes.Length()));
            files.Raw(bytes.Span());
        }
        const auto data = parsed.AnimationCount != 0 ? shared->LoadFile(next) : nullptr;
        next++;
        files.U32(data ? static_cast<std::uint32_t>(data->Animations.size()) : 0);
        if (!data) continue;
        for (const auto& animation : data->Animations) {
            files.Text(animation.Name);
            if (!recorded.Add(animation.Name)) {
                files.U32(0);
                continue;
            }
            files.U32(static_cast<std::uint32_t>(records.Out.size() + 1));
            WriteClip(records, DescribeClip(animation));
        }
    }
    Base::IndexWriter out;
    out.U32(IndexMagic);
    out.U32(IndexVersion);
    out.U64(IndexKey(gameRoot, pending));
    out.U32(static_cast<std::uint32_t>(out.Out.size() + 4 + files.Out.size()));
    out.Raw(files.Out);
    out.Raw(records.Out);
    return std::move(out.Out);
}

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
    Base::MemMark("animations: shared index begin");
    const auto shared = GetSharedIndex(gameRoot, registry);
    Base::MemMark("animations: shared index built");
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
    for (std::size_t file = 0; file < shared->ParsedFiles.size(); file++) {
      if (shared->ParsedFiles[file].AnimationCount == 0) continue;
      // One file at a time: the animations are not kept, only the clips made from them.
      const auto data = shared->LoadFile(file);
      if (!data) continue;
      for (const Animation& animationValue : data->Animations) {
        if (!seenNames.Add(animationValue.Name)) continue;
        result->Set(animationValue.Name, MakeClip(DescribeClip(animationValue), curveFiles, decodedCurves));
      }
    }
    Base::MemMark("animations: clip catalog built");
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
                                const std::optional<std::string>& userData, const Content::ObjectRegistry* registry) {
    PopulateCore(world, global, gameRoot, userData, registry, nullptr);
}

// The per-object tables fill themselves one object at a time (see LazyClipTable); the registry stays alive with the world.
void AvatarAnimations::Populate(SimulationWorld& world, const Formats::IffFile* global, const std::string& gameRoot,
                                const std::optional<std::string>& userData,
                                std::shared_ptr<const Content::ObjectRegistry> registry) {
    const auto* raw = registry.get();
    PopulateCore(world, global, gameRoot, userData, raw, std::move(registry));
}

void AvatarAnimations::PopulateCore(SimulationWorld& world, const Formats::IffFile* global, const std::string& gameRoot,
                                    const std::optional<std::string>&, const Content::ObjectRegistry* registry,
                                    std::shared_ptr<const Content::ObjectRegistry> lazyRegistry) {
    if (!global) return;
    // The live client (lazyRegistry) makes only the clips that are asked for; the oracles read the whole catalog.
    std::shared_ptr<LazyCatalog> lazyCatalog;
    CatalogPointer catalog;
    if (lazyRegistry)
        lazyCatalog = SharedLazyCatalog(GetSharedIndex(gameRoot, registry));
    else
        catalog = ReadCatalog(gameRoot, registry);
    Base::MemMark("animations: Populate begin");
    const auto tableNames = [&](std::uint16_t tableId) -> std::optional<std::vector<std::string>> {
        const auto* chunk = global->Find(ResourceType::Str, tableId);
        if (!chunk) return std::nullopt;
        return Formats::StringTable::Read(*global, *chunk).ForLanguage(1);
    };
    // By value: the lazy tables call this long after Populate returned.
    const auto lookup = [catalog, lazyCatalog](const std::string& name) -> ClipPointer {
        if (lazyCatalog) return lazyCatalog->Find(name);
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
        const auto addCustomWalk = [lookup](const Content::ObjectEntry& entry, const LazyClipTable<CustomWalkAnimationKey>::Add& add) {
            const auto* walk = entry.File->Find(ResourceType::Str, 150);
            if (!walk) return;
            const auto names = Formats::StringTable::Read(*entry.File, *walk).ForLanguage(1);
            for (std::size_t standardIndex = 0; standardIndex < names.size(); standardIndex++) {
                const std::string name(Base::Trim(names[standardIndex]));
                if (name.empty()) continue;
                // Every entry is read before any is applied in C#, but the dictionary only overwrites, so order is equal.
                if (const auto clip = lookup(name)) add(CustomWalkAnimationKey{entry.Guid(), static_cast<int>(standardIndex)}, clip);
            }
        };
        const auto addObject = [lookup](const Content::ObjectEntry& entry, const LazyClipTable<ObjectAnimationKey>::Add& add) {
            const int guidKey = static_cast<int>(entry.Guid());
            for (const std::uint16_t tableId : {129, 130, 131, 132}) {
                const auto* chunk = entry.File->Find(ResourceType::Str, tableId);
                if (!chunk) continue;
                const auto names = Formats::StringTable::Read(*entry.File, *chunk).ForLanguage(1);
                for (std::size_t index = 0; index < names.size(); index++) {
                    const std::string name(Base::Trim(names[index]));
                    if (name.empty()) continue;
                    if (const auto clip = lookup(name)) add(ObjectAnimationKey{guidKey, tableId, static_cast<int>(index)}, clip);
                }
            }
        };
        if (!lazyRegistry) {
            for (const auto& entry : registry->Entries()) {
                addCustomWalk(*entry, [&](const CustomWalkAnimationKey& k, ClipPointer c) { world.CustomWalkAvatarAnimationTable.Set(k, std::move(c)); });
                addObject(*entry, [&](const ObjectAnimationKey& k, ClipPointer c) { world.ObjectAvatarAnimationTable.Set(k, std::move(c)); });
            }
        } else {
            // The entries of one guid, in registry order (the later one wins, as in the eager loop).
            struct ByGuid {
                std::shared_ptr<const Content::ObjectRegistry> Registry;
                std::once_flag Built;
                std::unordered_map<std::uint32_t, std::vector<std::size_t>> Entries;
                const std::vector<std::size_t>* For(std::uint32_t guid) {
                    std::call_once(Built, [&] {
                        const auto& all = Registry->Entries();
                        for (std::size_t i = 0; i < all.size(); i++) Entries[all[i]->Guid()].push_back(i);
                    });
                    const auto found = Entries.find(guid);
                    return found == Entries.end() ? nullptr : &found->second;
                }
            };
            auto state = std::make_shared<ByGuid>();
            state->Registry = lazyRegistry;
            const auto loadGroup = [state](const auto& adder, std::uint32_t guid) {
                if (const auto* indexes = state->For(guid))
                    for (const auto i : *indexes) adder(*state->Registry->Entries()[i]);
            };
            LazyClipTable<CustomWalkAnimationKey>::Source walks;
            walks.LoadGroup = [=](std::uint32_t guid, const LazyClipTable<CustomWalkAnimationKey>::Add& add) {
                loadGroup([&](const Content::ObjectEntry& entry) { addCustomWalk(entry, add); }, guid);
            };
            walks.LoadAll = [=](const LazyClipTable<CustomWalkAnimationKey>::Add& add) {
                for (const auto& entry : state->Registry->Entries()) addCustomWalk(*entry, add);
            };
            walks.Any = [=] {
                bool any = false;
                for (const auto& entry : state->Registry->Entries()) {
                    addCustomWalk(*entry, [&](const CustomWalkAnimationKey&, ClipPointer) { any = true; });
                    if (any) break;
                }
                return any;
            };
            world.CustomWalkAvatarAnimationTable.SetSource(std::move(walks));
            LazyClipTable<ObjectAnimationKey>::Source objects;
            objects.LoadGroup = [=](std::uint32_t guid, const LazyClipTable<ObjectAnimationKey>::Add& add) {
                loadGroup([&](const Content::ObjectEntry& entry) { addObject(entry, add); }, guid);
            };
            objects.LoadAll = [=](const LazyClipTable<ObjectAnimationKey>::Add& add) {
                for (const auto& entry : state->Registry->Entries()) addObject(*entry, add);
            };
            world.ObjectAvatarAnimationTable.SetSource(std::move(objects));
        }
    }
    if (lazyCatalog) lazyCatalog->Trim();
    Base::MemMark("animations: Populate end");
}

}  // namespace SimsSimulation
