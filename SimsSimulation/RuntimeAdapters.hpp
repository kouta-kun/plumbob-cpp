#pragma once

// RuntimeAdapters.cs: the audio side of the server. Turns sound events into voice messages for the client.
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "Base/Collections.hpp"
#include "Base/Json.hpp"
#include "Base/Memory.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Formats/FscSequence.hpp"
#include "SimsEngine/Formats/HitVm.hpp"
#include "SimsEngine/Formats/SoundBank.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"

namespace SimsSimulation {

class HitAudioRuntime {
public:
    static constexpr int NeighborhoodOwnerID = -1;
    static constexpr int MaxVoices = 64;

    using Clock = std::chrono::steady_clock;

    struct VoiceInstance {
        std::int64_t VoiceId = 0;
        std::string Name;
        std::string File;
        std::string Group;
        float Duration = 0;
        bool IsLoop = false;
        bool IsPlaylist = false;
        bool ManagedByHitVm = false;
        int HitThreadId = 0;
        bool IsModeMusic = false;
        int OwnerId = 0;
        int SourceOwnerId = 0;
        bool FromSimulation = false;
        bool Spatial = false;
        bool Zoom = false;
        float Volume = 1.0f;
        float BaseScale = 1.0f;
        float Pan = 0;
        float PitchScale = 1.0f;
        float SourceRateScale = 1.0f;
        float HitPitchScale = 1.0f;
        std::uint16_t AmbienceGroupId = 0;
        bool PausedBySimulation = false;
        std::optional<Clock::time_point> PausedAt;
        Clock::time_point StartTime = Clock::now();
    };

    class AmbienceSequencer {
    public:
        AmbienceSequencer(HitAudioRuntime& audio, std::string name, int ownerId,
                          std::shared_ptr<const SimsEngine::Formats::FscSequence> sequence);

        const std::string& Name() const { return name_; }
        int OwnerId() const { return ownerId_; }
        void OnUnpaused(Clock::time_point now) { lastTick_ = now; }
        void StartInitialBedNote();
        void Advance(Clock::time_point now);
        void NextBeat();

    private:
        void Restart();
        int RandomNext(int maxValue);

        HitAudioRuntime& audio_;
        std::string name_;
        int ownerId_;
        std::shared_ptr<const SimsEngine::Formats::FscSequence> sequence_;
        SimsEngine::Formats::Random random_;
        float beatLength_ = 0;
        Clock::time_point lastTick_ = Clock::now();
        float elapsed_ = 0;
        int position_ = 0;
        int loopCount_ = -1;
    };

    HitAudioRuntime(std::string directory, std::string profile, std::function<void(const Base::Json&)> write,
                    std::optional<std::string> game = std::nullopt);
    HitAudioRuntime(const HitAudioRuntime&) = delete;
    HitAudioRuntime& operator=(const HitAudioRuntime&) = delete;
    ~HitAudioRuntime();

    bool Enabled() const { return enabled_; }
    bool SuppressActiveDuplicates = false;
    int SimulationSpeed() const { return simulationSpeed_; }
    int ActiveVoiceCount();
    std::vector<VoiceInstance> Voices() {
        std::lock_guard lock(sync_);
        std::vector<VoiceInstance> voices;
        for (const auto& [id, voice] : activeVoices_) voices.push_back(*voice);
        return voices;
    }
    // For the comparison with the C#.
    void Reseed(std::int32_t seed) {
        soundBank_.Reseed(seed);
        seed_ = seed;
        if (hitVm_) hitVm_->Reseed(seed);
    }

    static float AttenuationGain(float distance, float minDist = 5.0f, float rolloff = 1.0f, float maxDist = 40.0f);
    static Base::Bytes CreateWav(int sampleRate, std::int16_t channels, std::int16_t bitsPerSample, Base::ByteSpan pcmData);
    static std::string LotAmbienceEvent(std::int16_t house);

    bool PlayLotAmbience(std::int16_t house) { return Play(LotAmbienceEvent(house)); }
    bool Play(const std::string& name, std::optional<int> ownerID = std::nullopt);
    void SetSpeakerDemographic(std::int16_t speakerId, char voiceCode);
    bool Play(const std::string& name, const std::optional<std::string>& /*cue*/, std::optional<int> ownerID) {
        return Play(name, ownerID);
    }
    bool IsDemographicVoxEvent(const std::string& name) { return soundBank_.IsDemographicVoxEvent(name); }
    bool PlayForSimulationObject(const std::string& name, std::int16_t ownerID, bool pan, bool zoom,
                                 std::optional<char> voiceTypeOverride = std::nullopt,
                                 std::optional<int> pianoSkillLevel = std::nullopt);
    void PlayResource(const std::string& path, int ownerID, const std::string& cue, bool loop);
    void StopResource(int ownerID, const std::string& cue);
    void RemoveOwner(int ownerID);
    void End(std::int64_t voiceID);
    void Enable(bool enabled);
    void SetVolume(const std::string& group, float volume);
    void StopGroup(const std::string& group);
    void StopModeMusic();
    void SetSimulationSpeed(int speed);
    void SetMusicModeActive(bool active);
    void SetSimulationPaused(bool paused, bool blockingDialog = false);
    void SetPaused(bool paused);
    void Reset();
    void Tick(SimsEngine::Simulation::SimulationWorld& world);
    void Tick();
    Base::Json State();
    void Dispose();

private:
    using VoicePointer = std::shared_ptr<VoiceInstance>;
    struct ThreadContext {
        int OwnerId = 0;
        bool Spatial = false;
        bool Zoom = false;
        bool FromSimulation = false;
    };
    struct SpeakerHistory {
        std::string LastEvent;
        int LastVariation = 0;
        Clock::time_point LastTime;
    };
    struct NewVoice {
        std::string Name, File, Group;
        float Duration = 0;
        bool IsLoop = false;
        bool IsPlaylist = false;
        int Owner = 0;
        bool Spatial = false;
        bool Zoom = false;
        float BaseScale = 1.0f;
        float Pan = 0;
        float PitchScale = 1.0f;
        bool ManagedByHitVm = false;
        int HitThreadId = 0;
        bool IsModeMusic = false;
        int SourceOwnerId = 0;
        bool FromSimulation = false;
        float SourceRateScale = 1.0f;
        float HitPitchScale = 1.0f;
    };

    void OnHitThreadStarted(SimsEngine::Formats::HitVm::TrackThread& child, SimsEngine::Formats::HitVm::TrackThread* parent);
    void OnHitThreadKilled(int threadId);
    void StealVoiceIfFull();
    void StopVoice(std::int64_t voiceId, bool killHitThread = true);
    bool IsModeMusicEvent(const std::string& name, const std::string& group, bool isPositional);
    void StopNonPositionalMusic();
    void StopVoicesByCueName(const std::string& cueName);
    template <typename Predicate>
    std::vector<std::int64_t> VoiceIds(Predicate&& matches) const;
    VoicePointer Voice(std::int64_t id) const { return activeVoices_.GetValueOrDefault(id); }
    bool OwnerHasLoop(int owner, const std::string& name) const;
    ThreadContext ContextOr(int threadId, ThreadContext fallback) const;
    bool ShouldPauseHitThreadLocked(SimsEngine::Formats::HitVm::TrackThread& thread);
    void KillOwnerNonAmbienceSoundsLocked(int ownerId);
    bool HandleSpecialControlEventLocked(const std::string& name, std::optional<int> ownerID);
    bool StartHitTrackLocked(const SimsEngine::Formats::HotTrackDef& track, const std::string& eventName, int arg1, int ownerId,
                             bool spatial, bool zoom, std::optional<char> voiceTypeOverride, bool fromSimulation = false);
    void DrainHitVmCommands(int defaultOwnerId, bool pan, bool zoom, std::unordered_set<int>* failedPatchThreads = nullptr);
    std::int64_t EmitNewVoiceLocked(NewVoice voice);
    void EmitVoice(const VoiceInstance& voice, const char* command);
    void Command(const char* command, std::int64_t voiceId);
    void Register(const VoicePointer& voice);
    void EmitVoiceUpdateLocked(const VoiceInstance& voice) { EmitVoice(voice, "update"); }
    int GetSourceDataField(int objId, int fieldId);
    float MasterVolume(const std::string& group, float fallback) const;
    std::optional<std::string> ResolveAudioSettingsPath() const;
    void LoadPersistedVolumes();
    void SavePersistedVolumes();
    bool StartAmbience(const std::string& name, int owner);
    void SpawnAmbienceNote(const SimsEngine::Formats::FscNote& note, const SimsEngine::Formats::FscSequence& seq, int owner,
                           SimsEngine::Formats::Random& random);

    std::string directory_;
    std::string profile_;
    std::optional<std::string> gameDirectory_;
    std::function<void(const Base::Json&)> write_;
    std::recursive_mutex sync_;
    SimsEngine::Formats::SoundBank soundBank_;
    std::unique_ptr<SimsEngine::Formats::HitVm> hitVm_;
    std::optional<std::int32_t> seed_;
    void EnsureHitVm();

    // In the order the C# keeps the four groups.
    std::vector<std::pair<std::string, float>> volumes_ = {{"FX", 0.8f}, {"VOX", 0.8f}, {"MUSIC", 0.8f}, {"AMBIENCE", 1.0f}};

    Base::Dictionary<std::int64_t, VoicePointer> activeVoices_;
    Base::Dictionary<int, std::vector<std::int64_t>> ownerVoices_;
    std::unordered_map<int, Clock::time_point> lastCarHonkByOwner_;
    std::unordered_map<int, std::int64_t> threadToVoice_;
    std::unordered_map<std::int64_t, int> voiceToThread_;
    std::unordered_map<int, ThreadContext> pendingThreadContext_;
    std::unordered_map<int, std::pair<int, char>> threadDemographicOverrides_;  // (ObjId, VoiceCode)
    std::unordered_map<std::int16_t, SpeakerHistory> speakerVoiceHistory_;
    std::unordered_map<std::int16_t, char> speakerDemographics_;
    std::int64_t sequence_ = 0;
    bool paused_ = false;
    bool simulationPaused_ = false;
    bool musicModeActive_ = false;
    bool enabled_ = true;
    int simulationSpeed_ = 1;
    std::unique_ptr<AmbienceSequencer> ambience_;
    SimsEngine::Simulation::SimulationWorld* lastWorld_ = nullptr;
    Clock::time_point lastVmTick_ = Clock::now();
    std::optional<Clock::time_point> globalPausedAt_;
    int lastVmDuckPriority_ = 0;
};

}  // namespace SimsSimulation
