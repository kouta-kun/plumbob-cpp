#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Base/Collections.hpp"
#include "Base/Memory.hpp"
#include "Base/Text.hpp"

namespace SimsEngine::Formats {

// System.Random, as far as the engine uses it. A seeded instance gives .NET's sequence (the Net5 compatibility
// generator). An unseeded one takes its seed from the system; .NET uses another generator there, whose values
// cannot be reproduced anyway.
class Random {
public:
    Random();
    explicit Random(std::int32_t seed);

    int Next(int maxValue);

private:
    int InternalSample();

    std::array<std::int32_t, 56> seedArray_{};
    int inext_ = 0;
    int inextp_ = 21;
};

enum class HitEventAction {
    None = 0,
    SndobPlay = 1,
    SndobStop = 2,
    SndobKill = 3,
    SndobUpdate = 4,
    SndobSetVolume = 5,
    SndobSetPitch = 6,
    SndobSetPan = 7,
    SndobSetPosition = 8,
    SndobPause = 11,
    SndobUnpause = 12,
    SndobCancelNote = 19,
    KillAll = 20,
    Pause = 21,
    Unpause = 22,
    KillInstance = 23,
    TurnOnTv = 30,
    TurnOffTv = 31,
    UpdateSourceVolPan = 32,
    SetMusicMode = 36,
    PlayPiano = 43,
    SequenceTrackHitList = 100
};

// HIT register indices matching SimsSound.hsm / HotDate.hsm and 0057ca49.c.
struct HitReg {
    static constexpr int Arg1 = 0x01;
    static constexpr int Arg2 = 0x02;
    static constexpr int Arg3 = 0x03;
    static constexpr int Arg4 = 0x04;
    static constexpr int V1 = 0x05;
    static constexpr int V2 = 0x06;
    static constexpr int V3 = 0x07;
    static constexpr int V4 = 0x08;
    static constexpr int V5 = 0x09;
    static constexpr int V6 = 0x0a;
    static constexpr int V7 = 0x0b;
    static constexpr int V8 = 0x0c;
    static constexpr int H1 = 0x0d;
    static constexpr int H2 = 0x0e;
    static constexpr int H3 = 0x0f;
    static constexpr int H4 = 0x10;

    static constexpr int Priority = 0x11;
    static constexpr int Vol = 0x12;
    static constexpr int ExtVol = 0x13;
    static constexpr int Pan = 0x14;
    static constexpr int Pitch = 0x15;
    static constexpr int Paused = 0x16;
    static constexpr int FxType = 0x17;
    static constexpr int FxLevel = 0x18;
    static constexpr int DuckPri = 0x19;
    static constexpr int Is3d = 0x1a;
    static constexpr int IsHeadRelative = 0x1b;
    static constexpr int MinDistance = 0x1c;
    static constexpr int MaxDistance = 0x1d;
    static constexpr int X = 0x1e;
    static constexpr int Y = 0x1f;
    static constexpr int Z = 0x20;
    static constexpr int IsStreamed = 0x26;
    static constexpr int FadeDest = 0x28;
    static constexpr int FadeVar = 0x29;
    static constexpr int FadeSpeed = 0x2a;
    static constexpr int Preload = 0x2b;
    static constexpr int IsLooped = 0x2c;
    static constexpr int FadeOn = 0x2d;
    static constexpr int IsPlaying = 0x2e;
    static constexpr int Source = 0x2f;
    static constexpr int Patch = 0x32;
    static constexpr int Target = 0x35;
    static constexpr int Interrupt = 0x37;
    static constexpr int IsPositioned = 0x38;
    static constexpr int Spl = 0x39;
    static constexpr int MultipleInstances = 0x3a;

    static constexpr int SimSpeed = 0x64;
    static constexpr int MainSongNum = 0x6e;
    static constexpr int MainMusicHitListId = 0x6f;
    static constexpr int MainDuckPri = 0x7b;
    static constexpr int MainVol = 0x7c;
    static constexpr int MainFxType = 0x7d;
    static constexpr int MainFxLevel = 0x7e;
    static constexpr int MainPause = 0x7f;

    static constexpr int DefaultPitch = 3600;
    static constexpr int DefaultVolume = 1024;
    static constexpr int DefaultPan = 512;
};

class HitBankModule;

struct HotPatchDef {
    int PatchId = 0;
    std::string Symbol;
    std::string AssetPath;
    bool IsLoop = false;
    bool IsStreamed = false;
    bool Preload = false;
    bool Is3d = false;
    bool IsHeadRelative = false;
    int Pitch = HitReg::DefaultPitch;
    friend bool operator==(const HotPatchDef&, const HotPatchDef&) = default;
};

struct HotTrackDef {
    int TrackId = 0;
    std::string Symbol;
    std::string Group;
    int InitialVol = 0;
    int DuckPriority = 0;
    int Spl = 0;
    int InitialPatchId = 0;
    std::string Tkd;
    std::optional<int> EntryOffset;
    bool IsLoopedHint = false;
    bool IsPositionalObjectTrack = false;
    HitBankModule* Bank = nullptr;
    HitBankModule* CodeBank = nullptr;
    friend bool operator==(const HotTrackDef&, const HotTrackDef&) = default;
};

struct HitEventMapping {
    std::string EventName;
    HitEventAction Action = HitEventAction::None;
    std::optional<int> TrackId;
    std::optional<int> MusicMode;
    HitBankModule* Bank = nullptr;
    friend bool operator==(const HitEventMapping&, const HitEventMapping&) = default;
};

// Track and event records point back at their module, so a module is neither copied nor moved.
class HitBankModule {
public:
    template <typename T>
    using SymbolDictionary =
        Base::Dictionary<std::string, T, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual>;

    explicit HitBankModule(std::string name, Base::Bytes hitBytes = {})
        : name_(std::move(name)), hitBytes_(std::move(hitBytes)) {}
    HitBankModule(const HitBankModule&) = delete;
    HitBankModule& operator=(const HitBankModule&) = delete;

    const std::string& Name() const { return name_; }
    const Base::Bytes& HitBytes() const { return hitBytes_; }
    Base::Bytes& HitBytes() { return hitBytes_; }
    Base::Dictionary<int, int>& TrackDataOffsets() { return trackDataOffsets_; }
    const Base::Dictionary<int, int>& TrackDataOffsets() const { return trackDataOffsets_; }
    Base::Dictionary<int, HotTrackDef>& Tracks() { return tracks_; }
    const Base::Dictionary<int, HotTrackDef>& Tracks() const { return tracks_; }
    Base::Dictionary<int, HotPatchDef>& Patches() { return patches_; }
    const Base::Dictionary<int, HotPatchDef>& Patches() const { return patches_; }
    SymbolDictionary<HotPatchDef>& PatchesBySymbol() { return patchesBySymbol_; }
    const SymbolDictionary<HotPatchDef>& PatchesBySymbol() const { return patchesBySymbol_; }
    Base::Dictionary<int, std::vector<int>>& GlobalHitLists() { return globalHitLists_; }
    const Base::Dictionary<int, std::vector<int>>& GlobalHitLists() const { return globalHitLists_; }
    SymbolDictionary<HitEventMapping>& EventMappings() { return eventMappings_; }
    const SymbolDictionary<HitEventMapping>& EventMappings() const { return eventMappings_; }

private:
    std::string name_;
    Base::Bytes hitBytes_;
    Base::Dictionary<int, int> trackDataOffsets_;
    Base::Dictionary<int, HotTrackDef> tracks_;
    Base::Dictionary<int, HotPatchDef> patches_;
    SymbolDictionary<HotPatchDef> patchesBySymbol_;
    Base::Dictionary<int, std::vector<int>> globalHitLists_;
    SymbolDictionary<HitEventMapping> eventMappings_;
};

// HIT SmartList non-repeating shuffle container matching 0057d56c.c, 005806fe.c, 005806a8.c, 00580738.c.
class HitSmartList {
public:
    std::vector<int>& Available() { return available_; }
    const std::vector<int>& Available() const { return available_; }
    std::deque<int>& Used() { return used_; }
    const std::deque<int>& Used() const { return used_; }
    int Crush = 0;
    bool HasExplicitCrush = false;

    int TotalCount() const { return static_cast<int>(available_.size() + used_.size()); }

    HitSmartList() = default;

    explicit HitSmartList(const std::vector<int>& items, std::optional<int> explicitCrush = std::nullopt);

    void Add(int id);

    void Remove(int id);

    void Clear();

    void SetCrush(int crush);

    std::optional<int> Choose(Random& rng);

private:
    std::vector<int> available_;
    std::deque<int> used_;
};

struct HitVmCommand {
    virtual ~HitVmCommand() = default;
};

struct HitStartVoiceCommand : HitVmCommand {
    HitStartVoiceCommand(int threadId, int trackId, int patchId, std::string group, bool isLoop, float gain,
                         float pan, float pitchScale, int sourceObjectId, bool isPositionalObjectTrack,
                         std::string eventName, HitBankModule* bank = nullptr)
        : ThreadId(threadId), TrackId(trackId), PatchId(patchId), Group(std::move(group)), IsLoop(isLoop),
          Gain(gain), Pan(pan), PitchScale(pitchScale), SourceObjectId(sourceObjectId),
          IsPositionalObjectTrack(isPositionalObjectTrack), EventName(std::move(eventName)), Bank(bank) {}

    int ThreadId;
    int TrackId;
    int PatchId;
    std::string Group;
    bool IsLoop;
    float Gain;
    float Pan;
    float PitchScale;
    int SourceObjectId;
    bool IsPositionalObjectTrack;
    std::string EventName;
    HitBankModule* Bank;
};

struct HitUpdateVoiceCommand : HitVmCommand {
    HitUpdateVoiceCommand(int threadId, std::int64_t voiceId, float gain, float pan, float pitchScale)
        : ThreadId(threadId), VoiceId(voiceId), Gain(gain), Pan(pan), PitchScale(pitchScale) {}

    int ThreadId;
    std::int64_t VoiceId;
    float Gain;
    float Pan;
    float PitchScale;
};

struct HitStopVoiceCommand : HitVmCommand {
    HitStopVoiceCommand(int threadId, std::int64_t voiceId) : ThreadId(threadId), VoiceId(voiceId) {}

    int ThreadId;
    std::int64_t VoiceId;
};

struct HitChainPatchCommand : HitVmCommand {
    HitChainPatchCommand(int threadId, std::int64_t voiceId, int patchId, HitBankModule* bank = nullptr)
        : ThreadId(threadId), VoiceId(voiceId), PatchId(patchId), Bank(bank) {}

    int ThreadId;
    std::int64_t VoiceId;
    int PatchId;
    HitBankModule* Bank;
};

}  // namespace SimsEngine::Formats
