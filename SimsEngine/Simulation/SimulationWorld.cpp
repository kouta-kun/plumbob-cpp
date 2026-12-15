// SimulationWorld.cs, World.OverheadFeedback.cs and World.CollisionIndex.cs.
#include "SimsEngine/Simulation/SimulationWorld.hpp"

#include <algorithm>
#include <charconv>

#include "SimsEngine/Formats/FameTuning.hpp"
#include "SimsEngine/Simulation/RouteExecutor.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"
#include "SimsEngine/World/RoomMap.hpp"

namespace SimsEngine::Simulation {

const std::vector<int> FamePromotionChecks::DefaultFameStarThresholds = {2,   9,   21,  35,  52, 78,
                                                                         156, 300, 550, 900, 0};
const std::vector<int> FamePromotionChecks::DefaultFameFriendThresholds = {0, 0, 0, 0, 2, 4, 7, 11, 14, 18, 0};
const std::vector<std::vector<int>> FamePromotionChecks::DefaultFameSkillThresholds = {
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {0, 1, 2, 3, 4, 6, 6, 7, 8, 10, 0},
    {0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 0},
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {0, 1, 2, 3, 4, 4, 6, 7, 8, 9, 0}};

FamePromotionChecks::FamePromotionChecks()
    : FameStarThresholds(DefaultFameStarThresholds), FameSkillThresholds(DefaultFameSkillThresholds),
      FameFriendThresholds(DefaultFameFriendThresholds) {}

FamePromotionChecks::FamePromotionChecks(const Formats::FameTuning& tuning)
    : FameStarThresholds(tuning.FameStarThresholds), FameSkillThresholds(tuning.FameSkillThresholds),
      FameFriendThresholds(tuning.FameFriendThresholds) {}

GenericSimsCallRecordTarget FamePromotionChecks::ToTarget() const {
    GenericSimsCallRecordTarget target;
    target.FameStarThresholds = FameStarThresholds;
    target.FameSkillThresholds = FameSkillThresholds;
    target.FameFriendThresholds = FameFriendThresholds;
    return target;
}

bool FamePromotionChecks::EvaluateFamePromotion(std::int16_t personId, const std::vector<std::int16_t>&,
                                                SimulationWorld& world) {
    return world.EvaluateFamePromotion(personId);
}

bool FamePromotionChecks::TryDecrementFameStarPower(std::int16_t personId, const std::vector<std::int16_t>&,
                                                    SimulationWorld& world) {
    return world.TryDecrementFameStarPower(personId);
}

SimulationWorld::SimulationWorld() {
    GenericSimsCallRecordCallbackTarget = FamePromotionChecks().ToTarget();
    RoomScoreTuning = std::make_shared<const World::RoomScoreTuning>();
    RoomLightCandidates = std::make_shared<World::RoomLightCoordinateGrid>();
}

SimulationWorld::~SimulationWorld() = default;

void SimulationWorld::CancelDirectPositionRoutes(XPerson* person) {
    if (const auto* active = directPositionRoutes_.Find(person->Id)) {
        const auto frame = active->Frame;
        RouteExecutor::CancelDirectPosition(*this, person, *frame);
        directPositionRoutes_.Remove(person->Id);
    }
    if (person->NativeRoute && person->NativeRoute->OwnerFrame) {
        const auto routeFrame = person->NativeRoute->OwnerFrame;
        RouteExecutor::CancelDirectPosition(*this, person, *routeFrame);
    }
    person->NativeRoute.reset();
    StopCurrentAnimation(person);
    person->AnimatorControlState = 3;
}

namespace {

bool HasFrame(const std::shared_ptr<TreeStack>& stack, const StackFrame* frame) {
    return stack && std::ranges::any_of(stack->Frames, [frame](const auto& f) { return f.get() == frame; });
}

// {stars * 0.5f:0.0}
std::string HalfStars(std::int16_t stars) {
    char text[32];
    const auto end = std::to_chars(text, text + sizeof text, stars * 0.5f, std::chars_format::fixed, 1).ptr;
    return std::string(text, end);
}

int IndexOfNeighbor(const std::vector<std::optional<std::int16_t>>& ids, std::int16_t id) {
    const auto found = std::ranges::find(ids, std::optional<std::int16_t>(id));
    return found == ids.end() ? -1 : static_cast<int>(found - ids.begin());
}

}  // namespace

void SimulationWorld::CancelSyntheticDirectPositionRouteFor(XPerson* person) {
    const auto* route = directPositionRoutes_.Find(person->Id);
    if (!route) return;
    const auto stack = SavedExecutionStacks.GetValueOrDefault(person->Id);
    if (!HasFrame(stack, route->Frame.get())) CancelDirectPositionRoutes(person);
}

void SimulationWorld::CancelSyntheticDirectPositionRoutes() {
    std::vector<std::pair<std::int16_t, DirectPositionRoute>> routes;
    for (const auto& entry : directPositionRoutes_) routes.emplace_back(entry.first, entry.second);
    for (const auto& [personId, route] : routes) {
        if (auto* person = dynamic_cast<XPerson*>(ObjectById(personId))) {
            const auto stack = SavedExecutionStacks.GetValueOrDefault(personId);
            if (!HasFrame(stack, route.Frame.get())) CancelDirectPositionRoutes(person);
        } else {
            directPositionRoutes_.Remove(personId);
        }
    }
}

void SimulationWorld::OnStarPowerChange(std::int16_t personId, std::int16_t oldStars, std::int16_t newStars) {
    if (oldStars == newStars) return;

    PersistentPersonDataDirty = true;

    RecordUiMessage(0x110, "Sim " + std::to_string(personId) + " fame star changed: " + HalfStars(oldStars) +
                               "* -> " + HalfStars(newStars) + "*");
}

bool SimulationWorld::EvaluateFamePromotion(std::int16_t personId) {
    if (!GenericSimsCallRecordCallbackTarget) return false;
    const auto& target = *GenericSimsCallRecordCallbackTarget;

    int personRecordIndex = -1;
    if (auto* livePerson = dynamic_cast<XPerson*>(ObjectById(personId))) {
        try {
            personRecordIndex = PersonRecordIndex(livePerson);
        } catch (const Base::InvalidOperationException&) {
        }
    }

    if (personRecordIndex < 0) personRecordIndex = IndexOfNeighbor(PersonRecordNeighborIds, personId);
    if (personRecordIndex < 0) return false;

    const auto candidate = EvaluateFamePromotion(personRecordIndex, target);
    if (candidate && MeetsFameFriendPowerGate(personRecordIndex, candidate->FriendPowerThreshold)) {
        const auto oldStars = candidate->CurrentStarPower;
        ApplyFamePromotion(*candidate);
        const auto newStars = candidate->PersonData->at(static_cast<std::size_t>(PersonData::FameStarPower09));
        OnStarPowerChange(personId, oldStars, newStars);
        return true;
    }

    return false;
}

bool SimulationWorld::TryDecrementFameStarPower(std::int16_t personId) {
    if (!GenericSimsCallRecordCallbackTarget) return false;
    const auto& target = *GenericSimsCallRecordCallbackTarget;

    int personRecordIndex = -1;
    if (auto* livePerson = dynamic_cast<XPerson*>(ObjectById(personId))) {
        try {
            personRecordIndex = PersonRecordIndex(livePerson);
        } catch (const Base::InvalidOperationException&) {
        }
    }

    if (personRecordIndex < 0) personRecordIndex = IndexOfNeighbor(PersonRecordNeighborIds, personId);
    if (personRecordIndex < 0) return false;

    const auto* personData = PersonRecordData(personRecordIndex);
    const auto star = static_cast<std::size_t>(PersonData::FameStarPower09);
    const std::int16_t oldStars = personData ? personData->at(star) : std::int16_t{0};
    const bool success = TryDecrementFameStarPower(personRecordIndex, target.FameStarThresholds);
    if (success && personData) OnStarPowerChange(personId, oldStars, personData->at(star));
    return success;
}

void SimulationWorld::ProcessPersonMoneyOverhead(XPerson* person) {
    const int raw = (*person)[PersonData::MoneyAmountOverHead];
    if (raw == 0) return;

    (*person)[PersonData::MoneyAmountOverHead] = 0;

    const int nowTick = Clock.Ticks;
    PruneExpiredOverheadFeedback(nowTick);
    const int stackIndex = CountActiveOverheadForPerson(person->Id);

    OverheadFeedbackKind kind;
    std::string text;
    std::uint32_t bgRgb;
    std::uint32_t fgRgb;
    int delta;

    if (raw > -10001) {
        // Sims.exe 004a6bc2.c:26-29, 004d3696.c
        kind = OverheadFeedbackKind::Currency;
        delta = raw;
        text = (raw > 0 ? "+$" : "-$") + std::to_string(raw > 0 ? raw : -raw);
        bgRgb = 0x000052u;
        fgRgb = 0x00CA39u;
    } else if (raw >= -20000) {
        // Sims.exe 004a6bc2.c:31-37, 004d36b5.c
        kind = OverheadFeedbackKind::SkillUp;
        delta = -10000 - raw;
        text = std::to_string(delta);
        bgRgb = 0xFFCB17u;
        fgRgb = 0x000000u;
        if (PlaySoundEvent) PlaySoundEvent("sting_char_winner", person->Id, false, false);
    } else {
        // Sims.exe 004a6bc2.c:39-42, 004d3709.c
        kind = OverheadFeedbackKind::Magenta;
        delta = -20000 - raw;
        text = std::to_string(delta);
        bgRgb = 0xFF00FFu;
        fgRgb = 0x000000u;
    }

    overheadFeedback_.push_back({person->Id, kind, std::move(text), bgRgb, fgRgb, delta, nowTick,
                                 nowTick + OverheadFeedbackDurationTicks, stackIndex});
    DisplayRefreshRequested = true;
}

std::vector<OverheadFeedbackEvent> SimulationWorld::ActiveOverheadFeedback(std::optional<int> tickCounter) {
    PruneExpiredOverheadFeedback(tickCounter.value_or(Clock.Ticks));
    return overheadFeedback_;
}

void SimulationWorld::PruneExpiredOverheadFeedback(int nowTick) {
    std::erase_if(overheadFeedback_, [nowTick](const OverheadFeedbackEvent& entry) {
        return nowTick < entry.StartTick || nowTick >= entry.ExpiresAtTick;
    });
}

int SimulationWorld::CountActiveOverheadForPerson(std::int16_t personId) {
    return static_cast<int>(std::ranges::count_if(
        overheadFeedback_, [personId](const auto& entry) { return entry.PersonId == personId; }));
}

void SimulationWorld::EnterPersonCollisionScope() {
    if (PersonCollisionIndexScopes++ == 0) PlacementMutationStamp++;
}

bool SimulationWorld::PersonCollisionIndex::IsCurrent(const SimulationWorld& world, int level) const {
    return stamp_ == world.PlacementMutationStamp && level_ == level &&
           count_ == static_cast<int>(world.WalkOrder.size());
}

void SimulationWorld::PersonCollisionIndex::Build(SimulationWorld& world, int level) {
    const auto& order = world.WalkOrder;
    const int count = static_cast<int>(order.size());
    if (static_cast<int>(Objects.size()) < count) {
        const auto capacity = static_cast<std::size_t>(std::max(count, static_cast<int>(Objects.size()) * 2));
        Objects.assign(capacity, nullptr);
        persons_.assign(capacity, 0);
        unbucketed_.assign(capacity, 0);
        bounds_.assign(capacity, {});
        kind_.assign(capacity, 0);
    }
    stamp_ = world.PlacementMutationStamp;
    level_ = level;
    count_ = count;
    personCount_ = 0;
    unbucketedCount_ = 0;
    cellStart_.fill(0);
    std::size_t bucketed = 0;
    for (int i = 0; i < count; i++) {
        auto* item = order[i];
        Objects[i] = item;
        if (dynamic_cast<XPerson*>(item)) {
            kind_[i] = 1;
            persons_[personCount_++] = i;
            continue;
        }
        if (item->Position.Height != level) {
            kind_[i] = 0;
            continue;
        }
        const auto bounds = PlacementFootprintBounds(item, item->Position);
        bounds_[i] = bounds;
        if (bounds.MinX < 0 || bounds.MinY < 0 || bounds.MaxX > GridLimit || bounds.MaxY > GridLimit ||
            bounds.MinX >= bounds.MaxX || bounds.MinY >= bounds.MaxY) {
            kind_[i] = 2;
            unbucketed_[unbucketedCount_++] = i;
            continue;
        }
        kind_[i] = 3;
        for (int y = bounds.MinY >> 4; y <= (bounds.MaxY - 1) >> 4; y++) {
            for (int x = bounds.MinX >> 4; x <= (bounds.MaxX - 1) >> 4; x++) {
                cellStart_[y * GridSize + x + 1]++;
                bucketed++;
            }
        }
    }
    for (int cell = 0; cell < GridSize * GridSize; cell++) cellStart_[cell + 1] += cellStart_[cell];
    if (cellItems_.size() < bucketed) cellItems_.assign(std::max(bucketed, cellItems_.size() * 2), 0);
    std::copy_n(cellStart_.begin(), cellCursor_.size(), cellCursor_.begin());
    for (int i = 0; i < count; i++) {
        if (kind_[i] != 3) continue;
        const auto& bounds = bounds_[i];
        for (int y = bounds.MinY >> 4; y <= (bounds.MaxY - 1) >> 4; y++)
            for (int x = bounds.MinX >> 4; x <= (bounds.MaxX - 1) >> 4; x++)
                cellItems_[cellCursor_[y * GridSize + x]++] = i;
    }
}

std::span<const int> SimulationWorld::PersonCollisionIndex::Query(const FootprintBounds& bounds) {
    const int minX = std::max(0, bounds.MinX >> 4);
    const int minY = std::max(0, bounds.MinY >> 4);
    const int maxX = std::min(GridSize - 1, (bounds.MaxX - 1) >> 4);
    const int maxY = std::min(GridSize - 1, (bounds.MaxY - 1) >> 4);
    int needed = personCount_ + unbucketedCount_;
    for (int y = minY; y <= maxY; y++)
        for (int x = minX; x <= maxX; x++) needed += cellStart_[y * GridSize + x + 1] - cellStart_[y * GridSize + x];
    gather_.clear();
    gather_.reserve(static_cast<std::size_t>(needed));
    gather_.insert(gather_.end(), persons_.begin(), persons_.begin() + personCount_);
    gather_.insert(gather_.end(), unbucketed_.begin(), unbucketed_.begin() + unbucketedCount_);
    for (int y = minY; y <= maxY; y++)
        for (int x = minX; x <= maxX; x++)
            for (int at = cellStart_[y * GridSize + x]; at < cellStart_[y * GridSize + x + 1]; at++)
                gather_.push_back(cellItems_[at]);
    std::ranges::sort(gather_);
    gather_.erase(std::ranges::unique(gather_).begin(), gather_.end());
    return gather_;
}

}  // namespace SimsEngine::Simulation
