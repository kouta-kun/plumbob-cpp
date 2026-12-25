#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Base/Collections.hpp"
#include "Base/Memory.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Formats/FarArchive.hpp"
#include "SimsEngine/Formats/FscSequence.hpp"
#include "SimsEngine/Formats/HitVm.hpp"

namespace SimsEngine::Formats {

struct SoundResolution {
    std::string RelativePath;
    std::string Group;
    float Duration = 0;
    bool IsLoop = false;
    bool IsPositionalObjectTrack = true;
    bool IsPlaylist = false;
    float PitchScale = 1.0f;
    float VolumeScale = 1.0f;
    std::optional<int> TrackId = std::nullopt;
    float SourceRateScale = 1.0f;
    friend bool operator==(const SoundResolution&, const SoundResolution&) = default;
};

class SoundBank {
public:
    struct HotBank;

    struct TrackInfo {
        int TrackId = 0;
        std::string Symbol;
        std::string Group;
        int PatchId = 0;
        std::string Tkd;
        bool IsLooped = false;
        std::optional<int> Reg5 = std::nullopt;
        std::optional<int> Reg6 = std::nullopt;
        std::optional<int> Reg7 = std::nullopt;
        bool IsPositionalObjectTrack = true;
        std::optional<int> LoopPatchId = std::nullopt;
        std::optional<int> KilledTrackId = std::nullopt;
        HotBank* Bank = nullptr;
    };
    struct PatchInfo {
        int PatchId = 0;
        std::string Symbol;
        std::string AssetPath;
        bool IsLoop = false;
    };

    template <typename T>
    using IgnoreCaseMap =
        std::unordered_map<std::string, T, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual>;

    struct HotBank {
        std::unordered_map<int, TrackInfo> Tracks;
        std::unordered_map<int, PatchInfo> Patches;
        IgnoreCaseMap<PatchInfo> PatchesBySymbol;
        std::unordered_map<int, std::vector<int>> HitLists;
    };

    bool IsMock() const { return isMock_; }
    const std::string& SessionAudioDirectory() const { return sessionAudioDirectory_; }
    const std::optional<std::string>& GameDirectory() const { return gameDirectory_; }

    SoundBank(const std::optional<std::string>& gameDirectory, const std::string& sessionAudioDirectory);
    SoundBank(const SoundBank&) = delete;
    SoundBank& operator=(const SoundBank&) = delete;

    // For the comparison with the C#, which swaps its private Random for a seeded one.
    void Reseed(std::int32_t seed) { random_ = Random(seed); }

    bool IsDemographicVoxEvent(const std::string& name);
    std::optional<std::string> GetKilledTrackSymbol(const std::string& name);
    std::optional<SoundResolution> Resolve(const std::string& name,
                                           std::optional<int> pianoSkillLevel = std::nullopt);
    std::optional<SoundResolution> ResolveVoice(const std::string& name, char16_t voiceCode,
                                                std::optional<int> preferredVariation = std::nullopt);
    std::unique_ptr<HitVm> CreateVm(std::function<int(int, int)> getSourceDataField = nullptr,
                                    std::shared_ptr<Random> rng = nullptr);
    const HitEventMapping* GetEventMapping(const std::string& name);
    std::optional<int> GetMusicMode(const std::string& name);
    const HotTrackDef* GetTrackForEvent(const std::string& name);
    std::optional<SoundResolution> ResolvePatchById(int patchId, const std::string& group, bool isLoop,
                                                    bool isPositionalObjectTrack, float pitchScale = 1.0f,
                                                    float volumeScale = 1.0f,
                                                    std::optional<int> trackId = std::nullopt,
                                                    const HitBankModule* bank = nullptr);
    // Shared so that a sequence outlives Dispose, as a C# reference would.
    std::shared_ptr<const FscSequence> ResolveAmbienceSequence(const std::string& name);
    std::optional<SoundResolution> ResolveAmbienceNote(const std::string& filename, bool isLoop);
    void Dispose();

private:
    struct FarAsset {
        std::shared_ptr<FarArchive> Archive;
        FarArchive::Entry Entry;
    };
    struct EventMapping {
        std::optional<int> TrackId;
        std::optional<int> MusicMode;
        HotBank* Bank = nullptr;
    };
    struct SubroutineTarget {
        HitBankModule* Bank = nullptr;
        int Offset = 0;
    };
    struct HitSubroutineInfo {
        std::optional<int> Reg5;
        std::optional<int> Reg6;
        std::optional<int> Reg7;
        std::optional<int> LoopPatchId;
        std::optional<int> KilledTrackId;
        bool HasLoopOpcode = false;
        bool HasTimerWait = false;
    };

    // Takes sync_ and, the first time, builds the indexes.
    std::unique_lock<std::recursive_mutex> LockIndexed();
    bool indexed_ = false;

    std::vector<std::string> IndexFarArchivesAndDiskFiles(const std::string& gameDirectory);
    static std::vector<std::string> EnumerateIndexedSoundFiles(const std::string& gameDirectory);
    static bool IsIndexedSoundExtension(const std::string& ext);
    void IndexHotFiles(std::vector<std::string>& hotFiles);
    static std::optional<std::string> FindSiblingFileIgnoreCase(const std::string& baseFilePath,
                                                                const std::string& targetExtension);
    void ParseHotFile(const std::string& hotFilePath, IgnoreCaseMap<SubroutineTarget>& globalTkdSubroutines);
    void IndexMusic(const std::string& gameDirectory);
    static bool TryParseIntOrHex(std::string_view value, int& result);
    static int NextSubroutineBoundary(const std::vector<int>& sortedBoundaries, int offset, int hitLength);
    template <typename TOffsets>
    static HitSubroutineInfo AnalyzeHitSubroutine(Base::ByteSpan hit, int offset,
                                                  const std::vector<int>& subroutineBoundaries,
                                                  const TOffsets& trackDataOffsets);
    const TrackInfo* ResolveMappedTrack(const std::string& name) const;
    const PatchInfo* GetPatchForTrack(const TrackInfo* track, int patchId) const;
    bool TryGetHitListForTrack(const TrackInfo* track, int hitListId, const std::vector<int>*& listIds) const;
    const TrackInfo* GetSubTrackForTrack(const TrackInfo* track, int subTrackId) const;
    const PatchInfo* GetPatchBySymbolForTrack(const TrackInfo* track, const std::string& symbol) const;
    static int HitInstructionLength(std::uint8_t op);
    int ChooseNonRepeatingIndex(const std::string& key, int count);
    static bool MatchesDemographic(const std::string& symbol, const std::string& baseName, char16_t code);
    std::optional<SoundResolution> ResolveMusic(const std::string& name,
                                                std::optional<int> pianoSkillLevel = std::nullopt);
    std::optional<SoundResolution> ResolveStationOrPiano(const std::string& name,
                                                         std::optional<int> pianoSkillLevel = std::nullopt);
    static float CalculateMp3Duration(const std::string& filePath);
    std::optional<SoundResolution> ResolveAmbience(const std::string& name);
    std::optional<SoundResolution> ResolveHotEvent(const std::string& name);
    std::optional<SoundResolution> ResolveDirect(const std::string& name);
    static bool IsDirectAssetNameLooped(const std::string& name);
    std::optional<FarAsset> FindAsset(const std::string& relativePath) const;
    std::optional<SoundResolution> DecodePatch(const PatchInfo& patch, const std::string& group, bool isLoop,
                                               bool isPositionalObjectTrack = true);
    std::optional<SoundResolution> DecodeRawAudio(const std::string& name, Base::ByteSpan data,
                                                  const std::string& group, bool isLoop,
                                                  bool isPositionalObjectTrack = true);
    static int SourceSampleRate(Base::ByteSpan data);
    static float ReadWavDuration(const std::string& wavPath);
    SoundResolution CreateMockResolution(const std::string& name);
    static std::string Sanitize(const std::string& name);

    static constexpr int HitPlaybackSampleRate = 22050;

    bool isMock_ = false;
    std::string sessionAudioDirectory_;
    std::optional<std::string> gameDirectory_;

    // Owns the banks the C# keeps alive by reference.
    std::vector<std::unique_ptr<HotBank>> hotBanks_;
    std::vector<std::unique_ptr<HitBankModule>> ownedModules_;
    std::vector<std::shared_ptr<FarArchive>> archives_;
    IgnoreCaseMap<FarAsset> farEntries_;
    IgnoreCaseMap<std::string> diskFiles_;

    IgnoreCaseMap<EventMapping> eventMappings_;
    IgnoreCaseMap<HitEventMapping> fullEventMappings_;
    std::vector<HitBankModule*> hitBankModules_;
    Base::Dictionary<int, HotTrackDef> hotTracks_;
    Base::Dictionary<int, HotPatchDef> hotPatches_;
    Base::Dictionary<int, std::pair<std::vector<int>, std::optional<int>>> autoHitLists_;
    int nextAutoPatchId_ = 0x20000;
    Base::Dictionary<int, TrackInfo> tracks_;
    std::unordered_map<int, PatchInfo> patches_;
    IgnoreCaseMap<PatchInfo> patchesBySymbol_;
    std::vector<PatchInfo> allPatches_;
    std::unordered_map<int, std::vector<int>> hitLists_;
    IgnoreCaseMap<int> lastChosenIndex_;
    Base::HashSet<std::string, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual> multiVariationEvents_;
    Random random_;

    std::unordered_map<int, std::vector<std::string>> musicModes_;
    IgnoreCaseMap<SoundResolution> resolutionCache_;
    // C# locks are reentrant.
    std::recursive_mutex sync_;

    IgnoreCaseMap<std::vector<std::string>> stationDirectories_;
    IgnoreCaseMap<int> stationTrackIndices_;
    std::unordered_map<int, int> modeTrackIndices_;
    IgnoreCaseMap<std::shared_ptr<const FscSequence>> fscCache_;
};

}  // namespace SimsEngine::Formats
