#include "SimsEngine/Formats/HitVm.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"
#include "Base/Text.hpp"

namespace SimsEngine::Formats {

using Base::BinaryPrimitives::ReadInt32LittleEndian;

namespace {
constexpr std::uint8_t OpNote = 0x01;
constexpr std::uint8_t OpNoteOn = 0x02;
constexpr std::uint8_t OpNoteOff = 0x03;
constexpr std::uint8_t OpLoadB = 0x04;
constexpr std::uint8_t OpLoadL = 0x05;
constexpr std::uint8_t OpSet = 0x06;
constexpr std::uint8_t OpCall = 0x07;
constexpr std::uint8_t OpReturn = 0x08;
constexpr std::uint8_t OpWait = 0x09;
constexpr std::uint8_t OpWaitSamp = 0x0b;
constexpr std::uint8_t OpEnd = 0x0c;
constexpr std::uint8_t OpJump = 0x0d;
constexpr std::uint8_t OpTest = 0x0e;
constexpr std::uint8_t OpNop = 0x0f;
constexpr std::uint8_t OpAdd = 0x10;
constexpr std::uint8_t OpSub = 0x11;
constexpr std::uint8_t OpDiv = 0x12;
constexpr std::uint8_t OpMul = 0x13;
constexpr std::uint8_t OpCmp = 0x14;
constexpr std::uint8_t OpLess = 0x15;
constexpr std::uint8_t OpGreater = 0x16;
constexpr std::uint8_t OpNot = 0x17;
constexpr std::uint8_t OpRand = 0x18;
constexpr std::uint8_t OpAbs = 0x19;
constexpr std::uint8_t OpError = 0x1b;
constexpr std::uint8_t OpAssert = 0x1c;
constexpr std::uint8_t OpAddToGroup = 0x1d;
constexpr std::uint8_t OpRemoveFromGroup = 0x1e;
constexpr std::uint8_t OpGetVar = 0x1f;
constexpr std::uint8_t OpLoop = 0x20;
constexpr std::uint8_t OpSetLoop = 0x21;
constexpr std::uint8_t OpCallback = 0x22;
constexpr std::uint8_t OpSmartAdd = 0x23;
constexpr std::uint8_t OpSmartRemove = 0x24;
constexpr std::uint8_t OpSmartRemoveAll = 0x25;
constexpr std::uint8_t OpSmartSetCrit = 0x26;
constexpr std::uint8_t OpSmartChoose = 0x27;
constexpr std::uint8_t OpAnd = 0x28;
constexpr std::uint8_t OpNand = 0x29;
constexpr std::uint8_t OpOr = 0x2a;
constexpr std::uint8_t OpNor = 0x2b;
constexpr std::uint8_t OpXor = 0x2c;
constexpr std::uint8_t OpMax = 0x2d;
constexpr std::uint8_t OpMin = 0x2e;
constexpr std::uint8_t OpInc = 0x2f;
constexpr std::uint8_t OpDec = 0x30;
constexpr std::uint8_t OpPrintReg = 0x31;
constexpr std::uint8_t OpPlayTrk = 0x32;
constexpr std::uint8_t OpKillTrk = 0x33;
constexpr std::uint8_t OpTest1 = 0x3a;
constexpr std::uint8_t OpTest2 = 0x3b;
constexpr std::uint8_t OpTest3 = 0x3c;
constexpr std::uint8_t OpTest4 = 0x3d;
constexpr std::uint8_t OpIfEq = 0x3e;
constexpr std::uint8_t OpIfNe = 0x3f;
constexpr std::uint8_t OpIfGt = 0x40;
constexpr std::uint8_t OpIfLt = 0x41;
constexpr std::uint8_t OpIfGe = 0x42;
constexpr std::uint8_t OpIfLe = 0x43;
constexpr std::uint8_t OpSmartSetList = 0x44;
constexpr std::uint8_t OpSeqGroupKill = 0x45;
constexpr std::uint8_t OpSeqGroupWait = 0x46;
constexpr std::uint8_t OpSeqGroupReturn = 0x47;
constexpr std::uint8_t OpGetSrcDataField = 0x48;
constexpr std::uint8_t OpSeqGroupTrkId = 0x49;
constexpr std::uint8_t OpSetLL = 0x4a;
constexpr std::uint8_t OpSetLT = 0x4b;
constexpr std::uint8_t OpSetTL = 0x4c;
constexpr std::uint8_t OpWaitEq = 0x4d;
constexpr std::uint8_t OpWaitNe = 0x4e;
constexpr std::uint8_t OpWaitGt = 0x4f;
constexpr std::uint8_t OpWaitLt = 0x50;
constexpr std::uint8_t OpWaitGe = 0x51;
constexpr std::uint8_t OpWaitLe = 0x52;
constexpr std::uint8_t OpChainPatch = 0x53;
}  // namespace

HitVm::HitVm(const std::vector<HitBankModule*>& bankModules,
             const Base::Dictionary<int, HitListSource>* extraHitLists,
             const Base::Dictionary<int, HotPatchDef>* extraPatches,
             std::function<int(int, int)> getSourceDataField,
             std::shared_ptr<Random> rng)
    : getSourceDataField_(std::move(getSourceDataField)),
      rng_(rng ? std::move(rng) : std::make_shared<Random>()) {
    globalRegisters_[HitReg::SimSpeed - 0x64] = 1;
    globalRegisters_[HitReg::MainVol - 0x64] = HitReg::DefaultVolume;

    for (HitBankModule* mod : bankModules) {
        modules_.push_back(mod);
        for (const auto& [tid, trk] : mod->Tracks()) {
            tracksById_[tid] = trk;
        }
        for (const auto& [pid, pch] : mod->Patches()) {
            patchesById_[pid] = pch;
        }
        std::unordered_map<int, HitSmartList*> modLists;
        for (const auto& [hid, items] : mod->GlobalHitLists()) {
            if (!items.empty()) {
                HitSmartList* list = NewSmartList(HitSmartList(items));
                modLists[hid] = list;
                globalSmartLists_[hid] = list;
            }
        }
        moduleSmartLists_[mod] = std::move(modLists);
    }

    if (extraPatches != nullptr) {
        for (const auto& [pid, pch] : *extraPatches) {
            patchesById_[pid] = pch;
        }
    }

    if (extraHitLists != nullptr) {
        for (const auto& [hid, source] : *extraHitLists) {
            const auto& [items, crush] = source;
            extraSmartLists_[hid] = NewSmartList(HitSmartList(items, crush));
        }
    }
}

HitSmartList* HitVm::NewSmartList(HitSmartList&& list) {
    ownedSmartLists_.push_back(std::make_unique<HitSmartList>(std::move(list)));
    return ownedSmartLists_.back().get();
}

int HitVm::GetGlobalRegister(int reg) const {
    if (reg >= 0x64 && reg <= 0x7f)
        return globalRegisters_[reg - 0x64];
    return 0;
}

void HitVm::SetGlobalRegister(int reg, int value) {
    if (reg >= 0x64 && reg <= 0x7f)
        globalRegisters_[reg - 0x64] = value;
}

HitVm::Commands HitVm::DrainCommands() {
    return std::exchange(pendingCommands_, {});
}

std::shared_ptr<HitVm::TrackThread> HitVm::StartTrack(const HotTrackDef& track, int arg1, int arg2, int arg3, int arg4,
                                                      std::optional<std::string> eventName, bool runInitialBurst,
                                                      std::optional<int> voiceOwnerId) {
    HitBankModule* bank = track.Bank != nullptr ? track.Bank : modules_.empty() ? nullptr : modules_.front();
    HitBankModule* codeBank = track.CodeBank != nullptr ? track.CodeBank : bank;
    if (bank == nullptr || codeBank == nullptr) return nullptr;
    if (!track.EntryOffset.has_value()) return nullptr;
    const int entryOffset = *track.EntryOffset;
    if (entryOffset < 0 || entryOffset >= static_cast<int>(codeBank->HitBytes().size()))
        return nullptr;

    const auto thread = std::make_shared<TrackThread>();
    thread->InstanceId = nextThreadId_++;
    thread->Track = track;
    thread->Bank = bank;
    thread->CodeBank = codeBank;
    thread->EventName = eventName.has_value() ? std::move(*eventName) : track.Symbol;
    thread->Pc = entryOffset;
    thread->LoopPoint = entryOffset;
    thread->SourceObjectId = arg1;
    thread->VoiceOwnerId = voiceOwnerId.has_value() ? *voiceOwnerId : (track.IsPositionalObjectTrack ? arg1 : -1);

    thread->Registers[HitReg::Arg1] = arg1;
    thread->Registers[HitReg::Arg2] = arg2;
    thread->Registers[HitReg::Arg3] = arg3;
    thread->Registers[HitReg::Arg4] = arg4;
    thread->Registers[HitReg::Priority] = 0x20;
    thread->Registers[HitReg::Vol] = track.InitialVol > 0 ? track.InitialVol : HitReg::DefaultVolume;
    thread->Registers[HitReg::ExtVol] = HitReg::DefaultVolume;
    thread->Registers[HitReg::Pan] = HitReg::DefaultPan;
    thread->Registers[HitReg::Pitch] = HitReg::DefaultPitch;
    thread->Registers[HitReg::DuckPri] = track.DuckPriority;
    thread->Registers[HitReg::MinDistance] = 100;
    thread->Registers[HitReg::MaxDistance] = 10000;
    thread->Registers[HitReg::IsLooped] = track.IsLoopedHint ? 1 : 0;
    thread->Registers[HitReg::Source] = arg1;
    thread->Registers[HitReg::Patch] = track.InitialPatchId;
    thread->Registers[HitReg::Spl] = track.Spl > 0 ? track.Spl : 20;

    threads_.Set(thread->InstanceId, thread);

    if (runInitialBurst) {
        StepThread(*thread);
    }

    return thread;
}

void HitVm::BindVoice(int threadId, std::int64_t voiceId) {
    if (const auto thread = GetThread(threadId)) {
        if (thread->ActiveVoiceId != 0 && thread->ActiveVoiceId != voiceId) {
            voiceToThread_.erase(thread->ActiveVoiceId);
        }
        thread->PendingVoiceBind = false;
        thread->ActiveVoiceId = voiceId;
        thread->Registers[HitReg::IsPlaying] = 1;
        voiceToThread_[voiceId] = threadId;
    }
}

void HitVm::ClearPendingVoiceBind(int threadId) {
    if (const auto thread = GetThread(threadId)) {
        thread->PendingVoiceBind = false;
    }
}

bool HitVm::OnVoiceEnded(std::int64_t voiceId) {
    const auto found = voiceToThread_.find(voiceId);
    if (found == voiceToThread_.end())
        return false;
    const int threadId = found->second;
    voiceToThread_.erase(found);

    const auto thread = GetThread(threadId);
    if (thread == nullptr || thread->Killed)
        return false;

    if (thread->ActiveVoiceId == voiceId) {
        thread->ActiveVoiceId = 0;
        thread->Registers[HitReg::IsPlaying] = 0;
    }

    if (thread->WaitingForSample || IsPreSampleWait(*thread)) {
        thread->WaitingForSample = false;
        if (thread->PausedBySimulation) {
            thread->ResumeOnUnpause = true;
            thread->WaitUntilTick = 0;
        } else if (IsPaused || thread->Registers[HitReg::Paused] != 0) {
            thread->WaitUntilTick = std::max<std::int64_t>(1, currentTick_);
        } else {
            thread->WaitUntilTick = currentTick_;
            StepThread(*thread);
        }
    }

    return true;
}

bool HitVm::IsPreSampleWait(const TrackThread& thread) {
    // Station/TV tracks execute `wait 250` before `wait_samp` (0x0b) while a voice is playing.
    // If the voice ends early (e.g., short clip or radio_next_song), resume directly into wait_samp.
    const Base::Bytes& hit = thread.CodeBank->HitBytes();
    return thread.Pc >= 0 && thread.Pc < static_cast<int>(hit.size()) && hit[thread.Pc] == OpWaitSamp;
}

void HitVm::SetThreadSimulationPaused(int threadId, bool paused) {
    if (const auto thread = GetThread(threadId))
        SetThreadSimulationPaused(*thread, paused);
}

void HitVm::SetSimulationPaused(const std::function<bool(TrackThread&)>& shouldPause, bool paused) {
    for (const auto& [id, thread] : threads_) {
        if (paused) {
            if (!thread->PausedBySimulation && shouldPause(*thread))
                SetThreadSimulationPaused(*thread, true);
        } else if (thread->PausedBySimulation) {
            SetThreadSimulationPaused(*thread, false);
        }
    }
}

void HitVm::SetThreadSimulationPaused(TrackThread& thread, bool paused) {
    if (thread.PausedBySimulation == paused) return;
    if (paused) {
        thread.PausedBySimulation = true;
        thread.SimulationPausedAtTick = currentTick_;
    } else {
        thread.PausedBySimulation = false;
        if (thread.ResumeOnUnpause) {
            thread.ResumeOnUnpause = false;
            thread.WaitUntilTick = std::max<std::int64_t>(1, currentTick_);
        } else {
            const std::int64_t deltaTicks = std::max<std::int64_t>(0, currentTick_ - thread.SimulationPausedAtTick);
            if (thread.WaitUntilTick > 0)
                thread.WaitUntilTick += deltaTicks;
            if (thread.NoteOffTick > 0)
                thread.NoteOffTick += deltaTicks;
        }
    }
}

std::vector<std::shared_ptr<HitVm::TrackThread>> HitVm::ThreadSnapshot() const {
    std::vector<std::shared_ptr<TrackThread>> snapshot;
    snapshot.reserve(threads_.Count());
    for (const auto& [id, thread] : threads_) snapshot.push_back(thread);
    return snapshot;
}

void HitVm::KillThreadsForOwner(int ownerId) {
    auto matches = ThreadSnapshot();
    std::erase_if(matches, [ownerId](const auto& t) {
        return !(t->VoiceOwnerId == ownerId ||
                 (ownerId > 0 && t->SourceObjectId == ownerId &&
                  !Base::EqualsOrdinalIgnoreCase(t->EventName, "sting_fire")));
    });
    for (const auto& thread : matches) {
        KillThread(*thread);
    }
}

void HitVm::KillThreadsForTrackId(int trackId) {
    auto matches = ThreadSnapshot();
    std::erase_if(matches, [trackId](const auto& t) {
        return !(t->Track.TrackId == trackId || t->InstanceId == trackId);
    });
    for (const auto& thread : matches) {
        KillThread(*thread);
    }
}

void HitVm::KillThread(int threadId) {
    if (const auto thread = GetThread(threadId)) {
        KillThread(*thread);
    }
}

void HitVm::Reset() {
    for (const auto& thread : ThreadSnapshot()) {
        if (thread->ActiveVoiceId != 0) {
            pendingCommands_.push_back(
                std::make_unique<HitStopVoiceCommand>(thread->InstanceId, thread->ActiveVoiceId));
        }
    }
    threads_.Clear();
    voiceToThread_.clear();
    seqGroups_.Clear();
    tickAccumulator_ = 0.0f;
    if (duckers_.Count() > 0) {
        duckers_.Clear();
        globalRegisters_[HitReg::MainDuckPri - 0x64] = 0;
    }
}

void HitVm::Tick(float deltaSeconds) {
    if (IsPaused || deltaSeconds <= 0.0f) return;
    tickAccumulator_ += deltaSeconds;
    int steps = 0;
    while (tickAccumulator_ >= SecondsPerTick && steps < MaxTicksPerStep) {
        tickAccumulator_ -= SecondsPerTick;
        StepOneTick();
        steps++;
    }
    if (tickAccumulator_ > SecondsPerTick * MaxTicksPerStep) {
        tickAccumulator_ = 0.0f;
    }
}

void HitVm::StepTicks(int tickCount) {
    for (int i = 0; i < tickCount; i++) {
        StepOneTick();
    }
}

void HitVm::StepOneTick() {
    currentTick_++;
    for (const auto& thread : ThreadSnapshot()) {
        if (thread->Killed) continue;
        if (thread->PausedBySimulation || thread->Registers[HitReg::Paused] != 0) continue;

        StepThreadFade(*thread);
        if (thread->Killed) continue;

        if (thread->FadeKillPending && thread->Registers[HitReg::FadeOn] == 0) {
            thread->FadeKillPending = false;
            KillThread(*thread);
            continue;
        }

        if (thread->NoteOffTick != 0 && currentTick_ >= thread->NoteOffTick) {
            thread->NoteOffTick = 0;
            if (thread->ActiveVoiceId != 0) {
                pendingCommands_.push_back(
                    std::make_unique<HitStopVoiceCommand>(thread->InstanceId, thread->ActiveVoiceId));
                voiceToThread_.erase(thread->ActiveVoiceId);
                thread->ActiveVoiceId = 0;
                thread->Registers[HitReg::IsPlaying] = 0;
            }
        }

        if (thread->WaitUntilTick != 0 && currentTick_ >= thread->WaitUntilTick) {
            StepThread(*thread);
        }
    }
}

void HitVm::StepThreadFade(TrackThread& thread) {
    // 0057dac6.c:17-36
    if (thread.Registers[HitReg::FadeOn] == 0) return;

    const int targetReg = thread.Registers[HitReg::FadeVar];
    if (!IsValidRegister(targetReg)) {
        KillThread(thread);
        return;
    }
    const int dest = thread.Registers[HitReg::FadeDest];
    int speed = thread.Registers[HitReg::FadeSpeed];
    const int current = GetReg(thread, targetReg, /*forceLocal:*/ false);
    if (thread.Killed) return;

    if (speed == 0) {
        thread.Registers[HitReg::FadeOn] = 0;
        return;
    }

    if ((current < dest) != (speed > 0)) {
        speed = -speed;
    }

    int next = current + speed;
    if ((speed > 0 && next > dest) || (speed < 0 && next < dest) || next == dest) {
        thread.Registers[HitReg::FadeOn] = 0;
        next = dest;
    }

    SetReg(thread, targetReg, next, /*forceLocal:*/ false);
}

void HitVm::StepThread(TrackThread& thread) {
    if (thread.Killed) return;
    thread.WaitUntilTick = 0;
    thread.WaitingForSample = false;

    const Base::Bytes& hit = thread.CodeBank->HitBytes();
    const int length = static_cast<int>(hit.size());
    if (length == 0 || thread.Pc < 0 || thread.Pc >= length) {
        KillThread(thread);
        return;
    }

    // The C# try/finally.
    struct Restore {
        std::optional<int>& Current;
        std::optional<int> Previous;
        ~Restore() { Current = Previous; }
    } restore{currentThreadId_, currentThreadId_};
    currentThreadId_ = thread.InstanceId;

    for (int budget = 0; budget < MaxInstructionsPerTick; budget++) {
        if (thread.Killed || thread.WaitUntilTick != 0 || thread.Pc < 0 || thread.Pc >= length)
            break;

        if (!ExecuteSingleInstruction(thread, hit))
            break;
    }

    if (!thread.Killed && thread.WaitUntilTick == 0) {
        if (thread.Pc < 0 || thread.Pc >= length)
            KillThread(thread);
        else
            thread.WaitUntilTick = currentTick_ + 1;
    }
}

bool HitVm::ExecuteSingleInstruction(TrackThread& thread, const Base::Bytes& hit) {
    int instrStart = thread.Pc;
    const std::uint8_t op = hit[thread.Pc++];
    const int size = static_cast<int>(hit.size());

    switch (op) {
        case OpNote: {
            if (thread.Pc + 2 > size) { KillThread(thread); return false; }
            int r1 = hit[thread.Pc++];
            int r2 = hit[thread.Pc++];
            int noteArg = 0;
            int dur = 0;
            if (!TryReadReg(thread, r1, false, noteArg) || !TryReadReg(thread, r2, false, dur))
                return false;
            thread.NoteOffTick = currentTick_ + std::max(0, dur);
            EmitNoteOn(thread, noteArg);
            return true;
        }
        case OpNoteOn: {
            if (thread.Pc + 1 > size) { KillThread(thread); return false; }
            std::uint8_t b1 = hit[thread.Pc++];
            EmitNoteOn(thread, b1);
            return true;
        }
        case OpNoteOff: {
            if (thread.Pc + 1 > size) { KillThread(thread); return false; }
            thread.Pc++;
            StopThreadVoice(thread);
            return true;
        }
        case OpLoadB: {
            if (thread.Pc + 2 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            std::uint8_t val = hit[thread.Pc++];
            return TryWriteReg(thread, dest, val, false);
        }
        case OpLoadL: {
            if (thread.Pc + 5 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            int val = ReadInt32LittleEndian(Base::ByteSpan(hit).subspan(thread.Pc, 4));
            thread.Pc += 4;
            return TryWriteReg(thread, dest, val, false);
        }
        case OpSet: {
            if (thread.Pc + 2 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            std::uint8_t src = hit[thread.Pc++];
            if (!IsValidRegister(dest)) { KillThread(thread); return false; }
            int val = 0;
            if (!TryReadReg(thread, src, false, val)) return false;
            return TryWriteReg(thread, dest, val, false);
        }
        case OpCall: {
            if (thread.Pc + 4 > size) { KillThread(thread); return false; }
            int tkdId = ReadInt32LittleEndian(Base::ByteSpan(hit).subspan(thread.Pc, 4));
            thread.Pc += 4;
            int targetPc = 0;
            if (ResolveTrackDataOffset(*thread.CodeBank, tkdId, targetPc)) {
                thread.CallStack.push_back(thread.Pc);
                thread.Pc = targetPc;
            } else {
                KillThread(thread);
                return false;
            }
            return true;
        }
        case OpReturn:
        case OpEnd: {
            if (!thread.CallStack.empty()) {
                thread.Pc = thread.CallStack.back();
                thread.CallStack.pop_back();
                return true;
            }
            KillThread(thread);
            return false;
        }
        case OpWait: {
            if (thread.Pc + 1 > size) { KillThread(thread); return false; }
            std::uint8_t src = hit[thread.Pc++];
            int rawTicks = 0;
            if (!TryReadReg(thread, src, false, rawTicks)) return false;
            int ticks = std::max(0, rawTicks);
            if (ticks == 0) return true;
            thread.WaitUntilTick = currentTick_ + ticks;
            return false;
        }
        case OpWaitSamp: {
            if (thread.ActiveVoiceId == 0 && !thread.PendingVoiceBind)
                return true;
            thread.Pc = instrStart;
            thread.WaitingForSample = true;
            thread.WaitUntilTick = currentTick_ + 2;
            return false;
        }
        case OpJump: {
            if (thread.Pc + 4 > size) { KillThread(thread); return false; }
            int tkdId = ReadInt32LittleEndian(Base::ByteSpan(hit).subspan(thread.Pc, 4));
            thread.Pc += 4;
            int targetPc = 0;
            if (ResolveTrackDataOffset(*thread.CodeBank, tkdId, targetPc)) {
                thread.Pc = targetPc;
                return true;
            }
            KillThread(thread);
            return false;
        }
        case OpTest: {
            if (thread.Pc + 1 > size) { KillThread(thread); return false; }
            std::uint8_t src = hit[thread.Pc++];
            int v = 0;
            if (!TryReadReg(thread, src, false, v)) return false;
            thread.Zf = v == 0;
            thread.Gt = v > 0;
            thread.Lt = v < 0;
            return true;
        }
        case OpNop:
        case OpAddToGroup:
        case OpRemoveFromGroup:
        case OpSeqGroupWait:
            return true;
        case OpAdd: {
            if (thread.Pc + 2 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            std::uint8_t src = hit[thread.Pc++];
            int a = 0;
            int b = 0;
            if (!TryReadReg(thread, dest, false, a) || !TryReadReg(thread, src, false, b)) return false;
            return TryWriteReg(thread, dest, a + b, false);
        }
        case OpSub: {
            if (thread.Pc + 2 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            std::uint8_t src = hit[thread.Pc++];
            int a = 0;
            int b = 0;
            if (!TryReadReg(thread, dest, false, a) || !TryReadReg(thread, src, false, b)) return false;
            return TryWriteReg(thread, dest, a - b, false);
        }
        case OpDiv: {
            if (thread.Pc + 2 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            std::uint8_t src = hit[thread.Pc++];
            int dividend = 0;
            int divisor = 0;
            if (!TryReadReg(thread, dest, false, dividend) || !TryReadReg(thread, src, false, divisor)) return false;
            if (divisor != 0) {
                // .NET throws here, and the division would trap.
                if (divisor == -1 && dividend == std::numeric_limits<int>::min())
                    throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
                return TryWriteReg(thread, dest, dividend / divisor, false);
            }
            return true;
        }
        case OpMul: {
            if (thread.Pc + 2 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            std::uint8_t src = hit[thread.Pc++];
            int a = 0;
            int b = 0;
            if (!TryReadReg(thread, dest, false, a) || !TryReadReg(thread, src, false, b)) return false;
            return TryWriteReg(thread, dest, a * b, false);
        }
        case OpCmp: {
            if (thread.Pc + 2 > size) { KillThread(thread); return false; }
            std::uint8_t r1 = hit[thread.Pc++];
            std::uint8_t r2 = hit[thread.Pc++];
            int a = 0;
            int b = 0;
            if (!TryReadReg(thread, r1, false, a) || !TryReadReg(thread, r2, false, b)) return false;
            thread.Zf = a == b;
            thread.Gt = a > b;
            thread.Lt = a < b;
            return true;
        }
        case OpLess: {
            if (thread.Pc + 2 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            std::uint8_t src = hit[thread.Pc++];
            int a = 0;
            int b = 0;
            if (!TryReadReg(thread, dest, false, a) || !TryReadReg(thread, src, false, b)) return false;
            return TryWriteReg(thread, dest, a < b ? 1 : 0, false);
        }
        case OpGreater: {
            if (thread.Pc + 2 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            std::uint8_t src = hit[thread.Pc++];
            int a = 0;
            int b = 0;
            if (!TryReadReg(thread, dest, false, a) || !TryReadReg(thread, src, false, b)) return false;
            return TryWriteReg(thread, dest, a > b ? 1 : 0, false);
        }
        case OpNot: {
            if (thread.Pc + 1 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            int a = 0;
            if (!TryReadReg(thread, dest, false, a)) return false;
            return TryWriteReg(thread, dest, a == 0 ? 1 : 0, false);
        }
        case OpRand: {
            if (thread.Pc + 3 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            std::uint8_t minR = hit[thread.Pc++];
            std::uint8_t maxR = hit[thread.Pc++];
            if (!IsValidRegister(dest)) { KillThread(thread); return false; }
            int minVal = 0;
            int maxVal = 0;
            if (!TryReadReg(thread, minR, false, minVal) || !TryReadReg(thread, maxR, false, maxVal)) return false;
            int span = maxVal - minVal;
            int chosen = span > 0 ? minVal + rng_->Next(span) : minVal;
            return TryWriteReg(thread, dest, chosen, false);
        }
        case OpAbs: {
            if (thread.Pc + 1 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            int val = 0;
            if (!TryReadReg(thread, dest, false, val)) return false;
            return TryWriteReg(
                thread, dest,
                val == std::numeric_limits<int>::min() ? std::numeric_limits<int>::max() : std::abs(val), false);
        }
        case OpError: {
            KillThread(thread);
            return false;
        }
        case OpAssert: {
            if (thread.Pc + 1 <= size) thread.Pc++;
            KillThread(thread);
            return false;
        }
        case OpGetVar: {
            if (thread.Pc + 2 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            std::uint8_t src = hit[thread.Pc++];
            if (!IsValidRegister(dest)) { KillThread(thread); return false; }
            int indirectReg = 0;
            if (!TryReadReg(thread, src, false, indirectReg)) return false;
            int indirectVal = 0;
            if (!TryReadReg(thread, indirectReg, false, indirectVal)) return false;
            return TryWriteReg(thread, dest, indirectVal, false);
        }
        case OpLoop: {
            thread.Pc = thread.LoopPoint;
            return true;
        }
        case OpSetLoop: {
            thread.LoopPoint = thread.Pc;
            return true;
        }
        case OpCallback: {
            if (thread.Pc + 2 > size) { KillThread(thread); return false; }
            std::uint8_t r1 = hit[thread.Pc++];
            std::uint8_t r2 = hit[thread.Pc++];
            if (!IsValidRegister(r1) || !IsValidRegister(r2)) { KillThread(thread); return false; }
            return true;
        }
        case OpSmartAdd: {
            if (thread.Pc + 1 > size) { KillThread(thread); return false; }
            std::uint8_t src = hit[thread.Pc++];
            int val = 0;
            if (!TryReadReg(thread, src, false, val)) return false;
            thread.ActiveSmartList->Add(val);
            return true;
        }
        case OpSmartRemove: {
            if (thread.Pc + 1 > size) { KillThread(thread); return false; }
            std::uint8_t src = hit[thread.Pc++];
            int val = 0;
            if (!TryReadReg(thread, src, false, val)) return false;
            thread.ActiveSmartList->Remove(val);
            return true;
        }
        case OpSmartRemoveAll: {
            thread.ActiveSmartList->Clear();
            return true;
        }
        case OpSmartSetCrit: {
            if (thread.Pc + 1 > size) { KillThread(thread); return false; }
            std::uint8_t src = hit[thread.Pc++];
            int val = 0;
            if (!TryReadReg(thread, src, false, val)) return false;
            thread.ActiveSmartList->SetCrush(val);
            return true;
        }
        case OpSmartChoose: {
            if (thread.Pc + 1 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            if (!IsValidRegister(dest)) { KillThread(thread); return false; }
            const std::optional<int> chosen = thread.ActiveSmartList->Choose(*rng_);
            if (chosen.has_value()) {
                return TryWriteReg(thread, dest, *chosen, false);
            }
            return true;
        }
        case OpAnd: { // Sims.exe computes a > b (0057e3dc.c:444-449)
            if (thread.Pc + 2 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            std::uint8_t src = hit[thread.Pc++];
            int a = 0;
            int b = 0;
            if (!TryReadReg(thread, dest, false, a) || !TryReadReg(thread, src, false, b)) return false;
            return TryWriteReg(thread, dest, a > b ? 1 : 0, false);
        }
        case OpNand: {
            if (thread.Pc + 2 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            std::uint8_t src = hit[thread.Pc++];
            int a = 0;
            int b = 0;
            if (!TryReadReg(thread, dest, false, a) || !TryReadReg(thread, src, false, b)) return false;
            return TryWriteReg(thread, dest, (a == 0 || b == 0) ? 1 : 0, false);
        }
        case OpOr: {
            if (thread.Pc + 2 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            std::uint8_t src = hit[thread.Pc++];
            int a = 0;
            int b = 0;
            if (!TryReadReg(thread, dest, false, a) || !TryReadReg(thread, src, false, b)) return false;
            return TryWriteReg(thread, dest, a | b, false);
        }
        case OpNor: {
            if (thread.Pc + 2 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            std::uint8_t src = hit[thread.Pc++];
            int a = 0;
            int b = 0;
            if (!TryReadReg(thread, dest, false, a) || !TryReadReg(thread, src, false, b)) return false;
            return TryWriteReg(thread, dest, (a == 0 && b == 0) ? 1 : 0, false);
        }
        case OpXor: {
            if (thread.Pc + 2 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            std::uint8_t src = hit[thread.Pc++];
            int a = 0;
            int b = 0;
            if (!TryReadReg(thread, dest, false, a) || !TryReadReg(thread, src, false, b)) return false;
            return TryWriteReg(thread, dest, a ^ b, false);
        }
        case OpMax: { // Sims.exe caps to min(reg, imm32) (0057e3dc.c:526-540)
            if (thread.Pc + 5 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            int imm = ReadInt32LittleEndian(Base::ByteSpan(hit).subspan(thread.Pc, 4));
            thread.Pc += 4;
            int a = 0;
            if (!TryReadReg(thread, dest, false, a)) return false;
            return TryWriteReg(thread, dest, std::min(a, imm), false);
        }
        case OpMin: { // Sims.exe floors to max(reg, imm32) (0057e3dc.c:541-555)
            if (thread.Pc + 5 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            int imm = ReadInt32LittleEndian(Base::ByteSpan(hit).subspan(thread.Pc, 4));
            thread.Pc += 4;
            int a = 0;
            if (!TryReadReg(thread, dest, false, a)) return false;
            return TryWriteReg(thread, dest, std::max(a, imm), false);
        }
        case OpInc: {
            if (thread.Pc + 1 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            int a = 0;
            if (!TryReadReg(thread, dest, false, a)) return false;
            return TryWriteReg(thread, dest, a + 1, false);
        }
        case OpDec: {
            if (thread.Pc + 1 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            int a = 0;
            if (!TryReadReg(thread, dest, false, a)) return false;
            return TryWriteReg(thread, dest, a - 1, false);
        }
        case OpPrintReg: {
            if (thread.Pc + 1 > size) { KillThread(thread); return false; }
            std::uint8_t src = hit[thread.Pc++];
            if (!IsValidRegister(src)) { KillThread(thread); return false; }
            return true;
        }
        case OpPlayTrk: {
            if (thread.Pc + 1 > size) { KillThread(thread); return false; }
            std::uint8_t src = hit[thread.Pc++];
            int targetTrkId = 0;
            if (!TryReadReg(thread, src, false, targetTrkId)) return false;
            if (const HotTrackDef* found = TryFindTrack(*thread.Bank, targetTrkId)) {
                const HotTrackDef childTrack = *found;
                const int childArg1 = GetReg(thread, HitReg::Arg1, true);
                const int childArg2 = GetReg(thread, HitReg::Arg2, true);
                const int childArg3 = GetReg(thread, HitReg::Arg3, true);
                const auto child = StartTrack(
                    childTrack,
                    childArg1,
                    childArg2,
                    childArg3,
                    0,
                    childTrack.Symbol,
                    /*runInitialBurst:*/ false,
                    /*voiceOwnerId:*/ childTrack.IsPositionalObjectTrack ? thread.VoiceOwnerId : -1);
                if (child != nullptr) {
                    child->ParentThreadId = thread.InstanceId;
                    child->SourceObjectId = GetReg(thread, HitReg::Source, false);
                    child->Registers[HitReg::Source] = child->SourceObjectId;
                    if (ThreadStarted) ThreadStarted(*child, &thread);
                    StepThread(*child);
                }
            }
            return true;
        }
        case OpKillTrk: {
            if (thread.Pc + 1 > size) { KillThread(thread); return false; }
            std::uint8_t src = hit[thread.Pc++];
            int targetId = 0;
            if (!TryReadReg(thread, src, false, targetId)) return false;
            KillThreadsForTrackId(targetId);
            return true;
        }
        case OpTest1:
            return true;
        case OpTest2:
            SetReg(thread, HitReg::Pitch, 0xe10, false);
            return true;
        case OpTest3:
            SetReg(thread, HitReg::Pitch, 0x1004, false);
            return true;
        case OpTest4:
            SetReg(thread, HitReg::Pitch, 0x1210, false);
            return true;
        case OpIfEq:
        case OpIfNe:
        case OpIfGt:
        case OpIfLt:
        case OpIfGe:
        case OpIfLe: {
            if (thread.Pc + 4 > size) { KillThread(thread); return false; }
            int tkdId = ReadInt32LittleEndian(Base::ByteSpan(hit).subspan(thread.Pc, 4));
            thread.Pc += 4;
            bool cond = false;
            switch (op) {
                case OpIfEq: cond = thread.Zf; break;
                case OpIfNe: cond = !thread.Zf; break;
                case OpIfGt: cond = thread.Gt && !thread.Zf; break;
                case OpIfLt: cond = thread.Lt && !thread.Zf; break;
                case OpIfGe: cond = thread.Gt || thread.Zf; break;
                case OpIfLe: cond = thread.Lt || thread.Zf; break;
            }
            int targetPc = 0;
            if (cond && ResolveTrackDataOffset(*thread.CodeBank, tkdId, targetPc)) {
                thread.Pc = targetPc;
            }
            return true;
        }
        case OpSmartSetList: {
            if (thread.Pc + 1 > size) { KillThread(thread); return false; }
            std::uint8_t src = hit[thread.Pc++];
            int listId = 0;
            if (!TryReadReg(thread, src, false, listId)) return false;
            const auto module = moduleSmartLists_.find(thread.Bank);
            std::unordered_map<int, HitSmartList*>* bankLists =
                module == moduleSmartLists_.end() ? nullptr : &module->second;
            const std::vector<int>* arr = thread.Bank->GlobalHitLists().Find(listId);
            if (listId == 0) {
                thread.ActiveSmartList = &thread.LocalSmartList;
            } else if (bankLists != nullptr && bankLists->contains(listId)) {
                thread.ActiveSmartList = bankLists->at(listId);
            } else if (arr != nullptr && !arr->empty()) {
                HitSmartList* created = NewSmartList(HitSmartList(*arr));
                if (bankLists == nullptr) {
                    bankLists = &moduleSmartLists_[thread.Bank];
                }
                (*bankLists)[listId] = created;
                globalSmartLists_.try_emplace(listId, created);
                thread.ActiveSmartList = created;
            } else if (const auto extraList = extraSmartLists_.find(listId); extraList != extraSmartLists_.end()) {
                thread.ActiveSmartList = extraList->second;
            } else if (const auto list = globalSmartLists_.find(listId); list != globalSmartLists_.end()) {
                thread.ActiveSmartList = list->second;
            } else {
                thread.ActiveSmartList = &emptySmartList_;
            }
            return true;
        }
        case OpSeqGroupKill: {
            if (thread.Pc + 1 > size) { KillThread(thread); return false; }
            std::uint8_t src = hit[thread.Pc++];
            int grp = 0;
            if (!TryReadReg(thread, src, false, grp)) return false;
            const int priorId = seqGroups_.GetValueOrDefault(grp);
            const auto prior = priorId != 0 && priorId != thread.InstanceId ? GetThread(priorId) : nullptr;
            if (prior != nullptr && !prior->Killed) {
                if (GetReg(*prior, HitReg::ExtVol, false) == 0) {
                    KillThread(*prior);
                } else if (!prior->FadeKillPending) {
                    SetReg(*prior, HitReg::FadeSpeed, 200, false);
                    SetReg(*prior, HitReg::FadeVar, HitReg::ExtVol, false);
                    SetReg(*prior, HitReg::FadeDest, 0, false);
                    SetReg(*prior, HitReg::FadeOn, 1, false);
                    prior->FadeKillPending = true;
                }
            }
            seqGroups_.Set(grp, thread.InstanceId);
            return true;
        }
        case OpSeqGroupReturn: {
            if (thread.Pc + 1 > size) { KillThread(thread); return false; }
            std::uint8_t src = hit[thread.Pc++];
            int grp = 0;
            if (!TryReadReg(thread, src, false, grp)) return false;
            const int ownerId = seqGroups_.GetValueOrDefault(grp);
            if (ownerId != 0 &&
                ownerId != thread.InstanceId &&
                threads_.ContainsKey(ownerId)) {
                KillThread(thread);
                return false;
            }
            seqGroups_.Set(grp, thread.InstanceId);
            return true;
        }
        case OpGetSrcDataField: {
            if (thread.Pc + 3 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            std::uint8_t objReg = hit[thread.Pc++];
            std::uint8_t fieldReg = hit[thread.Pc++];
            if (!IsValidRegister(dest)) { KillThread(thread); return false; }
            int objId = 0;
            int fieldId = 0;
            if (!TryReadReg(thread, objReg, false, objId) || !TryReadReg(thread, fieldReg, false, fieldId)) return false;
            int val = getSourceDataField_ ? getSourceDataField_(objId, fieldId) : 0;
            return TryWriteReg(thread, dest, val, false);
        }
        case OpSeqGroupTrkId: { // 0057e3dc.c:791-800
            if (thread.Pc + 2 > size) { KillThread(thread); return false; }
            std::uint8_t grpReg = hit[thread.Pc++];
            std::uint8_t dest = hit[thread.Pc++];
            if (!IsValidRegister(dest)) { KillThread(thread); return false; }
            int grp = 0;
            if (!TryReadReg(thread, grpReg, false, grp)) return false;
            int ownerTid = 0;
            if (const int* ownerInst = seqGroups_.Find(grp)) {
                if (const auto ownerThread = GetThread(*ownerInst))
                    ownerTid = ownerThread->Track.TrackId;
            }
            return TryWriteReg(thread, dest, ownerTid, false);
        }
        case OpSetLL: {
            if (thread.Pc + 2 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            std::uint8_t src = hit[thread.Pc++];
            if (!IsValidRegister(dest)) { KillThread(thread); return false; }
            int val = 0;
            if (!TryReadReg(thread, src, /*forceLocal:*/ true, val)) return false;
            return TryWriteReg(thread, dest, val, /*forceLocal:*/ true);
        }
        case OpSetLT: {
            if (thread.Pc + 2 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            std::uint8_t src = hit[thread.Pc++];
            if (!IsValidRegister(dest)) { KillThread(thread); return false; }
            int val = 0;
            if (!TryReadReg(thread, src, /*forceLocal:*/ true, val)) return false;
            return TryWriteReg(thread, dest, val, /*forceLocal:*/ false);
        }
        case OpSetTL: {
            if (thread.Pc + 2 > size) { KillThread(thread); return false; }
            std::uint8_t dest = hit[thread.Pc++];
            std::uint8_t src = hit[thread.Pc++];
            if (!IsValidRegister(dest)) { KillThread(thread); return false; }
            int val = 0;
            if (!TryReadReg(thread, src, /*forceLocal:*/ false, val)) return false;
            return TryWriteReg(thread, dest, val, /*forceLocal:*/ true);
        }
        case OpWaitEq:
        case OpWaitNe:
        case OpWaitGt:
        case OpWaitLt:
        case OpWaitGe:
        case OpWaitLe: {
            if (thread.Pc + 2 > size) { KillThread(thread); return false; }
            std::uint8_t r1 = hit[thread.Pc++];
            std::uint8_t r2 = hit[thread.Pc++];
            int a = 0;
            int b = 0;
            if (!TryReadReg(thread, r1, false, a) || !TryReadReg(thread, r2, false, b)) return false;
            bool satisfied = true;
            switch (op) {
                case OpWaitEq: satisfied = a == b; break;
                case OpWaitNe: satisfied = a != b; break;
                case OpWaitGt: satisfied = a > b; break;
                case OpWaitLt: satisfied = a < b; break;
                case OpWaitGe: satisfied = a >= b; break;
                case OpWaitLe: satisfied = a <= b; break;
            }
            if (satisfied) return true;
            thread.Pc = instrStart;
            thread.WaitUntilTick = currentTick_ + 2;
            return false;
        }
        case OpChainPatch: {
            if (thread.Pc + 1 > size) { KillThread(thread); return false; }
            std::uint8_t src = hit[thread.Pc++];
            int patchId = 0;
            if (!TryReadReg(thread, src, false, patchId)) return false;
            if (thread.ActiveVoiceId != 0) {
                pendingCommands_.push_back(std::make_unique<HitChainPatchCommand>(
                    thread.InstanceId, thread.ActiveVoiceId, patchId, thread.Bank));
            } else {
                SetReg(thread, HitReg::Patch, patchId, false);
                EmitNoteOn(thread, 0);
            }
            return true;
        }
        default: {
            KillThread(thread);
            return false;
        }
    }
}

bool HitVm::TryReadReg(TrackThread& thread, int reg, bool forceLocal, int& value) {
    if (!IsValidRegister(reg)) {
        KillThread(thread);
        value = 0;
        return false;
    }
    value = GetReg(thread, reg, forceLocal);
    return !thread.Killed;
}

bool HitVm::TryWriteReg(TrackThread& thread, int reg, int value, bool forceLocal) {
    if (!IsValidRegister(reg)) {
        KillThread(thread);
        return false;
    }
    SetReg(thread, reg, value, forceLocal);
    return !thread.Killed;
}

int HitVm::GetReg(TrackThread& thread, int reg, bool forceLocal) {
    if (!IsValidRegister(reg)) {
        KillThread(thread);
        return 0;
    }

    if (reg >= 0x64 && reg <= 0x7f)
        return globalRegisters_[reg - 0x64];

    if (!forceLocal && reg != HitReg::Target && thread.TargetThreadOrTrackId != 0) {
        TrackThread* target = FindTargetThread(thread.TargetThreadOrTrackId);
        if (target != nullptr && target != &thread)
            return GetReg(*target, reg, /*forceLocal:*/ true);
    }

    if (reg >= 1 && reg < 0x64)
        return thread.Registers[reg];

    return 0;
}

void HitVm::SetReg(TrackThread& thread, int reg, int value, bool forceLocal) {
    if (!IsValidRegister(reg)) {
        KillThread(thread);
        return;
    }

    thread.Zf = value == 0;
    thread.Gt = value > 0;
    thread.Lt = value < 0;

    if (reg >= 0x64 && reg <= 0x7f) {
        if (reg == HitReg::MainDuckPri) {
            UpdateDucker(thread.InstanceId, value);
        } else {
            globalRegisters_[reg - 0x64] = value;
            if (reg == HitReg::MainVol) {
                RefreshAllVoiceVolumes();
            }
        }
        return;
    }

    if (!forceLocal && reg != HitReg::Target && thread.TargetThreadOrTrackId != 0) {
        TrackThread* target = FindTargetThread(thread.TargetThreadOrTrackId);
        if (target != nullptr && target != &thread) {
            SetReg(*target, reg, value, /*forceLocal:*/ true);
            return;
        }
    }

    if (reg < 1 || reg >= 0x64) return;

    thread.Registers[reg] = value;

    if (reg == HitReg::Target) {
        thread.TargetThreadOrTrackId = value;
        return;
    }

    if (thread.ActiveVoiceId != 0 && (reg == HitReg::Vol || reg == HitReg::ExtVol || reg == HitReg::Pan ||
                                      reg == HitReg::Pitch || reg == HitReg::DuckPri)) {
        EmitVoiceUpdate(thread);
    }
}

void HitVm::UpdateDucker(int threadId, int duckValue) {
    if (duckValue == 0)
        duckers_.Remove(threadId);
    else
        duckers_.Set(threadId, duckValue);

    int maxDuck = 0;
    for (const auto& [id, v] : duckers_) {
        if (v > maxDuck) maxDuck = v;
    }

    if (globalRegisters_[HitReg::MainDuckPri - 0x64] != maxDuck) {
        globalRegisters_[HitReg::MainDuckPri - 0x64] = maxDuck;
        RefreshAllVoiceVolumes();
    }
}

void HitVm::RefreshAllVoiceVolumes() {
    for (const auto& [id, thread] : threads_) {
        if (!thread->Killed && thread->ActiveVoiceId != 0) {
            EmitVoiceUpdate(*thread);
        }
    }
}

void HitVm::EmitVoiceUpdate(TrackThread& thread) {
    const auto [gain, pan, pitchScale] = ComputeChannelParams(thread);
    pendingCommands_.push_back(std::make_unique<HitUpdateVoiceCommand>(
        thread.InstanceId, thread.ActiveVoiceId, gain, pan, pitchScale));
}

void HitVm::EmitNoteOn(TrackThread& thread, int noteArg) {
    int patchId = thread.Registers[HitReg::Patch];
    if (patchId <= 1 && noteArg > 1) {
        patchId = noteArg;
    }
    if (patchId <= 0) return;

    StopThreadVoice(thread);

    const HotPatchDef* patch = ResolvePatch(*thread.Bank, patchId);
    bool isLoop = thread.Registers[HitReg::IsLooped] != 0 || (patch != nullptr && patch->IsLoop);
    // Radio/TV dynamic AutoPatch clips play non-looped so wait_samp advances on Ended.
    if (patchId >= 0x20000) {
        isLoop = false;
    }
    const auto [gain, pan, pitchScale] = ComputeChannelParams(thread, patch);
    thread.PendingVoiceBind = true;
    pendingCommands_.push_back(std::make_unique<HitStartVoiceCommand>(
        thread.InstanceId,
        thread.Track.TrackId,
        patchId,
        thread.Track.Group,
        isLoop,
        gain,
        pan,
        pitchScale,
        thread.SourceObjectId,
        thread.Track.IsPositionalObjectTrack,
        thread.EventName,
        thread.Bank));
}

HitVm::ChannelParams HitVm::ComputeChannelParams(const TrackThread& thread, const HotPatchDef* patch) const {
    const int vol = std::max(0, thread.Registers[HitReg::Vol]);
    const int extVol = std::max(0, thread.Registers[HitReg::ExtVol]);
    const int mainVol = std::max(0, globalRegisters_[HitReg::MainVol - 0x64]);
    float gain = std::clamp((vol / 1024.0f) * (extVol / 1024.0f) * (mainVol / 1024.0f), 0.0f, 1.0f);

    const int mainDuck = globalRegisters_[HitReg::MainDuckPri - 0x64];
    if (mainDuck != 0 && thread.Registers[HitReg::DuckPri] < mainDuck) {
        gain *= 0.5f;
    }

    const int panRaw = thread.Registers[HitReg::Pan];
    const float pan = std::clamp((panRaw - 512) / 512.0f, -1.0f, 1.0f);

    const int trackPitch = thread.Registers[HitReg::Pitch];
    if (patch == nullptr) patch = ResolvePatch(*thread.Bank, thread.Registers[HitReg::Patch]);
    const int patchPitch = patch != nullptr ? patch->Pitch : HitReg::DefaultPitch;
    const int combinedPitch = trackPitch + patchPitch - HitReg::DefaultPitch;
    const float pitchScale = combinedPitch == HitReg::DefaultPitch
        ? 1.0f
        : std::clamp(std::pow(2.0f, (combinedPitch - HitReg::DefaultPitch) / 1200.0f), 0.0625f, 4.0f);

    return {gain, pan, pitchScale};
}

void HitVm::StopThreadVoice(TrackThread& thread) {
    thread.PendingVoiceBind = false;
    if (thread.ActiveVoiceId != 0) {
        const std::int64_t vid = thread.ActiveVoiceId;
        thread.ActiveVoiceId = 0;
        thread.Registers[HitReg::IsPlaying] = 0;
        voiceToThread_.erase(vid);
        pendingCommands_.push_back(std::make_unique<HitStopVoiceCommand>(thread.InstanceId, vid));
    }
}

void HitVm::KillThread(TrackThread& thread) {
    if (thread.Killed) return;
    // Removing it below may drop the last other reference.
    const auto keepAlive = thread.weak_from_this().lock();
    thread.Killed = true;
    StopThreadVoice(thread);
    threads_.Remove(thread.InstanceId);

    if (duckers_.ContainsKey(thread.InstanceId)) {
        UpdateDucker(thread.InstanceId, 0);
    }

    std::vector<int> groups;
    for (const auto& [grp, owner] : seqGroups_) {
        if (owner == thread.InstanceId) groups.push_back(grp);
    }
    for (const int grp : groups) {
        seqGroups_.Remove(grp);
    }

    if (ThreadKilled) ThreadKilled(thread.InstanceId);
}

HitVm::TrackThread* HitVm::FindTargetThread(int targetId) const {
    if (const auto* byInst = threads_.Find(targetId); byInst != nullptr && !(*byInst)->Killed)
        return byInst->get();
    for (const auto& [id, t] : threads_) {
        if (!t->Killed && t->Track.TrackId == targetId) return t.get();
    }
    return nullptr;
}

bool HitVm::ResolveTrackDataOffset(const HitBankModule& bank, int tkdId, int& offset) {
    if (bank.TrackDataOffsets().TryGetValue(tkdId, offset) && offset >= 0 &&
        offset < static_cast<int>(bank.HitBytes().size()))
        return true;
    offset = 0;
    return false;
}

const HotTrackDef* HitVm::TryFindTrack(const HitBankModule& preferredBank, int trackId) const {
    if (const HotTrackDef* track = preferredBank.Tracks().Find(trackId)) return track;
    const auto found = tracksById_.find(trackId);
    return found == tracksById_.end() ? nullptr : &found->second;
}

const HotPatchDef* HitVm::ResolvePatch(const HitBankModule& preferredBank, int patchId) const {
    if (const HotPatchDef* bankPatch = preferredBank.Patches().Find(patchId))
        return bankPatch;
    const auto found = patchesById_.find(patchId);
    return found == patchesById_.end() ? nullptr : &found->second;
}

}  // namespace SimsEngine::Formats
