#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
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

// The sound tables' strings, each stored once. The records below hold views into it (or into literals).
class StringPool {
public:
    std::string_view Add(std::string_view text) {
        if (text.empty()) return {};
        if (text.size() > left_) {
            left_ = std::max<std::size_t>(text.size(), 16384);
            blocks_.push_back(std::make_unique<char[]>(left_));
            at_ = blocks_.back().get();
        }
        char* out = at_;
        std::copy(text.begin(), text.end(), out);
        at_ += text.size();
        left_ -= text.size();
        return {out, text.size()};
    }

private:
    std::vector<std::unique_ptr<char[]>> blocks_;
    char* at_ = nullptr;
    std::size_t left_ = 0;
};

// A map kept as one sorted array: a few bytes an entry, against several times that for a hash map. Entries are
// appended and then sorted by the first lookup; of equal keys the last wins, unless Replaces says otherwise.
struct LastWins {
    template <typename V>
    static bool Replaces(const V&) { return true; }
};

template <typename K, typename V, typename Less = std::less<K>, typename Policy = LastWins>
class FlatMap {
public:
    void Add(const K& key, const V& value) {
        entries_.emplace_back(key, value);
        sorted_ = false;
    }
    const V* Find(const K& key) const {
        Sort();
        const auto at = std::lower_bound(entries_.begin(), entries_.end(), key,
                                         [](const auto& entry, const K& k) { return Less{}(entry.first, k); });
        return at == entries_.end() || Less{}(key, at->first) ? nullptr : &at->second;
    }
    // After this nothing changes until the next Add, so that lookups are safe from any thread.
    void Finish() {
        Sort();
        entries_.shrink_to_fit();
    }
    void Clear() { entries_ = {}; }

private:
    void Sort() const {
        if (sorted_) return;
        std::stable_sort(entries_.begin(), entries_.end(),
                         [](const auto& a, const auto& b) { return Less{}(a.first, b.first); });
        std::size_t kept = 0;
        for (std::size_t i = 0; i < entries_.size(); i++) {
            if (kept > 0 && !Less{}(entries_[kept - 1].first, entries_[i].first)) {
                if (Policy::Replaces(entries_[i].second)) entries_[kept - 1].second = entries_[i].second;
            } else {
                entries_[kept++] = entries_[i];
            }
        }
        entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(kept), entries_.end());
        sorted_ = true;
    }

    mutable std::vector<std::pair<K, V>> entries_;
    mutable bool sorted_ = true;
};

template <typename V>
using SymbolMap = FlatMap<std::string_view, V, Base::OrdinalIgnoreCaseLess>;

struct HotPatchDef {
    int PatchId = 0;
    std::string_view Symbol;
    std::string_view AssetPath;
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
    std::string_view Symbol;
    std::string_view Group;
    int InitialVol = 0;
    int DuckPriority = 0;
    int Spl = 0;
    int InitialPatchId = 0;
    std::string_view Tkd;
    std::optional<int> EntryOffset;
    bool IsLoopedHint = false;
    bool IsPositionalObjectTrack = false;
    HitBankModule* Bank = nullptr;
    HitBankModule* CodeBank = nullptr;
    friend bool operator==(const HotTrackDef&, const HotTrackDef&) = default;
};

struct HitEventMapping {
    std::string_view EventName;
    HitEventAction Action = HitEventAction::None;
    std::optional<int> TrackId;
    std::optional<int> MusicMode;
    HitBankModule* Bank = nullptr;
    friend bool operator==(const HitEventMapping&, const HitEventMapping&) = default;
};

// Patches by id. The sound bank links the records it owns; Set keeps a copy of its own.
class PatchTable {
public:
    void Set(int id, const HotPatchDef& patch) {
        own_.push_back(std::make_unique<HotPatchDef>(patch));
        ids_.Add(id, own_.back().get());
    }
    void Link(int id, const HotPatchDef* patch) { ids_.Add(id, patch); }
    const HotPatchDef* Find(int id) const {
        const auto* found = ids_.Find(id);
        return found == nullptr ? nullptr : *found;
    }
    void Finish() { ids_.Finish(); }

private:
    std::vector<std::unique_ptr<HotPatchDef>> own_;
    FlatMap<int, const HotPatchDef*> ids_;
};

// Track records point back at their module, so a module is neither copied nor moved.
class HitBankModule {
public:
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
    PatchTable& Patches() { return patches_; }
    const PatchTable& Patches() const { return patches_; }
    SymbolMap<const HotPatchDef*>& PatchesBySymbol() { return patchesBySymbol_; }
    Base::Dictionary<int, std::vector<int>>& GlobalHitLists() { return globalHitLists_; }
    const Base::Dictionary<int, std::vector<int>>& GlobalHitLists() const { return globalHitLists_; }

private:
    std::string name_;
    Base::Bytes hitBytes_;
    Base::Dictionary<int, int> trackDataOffsets_;
    Base::Dictionary<int, HotTrackDef> tracks_;
    PatchTable patches_;
    SymbolMap<const HotPatchDef*> patchesBySymbol_;
    Base::Dictionary<int, std::vector<int>> globalHitLists_;
};

// HIT SmartList non-repeating shuffle container matching 0057d56c.c, 005806fe.c, 005806a8.c, 00580738.c.
class HitSmartList {
public:
    std::vector<int>& Available() { return available_; }
    const std::vector<int>& Available() const { return available_; }
    std::vector<int>& Used() { return used_; }  // oldest first
    const std::vector<int>& Used() const { return used_; }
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
    std::vector<int> used_;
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
