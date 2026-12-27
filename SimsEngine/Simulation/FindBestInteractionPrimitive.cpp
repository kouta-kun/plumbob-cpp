#include "Base/FloatClass.hpp"
#include "SimsEngine/Simulation/FindBestInteractionPrimitive.hpp"

#include <algorithm>
#include <climits>
#include <cmath>
#include <string>
#include <unordered_set>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Formats/InteractionTable.hpp"
#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsEngine/Formats/SimulatorConstants.hpp"
#include "SimsEngine/Simulation/GetDistanceToPrimitive.hpp"
#include "SimsEngine/Simulation/InteractionMenus.hpp"
#include "SimsEngine/Simulation/InteractionTestEvaluator.hpp"
#include "SimsEngine/Simulation/PersonMotiveDecay.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

namespace {

// unchecked((int)float), which .NET saturates and turns NaN into 0.
int ToInt32(float value) {
    if (Base::IsNaN(value)) return 0;
    if (value >= 2147483648.0f) return INT_MAX;
    if (value <= -2147483648.0f) return INT_MIN;
    return static_cast<int>(value);
}

}  // namespace

const std::vector<std::int16_t> AutonomyMotiveCatalog::MotiveIds = {5, 6, 7, 8, 9, 3, 13, 14, 15};

float AutonomyMotiveCatalog::EvaluateCurve(const PersonMotiveDecayTuning* tuning, XPerson* person,
                                           std::int16_t motiveId, float value) {
    int index = 0;
    switch (motiveId) {
        case 5: index = 0; break;
        case 6: index = 1; break;
        case 7: index = 2; break;
        case 8: index = 3; break;
        case 9: index = 4; break;
        case 3: index = 5; break;
        case 13: index = 6; break;
        case 14: index = 7; break;
        case 15: index = 8; break;
        default:
            throw Base::ArgumentOutOfRangeException(
                "The Sims 1 autonomy score averages the nine source-selected motive IDs in DAT_006c23f4. "
                "(Parameter 'motiveId')\nActual value was " +
                std::to_string(motiveId) + ".");
    }
    if (tuning != nullptr && person != nullptr) {
        if (const auto* curve = tuning->ScoreCurve(person, index)) return curve->Evaluate(value);
    }
    return std::clamp(value, -100.0f, 100.0f);
}

InteractionRecord InteractionRecord::FromTtab(const Formats::Interaction& interaction, bool passed,
                                              std::vector<MotiveAdvertisement> advertisement) {
    return InteractionRecord{(interaction.Flags & 0x100) != 0,
                             passed,
                             static_cast<std::int16_t>(interaction.AttenuationCode),
                             interaction.AttenuationValue,
                             std::move(advertisement),
                             static_cast<std::int16_t>(interaction.TtaIndex)};
}

InteractionRecord InteractionRecord::FromTtab(const Formats::Interaction& interaction, bool passed) {
    std::vector<MotiveAdvertisement> advertisement(16);
    for (std::size_t index = 0; index < std::min(interaction.Motives.size(), advertisement.size()); index++) {
        const auto& motive = interaction.Motives[index];
        advertisement[index] = MotiveAdvertisement{motive.Personality, motive.Minimum, motive.Delta};
    }
    return FromTtab(interaction, passed, std::move(advertisement));
}

FindBestInteractionTuning FindBestInteractionTuning::FromSimulatorConstants(
    const Formats::SimulatorConstants& constants) {
    FindBestInteractionTuning tuning;
    tuning.FamilyMinimum = constants.Get("min autonomy score for family", 0.2f);
    tuning.VisitorMinimum = constants.Get("min autonomy score for visitors", 0.05f);
    tuning.SittingMinimum = constants.Get("min autonomy score for sitting", 0.2f);
    tuning.RandomSelectionCount = ToInt32(constants.Get("random selection count", 10.0f));
    tuning.FriendshipThreshold = ToInt32(constants.Get("friendship threshold", 25.0f));
    tuning.FamilyLowAttenuation = constants.Get("low attenuation", 0.002f);
    tuning.FamilyModerateAttenuation = constants.Get("moderate attenuation", 0.02f);
    tuning.FamilyHighAttenuation = constants.Get("high attenuation", 0.1f);
    tuning.VisitorLowAttenuation = constants.Get("visitor low attenuation", 0.002f);
    tuning.VisitorModerateAttenuation = constants.Get("visitor moderate attenuation", 0.02f);
    tuning.VisitorHighAttenuation = constants.Get("visitor high attenuation", 0.1f);
    return tuning;
}

PrimitiveResult FindBestInteractionPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    static_cast<void>(operand);
    XPerson* person = Person(context);
    SimulationWorld& world = *context.World;
    const bool captureDiagnostics = world.CaptureExecutionTrace;
    int candidatesVisited = 0;
    int interactionRecords = 0;
    int passedRecords = 0;
    int zeroAdvertisementRecords = 0;
    int belowThresholdRecords = 0;
    int scoredRecords = 0;
    std::optional<float> maximumScore;
    std::optional<float> maximumScoreBaseline;
    std::optional<float> maximumScoreAdvertisement;
    std::optional<std::int16_t> maximumScoreObjectId;
    std::optional<std::int16_t> maximumScoreAction;
    std::optional<std::vector<MotiveAdvertisement>> maximumScoreMotives;
    std::optional<float> maximumAbsoluteMotiveDelta;
    std::optional<std::int16_t> maximumDeltaObjectId;
    std::optional<std::int16_t> maximumDeltaAction;
    std::optional<std::vector<MotiveAdvertisement>> maximumDeltaMotives;
    std::optional<int> maximumRawAdvertisement;
    std::optional<std::int16_t> maximumRawAdvertisementObjectId;
    std::optional<std::int16_t> maximumRawAdvertisementAction;
    bool forced = world.AutonomyForced().value_or(false);
    bool gatePassed = false;
    const auto Finish = [&](PrimitiveResult result, std::optional<std::int16_t> chosenObject = std::nullopt,
                            std::optional<std::int16_t> action = std::nullopt) {
        if (captureDiagnostics)
            world.AutonomyAttemptTrace.push_back(AutonomyAttemptDiagnostic{
                person->Id, forced, gatePassed, candidatesVisited, interactionRecords, passedRecords,
                zeroAdvertisementRecords, belowThresholdRecords, scoredRecords, maximumScore, maximumScoreBaseline,
                maximumScoreAdvertisement, maximumScoreObjectId, maximumScoreAction, maximumScoreMotives,
                maximumAbsoluteMotiveDelta, maximumDeltaObjectId, maximumDeltaAction, maximumDeltaMotives,
                maximumRawAdvertisement, maximumRawAdvertisementObjectId, maximumRawAdvertisementAction,
                chosenObject, action});
        return result;
    };
    // Disabling free will suppresses autonomy for household humans, not pets or visitors.
    if (world.AutonomyForced() == false && person->SelectionWord5CC() == 0 &&
        ((*person)[PersonData::Gender] & 6) == 0)
        return Finish(PrimitiveResult::False);
    ISimulationAutonomyHost& host = world.RequireAutonomyHost();
    const FindBestInteractionTuning tuning = world.SimulatorTuning;
    AutonomyLot lot = host.AutonomyLotState();
    if (const std::optional<bool> autonomyForced = world.AutonomyForced()) lot.Forced = *autonomyForced;

    forced = lot.Forced;
    if (!lot.Forced && !PassesGate(person, lot)) return Finish(PrimitiveResult::False);
    gatePassed = true;
    if (lot.Paused || (lot.LotKey == 0 && lot.ActivePerson == person)) return Finish(PrimitiveResult::False);

    const bool visitor = person->SelectionWord5CC() != 0;
    const std::int16_t state = world.EffectiveStateValue(person);
    const std::vector<std::int16_t>& motives = AutonomyMotiveCatalog::All();
    const float baseline = Baseline(world, person, motives);
    const float threshold = visitor ? tuning.VisitorMinimum : tuning.FamilyMinimum;
    const int count = static_cast<int>(world.ObjectTableEntries().size());
    const bool inTransit = world.StateClass(state) == 2 || InTransitRange(state);
    const bool classFlag = count > 0 && InTransitRange(state) &&
                           (*person)[PersonData::FamilyNumber] != lot.LotId && HasClassWithUses(person, count);
    const bool directsAutonomy = world.AutonomyHost != nullptr && world.AutonomyHost->DirectsAutonomy(person);
    int facing = (lot.Rotation + static_cast<std::uint16_t>(person->Id)) & 3;
    if (world.StateClass(state) != 0 || directsAutonomy) facing = 0;

    struct CandidateRecords {
        XObject* Candidate = nullptr;
        float Distance = 0;
        std::vector<InteractionRecord> Records;
        std::vector<std::int16_t> TargetIds;
        std::vector<std::uint8_t> JoinFlags;
    };
    struct PendingGuard {
        std::shared_ptr<ActionQueueSlot> Action;
        std::shared_ptr<CandidateRecords> Records;
        std::size_t Index = 0;
    };
    std::vector<std::shared_ptr<CandidateRecords>> candidateRecords;
    std::vector<PendingGuard> pendingGuards;
    std::vector<std::shared_ptr<ActionQueueSlot>> pendingActions;
    std::unordered_set<std::int16_t> evaluatedCandidates;
    for (int position = 1; position <= count; position++) {
        if (captureDiagnostics) candidatesVisited++;
        XObject* rawCandidate = person->ObjectTableEntry(static_cast<std::int16_t>(position));
        if (rawCandidate == nullptr || rawCandidate->Definition.at(InteractionsField) == 0) continue;
        if (((world.ClockManager.FlagsAt(position) >> EligibleBit) & 1) == 0) continue;
        if (inTransit && rawCandidate->TypeRecord != nullptr &&
            (rawCandidate->TypeRecord->AutonomyAlternativeTypeFlag == 4 ||
             rawCandidate->TypeRecord->AutonomyAlternativeTypeFlag == 5))
            continue;
        if (rawCandidate == person && (*person)[PersonData::Gender] < 2) continue;
        if (!ConsideredForScore(world, rawCandidate, classFlag)) continue;

        float distance = static_cast<float>(GetDistanceToPrimitive::DistanceBetween(person, rawCandidate));
        if (!FacingAllows(facing, rawCandidate, distance, tuning)) continue;

        XObject* candidate = ResolveInteractionLead(world, rawCandidate);
        if (!evaluatedCandidates.insert(candidate->Id).second) continue;
        distance = static_cast<float>(GetDistanceToPrimitive::DistanceBetween(person, candidate));

        const std::int16_t candidateType =
            candidate->TypeRecord != nullptr && candidate->TypeRecord->ObjectType > 0
                ? candidate->TypeRecord->ObjectType
                : static_cast<std::int16_t>(
                      candidate->Definition.at(static_cast<std::size_t>(Formats::ObjdField::Type)));
        if (candidateType == 7 && ((*person)[PersonData::Gender] & 6) == 0) continue;

        std::shared_ptr<CandidateRecords> entry;
        const auto records = [&]() -> CandidateRecords& {
            if (entry == nullptr) {
                entry = std::make_shared<CandidateRecords>();
                entry->Candidate = candidate;
                entry->Distance = distance;
            }
            return *entry;
        };
        const std::shared_ptr<const Formats::InteractionTable> interactionTable =
            candidate->TypeRecord != nullptr ? candidate->TypeRecord->Interactions : nullptr;
        if (interactionTable != nullptr) {
            const std::int16_t personAge = (*person)[PersonData::PersonAge];
            const std::int16_t personGender = (*person)[PersonData::Gender];
            const bool isChild = personAge > 0 && personAge <= 17;
            const bool isDog = (personGender & 2) != 0;
            const bool isCat = (personGender & 4) != 0;
            const bool isVisitor = person->SelectionWord5CC() != 0;
            const bool isGreeted = (*person)[PersonData::GreetStatus] != 0;
            const int stateClass = world.StateClass(state);
            const bool inTransitState = InTransitRange(state);

            for (const Formats::Interaction& interaction : interactionTable->Interactions()) {
                const auto autonomyThreshold = static_cast<std::int16_t>(interaction.AutonomyThreshold);
                if (autonomyThreshold <= 0) continue;

                if (inTransitState && ((*candidate)[ObjectData::Category] == 4 ||
                                       (*candidate)[ObjectData::Category] == 7)) {
                    if (!world.HasVisitorInventoryEntry(person)) continue;
                    if (isDog && (interaction.Flags & 0x400) == 0) continue;
                    if (isCat && (interaction.Flags & 0x200) == 0) continue;
                } else {
                    if (isDog && (interaction.Flags & 0x400) == 0) continue;
                    if (isCat && (interaction.Flags & 0x200) == 0) continue;
                    if (isChild) {
                        if ((interaction.Flags & 0x10) != 0) continue;
                    } else if (!isDog && !isCat && (interaction.Flags & 0x40) != 0) {
                        continue;
                    }
                    if ((*person)[PersonData::AutonomyLevel] < autonomyThreshold) continue;
                    if ((interaction.Flags & 0x80) != 0) continue;
                    if ((stateClass == 1 || (interaction.Flags & 0x20) == 0) && isVisitor &&
                        (interaction.Flags & 1) == 0)
                        continue;
                    if (stateClass == 1 && isVisitor && (isDog || isCat) && !isGreeted &&
                        (*candidate)[RoomKeyField] != 0)
                        continue;
                }

                CandidateRecords& list = records();
                auto action = std::make_shared<ActionQueueSlot>();
                action->Person = person;
                action->Owner = candidate;
                action->Secondary = candidate;
                action->RawDword10 = interaction.TtaIndex;
                const std::size_t recordIndex = list.Records.size();
                InteractionRecord record = InteractionRecord::FromTtab(interaction, false);
                if ((*candidate)[RoomKeyField] != (*person)[RoomKeyField])
                    record.Advertisement.at(13).Scale = static_cast<std::int16_t>(-record.Advertisement.at(13).Base);
                list.Records.push_back(std::move(record));
                list.TargetIds.push_back(candidate->Id);
                list.JoinFlags.push_back(0);
                pendingGuards.push_back(PendingGuard{action, entry, recordIndex});
                pendingActions.push_back(action);
            }
        }

        auto* targetPerson = dynamic_cast<XPerson*>(candidate);
        if (targetPerson != nullptr && targetPerson != person && targetPerson->CurrentActionRecord != nullptr &&
            targetPerson->CurrentActionRecord->Owner != nullptr) {
            const auto currentAction = targetPerson->CurrentActionRecord;
            XObject* joinOwner = ResolveInteractionLead(world, currentAction->Owner);
            const std::shared_ptr<const Formats::InteractionTable> joinTable = world.EffectiveInteractions(joinOwner);
            const auto firstWithIndex = [&joinTable](int index) -> const Formats::Interaction* {
                if (joinTable == nullptr) return nullptr;
                for (const Formats::Interaction& item : joinTable->Interactions()) {
                    if (item.TtaIndex == index) return &item;
                }
                return nullptr;
            };
            const Formats::Interaction* activeInteraction = firstWithIndex(currentAction->RawDword10);
            if (activeInteraction != nullptr && (activeInteraction->Flags & 2) != 0) {
                const Formats::Interaction* joinInteraction =
                    activeInteraction->JoiningIndex != -1 ? firstWithIndex(activeInteraction->JoiningIndex) : nullptr;
                if (joinInteraction != nullptr) {
                    CandidateRecords& list = records();
                    auto joinAction = std::make_shared<ActionQueueSlot>();
                    joinAction->RecordKind = 1;
                    joinAction->Person = person;
                    joinAction->Owner = joinOwner;
                    joinAction->Secondary =
                        currentAction->Secondary != nullptr ? currentAction->Secondary : joinOwner;
                    joinAction->RawDword10 = joinInteraction->TtaIndex;
                    joinAction->Threshold = 50;
                    joinAction->ActionTree = joinInteraction->ActionTree;
                    joinAction->Attenuation = world.InteractionAttenuation(person, *joinInteraction);
                    joinAction->Flags = (joinInteraction->Flags & 0x100) != 0 ? 1 : 0;
                    const std::size_t recordIndex = list.Records.size();
                    InteractionRecord record = InteractionRecord::FromTtab(*joinInteraction, false);
                    if ((*joinOwner)[RoomKeyField] != (*person)[RoomKeyField])
                        record.Advertisement.at(13).Scale =
                            static_cast<std::int16_t>(-record.Advertisement.at(13).Base);
                    list.Records.push_back(std::move(record));
                    list.TargetIds.push_back(joinOwner->Id);
                    list.JoinFlags.push_back(1);
                    pendingGuards.push_back(PendingGuard{joinAction, entry, recordIndex});
                    pendingActions.push_back(joinAction);
                }
            }
        }

        if (entry != nullptr) candidateRecords.push_back(entry);
    }

    if (!pendingGuards.empty()) {
        InteractionTestEvaluator::Evaluate(world, person, pendingActions, true);
        for (const PendingGuard& guard : pendingGuards) {
            InteractionRecord& record = guard.Records->Records[guard.Index];
            record.Passed = (guard.Action->Flags & InteractionTestEvaluator::Passed) != 0;
            if (guard.Action->EvaluatedAdvertisements) record.Advertisement = *guard.Action->EvaluatedAdvertisements;
        }
    }

    std::vector<ScoredInteraction> scored;
    std::optional<std::vector<AutonomyCandidateSnapshot>> directorCandidates;
    if (directsAutonomy) directorCandidates.emplace();
    for (const auto& entry : candidateRecords) {
        XObject* candidate = entry->Candidate;
        const float distance = entry->Distance;
        for (std::size_t recordIndex = 0; recordIndex < entry->Records.size(); recordIndex++) {
            const InteractionRecord& record = entry->Records[recordIndex];
            const std::int16_t targetObjectId = entry->TargetIds[recordIndex];
            const bool isJoin = entry->JoinFlags[recordIndex] != 0;
            if (captureDiagnostics) interactionRecords++;
            if (!record.Passed) continue;
            if (captureDiagnostics) passedRecords++;
            const float weight = One / (Attenuation(record, tuning, visitor) * distance + One);
            if (captureDiagnostics) {
                int rawAdvertisement = 0;
                for (const std::int16_t motive : motives) {
                    const MotiveAdvertisement& slot = record.Advertisement.at(static_cast<std::size_t>(motive));
                    rawAdvertisement =
                        std::max(rawAdvertisement, std::max(std::abs(static_cast<int>(slot.Base)),
                                                            std::abs(static_cast<int>(slot.Scale))));
                }
                if (!maximumRawAdvertisement || rawAdvertisement > *maximumRawAdvertisement) {
                    maximumRawAdvertisement = rawAdvertisement;
                    maximumRawAdvertisementObjectId = targetObjectId;
                    maximumRawAdvertisementAction = record.Action;
                }
            }
            if (!HasAnyAdvertisement(record.Advertisement)) {
                if (captureDiagnostics) zeroAdvertisementRecords++;
                continue;
            }
            const float advertised = AdvertisementMean(world, person, motives, record.Advertisement);
            if (advertised == 0 && !directsAutonomy) {
                if (captureDiagnostics) zeroAdvertisementRecords++;
                continue;
            }
            if (advertised == 0 && captureDiagnostics) zeroAdvertisementRecords++;

            const float vanillaScore = advertised == 0 ? 0.0f : (advertised - baseline) * weight;
            float score = vanillaScore;
            XObject* targetObject = world.ObjectById(targetObjectId);
            if (targetObject == nullptr) targetObject = candidate;
            std::string interactionName;
            bool blockedByHost = false;
            if (ISimulationAutonomyHost* autonomyHost = world.AutonomyHost) {
                if (const auto table = world.EffectiveInteractions(targetObject)) {
                    for (const Formats::Interaction& item : table->Interactions()) {
                        if (item.TtaIndex != record.Action) continue;
                        interactionName = item.Name.value_or(std::string());
                        break;
                    }
                }
                if (!directsAutonomy) {
                    score = autonomyHost->ScoreAutonomy(person, targetObject, record.Action, interactionName, score);
                    if (score <= 0.0f) continue;
                } else {
                    const float probeInput = score > 0.0f ? score : 1.0f;
                    const float probed = autonomyHost->ScoreAutonomy(person, targetObject, record.Action,
                                                                     interactionName, probeInput);
                    if (probed <= 0.0f) {
                        blockedByHost = true;
                        score = 0.0f;
                    } else if (score > 0.0f) {
                        score = probed;
                    } else {
                        const float scale = vanillaScore + 1.0f;
                        // Math.Max returns NaN for a NaN argument.
                        score = (probed / probeInput) * (Base::IsNaN(scale) ? scale : std::max(0.01f, scale)) - 1.0f;
                    }
                }
            }

            if (directorCandidates) {
                directorCandidates->push_back(AutonomyCandidateSnapshot{
                    targetObject, record.Action, interactionName, distance, vanillaScore, score, record.AutoFirst,
                    isJoin, blockedByHost, EvaluateMotiveDeltas(person, record.Advertisement)});
            }

            if (advertised == 0 || score <= 0.0f) continue;

            if (captureDiagnostics) {
                const float absoluteMotiveDelta = std::fabs(advertised - baseline);
                if (!maximumAbsoluteMotiveDelta || absoluteMotiveDelta > *maximumAbsoluteMotiveDelta) {
                    maximumAbsoluteMotiveDelta = absoluteMotiveDelta;
                    maximumDeltaObjectId = targetObjectId;
                    maximumDeltaAction = record.Action;
                    maximumDeltaMotives = record.Advertisement;
                }
                if (!maximumScore || score > *maximumScore) {
                    maximumScore = score;
                    maximumScoreBaseline = baseline;
                    maximumScoreAdvertisement = advertised;
                    maximumScoreObjectId = targetObjectId;
                    maximumScoreAction = record.Action;
                    maximumScoreMotives = record.Advertisement;
                }
            }
            if (threshold <= score) {
                if (captureDiagnostics) scoredRecords++;
                scored.push_back(ScoredInteraction{targetObjectId, record.Action, score, record.AutoFirst,
                                                   static_cast<int>(scored.size())});
            } else if (captureDiagnostics) {
                belowThresholdRecords++;
            }
        }
    }

    if (directorCandidates && !directorCandidates->empty() && world.AutonomyHost != nullptr) {
        ISimulationAutonomyHost* directorHost = world.AutonomyHost;
        const std::uint32_t seed = world.NextRandom();
        const std::optional<int> directorChoice = directorHost->SelectAutonomyCandidate(
            AutonomySelectionContext{person, baseline, threshold, seed}, *directorCandidates);
        if (directorChoice) {
            const int selectedIdx = *directorChoice;
            if (selectedIdx < 0 || selectedIdx >= static_cast<int>(directorCandidates->size()))
                return Finish(PrimitiveResult::False);
            const AutonomyCandidateSnapshot& picked = (*directorCandidates)[static_cast<std::size_t>(selectedIdx)];
            if (picked.BlockedByHost) return Finish(PrimitiveResult::False);
            person->SetInteractionActionWord72(picked.ActionIndex);
            context.Frame->StackObject = picked.Target->Id;
            return Finish(PrimitiveResult::True, picked.Target->Id, picked.ActionIndex);
        }
    }

    if (scored.empty()) return Finish(PrimitiveResult::False);
    // Scores here passed the threshold, so none is NaN; Order makes the ordering total.
    std::sort(scored.begin(), scored.end(), [](const ScoredInteraction& a, const ScoredInteraction& b) {
        if (a.Score != b.Score) return a.Score > b.Score;
        return a.Order < b.Order;
    });
    const ScoredInteraction top = scored[0];

    const int pool = std::max(1, tuning.RandomSelectionCount - (*person)[PersonData::LogicSkill] / 2000);
    const bool random = (person->SelectionWord5CC() == 0 && !top.AutoFirst) || world.StateClass(state) != 1;
    const int chosenIndex =
        random ? static_cast<int>(world.NextRandom() %
                                  static_cast<std::uint32_t>(std::min(static_cast<int>(scored.size()), pool)))
               : 0;
    if (chosenIndex >= static_cast<int>(scored.size())) return Finish(PrimitiveResult::False);
    const ScoredInteraction chosen = scored[static_cast<std::size_t>(chosenIndex)];
    if ((*person)[PersonData::Sitting] != 0 && chosen.Score < tuning.SittingMinimum)
        return Finish(PrimitiveResult::False);

    person->SetInteractionActionWord72(chosen.Action);
    context.Frame->StackObject = chosen.Candidate;
    return Finish(PrimitiveResult::True, chosen.Candidate, chosen.Action);
}

XObject* FindBestInteractionPrimitive::ResolveInteractionLead(SimulationWorld& world, XObject* candidate) {
    return InteractionMenus::Target(world, candidate);
}

bool FindBestInteractionPrimitive::PassesGate(XPerson* person, const AutonomyLot& lot) {
    return person->SelectionWord5CC() == 0
               ? ((*person)[PersonData::Gender] & 6) != 0 && !lot.FlagB
               : lot.LotKey != (*person)[PersonData::FamilyNumber] || (*person)[PersonData::Gender] > 1;
}

bool FindBestInteractionPrimitive::ConsideredForScore(SimulationWorld& world, XObject* candidate, bool classFlag) {
    if ((*candidate)[ObjectData::LockoutCount] >= 1) return false;
    if (!classFlag) return true;
    const std::int16_t key = (*candidate)[RoomKeyField];
    if (key == -5 || !world.HasRoomRecord(key) || world.RoomIsOutside(key)) return true;
    const std::int16_t category = (*candidate)[ObjectData::Category];
    return !(category == 5 || category == 6 || category == 7);
}

bool FindBestInteractionPrimitive::HasClassWithUses(XPerson* person, int count) {
    for (int position = 1; position <= count; position++) {
        XObject* item = person->ObjectTableEntry(static_cast<std::int16_t>(position));
        if (item != nullptr && (*item)[ObjectData::Category] == ClassWithUsesRoom) return true;
    }
    return false;
}

bool FindBestInteractionPrimitive::FacingAllows(int facing, XObject* candidate, float distance,
                                                const FindBestInteractionTuning& tuning) {
    switch (facing) {
        case 0: return true;
        case 1: return distance <= tuning.FacingDistanceLimit;
        case 2: return (candidate->RequestKey() & 1) == 0;
        default: return (candidate->RequestKey() & 1) != 0;
    }
}

float FindBestInteractionPrimitive::Attenuation(const InteractionRecord& record,
                                                const FindBestInteractionTuning& tuning, bool visitor) {
    switch (record.AttenuationCode) {
        case 0: return record.CustomAttenuation;
        case 1: return 0.0f;
        case 2: return visitor ? tuning.VisitorLowAttenuation : tuning.FamilyLowAttenuation;
        case 3: return visitor ? tuning.VisitorModerateAttenuation : tuning.FamilyModerateAttenuation;
        case 4: return visitor ? tuning.VisitorHighAttenuation : tuning.FamilyHighAttenuation;
        default: return tuning.FallbackAttenuation;
    }
}

float FindBestInteractionPrimitive::Baseline(SimulationWorld& world, XPerson* person,
                                             const std::vector<std::int16_t>& motives) {
    float sum = 0.0f;
    for (const std::int16_t motive : motives) {
        sum += AutonomyMotiveCatalog::EvaluateCurve(world.PersonMotiveDecayTuning.get(), person, motive,
                                                    person->Motives.at(static_cast<std::size_t>(motive)));
    }
    return motives.empty() ? 0.0f : sum / static_cast<float>(motives.size());
}

float FindBestInteractionPrimitive::EvaluateMotiveDelta(XPerson* person, const MotiveAdvertisement& entry) {
    if (entry.Kind == 0) return static_cast<float>(entry.Scale + entry.Base);
    if (entry.Kind < 1 || entry.Kind > 22) return entry.Base;
    const PersonalityUse use = Personality(entry.Kind);
    int value = use.Field >= 0 && use.Field < static_cast<int>(person->PersonData.size())
                    ? static_cast<int>(person->PersonData[static_cast<std::size_t>(use.Field)])
                    : 0;
    if (use.Invert) value = InvertedPersonality - value;
    return static_cast<float>(entry.Scale * value) * PersonalityScale + static_cast<float>(entry.Base);
}

std::vector<float> FindBestInteractionPrimitive::EvaluateMotiveDeltas(
    XPerson* person, const std::vector<MotiveAdvertisement>& advertisement) {
    std::vector<float> deltas(16);
    const std::size_t count = std::min<std::size_t>(16, advertisement.size());
    for (std::size_t i = 0; i < count; i++) deltas[i] = EvaluateMotiveDelta(person, advertisement[i]);
    return deltas;
}

bool FindBestInteractionPrimitive::HasAnyAdvertisement(const std::vector<MotiveAdvertisement>& advertisement) {
    for (const MotiveAdvertisement& entry : advertisement) {
        if (entry.Base != 0 || entry.Scale != 0) return true;
    }
    return false;
}

float FindBestInteractionPrimitive::AdvertisementMean(SimulationWorld& world, XPerson* person,
                                                      const std::vector<std::int16_t>& motives,
                                                      const std::vector<MotiveAdvertisement>& advertisement) {
    float sum = 0.0f;
    for (const std::int16_t motive : motives) {
        const MotiveAdvertisement& entry = advertisement.at(static_cast<std::size_t>(motive));
        float change = 0.0f;
        if (entry.Kind == 0) {
            change = static_cast<float>(entry.Scale + entry.Base);
        } else {
            const PersonalityUse use = Personality(entry.Kind);
            int value = static_cast<int>(person->PersonData.at(static_cast<std::size_t>(use.Field)));
            if (use.Invert) value = InvertedPersonality - value;
            change = static_cast<float>(entry.Scale * value) * PersonalityScale + static_cast<float>(entry.Base);
        }
        sum += AutonomyMotiveCatalog::EvaluateCurve(
            world.PersonMotiveDecayTuning.get(), person, motive,
            change * AdvertisementScale + person->Motives.at(static_cast<std::size_t>(motive)));
    }
    return motives.empty() ? 0.0f : sum / static_cast<float>(motives.size());
}

FindBestInteractionPrimitive::PersonalityUse FindBestInteractionPrimitive::Personality(std::int16_t kind) {
    switch (kind) {
        case 1: return {2, false};
        case 2: return {2, true};
        case 3: return {3, false};
        case 4: return {3, true};
        case 5: return {4, false};
        case 6: return {4, true};
        case 7: return {5, false};
        case 8: return {5, true};
        case 9: return {6, false};
        case 10: return {6, true};
        case 11: return {7, false};
        case 12: return {7, true};
        case 13: return {9, false};
        case 14: return {10, false};
        case 15: return {11, false};
        case 16: return {12, false};
        case 17: return {55, false};
        case 18: return {55, false};
        case 19: return {15, false};
        case 20: return {55, false};
        case 21: return {17, false};
        case 22: return {18, false};
        default:
            throw Base::ArgumentOutOfRangeException(
                "FUN_004214d4 only has personality table rows for kinds 1 through 22. (Parameter 'kind')\n"
                "Actual value was " +
                std::to_string(kind) + ".");
    }
}

XPerson* FindBestInteractionPrimitive::Person(const TreeContext& context) {
    if (auto* person = dynamic_cast<XPerson*>(context.Me)) return person;
    throw Base::InvalidOperationException("Object " + std::to_string(context.Me->Id) +
                                          " is not a person; FUN_0045cd1f runs for persons only.");
}

}  // namespace SimsEngine::Simulation
