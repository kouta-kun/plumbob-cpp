#include <doctest.h>

#include <array>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "SimsEngine/Formats/HitVm.hpp"

// The HIT VM tests of the C# HitVmAndAudioParityTests class.
using namespace SimsEngine::Formats;

namespace {
constexpr int OpNote = 0x01;
constexpr int OpNoteOn = 0x02;
constexpr int OpLoadB = 0x04;
constexpr int OpLoadL = 0x05;
constexpr int OpSet = 0x06;
constexpr int OpCall = 0x07;
constexpr int OpReturn = 0x08;
constexpr int OpWait = 0x09;
constexpr int OpWaitSamp = 0x0b;
constexpr int OpEnd = 0x0c;
constexpr int OpAdd = 0x10;
constexpr int OpSub = 0x11;
constexpr int OpDiv = 0x12;
constexpr int OpMul = 0x13;
constexpr int OpCmp = 0x14;
constexpr int OpError = 0x1b;
constexpr int OpGetVar = 0x1f;
constexpr int OpLoop = 0x20;
constexpr int OpSetLoop = 0x21;
constexpr int OpCallback = 0x22;
constexpr int OpSmartChoose = 0x27;
constexpr int OpMax = 0x2d;
constexpr int OpMin = 0x2e;
constexpr int OpInc = 0x2f;
constexpr int OpDec = 0x30;
constexpr int OpPrintReg = 0x31;
constexpr int OpKillTrk = 0x33;
constexpr int OpIfEq = 0x3e;
constexpr int OpIfLt = 0x41;
constexpr int OpSmartSetList = 0x44;
constexpr int OpSeqGroupKill = 0x45;
constexpr int OpSeqGroupReturn = 0x47;
constexpr int OpGetSrcDataField = 0x48;
constexpr int OpSeqGroupTrkId = 0x49;
constexpr int OpSetLL = 0x4a;
constexpr int OpWaitEq = 0x4d;

void Emit(Base::Bytes& buf, std::initializer_list<int> values) {
    // Reserved first: GCC 16 reports a false -Wstringop-overflow when push_back's reallocation is inlined here.
    buf.reserve(buf.size() + values.size());
    for (const int value : values) buf.push_back(static_cast<std::uint8_t>(value));
}

void EmitInt32(Base::Bytes& buf, int val) {
    for (int i = 0; i < 4; i++) buf.push_back(static_cast<std::uint8_t>(static_cast<std::uint32_t>(val) >> (8 * i)));
}

// Enumerable.OfType; the result points into the commands.
template <typename T>
std::vector<const T*> OfType(const HitVm::Commands& commands) {
    std::vector<const T*> result;
    for (const auto& command : commands) {
        if (const auto* typed = dynamic_cast<const T*>(command.get())) result.push_back(typed);
    }
    return result;
}

// The same for a temporary list, so what is returned has to be a copy.
template <typename T>
std::vector<T> OfType(HitVm::Commands&& commands) {
    std::vector<T> result;
    for (const T* typed : OfType<T>(static_cast<const HitVm::Commands&>(commands))) result.push_back(*typed);
    return result;
}

template <typename T, typename Predicate>
std::vector<T> Where(const std::vector<T>& items, Predicate predicate) {
    std::vector<T> result;
    for (const auto& item : items) {
        if constexpr (std::is_pointer_v<T>) {
            if (predicate(*item)) result.push_back(item);
        } else {
            if (predicate(item)) result.push_back(item);
        }
    }
    return result;
}

template <typename T>
T Single(const std::vector<T>& items) {
    REQUIRE(items.size() == 1);
    return items[0];
}
}  // namespace

TEST_SUITE("HitVmAndAudioParityTests") {
    TEST_CASE("HitVm_OpcodesTrackDataJumpsArithmeticWaitAndNoteOffTick_ExecuteGenuinely") {
        Base::Bytes hit;
        std::map<int, int> tkdOffsets;

        tkdOffsets[100] = static_cast<int>(hit.size());
        Emit(hit, {OpLoadB, HitReg::V8, 0});
        Emit(hit, {OpGetSrcDataField, HitReg::V1, HitReg::Arg1, HitReg::V8});
        Emit(hit, {OpLoadB, HitReg::V2, 2});
        Emit(hit, {OpCmp, HitReg::V1, HitReg::V2});
        Emit(hit, {OpIfEq}); EmitInt32(hit, 200);
        Emit(hit, {OpError});

        tkdOffsets[200] = static_cast<int>(hit.size());
        Emit(hit, {OpLoadB, HitReg::V3, 10});
        Emit(hit, {OpLoadB, HitReg::V4, 3});
        Emit(hit, {OpAdd, HitReg::V3, HitReg::V4});
        Emit(hit, {OpSub, HitReg::V3, HitReg::V4});
        Emit(hit, {OpMul, HitReg::V3, HitReg::V4});
        Emit(hit, {OpDiv, HitReg::V3, HitReg::V4});
        Emit(hit, {OpInc, HitReg::V3});
        Emit(hit, {OpDec, HitReg::V3});
        Emit(hit, {OpMax}); Emit(hit, {HitReg::V3}); EmitInt32(hit, 8); // Sims.exe HIT max caps to min(reg, imm32)
        Emit(hit, {OpMin}); Emit(hit, {HitReg::V3}); EmitInt32(hit, 12); // Sims.exe HIT min floors to max(reg, imm32)
        Emit(hit, {OpCall}); EmitInt32(hit, 300);
        Emit(hit, {OpLoadL}); Emit(hit, {HitReg::Patch}); EmitInt32(hit, 50);
        Emit(hit, {OpLoadB, HitReg::V5, 4});
        Emit(hit, {OpNote, HitReg::V5, HitReg::V5});
        Emit(hit, {OpLoadB, HitReg::V6, 2});
        Emit(hit, {OpWait, HitReg::V6});
        Emit(hit, {OpWaitSamp});
        Emit(hit, {OpEnd});

        tkdOffsets[300] = static_cast<int>(hit.size());
        Emit(hit, {OpLoadL}); Emit(hit, {HitReg::Pitch}); EmitInt32(hit, 4800);
        Emit(hit, {OpReturn});

        HitBankModule mod("test", hit);
        for (const auto& [k, v] : tkdOffsets) mod.TrackDataOffsets().Set(k, v);
        mod.Patches().Set(50, HotPatchDef{50, "PchTest", "test.wav", false});
        const HotTrackDef trk{1, "TrkTest", "FX", 1024, 10, 20, 0, "@100", tkdOffsets[100], false, true, &mod};
        mod.Tracks().Set(1, trk);

        HitVm vm({&mod}, nullptr, nullptr, [](int obj, int fld) { return (obj == 77 && fld == 0) ? 2 : 0; },
                 std::make_shared<Random>(1));
        const auto thread = vm.StartTrack(trk, 77);
        REQUIRE(thread != nullptr);
        CHECK(thread->Registers[HitReg::V3] == 12);
        CHECK(thread->Registers[HitReg::Pitch] == 4800);

        const auto cmds = vm.DrainCommands();
        const auto startCmd = Single(OfType<HitStartVoiceCommand>(cmds));
        CHECK(startCmd->PatchId == 50);
        CHECK(startCmd->PitchScale == doctest::Approx(2.0f).epsilon(0.0005));
        vm.BindVoice(thread->InstanceId, 901);

        vm.StepTicks(2);
        CHECK(vm.DrainCommands().empty());
        REQUIRE(vm.GetThread(thread->InstanceId) != nullptr);

        vm.StepTicks(2);
        const auto stopCmds = vm.DrainCommands();
        const auto stopCmd = Single(OfType<HitStopVoiceCommand>(stopCmds));
        CHECK(stopCmd->VoiceId == 901);
    }

    TEST_CASE("HitSmartList_CrushAndFifoRecycling_FollowsDecompiledSemantics") {
        HitSmartList list({10, 20, 30, 40});
        CHECK(list.Crush == 2);
        CHECK_FALSE(list.HasExplicitCrush);

        Random rng(42);
        std::vector<int> picks;
        for (int i = 0; i < 6; i++) {
            picks.push_back(list.Choose(rng).value());
        }
        for (int i = 2; i < static_cast<int>(picks.size()); i++) {
            CHECK(picks[i - 1] != picks[i]);
            CHECK(picks[i - 2] != picks[i]);
        }

        HitSmartList full({1, 2, 3}, 1000000);
        CHECK(full.HasExplicitCrush);
        const std::vector<int> round1{full.Choose(rng).value(), full.Choose(rng).value(), full.Choose(rng).value()};
        CHECK(std::set<int>(round1.begin(), round1.end()).size() == 3);
        const std::vector<int> round2{full.Choose(rng).value(), full.Choose(rng).value(), full.Choose(rng).value()};
        CHECK(round1 == round2);
    }

    TEST_CASE("HitVm_DuckingSeqGroupFadeAndTargetForwarding_ExecuteCorrectly") {
        Base::Bytes hit;
        std::map<int, int> tkdOffsets;

        tkdOffsets[1] = static_cast<int>(hit.size());
        Emit(hit, {OpSetLoop});
        Emit(hit, {OpNoteOn, 10});
        Emit(hit, {OpWaitSamp});
        Emit(hit, {OpLoop});

        tkdOffsets[2] = static_cast<int>(hit.size());
        Emit(hit, {OpLoadB, HitReg::V1, 30});
        Emit(hit, {OpSet, HitReg::MainDuckPri, HitReg::V1});
        Emit(hit, {OpNoteOn, 20});
        Emit(hit, {OpLoadB, HitReg::V2, 3});
        Emit(hit, {OpWait, HitReg::V2});
        Emit(hit, {OpLoadB, HitReg::V1, 0});
        Emit(hit, {OpSet, HitReg::MainDuckPri, HitReg::V1});
        Emit(hit, {OpEnd});

        tkdOffsets[3] = static_cast<int>(hit.size());
        Emit(hit, {OpSet, HitReg::Target, HitReg::Arg1});
        Emit(hit, {OpLoadL}); Emit(hit, {HitReg::FadeDest}); EmitInt32(hit, 0);
        Emit(hit, {OpLoadB, HitReg::FadeVar, HitReg::Vol});
        Emit(hit, {OpLoadL}); Emit(hit, {HitReg::FadeSpeed}); EmitInt32(hit, 512);
        Emit(hit, {OpLoadB, HitReg::FadeOn, 1});
        Emit(hit, {OpLoadB, HitReg::V1, 0});
        Emit(hit, {OpWaitEq, HitReg::FadeOn, HitReg::V1});
        Emit(hit, {OpSetLL, HitReg::V2, HitReg::Arg1});
        Emit(hit, {OpLoadB, HitReg::Target, 0});
        Emit(hit, {OpKillTrk, HitReg::V2});
        Emit(hit, {OpEnd});

        HitBankModule mod("duckfade", hit);
        for (const auto& [k, v] : tkdOffsets) mod.TrackDataOffsets().Set(k, v);
        mod.Patches().Set(10, HotPatchDef{10, "PchMusic", "music.wav", true});
        mod.Patches().Set(20, HotPatchDef{20, "PchSting", "sting.wav", false});
        const HotTrackDef trk1{1, "Music", "MUSIC", 1024, 10, 20, 10, "@1", tkdOffsets[1], true, false, &mod};
        const HotTrackDef trk2{2, "Sting", "FX", 1024, 30, 20, 20, "@2", tkdOffsets[2], false, false, &mod};
        const HotTrackDef trk3{3, "Fader", "FX", 1024, 10, 20, 0, "@3", tkdOffsets[3], false, false, &mod};
        mod.Tracks().Set(1, trk1);
        mod.Tracks().Set(2, trk2);
        mod.Tracks().Set(3, trk3);

        HitVm vm({&mod}, nullptr, nullptr, nullptr, std::make_shared<Random>(1));
        const auto t1 = vm.StartTrack(trk1);
        const auto s1Commands = vm.DrainCommands();
        const auto s1 = Single(OfType<HitStartVoiceCommand>(s1Commands));
        CHECK(s1->Gain == doctest::Approx(1.0f).epsilon(0.0005));
        vm.BindVoice(t1->InstanceId, 101);

        const auto t2 = vm.StartTrack(trk2);
        const auto cmds2 = vm.DrainCommands();
        CHECK(vm.MainDuckPriority() == 30);
        const auto duckUpdate = Single(Where(OfType<HitUpdateVoiceCommand>(cmds2),
            [](const auto& u) { return u.VoiceId == 101; }));
        CHECK(duckUpdate->Gain == doctest::Approx(0.5f).epsilon(0.0005));
        vm.BindVoice(t2->InstanceId, 102);

        vm.StepTicks(3);
        const auto cmds3 = vm.DrainCommands();
        CHECK(vm.MainDuckPriority() == 0);
        const auto unduckUpdate = Single(Where(OfType<HitUpdateVoiceCommand>(cmds3),
            [](const auto& u) { return u.VoiceId == 101; }));
        CHECK(unduckUpdate->Gain == doctest::Approx(1.0f).epsilon(0.0005));

        vm.StartTrack(trk3, 1);
        vm.DrainCommands();
        vm.StepTicks(6);
        const auto fadeCmds = vm.DrainCommands();
        CHECK(!Where(OfType<HitUpdateVoiceCommand>(fadeCmds),
            [](const auto& u) { return u.VoiceId == 101 && u.Gain < 0.6f; }).empty());
        CHECK(!Where(OfType<HitStopVoiceCommand>(fadeCmds), [](const auto& s) { return s.VoiceId == 101; }).empty());
        CHECK(vm.GetThread(t1->InstanceId) == nullptr);
    }

    TEST_CASE("HitVm_SeqGroupKillAndReturn_ManageExclusiveGroupThreads") {
        Base::Bytes hit;
        std::map<int, int> tkdOffsets;

        tkdOffsets[1] = static_cast<int>(hit.size());
        Emit(hit, {OpSeqGroupKill, HitReg::Arg1});
        Emit(hit, {OpSeqGroupTrkId, HitReg::Arg1, HitReg::V1});
        Emit(hit, {OpNoteOn, 10});
        Emit(hit, {OpWaitSamp});
        Emit(hit, {OpEnd});

        tkdOffsets[2] = static_cast<int>(hit.size());
        Emit(hit, {OpSeqGroupReturn, HitReg::Arg1});
        Emit(hit, {OpNoteOn, 10});
        Emit(hit, {OpEnd});

        HitBankModule mod("seq", hit);
        for (const auto& [k, v] : tkdOffsets) mod.TrackDataOffsets().Set(k, v);
        mod.Patches().Set(10, HotPatchDef{10, "Pch", "a.wav", false});
        const HotTrackDef trk1{11, "T1", "VOX", 1024, 10, 20, 10, "@1", tkdOffsets[1], false, true, &mod};
        const HotTrackDef trk2{12, "T2", "VOX", 1024, 10, 20, 10, "@2", tkdOffsets[2], false, true, &mod};
        mod.Tracks().Set(11, trk1);
        mod.Tracks().Set(12, trk2);

        HitVm vm({&mod});
        const auto t1 = vm.StartTrack(trk1, 55);
        CHECK(t1->Registers[HitReg::V1] == 11);
        CHECK(OfType<HitStartVoiceCommand>(vm.DrainCommands()).size() == 1);
        vm.BindVoice(t1->InstanceId, 501);

        const auto t2 = vm.StartTrack(trk2, 55);
        CHECK(vm.DrainCommands().empty());
        CHECK(vm.GetThread(t2->InstanceId) == nullptr);

        const auto t3 = vm.StartTrack(trk1, 55);
        CHECK(t1->FadeKillPending);
        CHECK(OfType<HitStartVoiceCommand>(vm.DrainCommands()).size() == 1);
        vm.StepTicks(10);
        CHECK(!Where(OfType<HitStopVoiceCommand>(vm.DrainCommands()),
            [](const auto& s) { return s.VoiceId == 501; }).empty());
        CHECK(vm.GetThread(t1->InstanceId) == nullptr);
        REQUIRE(vm.GetThread(t3->InstanceId) != nullptr);
    }

    TEST_CASE("HitVm_ModuleScoping_IsolatesCollidingPatchesAndGlobalHitLists_AndRejectsNullEntryOffset") {
        const auto BuildChooseAndPlayBytecode = [](int loops) {
            Base::Bytes buf;
            if (loops > 0) {
                Emit(buf, {OpLoadB, HitReg::V1, 0});
                Emit(buf, {OpLoadB, HitReg::V2, loops});
                Emit(buf, {OpInc, HitReg::V1});
                Emit(buf, {OpCmp, HitReg::V1, HitReg::V2});
                Emit(buf, {OpIfLt});
                EmitInt32(buf, 2);
            }
            Emit(buf, {OpLoadL, HitReg::V3});
            EmitInt32(buf, 500);
            Emit(buf, {OpSmartSetList, HitReg::V3});
            Emit(buf, {OpSmartChoose, HitReg::Patch});
            Emit(buf, {OpNoteOn, 0});
            Emit(buf, {OpWaitSamp});
            Emit(buf, {OpEnd});
            return buf;
        };

        const auto hitA = BuildChooseAndPlayBytecode(/*loops:*/ 60);
        HitBankModule modA("modA", hitA);
        modA.TrackDataOffsets().Set(1, 0);
        modA.TrackDataOffsets().Set(2, 6);
        modA.Patches().Set(6400, HotPatchDef{6400, "PatchA", "a_6400.wav", false});
        modA.GlobalHitLists().Set(500, {6400});
        const HotTrackDef trkA{6403, "TrackA", "FX", 1024, 10, 20, 6400, "@1", 0, false, true, &modA, &modA};
        modA.Tracks().Set(6403, trkA);

        const auto hitB = BuildChooseAndPlayBytecode(/*loops:*/ 0);
        HitBankModule modB("modB", hitB);
        modB.TrackDataOffsets().Set(1, 0);
        modB.Patches().Set(6400, HotPatchDef{6400, "PatchB", "b_6400.wav", false});
        modB.GlobalHitLists().Set(500, {6400});
        const HotTrackDef trkB{6403, "TrackB", "FX", 1024, 10, 20, 6400, "@1", 0, false, true, &modB, &modB};
        modB.Tracks().Set(6403, trkB);

        const HotTrackDef nullOffsetTrack{9999, "NullTrack", "FX", 1024, 10, 20, 6400, "@missing",
            std::nullopt, false, true, &modA, &modA};

        HitVm vm({&modA, &modB});

        CHECK(vm.StartTrack(nullOffsetTrack, 1) == nullptr);
        CHECK(vm.DrainCommands().empty());

        const auto tA = vm.StartTrack(trkA, 10);
        REQUIRE(tA != nullptr);
        CHECK(vm.DrainCommands().empty());
        CHECK(tA->WaitUntilTick > vm.CurrentTick());
        vm.StepTicks(1);
        const auto startACommands = vm.DrainCommands();
        const auto startA = Single(OfType<HitStartVoiceCommand>(startACommands));
        CHECK(startA->PatchId == 6400);
        CHECK(&modA == startA->Bank);

        const auto tB = vm.StartTrack(trkB, 20);
        REQUIRE(tB != nullptr);
        const auto startBCommands = vm.DrainCommands();
        const auto startB = Single(OfType<HitStartVoiceCommand>(startBCommands));
        CHECK(startB->PatchId == 6400);
        CHECK(&modB == startB->Bank);
    }

    TEST_CASE("HitSmartList_Remove_DrainsUsedDownToCrush") {
        HitSmartList list({1, 2, 3, 4});
        CHECK(list.Crush == 2);
        Random rng(123);

        const std::optional<int> c1 = list.Choose(rng);
        const std::optional<int> c2 = list.Choose(rng);
        CHECK(c1.has_value());
        CHECK(c2.has_value());
        CHECK(list.Available().size() == 2);
        CHECK(list.Used().size() == 2);

        for (const int remaining : std::vector<int>(list.Available())) {
            list.Remove(remaining);
        }

        CHECK(list.TotalCount() == 2);
        CHECK(list.Crush == 1);
        CHECK(static_cast<int>(list.Used().size()) <= list.Crush);
        CHECK(list.Used().size() == 1);
        CHECK(list.Available().size() == 1);
    }

    TEST_CASE("HitVm_OutOfRangeRegisters_KillThreadWithoutExecutingTrailingNoteOn_AndAllowLiteralZeroOperands") {
        const std::array<int, 2> invalidRegs{0x00, 0x80};
        std::vector<std::pair<std::string, Base::Bytes>> cases;

        for (const int bad : invalidRegs) {
            const std::string hex = bad == 0 ? "00" : "80";
            Base::Bytes loadl;
            Emit(loadl, {OpLoadL, bad});
            EmitInt32(loadl, 1);
            cases.emplace_back("loadl_0x" + hex, loadl);
            const auto add = [&](const std::string& label, std::initializer_list<int> body) {
                Base::Bytes bytes;
                Emit(bytes, body);
                cases.emplace_back(label + "_0x" + hex, bytes);
            };
            add("set_dest", {OpSet, bad, HitReg::V1});
            add("set_src", {OpSet, HitReg::V1, bad});
            add("wait", {OpWait, bad});
            add("callback_r1", {OpCallback, bad, HitReg::V1});
            add("callback_r2", {OpCallback, HitReg::V1, bad});
            add("printreg", {OpPrintReg, bad});
            add("get_var_dest", {OpGetVar, bad, HitReg::V1});
            add("get_var_src", {OpGetVar, HitReg::V1, bad});
            Base::Bytes indirect;
            Emit(indirect, {OpLoadL, HitReg::V2});
            EmitInt32(indirect, bad);
            Emit(indirect, {OpGetVar, HitReg::V1, HitReg::V2});
            cases.emplace_back("get_var_indirect_0x" + hex, indirect);
        }

        for (const auto& [label, body] : cases) {
            Base::Bytes hit = body;
            Emit(hit, {OpNoteOn, 2, OpEnd});

            HitBankModule mod("bad_" + label, hit);
            mod.TrackDataOffsets().Set(100, 0);
            mod.Patches().Set(2, HotPatchDef{2, "Pch2", "two.wav", false});
            const HotTrackDef trk{10, "TrkBad", "FX", 1024, 10, 20, 0, "@100", 0, false, true, &mod};
            mod.Tracks().Set(10, trk);

            HitVm vm({&mod}, nullptr, nullptr, nullptr, std::make_shared<Random>(1));
            const auto thread = vm.StartTrack(trk, 1);
            REQUIRE(thread != nullptr);
            INFO(label << " should kill the thread.");
            CHECK(thread->Killed);
            CHECK(vm.ActiveThreadCount() == 0);
            CHECK(vm.GetThread(thread->InstanceId) == nullptr);
            CHECK(vm.DrainCommands().empty());
        }

        Base::Bytes validHit;
        Emit(validHit, {OpLoadB, HitReg::V1, 0x00});
        Emit(validHit, {OpLoadL}); Emit(validHit, {HitReg::Patch}); EmitInt32(validHit, 50);
        Emit(validHit, {OpNoteOn, 0x00});
        Emit(validHit, {OpEnd});

        HitBankModule validMod("valid_lit_zero", validHit);
        validMod.TrackDataOffsets().Set(200, 0);
        validMod.Patches().Set(50, HotPatchDef{50, "Pch50", "fifty.wav", false});
        const HotTrackDef validTrk{20, "TrkValid", "FX", 1024, 10, 20, 0, "@200", 0, false, true, &validMod};
        validMod.Tracks().Set(20, validTrk);

        HitVm validVm({&validMod}, nullptr, nullptr, nullptr, std::make_shared<Random>(1));
        const auto validThread = validVm.StartTrack(validTrk, 1);
        REQUIRE(validThread != nullptr);
        CHECK(validThread->Registers[HitReg::V1] == 0);
        const auto startCommands = validVm.DrainCommands();
        const auto start = Single(OfType<HitStartVoiceCommand>(startCommands));
        CHECK(start->PatchId == 50);
    }

    TEST_CASE("HitVm_StepThreadFade_OutOfRangeFadeVar_KillsThreadCleanly") {
        for (const int badReg : {0x00, 0x80}) {
            Base::Bytes hit; {
                Emit(hit, {OpLoadL, HitReg::V1}); EmitInt32(hit, badReg);
                Emit(hit, {OpSet, HitReg::FadeVar, HitReg::V1});
                Emit(hit, {OpLoadB, HitReg::FadeSpeed, 10});
                Emit(hit, {OpLoadB, HitReg::FadeDest, 50});
                Emit(hit, {OpLoadB, HitReg::FadeOn, 1});
                Emit(hit, {OpLoadB, HitReg::V2, 5});
                Emit(hit, {OpWait, HitReg::V2});
                Emit(hit, {OpEnd});
            }

            HitBankModule mod("fade_bad", hit);
            mod.TrackDataOffsets().Set(1, 0);
            const HotTrackDef trk{1, "TrkFadeBad", "FX", 1024, 10, 20, 0, "@1", 0, false, true, &mod};
            mod.Tracks().Set(1, trk);

            HitVm vm({&mod}, nullptr, nullptr, nullptr, std::make_shared<Random>(1));
            const auto thread = vm.StartTrack(trk);
            REQUIRE(thread != nullptr);
            CHECK_FALSE(thread->Killed);

            vm.StepTicks(1);
            CHECK(thread->Killed);
            CHECK(vm.ActiveThreadCount() == 0);
        }
    }

    TEST_CASE("HitVm_SimulationPause_FreezesSimThreadsPreservesTimersAndDefersVoiceEndUntilUnpause") {
        Base::Bytes hit;
        std::map<int, int> tkdOffsets;

        tkdOffsets[1] = static_cast<int>(hit.size());
        Emit(hit, {OpNoteOn, 10});
        Emit(hit, {OpWaitSamp});
        Emit(hit, {OpLoadB, HitReg::V1, 4});
        Emit(hit, {OpWait, HitReg::V1});
        Emit(hit, {OpLoadL}); Emit(hit, {HitReg::Patch}); EmitInt32(hit, 11);
        Emit(hit, {OpLoadB, HitReg::V2, 3});
        Emit(hit, {OpNote, HitReg::V2, HitReg::V2});
        Emit(hit, {OpLoadB, HitReg::V3, 10});
        Emit(hit, {OpWait, HitReg::V3});
        Emit(hit, {OpEnd});

        tkdOffsets[2] = static_cast<int>(hit.size());
        Emit(hit, {OpNoteOn, 20});
        Emit(hit, {OpLoadB, HitReg::V1, 2});
        Emit(hit, {OpWait, HitReg::V1});
        Emit(hit, {OpNoteOn, 21});
        Emit(hit, {OpEnd});

        HitBankModule mod("simpause", hit);
        for (const auto& [k, v] : tkdOffsets) mod.TrackDataOffsets().Set(k, v);
        mod.Patches().Set(10, HotPatchDef{10, "PchSim1", "sim1.wav", false});
        mod.Patches().Set(11, HotPatchDef{11, "PchSim2", "sim2.wav", false});
        mod.Patches().Set(20, HotPatchDef{20, "PchUi1", "ui1.wav", false});
        mod.Patches().Set(21, HotPatchDef{21, "PchUi2", "ui2.wav", false});
        const HotTrackDef trkSim{1, "TrkSim", "VOX", 1024, 10, 20, 0, "@1", tkdOffsets[1], false, true, &mod};
        const HotTrackDef trkUi{2, "TrkUi", "FX", 1024, 10, 20, 0, "@2", tkdOffsets[2], false, false, &mod};
        mod.Tracks().Set(1, trkSim);
        mod.Tracks().Set(2, trkUi);

        HitVm vm({&mod}, nullptr, nullptr, nullptr, std::make_shared<Random>(1));
        const auto simThread = vm.StartTrack(trkSim, 55);
        const auto simStart1Commands = vm.DrainCommands();
        const auto simStart1 = Single(OfType<HitStartVoiceCommand>(simStart1Commands));
        CHECK(simStart1->PatchId == 10);
        vm.BindVoice(simThread->InstanceId, 1001);

        vm.SetSimulationPaused([](HitVm::TrackThread& t) { return t.VoiceOwnerId > 0; }, true);
        CHECK(simThread->PausedBySimulation);

        const auto uiThread = vm.StartTrack(trkUi, -4);
        const auto uiStart1Commands = vm.DrainCommands();
        const auto uiStart1 = Single(OfType<HitStartVoiceCommand>(uiStart1Commands));
        CHECK(uiStart1->PatchId == 20);
        vm.BindVoice(uiThread->InstanceId, 2001);

        CHECK(vm.OnVoiceEnded(1001));
        CHECK(vm.DrainCommands().empty());
        CHECK_FALSE(simThread->WaitingForSample);

        vm.StepTicks(4);
        const auto uiStart2Commands = vm.DrainCommands();
        const auto uiStart2 = Single(OfType<HitStartVoiceCommand>(uiStart2Commands));
        CHECK(uiStart2->PatchId == 21);
        CHECK(vm.GetThread(uiThread->InstanceId) == nullptr);
        REQUIRE(vm.GetThread(simThread->InstanceId) != nullptr);

        vm.SetSimulationPaused([](HitVm::TrackThread& t) { return t.VoiceOwnerId > 0; }, false);
        CHECK_FALSE(simThread->PausedBySimulation);

        vm.StepTicks(1);
        CHECK(vm.DrainCommands().empty());

        vm.StepTicks(3);
        CHECK(vm.DrainCommands().empty());

        vm.StepTicks(1);
        const auto simStart2Commands = vm.DrainCommands();
        const auto simStart2 = Single(OfType<HitStartVoiceCommand>(simStart2Commands));
        CHECK(simStart2->PatchId == 11);
        vm.BindVoice(simThread->InstanceId, 1002);

        vm.SetSimulationPaused([](HitVm::TrackThread& t) { return t.VoiceOwnerId > 0; }, true);
        vm.StepTicks(10);
        CHECK(vm.DrainCommands().empty());

        vm.SetSimulationPaused([](HitVm::TrackThread& t) { return t.VoiceOwnerId > 0; }, false);
        vm.StepTicks(2);
        CHECK(vm.DrainCommands().empty());

        vm.StepTicks(1);
        const auto stopCmdCommands = vm.DrainCommands();
        const auto stopCmd = Single(OfType<HitStopVoiceCommand>(stopCmdCommands));
        CHECK(stopCmd->VoiceId == 1002);
    }
}
