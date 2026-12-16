#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Base/Collections.hpp"
#include "SimsEngine/Formats/HitVmTypes.hpp"

namespace SimsEngine::Formats {

// Sims.exe HIT VM parity (0057e3dc.c, 0057dac6.c, 0057dbfe.c).
// The bank modules are not owned and must outlive the VM.
class HitVm {
public:
    static constexpr float SecondsPerTick = 0.005f;  // 200 Hz HIT clock (0057163b.c:462)
    static constexpr int MaxInstructionsPerTick = 100;  // 0057dbfe.c:14
    static constexpr int MaxTicksPerStep = 40;

    // Shared: a caller may keep a thread after the VM has killed and dropped it.
    struct TrackThread : std::enable_shared_from_this<TrackThread> {
        int InstanceId = 0;
        HotTrackDef Track;
        HitBankModule* Bank = nullptr;
        HitBankModule* CodeBank = nullptr;
        std::string EventName;
        std::array<int, 0x64> Registers{};
        int Pc = 0;
        int LoopPoint = 0;
        std::vector<int> CallStack;  // Stack<int>; the top is the back
        bool Zf = false;
        bool Gt = false;
        bool Lt = false;
        std::int64_t WaitUntilTick = 0;
        std::int64_t NoteOffTick = 0;
        bool WaitingForSample = false;
        bool FadeKillPending = false;
        bool PausedBySimulation = false;
        std::int64_t SimulationPausedAtTick = 0;
        bool ResumeOnUnpause = false;
        int TargetThreadOrTrackId = 0;
        int SourceObjectId = 0;
        int VoiceOwnerId = 0;
        std::optional<int> ParentThreadId;
        std::int64_t ActiveVoiceId = 0;
        bool PendingVoiceBind = false;
        HitSmartList LocalSmartList;
        HitSmartList* ActiveSmartList = nullptr;
        bool Killed = false;

        TrackThread() : ActiveSmartList(&LocalSmartList) {}
        TrackThread(const TrackThread&) = delete;
        TrackThread& operator=(const TrackThread&) = delete;
    };

    using HitListSource = std::pair<std::vector<int>, std::optional<int>>;  // (Items, ExplicitCrush)
    using Commands = std::vector<std::unique_ptr<HitVmCommand>>;

    std::int64_t CurrentTick() const { return currentTick_; }
    int ActiveThreadCount() const { return static_cast<int>(threads_.Count()); }
    int MainDuckPriority() const { return globalRegisters_[HitReg::MainDuckPri - 0x64]; }
    bool IsPaused = false;
    std::optional<int> CurrentThreadId() const { return currentThreadId_; }
    std::function<void(TrackThread&, TrackThread*)> ThreadStarted;
    std::function<void(int)> ThreadKilled;

    explicit HitVm(const std::vector<HitBankModule*>& bankModules,
                   const Base::Dictionary<int, HitListSource>* extraHitLists = nullptr,
                   const Base::Dictionary<int, HotPatchDef>* extraPatches = nullptr,
                   std::function<int(int, int)> getSourceDataField = nullptr,
                   std::shared_ptr<Random> rng = nullptr);
    HitVm(const HitVm&) = delete;
    HitVm& operator=(const HitVm&) = delete;

    // For the comparison with the C#, which swaps its private Random for a seeded one.
    void Reseed(std::int32_t seed) { *rng_ = Random(seed); }

    int GetGlobalRegister(int reg) const;

    void SetGlobalRegister(int reg, int value);

    std::shared_ptr<TrackThread> GetThread(int instanceId) const { return threads_.GetValueOrDefault(instanceId); }

    Commands DrainCommands();

    std::shared_ptr<TrackThread> StartTrack(const HotTrackDef& track, int arg1 = 0, int arg2 = 0, int arg3 = 0,
                                            int arg4 = 0, std::optional<std::string> eventName = std::nullopt,
                                            bool runInitialBurst = true,
                                            std::optional<int> voiceOwnerId = std::nullopt);

    void RunInitialBurst(TrackThread& thread) { StepThread(thread); }

    void BindVoice(int threadId, std::int64_t voiceId);

    void ClearPendingVoiceBind(int threadId);

    bool OnVoiceEnded(std::int64_t voiceId);

    void SetThreadSimulationPaused(int threadId, bool paused);

    void SetSimulationPaused(const std::function<bool(TrackThread&)>& shouldPause, bool paused);

    void KillThreadsForOwner(int ownerId);

    void KillThreadsForTrackId(int trackId);

    void KillThread(int threadId);

    void Reset();

    void Tick(float deltaSeconds);

    void StepTicks(int tickCount);

    int GetReg(TrackThread& thread, int reg, bool forceLocal);

    void SetReg(TrackThread& thread, int reg, int value, bool forceLocal);

private:
    static bool IsPreSampleWait(const TrackThread& thread);
    void SetThreadSimulationPaused(TrackThread& thread, bool paused);
    void StepOneTick();
    void StepThreadFade(TrackThread& thread);
    void StepThread(TrackThread& thread);
    bool ExecuteSingleInstruction(TrackThread& thread, const Base::Bytes& hit);
    static bool IsValidRegister(int reg) { return reg >= 1 && reg <= 0x7f; }
    bool TryReadReg(TrackThread& thread, int reg, bool forceLocal, int& value);
    bool TryWriteReg(TrackThread& thread, int reg, int value, bool forceLocal);
    void UpdateDucker(int threadId, int duckValue);
    void RefreshAllVoiceVolumes();
    void EmitVoiceUpdate(TrackThread& thread);
    void EmitNoteOn(TrackThread& thread, int noteArg);

    struct ChannelParams {
        float Gain;
        float Pan;
        float PitchScale;
    };
    ChannelParams ComputeChannelParams(const TrackThread& thread, const HotPatchDef* patch = nullptr) const;

    void StopThreadVoice(TrackThread& thread);
    void KillThread(TrackThread& thread);
    TrackThread* FindTargetThread(int targetId) const;
    static bool ResolveTrackDataOffset(const HitBankModule& bank, int tkdId, int& offset);
    const HotTrackDef* TryFindTrack(const HitBankModule& preferredBank, int trackId) const;
    const HotPatchDef* ResolvePatch(const HitBankModule& preferredBank, int patchId) const;
    std::vector<std::shared_ptr<TrackThread>> ThreadSnapshot() const;
    HitSmartList* NewSmartList(HitSmartList&& list);

    std::vector<HitBankModule*> modules_;
    std::unordered_map<int, HotTrackDef> tracksById_;
    std::unordered_map<int, HotPatchDef> patchesById_;
    // The maps below share the lists; this owns them.
    std::vector<std::unique_ptr<HitSmartList>> ownedSmartLists_;
    std::unordered_map<const HitBankModule*, std::unordered_map<int, HitSmartList*>> moduleSmartLists_;
    std::unordered_map<int, HitSmartList*> extraSmartLists_;
    std::unordered_map<int, HitSmartList*> globalSmartLists_;
    Base::Dictionary<int, std::shared_ptr<TrackThread>> threads_;
    std::unordered_map<std::int64_t, int> voiceToThread_;
    Base::Dictionary<int, int> seqGroups_;
    Base::Dictionary<int, int> duckers_;
    std::array<int, 0x20> globalRegisters_{};
    std::function<int(int, int)> getSourceDataField_;
    std::shared_ptr<Random> rng_;
    Commands pendingCommands_;  // Queue<HitVmCommand>, only ever drained whole

    std::int64_t currentTick_ = 1;
    float tickAccumulator_ = 0;
    int nextThreadId_ = 1;
    HitSmartList emptySmartList_;
    std::optional<int> currentThreadId_;
};

}  // namespace SimsEngine::Formats
