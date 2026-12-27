#include "Base/FloatClass.hpp"
#include "SimsSimulation/RuntimeAdapters.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "SimsEngine/Formats/XaAudio.hpp"
#include "SimsEngine/Simulation/PersonAgeCategory.hpp"

namespace SimsSimulation {

using Base::Json;
using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;

namespace {

const bool LogAudio = [] {
    const char* value = std::getenv("SIMS_LOG_AUDIO");
    return value != nullptr && std::string_view(value) == "1";
}();

bool Is(std::string_view a, std::string_view b) { return Base::EqualsOrdinalIgnoreCase(a, b); }

bool StartsWith(std::string_view value, std::string_view prefix) {
    return value.size() >= prefix.size() && Is(value.substr(0, prefix.size()), prefix);
}

bool Contains(std::string_view value, std::string_view part) {
    for (std::size_t at = 0; at + part.size() <= value.size(); at++)
        if (Is(value.substr(at, part.size()), part)) return true;
    return false;
}

bool IsBlank(std::string_view value) { return Base::Trim(value).empty(); }

double Seconds(HitAudioRuntime::Clock::duration duration) { return std::chrono::duration<double>(duration).count(); }

// Random.NextDouble, from the only draw Formats::Random offers.
double NextDouble(Random& random) { return random.Next(0x7FFFFFFF) * (1.0 / 0x7FFFFFFF); }

std::int32_t Seed() { return static_cast<std::int32_t>(std::random_device{}() & 0x7FFFFFFF); }

bool IsPauseExemptEvent(std::string_view name) {
    return StartsWith(name, "event_") || StartsWith(name, "ui_") || Contains(name, "sting");
}

bool IsCarHonkEvent(std::string_view name) { return Contains(name, "honk"); }

bool ShouldPauseForSimulation(std::string_view name, std::string_view group, bool isModeMusic, int ownerId, int sourceOwnerId,
                              bool fromSimulation = false) {
    if (isModeMusic || (Is(group, "MUSIC") && ownerId <= 0)) return false;
    if (!fromSimulation && ownerId <= 0 && sourceOwnerId <= 0 && !Is(group, "AMBIENCE")) return false;
    if (IsPauseExemptEvent(name)) return false;
    return true;
}

// A HIT pitch other than the default names an absolute rate relative to 22050 Hz, which the cheap and expensive
// TV tracks use to play their 11025 Hz clips; the default pitch keeps each clip at its own recorded rate.
float HitPlaybackPitch(float hitPitch, float sourceRateScale) { return hitPitch == 1.0f ? 1.0f : hitPitch * sourceRateScale; }

int VoiceTypeValue(char code) {
    switch (code >= 'A' && code <= 'Z' ? code + ('a' - 'A') : code) {
        case 'p': return 1000;
        case 'k': return 2;
        case 'f': return 1;
        default: return 0;
    }
}

std::string_view TrimSeparators(std::string_view path) {
    while (!path.empty() && path.back() == '/') path.remove_suffix(1);
    return path;
}

bool IsGameInstallDirectory(const std::string& candidatePath, const std::optional<std::string>& gameDir) {
    try {
        const auto full = Base::GetFullPath(candidatePath);
        const auto fullCandidate = std::string(TrimSeparators(full));
        if (gameDir && !IsBlank(*gameDir)) {
            const auto game = Base::GetFullPath(*gameDir);
            if (fullCandidate == TrimSeparators(game)) return true;
        }
        return Base::FileExists(Base::Path::Combine(fullCandidate, "Sims.exe")) ||
               Base::Directory::Exists(Base::Path::Combine(fullCandidate, "SoundData"));
    } catch (const std::exception&) {
        return true;
    }
}

}  // namespace

HitAudioRuntime::HitAudioRuntime(std::string directory, std::string profile, std::function<void(const Json&)> write,
                                 std::optional<std::string> game)
    : directory_(std::move(directory)),
      profile_(std::move(profile)),
      gameDirectory_(std::move(game)),
      write_(std::move(write)),
#ifdef _EE
      // No sound on the PS2 yet, and the bank's indexes are tens of megabytes: the bank is made as for a missing game.
      soundBank_(std::nullopt, directory_) {
#else
      soundBank_(gameDirectory_, directory_) {
#endif
    try {
        Base::CreateDirectory(directory_);
    } catch (const std::exception&) {
    }
    LoadPersistedVolumes();
}

// The VM copies the sound bank's tracks and patches, so making it builds the bank's indexes (about 25 MB for the base
// game). It is made by the first sound that needs a track, and takes on the state the runtime has by then.
void HitAudioRuntime::EnsureHitVm() {
    if (hitVm_ || soundBank_.IsMock()) return;
    hitVm_ = soundBank_.CreateVm([this](int objId, int fieldId) { return GetSourceDataField(objId, fieldId); });
    hitVm_->ThreadStarted = [this](HitVm::TrackThread& child, HitVm::TrackThread* parent) { OnHitThreadStarted(child, parent); };
    hitVm_->ThreadKilled = [this](int threadId) { OnHitThreadKilled(threadId); };
    hitVm_->SetGlobalRegister(HitReg::SimSpeed, simulationSpeed_);
    hitVm_->IsPaused = paused_;
    if (seed_) hitVm_->Reseed(*seed_);
}

HitAudioRuntime::~HitAudioRuntime() = default;

int HitAudioRuntime::ActiveVoiceCount() {
    std::lock_guard lock(sync_);
    return static_cast<int>(activeVoices_.Count());
}

void HitAudioRuntime::OnHitThreadStarted(HitVm::TrackThread& child, HitVm::TrackThread* parent) {
    if (parent == nullptr) return;
    if (const auto found = pendingThreadContext_.find(parent->InstanceId); found != pendingThreadContext_.end()) {
        const auto context = found->second;
        pendingThreadContext_[child.InstanceId] = context;
    }
    if (const auto found = threadDemographicOverrides_.find(parent->InstanceId); found != threadDemographicOverrides_.end()) {
        const auto value = found->second;
        threadDemographicOverrides_[child.InstanceId] = value;
    }
    if (simulationPaused_ && hitVm_ && ShouldPauseHitThreadLocked(child)) hitVm_->SetThreadSimulationPaused(child.InstanceId, true);
}

void HitAudioRuntime::OnHitThreadKilled(int threadId) {
    pendingThreadContext_.erase(threadId);
    threadDemographicOverrides_.erase(threadId);
}

float HitAudioRuntime::AttenuationGain(float distance, float minDist, float rolloff, float maxDist) {
    if (distance <= minDist) return 1.0f;
    if (distance >= maxDist) return 0.0f;
    return minDist / (minDist + rolloff * (distance - minDist));
}

Base::Bytes HitAudioRuntime::CreateWav(int sampleRate, std::int16_t channels, std::int16_t bitsPerSample, Base::ByteSpan pcmData) {
    return XaAudio::CreateRiffWav(sampleRate, channels, bitsPerSample, pcmData);
}

template <typename Predicate>
std::vector<std::int64_t> HitAudioRuntime::VoiceIds(Predicate&& matches) const {
    std::vector<std::int64_t> ids;
    for (const auto& [id, voice] : activeVoices_)
        if (matches(*voice)) ids.push_back(id);
    return ids;
}

bool HitAudioRuntime::OwnerHasLoop(int owner, const std::string& name) const {
    const auto* ids = ownerVoices_.Find(owner);
    return ids != nullptr && std::any_of(ids->begin(), ids->end(), [&](std::int64_t id) {
        const auto voice = Voice(id);
        return voice && voice->IsLoop && Is(voice->Name, name);
    });
}

HitAudioRuntime::ThreadContext HitAudioRuntime::ContextOr(int threadId, ThreadContext fallback) const {
    const auto found = pendingThreadContext_.find(threadId);
    return found != pendingThreadContext_.end() ? found->second : fallback;
}

void HitAudioRuntime::StealVoiceIfFull() {
    if (activeVoices_.Count() < MaxVoices) return;
    const auto rank = [](const VoiceInstance& v) {
        return Is(v.Group, "MUSIC") && v.OwnerId <= 0 ? 2 : v.IsLoop || StartsWith(v.Name, "ui_") ? 1 : 0;
    };
    VoicePointer victim;
    for (const auto& [id, v] : activeVoices_) {
        if (!victim || rank(*v) < rank(*victim) || (rank(*v) == rank(*victim) && v->StartTime < victim->StartTime)) victim = v;
    }
    if (victim) StopVoice(victim->VoiceId);
}

void HitAudioRuntime::Command(const char* command, std::int64_t voiceId) {
    write_(Json::Object({{"type", "audio"}, {"command", command}, {"voice", static_cast<long long>(voiceId)}}));
}

void HitAudioRuntime::EmitVoice(const VoiceInstance& voice, const char* command) {
    write_(Json::Object({{"type", "audio"},
                         {"command", command},
                         {"voice", static_cast<long long>(voice.VoiceId)},
                         {"file", voice.File},
                         {"duration", voice.Duration},
                         {"group", voice.Group},
                         {"volume", voice.Volume},
                         {"pan", voice.Pan},
                         {"loop", voice.IsLoop},
                         {"ownerID", voice.OwnerId},
                         {"spatial", voice.Spatial},
                         {"zoom", voice.Zoom},
                         {"pitchScale", voice.PitchScale}}));
}

void HitAudioRuntime::StopVoice(std::int64_t voiceId, bool killHitThread) {
    if (const auto mapping = voiceToThread_.find(voiceId); mapping != voiceToThread_.end()) {
        const int threadId = mapping->second;
        voiceToThread_.erase(mapping);
        if (const auto mapped = threadToVoice_.find(threadId); mapped != threadToVoice_.end() && mapped->second == voiceId)
            threadToVoice_.erase(mapped);
        if (killHitThread && hitVm_) hitVm_->KillThread(threadId);
    }
    if (const auto voice = Voice(voiceId)) {
        activeVoices_.Remove(voiceId);
        if (auto* list = ownerVoices_.Find(voice->OwnerId)) {
            std::erase(*list, voiceId);
            if (list->empty()) ownerVoices_.Remove(voice->OwnerId);
        }
        Command("stop", voiceId);
    }
}

bool HitAudioRuntime::IsModeMusicEvent(const std::string& name, const std::string& group, bool isPositional) {
    return soundBank_.GetMusicMode(name).has_value() ||
           (soundBank_.IsMock() && Is(group, "MUSIC") && !isPositional && !StartsWith(name, "sting"));
}

void HitAudioRuntime::StopNonPositionalMusic() {
    for (const auto id : VoiceIds([](const VoiceInstance& v) { return v.IsModeMusic; })) StopVoice(id);
}

std::string HitAudioRuntime::LotAmbienceEvent(std::int16_t house) {
    if (house == 28 || house == 29 || (house >= 46 && house <= 48)) return "setambience_beach";
    if ((house >= 21 && house <= 30) || (house >= 43 && house <= 45)) return "setambience_park";
    if (house >= 90 && house <= 92) return "setambience_magictown";
    return "setambience_backyard";
}

bool HitAudioRuntime::Play(const std::string& name, std::optional<int> ownerID) {
    if (!enabled_ || IsBlank(name)) return false;
    std::lock_guard lock(sync_);
    if (!soundBank_.IsMock() && HandleSpecialControlEventLocked(name, ownerID)) return true;

    if (const auto killedSymbol = soundBank_.GetKilledTrackSymbol(name)) {
        StopVoicesByCueName(*killedSymbol);
        return true;
    }

    if (!soundBank_.IsMock() && (!ownerID || *ownerID <= 0) && StartsWith(name, "setambience_") &&
        StartAmbience(name, ownerID.value_or(NeighborhoodOwnerID)))
        return true;

    if (!soundBank_.IsMock() && !soundBank_.GetMusicMode(name) && !Is(name, "play_piano") && !Is(name, "piano_play")) {
        if (const auto* hotTrack = soundBank_.GetTrackForEvent(name)) {
            const int argOwner = ownerID.value_or(0);
            const int checkOwner = ownerID && *ownerID < 0       ? *ownerID
                                   : !hotTrack->IsPositionalObjectTrack ? NeighborhoodOwnerID
                                                                        : ownerID.value_or(NeighborhoodOwnerID);
            if (!Is(hotTrack->Group, "MUSIC") && checkOwner != 0 && OwnerHasLoop(checkOwner, name)) return true;

            const bool isSpatialHint = hotTrack->IsPositionalObjectTrack && ((ownerID && *ownerID > 0) || hotTrack->Group == "VOX");
            const bool isVoxTrack = hotTrack->Group == "VOX";
            if (StartHitTrackLocked(*hotTrack, name, argOwner, checkOwner, isSpatialHint, isSpatialHint, std::nullopt)) return true;
            if (isVoxTrack) return false;
        }
    }

    const auto res = soundBank_.Resolve(name);
    if (!res) return false;

    const bool isVox = soundBank_.IsDemographicVoxEvent(name);
    const std::string group = isVox ? "VOX" : res->Group;
    const bool isModeMusic = IsModeMusicEvent(name, group, res->IsPositionalObjectTrack);
    if (isModeMusic) StopNonPositionalMusic();
    const bool isSpatial = res->IsPositionalObjectTrack && ((ownerID && *ownerID > 0) || isVox);
    const int owner = ownerID && *ownerID < 0        ? *ownerID
                      : !res->IsPositionalObjectTrack ? NeighborhoodOwnerID
                                                      : ownerID.value_or(NeighborhoodOwnerID);

    if (res->IsLoop && !Is(group, "MUSIC") && owner != 0 && OwnerHasLoop(owner, name)) return true;

    EmitNewVoiceLocked({.Name = name,
                        .File = res->RelativePath,
                        .Group = group,
                        .Duration = res->Duration,
                        .IsLoop = res->IsLoop,
                        .IsPlaylist = res->IsPlaylist,
                        .Owner = owner,
                        .Spatial = isSpatial,
                        .Zoom = isSpatial,
                        .BaseScale = res->VolumeScale,
                        .PitchScale = res->PitchScale,
                        .IsModeMusic = isModeMusic});
    return true;
}

void HitAudioRuntime::SetSpeakerDemographic(std::int16_t speakerId, char voiceCode) {
    std::lock_guard lock(sync_);
    speakerDemographics_[speakerId] = voiceCode;
}

void HitAudioRuntime::StopVoicesByCueName(const std::string& cueName) {
    for (const auto id : VoiceIds([&](const VoiceInstance& v) { return Is(v.Name, cueName); })) StopVoice(id);
}

bool HitAudioRuntime::PlayForSimulationObject(const std::string& name, std::int16_t ownerID, bool pan, bool zoom,
                                              std::optional<char> voiceTypeOverride, std::optional<int> pianoSkillLevel) {
    if (!enabled_ || ownerID < 0 || IsBlank(name)) return false;
    std::lock_guard lock(sync_);
    if (!soundBank_.IsMock() && HandleSpecialControlEventLocked(name, ownerID)) return true;

    if (const auto killedSymbol = soundBank_.GetKilledTrackSymbol(name)) {
        StopVoicesByCueName(*killedSymbol);
        return true;
    }

    const auto now = Clock::now();
    if (SuppressActiveDuplicates) {
        std::vector<VoicePointer> snapshot;
        for (const auto& [id, voice] : activeVoices_) snapshot.push_back(voice);
        for (const auto& active : snapshot) {
            if (!active->IsLoop && !active->IsPlaylist && !active->ManagedByHitVm && !paused_ && !active->PausedBySimulation) {
                const float effectiveDuration = active->Duration / std::clamp(active->PitchScale, 0.0625f, 4.0f);
                if (Seconds(now - active->StartTime) >= effectiveDuration) StopVoice(active->VoiceId);
            }
        }
    }

    const bool isVox = soundBank_.IsDemographicVoxEvent(name);
    if (isVox && ownerID <= 0) return false;

    if (SuppressActiveDuplicates) {
        if (ownerID > 0) {
            if (const auto* activeForOwner = ownerVoices_.Find(ownerID)) {
                for (const auto id : *activeForOwner) {
                    const auto existing = Voice(id);
                    if (!existing) continue;
                    if (Is(existing->Name, name)) return true;
                    if (isVox && Is(existing->Group, "VOX")) return true;
                }
            }
            for (const auto& [id, existing] : activeVoices_)
                if (existing->SourceOwnerId == ownerID && Is(existing->Name, name)) return true;
        }

        if (simulationSpeed_ > 1 && !isVox) {
            for (const auto& [id, existing] : activeVoices_) {
                if ((existing->OwnerId > 0 || existing->SourceOwnerId > 0) && !Is(existing->Group, "VOX") && Is(existing->Name, name))
                    return true;
            }
            if (ownerID > 0 && IsCarHonkEvent(name)) {
                if (const auto lastHonk = lastCarHonkByOwner_.find(ownerID); lastHonk != lastCarHonkByOwner_.end()) {
                    const double cooldownSeconds = simulationSpeed_ >= 10 ? 8.0 : 5.0;
                    if (Seconds(now - lastHonk->second) < cooldownSeconds) return true;
                }
            }
        }
    }

    if (!soundBank_.IsMock() && !soundBank_.GetMusicMode(name) && !Is(name, "play_piano") && !Is(name, "piano_play")) {
        if (const auto* hotTrack = soundBank_.GetTrackForEvent(name)) {
            const bool trackPositional = isVox || hotTrack->IsPositionalObjectTrack;
            if (trackPositional && ownerID <= 0) return false;
            const int trackOwner = trackPositional ? static_cast<int>(ownerID) : NeighborhoodOwnerID;

            if (trackPositional && OwnerHasLoop(ownerID, name)) return true;

            if (StartHitTrackLocked(*hotTrack, name, ownerID, trackOwner, trackPositional && pan, trackPositional && zoom,
                                    voiceTypeOverride, true)) {
                if (isVox) speakerVoiceHistory_[ownerID] = {name, 1, now};
                return true;
            }
            if (isVox) return false;
        }
    }

    std::optional<SoundResolution> res;
    if (isVox) {
        char voiceCode = 'm';
        if (voiceTypeOverride) {
            voiceCode = *voiceTypeOverride;
        } else if (const auto found = speakerDemographics_.find(ownerID); found != speakerDemographics_.end()) {
            voiceCode = found->second;
        }
        std::optional<int> variation;
        if (soundBank_.IsMock()) variation = 1;

        if (const auto history = speakerVoiceHistory_.find(ownerID); history != speakerVoiceHistory_.end()) {
            if (Is(history->second.LastEvent, name) && Seconds(now - history->second.LastTime) < 3.0) {
                if (soundBank_.IsMock()) variation = history->second.LastVariation == 1 ? 2 : 1;
            }
        }

        res = soundBank_.ResolveVoice(name, static_cast<char16_t>(voiceCode), variation);
        if (res) speakerVoiceHistory_[ownerID] = {name, variation.value_or(1), now};
    } else {
        res = soundBank_.Resolve(name, pianoSkillLevel);
    }

    if (!res) return false;

    const std::string group = isVox ? "VOX" : res->Group;
    const bool isPositional = isVox || res->IsPositionalObjectTrack;
    if (isPositional && ownerID <= 0) return false;
    const bool isModeMusic = IsModeMusicEvent(name, group, isPositional);
    const bool loop = res->IsLoop || (soundBank_.IsMock() && isPositional && Contains(name, "loop"));

    const int effectiveOwner = isPositional ? static_cast<int>(ownerID) : NeighborhoodOwnerID;

    if (isPositional) {
        if (const auto* found = ownerVoices_.Find(ownerID); found != nullptr && !found->empty()) {
            const std::vector<std::int64_t> existingIds = *found;
            if ((loop || res->IsPlaylist) && std::any_of(existingIds.begin(), existingIds.end(), [&](std::int64_t id) {
                    const auto v = Voice(id);
                    return v && Is(v->Name, name);
                }))
                return true;
            if (!soundBank_.IsMock() && (loop || res->IsPlaylist) && Is(group, "MUSIC")) {
                std::vector<std::int64_t> old;
                for (const auto id : existingIds) {
                    const auto v = Voice(id);
                    if (v && (v->IsLoop || v->IsPlaylist) && Is(v->Group, "MUSIC")) old.push_back(id);
                }
                for (const auto id : old) StopVoice(id);
            }
        }
    } else if (isModeMusic) {
        StopNonPositionalMusic();
    } else if (loop && effectiveOwner != 0 && OwnerHasLoop(effectiveOwner, name)) {
        return true;
    }

    EmitNewVoiceLocked({.Name = name,
                        .File = res->RelativePath,
                        .Group = group,
                        .Duration = res->Duration,
                        .IsLoop = loop,
                        .IsPlaylist = res->IsPlaylist,
                        .Owner = effectiveOwner,
                        .Spatial = isPositional && pan,
                        .Zoom = isPositional && zoom,
                        .BaseScale = res->VolumeScale,
                        .PitchScale = res->PitchScale,
                        .IsModeMusic = isModeMusic,
                        .SourceOwnerId = ownerID,
                        .FromSimulation = true});
    return true;
}

void HitAudioRuntime::PlayResource(const std::string&, int ownerID, const std::string& cue, bool) {
    if (!enabled_ || ownerID <= 0) return;
    PlayForSimulationObject(cue, static_cast<std::int16_t>(ownerID), true, true);
}

void HitAudioRuntime::StopResource(int ownerID, const std::string& cue) {
    if (IsBlank(cue)) {
        RemoveOwner(ownerID);
        return;
    }
    std::lock_guard lock(sync_);
    if (const auto* list = ownerVoices_.Find(ownerID)) {
        const std::vector<std::int64_t> ids = *list;
        for (const auto id : ids) {
            const auto voice = Voice(id);
            if (voice && Is(voice->Name, cue)) StopVoice(id);
        }
    }
}

void HitAudioRuntime::RemoveOwner(int ownerID) {
    std::lock_guard lock(sync_);
    lastCarHonkByOwner_.erase(ownerID);
    if (ambience_ && ambience_->OwnerId() == ownerID) ambience_.reset();
    if (const auto* list = ownerVoices_.Find(ownerID)) {
        const std::vector<std::int64_t> ids = *list;
        ownerVoices_.Remove(ownerID);
        for (const auto id : ids) StopVoice(id);
    }
    if (ownerID > 0) {
        for (const auto id : VoiceIds(
                 [&](const VoiceInstance& v) { return v.SourceOwnerId == ownerID && !Is(v.Name, "sting_fire"); }))
            StopVoice(id);
    }
    if (hitVm_) hitVm_->KillThreadsForOwner(ownerID);
    DrainHitVmCommands(ownerID, true, true);
}

void HitAudioRuntime::End(std::int64_t voiceID) {
    std::lock_guard lock(sync_);
    const auto voice = Voice(voiceID);
    if (!voice) return;
    activeVoices_.Remove(voiceID);
    if (auto* list = ownerVoices_.Find(voice->OwnerId)) {
        std::erase(*list, voiceID);
        if (list->empty()) ownerVoices_.Remove(voice->OwnerId);
    }

    if (voice->ManagedByHitVm && hitVm_) {
        voiceToThread_.erase(voiceID);
        if (const auto mapped = threadToVoice_.find(voice->HitThreadId); mapped != threadToVoice_.end() && mapped->second == voiceID)
            threadToVoice_.erase(mapped);
        hitVm_->OnVoiceEnded(voiceID);
        const auto context = ContextOr(voice->HitThreadId, {voice->OwnerId, voice->Spatial, voice->Zoom, voice->FromSimulation});
        DrainHitVmCommands(context.OwnerId, context.Spatial, context.Zoom);
    } else if (voice->IsPlaylist) {
        if (voice->OwnerId > 0)
            PlayForSimulationObject(voice->Name, static_cast<std::int16_t>(voice->OwnerId), voice->Spatial, voice->Zoom);
        else
            Play(voice->Name, voice->OwnerId);
    }
}

void HitAudioRuntime::Enable(bool enabled) {
    std::lock_guard lock(sync_);
    if (enabled_ == enabled) return;
    enabled_ = enabled;
    if (!enabled) Reset();
}

float HitAudioRuntime::MasterVolume(const std::string& group, float fallback) const {
    for (const auto& [name, volume] : volumes_)
        if (Is(name, group)) return volume;
    return fallback;
}

void HitAudioRuntime::SetVolume(const std::string& group, float volume) {
    std::lock_guard lock(sync_);
    const auto normalizedGroup = Base::ToUpperInvariant(group);
    const auto entry = std::find_if(volumes_.begin(), volumes_.end(), [&](const auto& v) { return v.first == normalizedGroup; });
    if (entry == volumes_.end() || !Base::IsFinite(volume) || volume < 0.0f || volume > 1.0f)
        throw Base::ArgumentException("Invalid audio group volume");

    entry->second = volume;
    SavePersistedVolumes();
    for (const auto& [id, voice] : activeVoices_) {
        if (!Is(voice->Group, normalizedGroup)) continue;
        voice->Volume = std::clamp(volume * voice->BaseScale, 0.0f, 1.0f);
        EmitVoiceUpdateLocked(*voice);
    }
}

void HitAudioRuntime::StopGroup(const std::string& group) {
    if (IsBlank(group)) return;
    std::lock_guard lock(sync_);
    for (const auto id : VoiceIds([&](const VoiceInstance& v) { return Is(v.Group, group); })) StopVoice(id);
}

void HitAudioRuntime::StopModeMusic() {
    std::lock_guard lock(sync_);
    StopNonPositionalMusic();
}

void HitAudioRuntime::SetSimulationSpeed(int speed) {
    std::lock_guard lock(sync_);
    simulationSpeed_ = std::max(0, speed);
    if (hitVm_) hitVm_->SetGlobalRegister(HitReg::SimSpeed, simulationSpeed_);
}

void HitAudioRuntime::SetMusicModeActive(bool active) {
    std::lock_guard lock(sync_);
    if (musicModeActive_ == active) return;
    musicModeActive_ = active;
    const auto now = Clock::now();
    if (!active && !simulationPaused_ && !paused_ && ambience_) ambience_->OnUnpaused(now);
    for (const auto& [id, voice] : activeVoices_) {
        if (!Is(voice->Group, "AMBIENCE")) continue;
        if (active && !voice->PausedBySimulation && !paused_) {
            voice->PausedBySimulation = true;
            voice->PausedAt = now;
            Command("pause", voice->VoiceId);
        } else if (!active && !simulationPaused_ && !paused_ && voice->PausedBySimulation) {
            voice->PausedBySimulation = false;
            if (voice->PausedAt) {
                voice->StartTime += now - *voice->PausedAt;
                voice->PausedAt.reset();
            }
            Command("resume", voice->VoiceId);
        }
    }
}

bool HitAudioRuntime::ShouldPauseHitThreadLocked(HitVm::TrackThread& thread) {
    const std::string group(thread.Track.Group);
    const bool isVox = Is(group, "VOX") || soundBank_.IsDemographicVoxEvent(thread.EventName);
    const bool isPositional = isVox || thread.Track.IsPositionalObjectTrack;
    const bool isModeMusic = IsModeMusicEvent(thread.EventName, group, isPositional);
    int ownerId = thread.VoiceOwnerId;
    int sourceOwnerId = thread.SourceObjectId > 0 ? thread.SourceObjectId : (ownerId > 0 ? ownerId : 0);
    bool fromSimulation = false;
    if (const auto found = pendingThreadContext_.find(thread.InstanceId); found != pendingThreadContext_.end()) {
        const auto& context = found->second;
        if (ownerId <= 0 && context.OwnerId > 0) ownerId = context.OwnerId;
        if (sourceOwnerId <= 0 && context.OwnerId > 0) sourceOwnerId = context.OwnerId;
        fromSimulation = context.FromSimulation;
    }
    return ShouldPauseForSimulation(thread.EventName, group, isModeMusic, ownerId, sourceOwnerId, fromSimulation);
}

void HitAudioRuntime::SetSimulationPaused(bool paused, bool blockingDialog) {
    std::lock_guard lock(sync_);
    if (simulationPaused_ == paused) return;
    simulationPaused_ = paused;
    const auto now = Clock::now();
    const auto shouldPause = [this](HitVm::TrackThread& thread) { return ShouldPauseHitThreadLocked(thread); };
    if (paused) {
        if (hitVm_) hitVm_->SetSimulationPaused(shouldPause, true);
        for (const auto& [id, voice] : activeVoices_) {
            if (voice->PausedBySimulation) continue;
            if (!ShouldPauseForSimulation(voice->Name, voice->Group, voice->IsModeMusic, voice->OwnerId, voice->SourceOwnerId,
                                          voice->FromSimulation))
                continue;
            if (blockingDialog && !voice->IsLoop && Seconds(now - voice->StartTime) < 0.5) continue;

            voice->PausedBySimulation = true;
            voice->PausedAt = now;
            Command("pause", voice->VoiceId);
        }
    } else {
        if (ambience_) ambience_->OnUnpaused(now);
        if (hitVm_) hitVm_->SetSimulationPaused(shouldPause, false);
        for (const auto& [id, voice] : activeVoices_) {
            if (!voice->PausedBySimulation) continue;
            if (musicModeActive_ && Is(voice->Group, "AMBIENCE")) continue;
            voice->PausedBySimulation = false;
            if (voice->PausedAt) {
                voice->StartTime += now - *voice->PausedAt;
                voice->PausedAt.reset();
            }
            Command("resume", voice->VoiceId);
        }
    }
}

void HitAudioRuntime::SetPaused(bool paused) {
    std::lock_guard lock(sync_);
    if (paused_ == paused) return;
    paused_ = paused;
    const auto now = Clock::now();
    if (hitVm_) hitVm_->IsPaused = paused;
    if (paused) {
        globalPausedAt_ = now;
    } else if (globalPausedAt_) {
        const auto delta = now - *globalPausedAt_;
        for (const auto& [id, voice] : activeVoices_) voice->StartTime += delta;
        globalPausedAt_.reset();
        lastVmTick_ = now;
    }
    const char* command = paused ? "pause" : "resume";
    for (const auto& [id, voice] : activeVoices_) Command(command, voice->VoiceId);
}

void HitAudioRuntime::Reset() {
    std::lock_guard lock(sync_);
    ambience_.reset();
    musicModeActive_ = false;
    globalPausedAt_.reset();
    lastVmTick_ = Clock::now();
    activeVoices_.Clear();
    ownerVoices_.Clear();
    lastCarHonkByOwner_.clear();
    threadToVoice_.clear();
    voiceToThread_.clear();
    pendingThreadContext_.clear();
    threadDemographicOverrides_.clear();
    lastVmDuckPriority_ = 0;
    if (hitVm_) {
        hitVm_->Reset();
        hitVm_->DrainCommands();
    }
    write_(Json::Object({{"type", "audio"}, {"command", "reset"}}));
}

void HitAudioRuntime::Tick(SimulationWorld& world) {
    std::lock_guard lock(sync_);
    lastWorld_ = &world;
    if (!enabled_ || paused_) return;
    std::vector<int> owners;
    for (const auto& [owner, ids] : ownerVoices_) owners.push_back(owner);
    for (const int owner : owners) {
        if (owner > 0 && world.ObjectById(static_cast<std::int16_t>(owner)) == nullptr) RemoveOwner(owner);
    }
    Tick();
}

void HitAudioRuntime::Tick() {
    std::lock_guard lock(sync_);
    if (!enabled_ || paused_) return;
    const auto now = Clock::now();
    if (hitVm_) {
        const auto dt = static_cast<float>(std::clamp(Seconds(now - lastVmTick_), 0.0, 0.1));
        lastVmTick_ = now;
        if (dt > 0.0f) {
            hitVm_->Tick(dt);
            DrainHitVmCommands(NeighborhoodOwnerID, false, false);
        }
    }
    if (!simulationPaused_ && !musicModeActive_ && ambience_) ambience_->Advance(now);
    std::vector<VoicePointer> snapshot;
    for (const auto& [id, voice] : activeVoices_) snapshot.push_back(voice);
    for (const auto& voice : snapshot) {
        if (voice->PausedBySimulation) continue;
        if (voice->IsPlaylist || voice->ManagedByHitVm) continue;
        const bool shouldExpire = !voice->IsLoop || Is(voice->Group, "AMBIENCE");
        const float effectiveDuration = voice->Duration / std::clamp(voice->PitchScale, 0.0625f, 4.0f);
        if (shouldExpire && Seconds(now - voice->StartTime) >= effectiveDuration) StopVoice(voice->VoiceId);
    }
}

void HitAudioRuntime::KillOwnerNonAmbienceSoundsLocked(int ownerId) {
    if (ownerId <= 0) return;
    if (const auto* list = ownerVoices_.Find(ownerId)) {
        const std::vector<std::int64_t> ids = *list;
        for (const auto id : ids) {
            const auto v = Voice(id);
            if (v && !Is(v->Group, "AMBIENCE")) StopVoice(id);
        }
    }
    for (const auto id :
         VoiceIds([&](const VoiceInstance& v) { return v.SourceOwnerId == ownerId && !Is(v.Group, "AMBIENCE"); }))
        StopVoice(id);
    if (hitVm_) hitVm_->KillThreadsForOwner(ownerId);
    DrainHitVmCommands(ownerId, true, true);
}

bool HitAudioRuntime::HandleSpecialControlEventLocked(const std::string& name, std::optional<int> ownerID) {
    const auto mode = soundBank_.GetMusicMode(name);
    if (mode && (*mode == 0 || (*mode >= 7 && *mode <= 9))) {
        StopNonPositionalMusic();
        if (*mode == 0)
            SetMusicModeActive(false);
        else if (*mode == 7 || *mode == 8)
            SetMusicModeActive(true);
        return true;
    }

    const auto* mapping = soundBank_.GetEventMapping(name);
    if (mapping == nullptr) return false;
    switch (mapping->Action) {
        case HitEventAction::KillInstance:
        case HitEventAction::TurnOffTv:
            if (ownerID && *ownerID > 0) KillOwnerNonAmbienceSoundsLocked(*ownerID);
            return true;
        case HitEventAction::TurnOnTv:
            if (ownerID && *ownerID > 0) KillOwnerNonAmbienceSoundsLocked(*ownerID);
            return false;
        case HitEventAction::KillAll: {
            for (const auto id : VoiceIds([](const VoiceInstance&) { return true; })) StopVoice(id);
            threadToVoice_.clear();
            voiceToThread_.clear();
            pendingThreadContext_.clear();
            threadDemographicOverrides_.clear();
            lastVmDuckPriority_ = 0;
            if (hitVm_) {
                hitVm_->Reset();
                hitVm_->DrainCommands();
            }
            return true;
        }
        case HitEventAction::SndobCancelNote: {
            const int targetOwner = ownerID.value_or(NeighborhoodOwnerID);
            const auto fading = [this](const VoiceInstance& v) {
                if (!v.ManagedByHitVm || !hitVm_) return 0;
                const auto thread = hitVm_->GetThread(v.HitThreadId);
                return thread && thread->FadeKillPending ? 1 : 0;
            };
            VoicePointer station;
            for (const auto& [id, v] : activeVoices_) {
                if (v->OwnerId != targetOwner || !(v->ManagedByHitVm || v->IsPlaylist) ||
                    !(Is(v->Group, "MUSIC") || StartsWith(v->Name, "tv_")))
                    continue;
                if (!station || fading(*v) < fading(*station) || (fading(*v) == fading(*station) && v->VoiceId > station->VoiceId))
                    station = v;
            }
            if (station) {
                const auto id = station->VoiceId;
                StopVoice(id, !station->ManagedByHitVm);
                if (station->ManagedByHitVm && hitVm_) {
                    hitVm_->OnVoiceEnded(id);
                    const auto context =
                        ContextOr(station->HitThreadId, {station->OwnerId, station->Spatial, station->Zoom, station->FromSimulation});
                    DrainHitVmCommands(context.OwnerId, context.Spatial, context.Zoom);
                } else if (station->IsPlaylist) {
                    if (station->OwnerId > 0)
                        PlayForSimulationObject(station->Name, static_cast<std::int16_t>(station->OwnerId), station->Spatial,
                                                station->Zoom);
                    else
                        Play(station->Name, station->OwnerId);
                }
            }
            return true;
        }
        default:
            return false;
    }
}

bool HitAudioRuntime::StartHitTrackLocked(const HotTrackDef& track, const std::string& eventName, int arg1, int ownerId,
                                          bool spatial, bool zoom, std::optional<char> voiceTypeOverride, bool fromSimulation) {
    EnsureHitVm();
    if (!hitVm_) return false;
    const auto beforeSeq = sequence_;
    const auto thread = hitVm_->StartTrack(track, arg1, 0, 0, 0, eventName, false, ownerId);
    if (!thread) return false;
    pendingThreadContext_[thread->InstanceId] = {ownerId, spatial, zoom, fromSimulation};
    if (voiceTypeOverride) threadDemographicOverrides_[thread->InstanceId] = {arg1, *voiceTypeOverride};
    hitVm_->RunInitialBurst(*thread);
    std::unordered_set<int> failedPatchThreads;
    DrainHitVmCommands(ownerId, spatial, zoom, &failedPatchThreads);
    for (const int failed : failedPatchThreads) hitVm_->KillThread(failed);
    if (sequence_ == beforeSeq && !failedPatchThreads.empty()) {
        hitVm_->KillThread(thread->InstanceId);
        DrainHitVmCommands(ownerId, spatial, zoom);
        return false;
    }
    if (!failedPatchThreads.empty()) DrainHitVmCommands(ownerId, spatial, zoom);
    if (simulationPaused_) {
        if (const auto running = hitVm_->GetThread(thread->InstanceId); running && ShouldPauseHitThreadLocked(*running))
            hitVm_->SetThreadSimulationPaused(running->InstanceId, true);
    }
    return sequence_ > beforeSeq || hitVm_->GetThread(thread->InstanceId) != nullptr;
}

void HitAudioRuntime::DrainHitVmCommands(int defaultOwnerId, bool pan, bool zoom, std::unordered_set<int>* failedPatchThreads) {
    if (!hitVm_) return;
    for (const auto& command : hitVm_->DrainCommands()) {
        if (const auto* start = dynamic_cast<const HitStartVoiceCommand*>(command.get())) {
            const auto res = soundBank_.ResolvePatchById(start->PatchId, start->Group, start->IsLoop, start->IsPositionalObjectTrack,
                                                         start->PitchScale, start->Gain, start->TrackId, start->Bank);
            if (!res) {
                hitVm_->ClearPendingVoiceBind(start->ThreadId);
                if (failedPatchThreads != nullptr) failedPatchThreads->insert(start->ThreadId);
                continue;
            }

            const auto context = ContextOr(start->ThreadId, {defaultOwnerId, pan, zoom, false});
            pendingThreadContext_[start->ThreadId] = context;

            const bool isVox = res->Group == "VOX" || soundBank_.IsDemographicVoxEvent(start->EventName);
            const bool isPositional = isVox || res->IsPositionalObjectTrack;
            const int effectiveOwner = context.OwnerId < 0 ? context.OwnerId
                                       : isPositional      ? (start->SourceObjectId > 0 ? start->SourceObjectId : context.OwnerId)
                                                           : NeighborhoodOwnerID;

            const bool isModeMusic = IsModeMusicEvent(start->EventName, res->Group, isPositional);
            const int sourceOwnerId =
                start->SourceObjectId > 0 ? start->SourceObjectId : (context.OwnerId > 0 ? context.OwnerId : 0);
            if (isModeMusic) {
                StopNonPositionalMusic();
            } else if (!soundBank_.IsMock() && isPositional && effectiveOwner > 0 && Is(res->Group, "MUSIC")) {
                if (const auto* stations = ownerVoices_.Find(effectiveOwner)) {
                    std::vector<std::int64_t> old;
                    for (const auto id : *stations) {
                        const auto v = Voice(id);
                        if (v && Is(v->Group, "MUSIC") && v->HitThreadId != start->ThreadId) old.push_back(id);
                    }
                    for (const auto id : old) StopVoice(id);
                }
            }

            const auto voiceId = EmitNewVoiceLocked({.Name = start->EventName,
                                                     .File = res->RelativePath,
                                                     .Group = res->Group,
                                                     .Duration = res->Duration,
                                                     .IsLoop = res->IsLoop,
                                                     .Owner = effectiveOwner,
                                                     .Spatial = isPositional && context.Spatial,
                                                     .Zoom = isPositional && context.Zoom,
                                                     .BaseScale = start->Gain,
                                                     .Pan = start->Pan,
                                                     .PitchScale = HitPlaybackPitch(start->PitchScale, res->SourceRateScale),
                                                     .ManagedByHitVm = true,
                                                     .HitThreadId = start->ThreadId,
                                                     .IsModeMusic = isModeMusic,
                                                     .SourceOwnerId = sourceOwnerId,
                                                     .FromSimulation = context.FromSimulation,
                                                     .SourceRateScale = res->SourceRateScale,
                                                     .HitPitchScale = start->PitchScale});

            threadToVoice_[start->ThreadId] = voiceId;
            voiceToThread_[voiceId] = start->ThreadId;
            hitVm_->BindVoice(start->ThreadId, voiceId);
        } else if (const auto* update = dynamic_cast<const HitUpdateVoiceCommand*>(command.get())) {
            if (const auto voice = Voice(update->VoiceId)) {
                voice->BaseScale = std::clamp(update->Gain, 0.0f, 1.0f);
                voice->Pan = std::clamp(update->Pan, -1.0f, 1.0f);
                voice->HitPitchScale = update->PitchScale;
                voice->PitchScale = std::clamp(HitPlaybackPitch(update->PitchScale, voice->SourceRateScale), 0.0625f, 4.0f);
                voice->Volume = std::clamp(MasterVolume(voice->Group, 0.8f) * voice->BaseScale, 0.0f, 1.0f);
                EmitVoiceUpdateLocked(*voice);
            }
        } else if (const auto* stop = dynamic_cast<const HitStopVoiceCommand*>(command.get())) {
            StopVoice(stop->VoiceId, false);
        } else if (const auto* chain = dynamic_cast<const HitChainPatchCommand*>(command.get())) {
            const auto oldVoice = Voice(chain->VoiceId);
            if (!oldVoice) continue;
            const auto context =
                ContextOr(chain->ThreadId, {oldVoice->OwnerId, oldVoice->Spatial, oldVoice->Zoom, oldVoice->FromSimulation});
            StopVoice(chain->VoiceId, false);
            const auto res = soundBank_.ResolvePatchById(chain->PatchId, oldVoice->Group, oldVoice->IsLoop,
                                                         oldVoice->Spatial || oldVoice->OwnerId > 0, oldVoice->HitPitchScale,
                                                         oldVoice->BaseScale, std::nullopt, chain->Bank);
            if (!res) continue;
            const auto next = EmitNewVoiceLocked({.Name = oldVoice->Name,
                                                  .File = res->RelativePath,
                                                  .Group = res->Group,
                                                  .Duration = res->Duration,
                                                  .IsLoop = res->IsLoop,
                                                  .Owner = context.OwnerId,
                                                  .Spatial = context.Spatial,
                                                  .Zoom = context.Zoom,
                                                  .BaseScale = oldVoice->BaseScale,
                                                  .Pan = oldVoice->Pan,
                                                  .PitchScale = HitPlaybackPitch(oldVoice->HitPitchScale, res->SourceRateScale),
                                                  .ManagedByHitVm = true,
                                                  .HitThreadId = chain->ThreadId,
                                                  .IsModeMusic = oldVoice->IsModeMusic,
                                                  .SourceOwnerId = oldVoice->SourceOwnerId,
                                                  .FromSimulation = oldVoice->FromSimulation,
                                                  .SourceRateScale = res->SourceRateScale,
                                                  .HitPitchScale = oldVoice->HitPitchScale});
            threadToVoice_[chain->ThreadId] = next;
            voiceToThread_[next] = chain->ThreadId;
            hitVm_->BindVoice(chain->ThreadId, next);
        }
    }

    // Propagate global ducking (0057fa52.c:50-56) to non-VM mode music voices as well.
    const int currentDuck = hitVm_->MainDuckPriority();
    if (currentDuck != lastVmDuckPriority_) {
        lastVmDuckPriority_ = currentDuck;
        const float duckFactor = currentDuck > 10 ? 0.5f : 1.0f;
        for (const auto& [id, voice] : activeVoices_) {
            if (!voice->ManagedByHitVm && voice->IsModeMusic) {
                voice->BaseScale = duckFactor;
                voice->Volume = std::clamp(MasterVolume("MUSIC", 0.8f) * duckFactor, 0.0f, 1.0f);
                EmitVoiceUpdateLocked(*voice);
            }
        }
    }
}

void HitAudioRuntime::Register(const VoicePointer& voice) {
    activeVoices_.Set(voice->VoiceId, voice);
    if (voice->OwnerId == 0) return;
    if (auto* list = ownerVoices_.Find(voice->OwnerId))
        list->push_back(voice->VoiceId);
    else
        ownerVoices_.Set(voice->OwnerId, {voice->VoiceId});
}

std::int64_t HitAudioRuntime::EmitNewVoiceLocked(NewVoice request) {
    StealVoiceIfFull();
    const auto id = ++sequence_;
    const float master = MasterVolume(request.Group, 0.8f);
    const float initialDuck = request.IsModeMusic && hitVm_ && hitVm_->MainDuckPriority() > 10 ? 0.5f : 1.0f;
    const float effectiveBaseScale = std::clamp(request.BaseScale * initialDuck, 0.0f, 1.0f);
    const auto startedAt = Clock::now();
    const int sourceOwner = request.SourceOwnerId > 0 ? request.SourceOwnerId : (request.Owner > 0 ? request.Owner : 0);
    const bool pauseForSimulation =
        simulationPaused_ && ShouldPauseForSimulation(request.Name, request.Group, request.IsModeMusic, request.Owner, sourceOwner,
                                                      request.FromSimulation);
    auto voice = std::make_shared<VoiceInstance>();
    voice->VoiceId = id;
    voice->Name = request.Name;
    voice->File = request.File;
    voice->Group = request.Group;
    voice->Duration = request.Duration;
    voice->IsLoop = request.IsLoop;
    voice->IsPlaylist = request.IsPlaylist;
    voice->ManagedByHitVm = request.ManagedByHitVm;
    voice->HitThreadId = request.HitThreadId;
    voice->IsModeMusic = request.IsModeMusic;
    voice->OwnerId = request.Owner;
    voice->SourceOwnerId = sourceOwner;
    voice->FromSimulation = request.FromSimulation;
    voice->Spatial = request.Spatial;
    voice->Zoom = request.Zoom;
    voice->Volume = std::clamp(master * effectiveBaseScale, 0.0f, 1.0f);
    voice->BaseScale = effectiveBaseScale;
    voice->Pan = std::clamp(request.Pan, -1.0f, 1.0f);
    voice->PitchScale = std::clamp(request.PitchScale, 0.0625f, 4.0f);
    voice->SourceRateScale = request.SourceRateScale;
    voice->HitPitchScale = request.HitPitchScale;
    voice->PausedBySimulation = pauseForSimulation;
    if (pauseForSimulation) voice->PausedAt = startedAt;
    voice->StartTime = startedAt;
    if (voice->SourceOwnerId > 0 && IsCarHonkEvent(voice->Name)) lastCarHonkByOwner_[voice->SourceOwnerId] = startedAt;
    Register(voice);

    if (LogAudio) {
        std::fprintf(stderr, "[Audio] play cue=%s file=%s group=%s loop=%s owner=%d spatial=%s pitch=%.3g\n", voice->Name.c_str(),
                     voice->File.c_str(), voice->Group.c_str(), voice->IsLoop ? "True" : "False", voice->OwnerId,
                     voice->Spatial ? "True" : "False", static_cast<double>(voice->PitchScale));
    }
    EmitVoice(*voice, "play");
    if (pauseForSimulation) Command("pause", id);
    return id;
}

int HitAudioRuntime::GetSourceDataField(int objId, int fieldId) {
    const auto shortId = static_cast<std::int16_t>(objId);
    XPerson* person = nullptr;
    if (lastWorld_ != nullptr && objId > 0) person = dynamic_cast<XPerson*>(lastWorld_->ObjectById(shortId));
    if (fieldId == 0) {
        if (const auto thread = hitVm_ ? hitVm_->CurrentThreadId() : std::nullopt) {
            const auto found = threadDemographicOverrides_.find(*thread);
            if (found != threadDemographicOverrides_.end() && found->second.first == objId)
                return VoiceTypeValue(found->second.second);
        }
        if (const auto found = speakerDemographics_.find(shortId); found != speakerDemographics_.end())
            return VoiceTypeValue(found->second);
        if (person != nullptr) {
            if (((*person)[PersonData::RenderDisplayFlags] & 0x0C) != 0) return 1000;
            return VoiceTypeValue(PersonAgeCategory::VoiceCode(person));
        }
        return 0;
    }

    if (person != nullptr) {
        auto& p = *person;
        switch (fieldId) {
            case 1: return p[PersonData::PersonAge];
            case 2: return p[PersonData::NiceLoyalPersonality] / 10;
            case 3: return p[PersonData::ActivePlayfulPersonality] / 10;
            case 5: return p[PersonData::NeatQuietPersonality] / 10;
            case 6: return p[PersonData::GenerousPersonality10NPCStillUseThis] / 10;
            case 7: return p[PersonData::PlayfulSmartPersonality] / 10;
            case 11: return p[PersonData::OutgoingFriendlyPersonality] / 10;
            default: return 50;
        }
    }
    return fieldId == 1 ? 25 : 50;
}

std::optional<std::string> HitAudioRuntime::ResolveAudioSettingsPath() const {
    if (IsBlank(profile_) || profile_[0] != '/' || !Base::Directory::Exists(profile_)) return std::nullopt;
    if (IsGameInstallDirectory(profile_, gameDirectory_)) return std::nullopt;
    return Base::Path::Combine(Base::Path::Combine(profile_, "Settings"), "audio.json");
}

void HitAudioRuntime::LoadPersistedVolumes() {
    const auto path = ResolveAudioSettingsPath();
    if (!path || !Base::FileExists(*path)) return;
    try {
        const auto bytes = Base::ReadAllBytes(*path);
        const auto root = Json::Parse(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        if (!root.IsObject()) return;

        static constexpr const char* Keys[] = {"FX", "MUSIC", "VOX", "AMBIENCE"};
        const auto assign = [this](const char* key, float value) {
            for (auto& [name, volume] : volumes_)
                if (name == key) volume = std::clamp(value, 0.0f, 1.0f);
        };
        const auto* schema = root.Find("schemaVersion");
        const auto* array = root.Find("volumes");
        if (schema != nullptr && schema->TryInt32() == 1 && array != nullptr && array->IsArray() && array->Items().size() == 4) {
            float parsed[4];
            for (std::size_t i = 0; i < 4; i++) {
                const auto value = array->Items()[i].TrySingle();
                if (!value || !Base::IsFinite(*value)) return;
                parsed[i] = *value;
            }
            for (std::size_t i = 0; i < 4; i++) assign(Keys[i], parsed[i]);
            return;
        }

        for (const char* key : Keys) {
            const auto* property = root.Find(key);
            const auto value = property != nullptr ? property->TrySingle() : std::nullopt;
            if (value && Base::IsFinite(*value)) assign(key, *value);
        }
    } catch (const std::exception&) {
    }
}

void HitAudioRuntime::SavePersistedVolumes() {
    const auto path = ResolveAudioSettingsPath();
    if (!path) return;
    try {
        const auto settingsDir = Base::Path::Combine(profile_, "Settings");
        Base::CreateDirectory(settingsDir);
        const auto payload = Json::Object({{"schemaVersion", 1},
                                           {"volumes", Json::Array({MasterVolume("FX", 0.8f), MasterVolume("MUSIC", 0.8f),
                                                                    MasterVolume("VOX", 0.8f), MasterVolume("AMBIENCE", 1.0f)})}})
                                 .ToString();
        const auto tmpPath = Base::Path::Combine(settingsDir, ".audio-" + std::to_string(std::random_device{}()) + ".tmp");
        Base::WriteAllBytes(tmpPath, Base::Bytes(payload.begin(), payload.end()));
        if (std::rename(tmpPath.c_str(), path->c_str()) != 0) std::remove(tmpPath.c_str());
    } catch (const std::exception&) {
    }
}

bool HitAudioRuntime::StartAmbience(const std::string& name, int owner) {
    const auto sequence = soundBank_.ResolveAmbienceSequence(name);
    if (!sequence) return false;
    if (ambience_ && Is(ambience_->Name(), name) && ambience_->OwnerId() == owner) return true;

    StopGroup("AMBIENCE");
    ambience_ = std::make_unique<AmbienceSequencer>(*this, name, owner, sequence);
    if (!simulationPaused_ && !musicModeActive_ && !paused_) ambience_->StartInitialBedNote();
    return true;
}

void HitAudioRuntime::SpawnAmbienceNote(const FscNote& note, const FscSequence& seq, int owner, Random& random) {
    const auto res = soundBank_.ResolveAmbienceNote(note.Filename, note.Loop2);
    if (!res) return;

    float baseScale = std::clamp((note.Volume / 1024.0f) * (seq.MasterVolume() / 1024.0f), 0.02f, 1.0f);
    if (note.Rand) baseScale -= static_cast<float>(NextDouble(random) * (baseScale / 3.0f));

    float pan = std::clamp((note.LrPan - 512) / 512.0f, -1.0f, 1.0f);
    if (note.Rand2 && note.LrPan == 512) pan = static_cast<float>(NextDouble(random) * 2.0 - 1.0);

    const float beatLength = 60.0f / std::max<std::uint16_t>(1, seq.Tempo());
    const float duration = note.Loop2 ? std::max(res->Duration, std::max(1, static_cast<int>(note.Loop)) *
                                                                    std::max(1, static_cast<int>(seq.BeatsPerBar())) * beatLength)
                                      : res->Duration;

    StealVoiceIfFull();
    const auto id = ++sequence_;
    const float masterVol = MasterVolume("AMBIENCE", 1.0f);
    const bool shouldStartPaused = simulationPaused_ || musicModeActive_;
    float pitchScale = 1.0f;
    if (note.PitchL != 0 || note.PitchR != 0) {
        const int lo = std::min(note.PitchL, note.PitchR);
        const int hi = std::max(note.PitchL, note.PitchR);
        const double semitones = lo == hi ? lo : lo + NextDouble(random) * (hi - lo);
        pitchScale = std::clamp(std::pow(2.0f, static_cast<float>(semitones / 12.0)), 0.0625f, 4.0f);
    }

    auto voice = std::make_shared<VoiceInstance>();
    voice->VoiceId = id;
    voice->Name = ambience_ ? ambience_->Name() : "setambience_backyard";
    voice->File = res->RelativePath;
    voice->Group = "AMBIENCE";
    voice->Duration = duration;
    voice->IsLoop = note.Loop2;
    voice->OwnerId = owner;
    voice->Volume = std::clamp(masterVol * baseScale, 0.0f, 1.0f);
    voice->BaseScale = baseScale;
    voice->Pan = pan;
    voice->PitchScale = pitchScale;
    voice->AmbienceGroupId = note.GroupId;
    voice->PausedBySimulation = shouldStartPaused;
    Register(voice);

    if (LogAudio) {
        std::fprintf(stderr, "[Audio] play cue=%s:%s file=%s group=%s loop=%s owner=%d spatial=False pitch=%.3g\n", voice->Name.c_str(),
                     note.Filename.c_str(), voice->File.c_str(), voice->Group.c_str(), voice->IsLoop ? "True" : "False",
                     voice->OwnerId, static_cast<double>(voice->PitchScale));
    }
    EmitVoice(*voice, "play");
    if (shouldStartPaused) Command("pause", id);
}

HitAudioRuntime::AmbienceSequencer::AmbienceSequencer(HitAudioRuntime& audio, std::string name, int ownerId,
                                                      std::shared_ptr<const FscSequence> sequence)
    : audio_(audio), name_(std::move(name)), ownerId_(ownerId), sequence_(std::move(sequence)), random_(Seed()) {
    beatLength_ = 60.0f / std::max<std::uint16_t>(1, sequence_->Tempo());
    Restart();
}

int HitAudioRuntime::AmbienceSequencer::RandomNext(int maxValue) { return random_.Next(maxValue); }

void HitAudioRuntime::AmbienceSequencer::StartInitialBedNote() {
    for (const bool preferLoop : {true, false}) {
        for (const auto& note : sequence_->Notes()) {
            if (preferLoop && !note.Loop2) continue;
            if (note.Prob > 0 && !IsBlank(note.Filename) && !Is(note.Filename, "NONE")) {
                audio_.SpawnAmbienceNote(note, *sequence_, ownerId_, random_);
                return;
            }
        }
    }
}

void HitAudioRuntime::AmbienceSequencer::Advance(Clock::time_point now) {
    const auto dt = static_cast<float>(std::clamp(Seconds(now - lastTick_), 0.0, 0.25));
    lastTick_ = now;
    elapsed_ += dt;
    while (elapsed_ >= beatLength_) {
        elapsed_ -= beatLength_;
        NextBeat();
    }
}

void HitAudioRuntime::AmbienceSequencer::Restart() {
    const auto& points = sequence_->RandomJumpPoints();
    position_ = points.empty() ? 0 : points[static_cast<std::size_t>(RandomNext(static_cast<int>(points.size())))];
}

void HitAudioRuntime::AmbienceSequencer::NextBeat() {
    const auto& notes = sequence_->Notes();
    if (notes.empty()) return;

    std::vector<VoicePointer> activeAmbience;
    for (const auto& [id, voice] : audio_.activeVoices_)
        if (Is(voice->Group, "AMBIENCE")) activeAmbience.push_back(voice);

    if (activeAmbience.empty()) {
        StartInitialBedNote();
        return;
    }

    if (static_cast<int>(activeAmbience.size()) >= std::max(1, static_cast<int>(sequence_->Max()))) return;

    if (loopCount_ > 0) {
        loopCount_--;
        return;
    }

    if (position_ >= static_cast<int>(notes.size())) Restart();

    const auto* note = &notes.at(static_cast<std::size_t>(position_++));
    if (note->Rand) {
        Restart();
        note = &notes.at(static_cast<std::size_t>(position_++));
    }

    if (IsBlank(note->Filename) || Is(note->Filename, "NONE") || note->Prob == 0) return;

    if (note->GroupId != 0 && std::any_of(activeAmbience.begin(), activeAmbience.end(),
                                          [&](const VoicePointer& v) { return v->AmbienceGroupId == note->GroupId; }))
        return;

    if (RandomNext(20) < note->Prob) audio_.SpawnAmbienceNote(*note, *sequence_, ownerId_, random_);
    loopCount_ = note->Loop2 ? std::max(0, static_cast<int>(note->Loop) - 1) : 0;
}

Json HitAudioRuntime::State() {
    std::lock_guard lock(sync_);
    auto volumes = Json::Object();
    for (const auto& [name, volume] : volumes_) volumes.Set(name, volume);
    return Json::Object({{"enabled", enabled_}, {"voices", static_cast<int>(activeVoices_.Count())}, {"volumes", volumes}});
}

void HitAudioRuntime::Dispose() {
    Reset();
    soundBank_.Dispose();
}

}  // namespace SimsSimulation
