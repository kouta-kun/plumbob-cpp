#include "SimsEngine/Simulation/OffLotTransit.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "Base/Text.hpp"
#include "SimsEngine/Character/AvatarDirection.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Simulation/RouteExecutor.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

namespace {

bool ContainsIgnoreCase(std::string_view text, std::string_view part) {
    if (part.size() > text.size()) return false;
    for (std::size_t at = 0; at + part.size() <= text.size(); at++)
        if (Base::EqualsOrdinalIgnoreCase(text.substr(at, part.size()), part)) return true;
    return false;
}

std::uint32_t GuidOf(const XObject* item) {
    return static_cast<std::uint32_t>(item->TypeRecord ? item->TypeRecord->Key : 0);
}

Base::Vector2 Interpolate(float prevX, float prevY, float currentX, float currentY, float alpha) {
    const float amount = std::clamp(alpha, 0.0f, 1.0f);
    return {prevX + (currentX - prevX) * amount, prevY + (currentY - prevY) * amount};
}

std::vector<XPerson*> PeopleInWalkOrder(SimulationWorld& world) {
    std::vector<XPerson*> people;
    for (auto* item : world.WalkOrder)
        if (auto* person = dynamic_cast<XPerson*>(item)) people.push_back(person);
    return people;
}

}  // namespace

Base::Vector2 OffLotTransitManager::ApproachingVehicle::InterpolatedLead(float subTickAlpha) const {
    return Interpolate(PrevLeadX, PrevLeadY, CurrentLeadX, CurrentLeadY, subTickAlpha);
}

Base::Vector2 OffLotTransitManager::DepartingVehicle::InterpolatedLead(float subTickAlpha) const {
    return Interpolate(PrevLeadX, PrevLeadY, CurrentLeadX, CurrentLeadY, subTickAlpha);
}

Base::Vector2 OffLotTransitManager::ApproachingPerson::InterpolatedTile(float subTickAlpha) const {
    return Interpolate(PrevTileX, PrevTileY, CurrentTileX, CurrentTileY, subTickAlpha);
}

Base::Vector2 OffLotTransitManager::DepartingPerson::InterpolatedTile(float subTickAlpha) const {
    return Interpolate(PrevTileX, PrevTileY, CurrentTileX, CurrentTileY, subTickAlpha);
}

std::vector<std::shared_ptr<OffLotTransitManager::ApproachingVehicle>> OffLotTransitManager::ApproachingVehicles()
    const {
    std::vector<std::shared_ptr<ApproachingVehicle>> result;
    for (const auto& [id, vehicle] : approachingVehicles_) result.push_back(vehicle);
    return result;
}

std::vector<std::shared_ptr<OffLotTransitManager::ApproachingPerson>> OffLotTransitManager::ApproachingPeople() const {
    std::vector<std::shared_ptr<ApproachingPerson>> result;
    for (const auto& [id, person] : approachingPeople_) result.push_back(person);
    return result;
}

bool OffLotTransitManager::HasActiveVehicleTransit() const {
    return approachingVehicles_.Count() > 0 || !departingVehicles_.empty();
}

std::int16_t OffLotTransitManager::NextSyntheticObjectId() {
    const int seq = nextTransitSeq_++;
    return static_cast<std::int16_t>(SyntheticIdBase + (seq % SyntheticIdSpan));
}

void OffLotTransitManager::CaptureBaseline(SimulationWorld& world) {
    baselineCaptured_ = true;
    seenVehicleLeads_.Clear();
    seenVisiblePeople_.Clear();
    baselinePeople_.Clear();
    prevVisiblePeople_.Clear();
    approachingVehicles_.Clear();
    approachingVehicleByMember_.Clear();
    heldPassengers_.Clear();
    departingVehicles_.clear();
    liveVehicles_.Clear();
    approachingPeople_.Clear();
    departingPeople_.clear();
    liveBorderPeople_.Clear();

    for (auto* item : world.WalkOrder) {
        if (auto* person = dynamic_cast<XPerson*>(item)) {
            baselinePeople_.Add(person->Id);
            if (IsVisibleOnLot(person)) {
                seenVisiblePeople_.Add(person->Id);
                prevVisiblePeople_.Add(person->Id);
            }
        } else if (IsCarGlobalsLead(world, item) && IsVisibleOnLot(item)) {
            seenVehicleLeads_.Add(item->Id);
        }
    }
}

void OffLotTransitManager::EnsureBaseline(SimulationWorld& world) {
    if (!baselineCaptured_) CaptureBaseline(world);
}

bool OffLotTransitManager::ShouldHoldObjectTick(XObject* item) const {
    if (heldPassengers_.Contains(item->Id)) return true;
    if (dynamic_cast<XPerson*>(item) && approachingPeople_.ContainsKey(item->Id)) return true;
    if (const auto* leadId = approachingVehicleByMember_.Find(item->Id))
        if (const auto* vehicle = approachingVehicles_.Find(*leadId)) return !(*vehicle)->WarmupTickPending;
    return false;
}

bool OffLotTransitManager::TryGetApproachingPersonVisual(std::int16_t personId, float subTickAlpha,
                                                         Base::Vector2& tilePos, float& rootDirection) const {
    if (const auto* found = approachingPeople_.Find(personId)) {
        tilePos = (*found)->InterpolatedTile(subTickAlpha);
        rootDirection = (*found)->RootDirection;
        return true;
    }
    tilePos = {};
    rootDirection = 0.0f;
    return false;
}

bool OffLotTransitManager::IsEntityOutsideLotBounds(SimulationWorld& world, std::int16_t objectId) const {
    if (objectId >= SyntheticIdBase) return true;
    if (heldPassengers_.Contains(objectId)) return true;
    const int dim = world.ActiveLotDimension();
    if (const auto* found = approachingPeople_.Find(objectId)) {
        const auto& person = **found;
        return person.CurrentTileX < 1.1f || person.CurrentTileY < 1.1f || person.CurrentTileX > dim - 1.1f ||
               person.CurrentTileY > dim - 1.1f;
    }
    if (const auto* leadId = approachingVehicleByMember_.Find(objectId)) {
        if (const auto* found = approachingVehicles_.Find(*leadId)) {
            const auto& vehicle = **found;
            const auto offset = vehicle.MemberOffsets.GetValueOrDefault(objectId);
            const float mx = vehicle.CurrentLeadX + offset.Dx;
            const float my = vehicle.CurrentLeadY + offset.Dy;
            return mx < 1.0f || my < 1.0f || mx > dim - 1.0f || my > dim - 1.0f;
        }
    }
    return false;
}

bool OffLotTransitManager::IsCarGlobalsLead(SimulationWorld& world, XObject* item) {
    if (dynamic_cast<XPerson*>(item) || item->MultiTileMasterId != 0) return false;
    if (item->TypeRecord) {
        const auto* scope = dynamic_cast<const Content::BehaviorScope*>(item->TypeRecord->BehaviorScope.get());
        if (scope && scope->SemiGlobal && ContainsIgnoreCase(scope->SemiGlobal->Source(), "CarGlobals")) return true;
    }
    const auto guid = GuidOf(item);
    if (guid != 0 && world.ObjectRegistry) {
        const auto entry = world.ObjectRegistry->Find(guid);
        if (entry && entry->SemiGlobal && Base::EqualsOrdinalIgnoreCase(*entry->SemiGlobal, "CarGlobals")) return true;
    }
    return false;
}

bool OffLotTransitManager::IsVisibleOnLot(XObject* item) {
    return item->Position.X >= 0 && item->Position.Y >= 0 && item->Position.Height >= 1 &&
           (*item)[ObjectData::Hidden] == 0;
}

OffLotTransitManager::Forward OffLotTransitManager::ForwardVector(std::int16_t direction) {
    switch (direction & 6) {
        case 0: return {0.0f, -1.0f};
        case 2: return {1.0f, 0.0f};
        case 4: return {0.0f, 1.0f};
        default: return {-1.0f, 0.0f};
    }
}

std::vector<OffLotTransitManager::TilePosition> OffLotTransitManager::CollectBorderPedestrianPortals(
    SimulationWorld& world, int lotDim) {
    std::vector<TilePosition> portals;
    for (auto* obj : world.WalkOrder) {
        if (dynamic_cast<XPerson*>(obj) || obj->Position.X < 0 || obj->Position.Y < 0) continue;
        const int tx = obj->Position.X >> 4;
        const int ty = obj->Position.Y >> 4;
        if (tx > 3 && ty > 3 && tx < lotDim - 4 && ty < lotDim - 4) continue;
        const auto guid = GuidOf(obj);
        const std::string name = obj->TypeRecord ? obj->TypeRecord->Name.value_or("") : std::string();
        if (guid == 0x81E6BEF9u || ContainsIgnoreCase(name, "Portal - Pedestrian") ||
            ContainsIgnoreCase(name, "Ped Marker"))
            portals.push_back({tx, ty});
    }
    return portals;
}

bool OffLotTransitManager::HasCarPortal(SimulationWorld& world) {
    return std::ranges::any_of(world.WalkOrder, [](const XObject* obj) { return GuidOf(obj) == 0x865A6812u; });
}

void OffLotTransitManager::StepAfterTick(SimulationWorld& world) {
    EnsureBaseline(world);
    const int lotDim = world.ActiveLotDimension();
    if (lotDim <= 6 || world[SimulationGlobal::CurrentHouse] == 99) return;

    const bool hasCarPortal = HasCarPortal(world);
    const auto borderPortals = CollectBorderPedestrianPortals(world, lotDim);

    Base::HashSet<std::int16_t> currentVisibleVehicles;
    std::vector<XObject*> newVehicles;
    for (auto* item : world.WalkOrder) {
        if (!IsCarGlobalsLead(world, item) || !IsVisibleOnLot(item)) continue;
        currentVisibleVehicles.Add(item->Id);
        if (hasCarPortal && seenVehicleLeads_.Add(item->Id)) newVehicles.push_back(item);
    }

    Base::HashSet<std::int16_t> currentVisiblePeople;
    for (auto* p : PeopleInWalkOrder(world))
        if (IsVisibleOnLot(p)) currentVisiblePeople.Add(p->Id);

    for (auto* lead : newVehicles) {
        const auto [fx, fy] = ForwardVector((*lead)[ObjectData::Direction]);
        const float leadTileX = lead->Position.X / 16.0f;
        const float leadTileY = lead->Position.Y / 16.0f;

        auto vehicle = std::make_shared<ApproachingVehicle>();
        float maxFwdProj = 0.0f;
        float minRearProj = 0.0f;
        for (auto* m : world.MultiTileMembers(lead)) {
            vehicle->MemberIds.Add(m->Id);
            const float dx = (m->Position.X - lead->Position.X) / 16.0f;
            const float dy = (m->Position.Y - lead->Position.Y) / 16.0f;
            vehicle->MemberOffsets.Set(m->Id, {dx, dy});
            const float proj = dx * fx + dy * fy;
            if (proj > maxFwdProj) maxFwdProj = proj;
            if (proj < minRearProj) minRearProj = proj;
        }

        float startX = fx > 0.5f    ? 1.0f - maxFwdProj - 34.0f
                       : fx < -0.5f ? (lotDim - 2.0f) - maxFwdProj + 34.0f
                                    : leadTileX;
        float startY = fy > 0.5f    ? 1.0f - maxFwdProj - 34.0f
                       : fy < -0.5f ? (lotDim - 2.0f) - maxFwdProj + 34.0f
                                    : leadTileY;

        float startProj = startX * fx + startY * fy;
        for (const auto& [id, existing] : approachingVehicles_) {
            if (std::fabs(existing->Fx - fx) > 0.1f || std::fabs(existing->Fy - fy) > 0.1f) continue;
            const float existingRearProj =
                (existing->CurrentLeadX * fx + existing->CurrentLeadY * fy) + existing->MinRearProj;
            const float maxAllowedStartProj = existingRearProj - 2.5f - maxFwdProj;
            if (startProj > maxAllowedStartProj) {
                const float shift = startProj - maxAllowedStartProj;
                startX -= fx * shift;
                startY -= fy * shift;
                startProj = maxAllowedStartProj;
            }
        }

        for (auto* p : PeopleInWalkOrder(world)) {
            if (!currentVisiblePeople.Contains(p->Id) || prevVisiblePeople_.Contains(p->Id)) continue;
            if (!baselinePeople_.Contains(p->Id)) continue;
            const float px = p->Position.X / 16.0f;
            const float py = p->Position.Y / 16.0f;
            if (std::fabs(px - leadTileX) <= 8.0f && std::fabs(py - leadTileY) <= 8.0f) {
                vehicle->HeldPassengerIds.Add(p->Id);
                heldPassengers_.Add(p->Id);
            }
        }

        const float entryDist = EntryBorderDistance(leadTileX, leadTileY, fx, fy, lotDim);
        vehicle->LeadId = lead->Id;
        vehicle->Level = std::max(1, static_cast<int>(lead->Position.Height));
        vehicle->Fx = fx;
        vehicle->Fy = fy;
        vehicle->MinRearProj = minRearProj;
        vehicle->MaxFwdProj = maxFwdProj;
        vehicle->TargetLeadX = leadTileX;
        vehicle->TargetLeadY = leadTileY;
        vehicle->PrevLeadX = startX;
        vehicle->PrevLeadY = startY;
        vehicle->CurrentLeadX = startX;
        vehicle->CurrentLeadY = startY;
        vehicle->WarmupTickPending = true;
        vehicle->BrakingStop = entryDist > 12.0f;

        approachingVehicles_.Set(lead->Id, vehicle);
        for (const auto mid : vehicle->MemberIds) approachingVehicleByMember_.Set(mid, lead->Id);
    }

    std::vector<std::pair<std::int16_t, std::shared_ptr<ApproachingVehicle>>> approaching;
    for (const auto& [id, vehicle] : approachingVehicles_) approaching.emplace_back(id, vehicle);
    for (const auto& [leadId, vehicle] : approaching) {
        auto* leadObj = world.ObjectById(leadId);
        if (!leadObj || leadObj->Position.X < 0 || leadObj->Position.Y < 0) {
            ReleaseApproachingVehicle(leadId, *vehicle);
            continue;
        }

        if (vehicle->WarmupTickPending) {
            const auto [fx, fy] = ForwardVector((*leadObj)[ObjectData::Direction]);
            const float newTargetX = leadObj->Position.X / 16.0f;
            const float newTargetY = leadObj->Position.Y / 16.0f;
            vehicle->TargetLeadX = newTargetX;
            vehicle->TargetLeadY = newTargetY;
            vehicle->MemberOffsets.Clear();
            for (auto* m : world.MultiTileMembers(leadObj)) {
                vehicle->MemberIds.Add(m->Id);
                approachingVehicleByMember_.Set(m->Id, leadId);
                vehicle->MemberOffsets.Set(m->Id, {(m->Position.X - leadObj->Position.X) / 16.0f,
                                                   (m->Position.Y - leadObj->Position.Y) / 16.0f});
            }
            if (std::fabs(fx) > 0.5f) {
                vehicle->CurrentLeadY = newTargetY;
                vehicle->PrevLeadY = newTargetY;
            } else {
                vehicle->CurrentLeadX = newTargetX;
                vehicle->PrevLeadX = newTargetX;
            }
            vehicle->BrakingStop =
                EntryBorderDistance(newTargetX, newTargetY, vehicle->Fx, vehicle->Fy, lotDim) > 12.0f;
            vehicle->WarmupTickPending = false;
        }

        vehicle->PrevLeadX = vehicle->CurrentLeadX;
        vehicle->PrevLeadY = vehicle->CurrentLeadY;

        const float rem = (vehicle->TargetLeadX - vehicle->CurrentLeadX) * vehicle->Fx +
                          (vehicle->TargetLeadY - vehicle->CurrentLeadY) * vehicle->Fy;
        float step = vehicle->BrakingStop
                         ? std::clamp(0.11f + 0.37f * std::clamp(rem / 6.5f, 0.0f, 1.0f), 0.11f, 0.48f)
                         : 0.375f;

        if (rem <= step + 0.001f) {
            ReleaseApproachingVehicle(leadId, *vehicle);
        } else {
            const float proposedProj = (vehicle->CurrentLeadX * vehicle->Fx + vehicle->CurrentLeadY * vehicle->Fy) +
                                       step + vehicle->MaxFwdProj;
            for (const auto& [otherId, other] : approachingVehicles_) {
                if (other->LeadId == leadId || std::fabs(other->Fx - vehicle->Fx) > 0.1f ||
                    std::fabs(other->Fy - vehicle->Fy) > 0.1f)
                    continue;
                const float myTargetProj = vehicle->TargetLeadX * vehicle->Fx + vehicle->TargetLeadY * vehicle->Fy;
                const float otherTargetProj = other->TargetLeadX * vehicle->Fx + other->TargetLeadY * vehicle->Fy;
                if (otherTargetProj <= myTargetProj) continue;
                const float otherRear =
                    (other->CurrentLeadX * vehicle->Fx + other->CurrentLeadY * vehicle->Fy) + other->MinRearProj;
                const float allowedStep =
                    (otherRear - 2.0f) - ((vehicle->CurrentLeadX * vehicle->Fx +
                                           vehicle->CurrentLeadY * vehicle->Fy) +
                                          vehicle->MaxFwdProj);
                if (proposedProj > otherRear - 2.0f) step = std::max(0.0f, std::min(step, allowedStep));
            }
            vehicle->CurrentLeadX += vehicle->Fx * step;
            vehicle->CurrentLeadY += vehicle->Fy * step;
        }
    }

    std::vector<std::pair<std::int16_t, LiveVehicleState>> live;
    for (const auto& [id, snap] : liveVehicles_) live.emplace_back(id, snap);
    for (const auto& [leadId, snap] : live) {
        if (currentVisibleVehicles.Contains(leadId)) continue;
        liveVehicles_.Remove(leadId);
        seenVehicleLeads_.Remove(leadId);
        const auto [fx, fy] = ForwardVector(snap.Direction);
        const float exitDist = ExitBorderDistance(snap.LeadTileX, snap.LeadTileY, fx, fy, lotDim);
        if (exitDist <= 12.0f) {
            const float nextX = snap.LeadTileX + fx * 0.375f;
            const float nextY = snap.LeadTileY + fy * 0.375f;
            auto departing = std::make_shared<DepartingVehicle>();
            departing->SyntheticObjectId = NextSyntheticObjectId();
            departing->Level = snap.Level;
            departing->Fx = fx;
            departing->Fy = fy;
            departing->MinRearProj = snap.MinRearProj;
            departing->Parts = snap.Parts;
            departing->PrevLeadX = snap.LeadTileX;
            departing->PrevLeadY = snap.LeadTileY;
            departing->CurrentLeadX = nextX;
            departing->CurrentLeadY = nextY;
            departingVehicles_.push_back(std::move(departing));
        }
    }

    for (auto* item : world.WalkOrder) {
        if (!currentVisibleVehicles.Contains(item->Id) || approachingVehicles_.ContainsKey(item->Id)) continue;
        const auto [fx, fy] = ForwardVector((*item)[ObjectData::Direction]);
        const float lx = item->Position.X / 16.0f;
        const float ly = item->Position.Y / 16.0f;
        std::vector<VehiclePartSnapshot> parts;
        float minRear = 0.0f;
        for (auto* m : world.MultiTileMembers(item)) {
            if (m->Definition.at(static_cast<std::size_t>(Formats::ObjdField::SubIndex)) < 0 &&
                m->Definition.at(static_cast<std::size_t>(Formats::ObjdField::MasterId)) != 0)
                continue;
            const auto mGuid = GuidOf(m);
            if (mGuid == 0) continue;
            const float rx = (m->Position.X - item->Position.X) / 16.0f;
            const float ry = (m->Position.Y - item->Position.Y) / 16.0f;
            const float proj = rx * fx + ry * fy;
            if (proj < minRear) minRear = proj;
            parts.push_back({mGuid, rx, ry, (*m)[ObjectData::Direction], (*m)[ObjectData::Graphic],
                             m->DynamicSpriteFlags});
        }
        if (!parts.empty()) {
            liveVehicles_.Set(item->Id, LiveVehicleState{item->Id,
                                                         std::max(1, static_cast<int>(item->Position.Height)),
                                                         (*item)[ObjectData::Direction], lx, ly, minRear,
                                                         std::move(parts)});
        }
    }

    for (int i = static_cast<int>(departingVehicles_.size()) - 1; i >= 0; i--) {
        auto& dep = *departingVehicles_[i];
        dep.PrevLeadX = dep.CurrentLeadX;
        dep.PrevLeadY = dep.CurrentLeadY;
        dep.CurrentLeadX += dep.Fx * 0.375f;
        dep.CurrentLeadY += dep.Fy * 0.375f;
        const float rearX = dep.CurrentLeadX + dep.Fx * dep.MinRearProj;
        const float rearY = dep.CurrentLeadY + dep.Fy * dep.MinRearProj;
        const bool pastScreen = (dep.Fx > 0.5f && rearX > lotDim - 2.0f + 44.0f) ||
                                (dep.Fx < -0.5f && rearX < 1.0f - 44.0f) ||
                                (dep.Fy > 0.5f && rearY > lotDim - 2.0f + 44.0f) ||
                                (dep.Fy < -0.5f && rearY < 1.0f - 44.0f);
        if (pastScreen) departingVehicles_.erase(departingVehicles_.begin() + i);
    }

    if (!borderPortals.empty()) {
        for (auto* p : PeopleInWalkOrder(world)) {
            if (!currentVisiblePeople.Contains(p->Id)) continue;
            if (!seenVisiblePeople_.Add(p->Id)) continue;
            if (heldPassengers_.Contains(p->Id) || baselinePeople_.Contains(p->Id)) continue;

            const int ptx = p->Position.X >> 4;
            const int pty = p->Position.Y >> 4;
            if (!IsNearAnyPortal(ptx, pty, borderPortals, 2)) continue;

            const auto [inX, inY, inDir] = InwardBorderDirection(ptx, pty, lotDim);
            const float targetX = p->Position.X / 16.0f;
            const float targetY = p->Position.Y / 16.0f;
            const float startX = targetX - inX * 22.0f;
            const float startY = targetY - inY * 22.0f;
            const float rootDir = Character::AvatarDirection::Toward(inX, inY);

            auto approach = std::make_shared<ApproachingPerson>();
            approach->SavedDirection = (*p)[ObjectData::Direction];
            approach->SavedRootDirection = p->AnimatorRootDirection;
            approach->SavedControlState = p->AnimatorControlState;
            approach->SavedPlayback = p->AnimationPlayback;

            (*p)[ObjectData::Direction] = inDir;
            p->AnimatorRootDirection = rootDir;
            const float speed = ConfigureWalkLoop(world, p, false);

            approach->PersonId = p->Id;
            approach->InwardX = inX;
            approach->InwardY = inY;
            approach->RootDirection = rootDir;
            approach->TilesPerTick = speed;
            approach->TargetTileX = targetX;
            approach->TargetTileY = targetY;
            approach->PrevTileX = startX;
            approach->PrevTileY = startY;
            approach->CurrentTileX = startX;
            approach->CurrentTileY = startY;
            approachingPeople_.Set(p->Id, std::move(approach));
        }
    }

    std::vector<std::pair<std::int16_t, std::shared_ptr<ApproachingPerson>>> walkingIn;
    for (const auto& [id, approach] : approachingPeople_) walkingIn.emplace_back(id, approach);
    for (const auto& [pid, approach] : walkingIn) {
        auto* person = dynamic_cast<XPerson*>(world.ObjectById(pid));
        if (!person || !IsVisibleOnLot(person)) {
            approachingPeople_.Remove(pid);
            continue;
        }
        approach->PrevTileX = approach->CurrentTileX;
        approach->PrevTileY = approach->CurrentTileY;

        const float rem = (approach->TargetTileX - approach->CurrentTileX) * approach->InwardX +
                          (approach->TargetTileY - approach->CurrentTileY) * approach->InwardY;
        if (rem <= approach->TilesPerTick + 0.001f) {
            approachingPeople_.Remove(pid);
            if (person->NativeRoute) {
                (*person)[ObjectData::Direction] = approach->SavedDirection;
                person->AnimatorRootDirection = approach->SavedRootDirection;
                person->AnimatorControlState = approach->SavedControlState;
                person->AnimationPlayback = approach->SavedPlayback;
            } else {
                person->AnimatorControlState = 3;
                world.StopCurrentAnimation(person);
            }
        } else {
            approach->CurrentTileX += approach->InwardX * approach->TilesPerTick;
            approach->CurrentTileY += approach->InwardY * approach->TilesPerTick;
        }
    }

    std::vector<std::pair<std::int16_t, LiveBorderPersonState>> borderPeople;
    for (const auto& [id, snap] : liveBorderPeople_) borderPeople.emplace_back(id, snap);
    for (const auto& [pid, snap] : borderPeople) {
        if (currentVisiblePeople.Contains(pid)) continue;
        liveBorderPeople_.Remove(pid);
        seenVisiblePeople_.Remove(pid);

        auto* stillOnLot = dynamic_cast<XPerson*>(world.ObjectById(pid));
        if (stillOnLot && stillOnLot->Position.X >= 0 && stillOnLot->Position.Y >= 0) continue;

        const int ltx = static_cast<int>(std::floor(snap.TileX));
        const int lty = static_cast<int>(std::floor(snap.TileY));
        if (!IsNearAnyPortal(ltx, lty, borderPortals, 3)) continue;
        std::vector<LiveVehicleState> vehicles;
        for (const auto& [id, vehicle] : liveVehicles_) vehicles.push_back(vehicle);
        if (IsNearAnyVehicle(snap.TileX, snap.TileY, vehicles)) continue;

        const auto inward = InwardBorderDirection(ltx, lty, lotDim);
        const float outX = -inward.InX;
        const float outY = -inward.InY;
        const auto outDir =
            Character::AvatarDirection::ToObjectDirection(Character::AvatarDirection::Toward(outX, outY));
        const float rootDir = Character::AvatarDirection::Toward(outX, outY);

        auto* clone = snap.Person;
        (*clone)[ObjectData::Direction] = outDir;
        (*clone)[ObjectData::Hidden] = 0;
        clone->AnimatorRootDirection = rootDir;
        const float speed = ConfigureWalkLoop(world, clone, true);
        world.TickAvatarAnimations(clone);

        auto departing = std::make_shared<DepartingPerson>();
        departing->TransitId = nextTransitSeq_;
        departing->SyntheticObjectId = NextSyntheticObjectId();
        departing->Person = clone;
        departing->Level = snap.Level;
        departing->OutwardX = outX;
        departing->OutwardY = outY;
        departing->RootDirection = rootDir;
        departing->TilesPerTick = speed;
        departing->PrevTileX = snap.TileX;
        departing->PrevTileY = snap.TileY;
        departing->CurrentTileX = snap.TileX + outX * speed;
        departing->CurrentTileY = snap.TileY + outY * speed;
        departingPeople_.push_back(std::move(departing));
    }

    liveBorderPeople_.Clear();
    if (!borderPortals.empty()) {
        for (auto* p : PeopleInWalkOrder(world)) {
            if (!currentVisiblePeople.Contains(p->Id) || approachingPeople_.ContainsKey(p->Id)) continue;
            const int tx = p->Position.X >> 4;
            const int ty = p->Position.Y >> 4;
            if (IsNearAnyPortal(tx, ty, borderPortals, 4)) {
                liveBorderPeople_.Set(p->Id,
                                      LiveBorderPersonState{p, std::max(1, static_cast<int>(p->Position.Height)),
                                                            p->Position.X / 16.0f, p->Position.Y / 16.0f});
            }
        }
    }

    for (int i = static_cast<int>(departingPeople_.size()) - 1; i >= 0; i--) {
        auto& dep = *departingPeople_[i];
        dep.PrevTileX = dep.CurrentTileX;
        dep.PrevTileY = dep.CurrentTileY;
        dep.CurrentTileX += dep.OutwardX * dep.TilesPerTick;
        dep.CurrentTileY += dep.OutwardY * dep.TilesPerTick;
        world.TickAvatarAnimations(dep.Person);

        const bool pastScreen = (dep.OutwardX > 0.5f && dep.CurrentTileX > lotDim - 2.0f + 30.0f) ||
                                (dep.OutwardX < -0.5f && dep.CurrentTileX < 1.0f - 30.0f) ||
                                (dep.OutwardY > 0.5f && dep.CurrentTileY > lotDim - 2.0f + 30.0f) ||
                                (dep.OutwardY < -0.5f && dep.CurrentTileY < 1.0f - 30.0f);
        if (pastScreen) departingPeople_.erase(departingPeople_.begin() + i);
    }

    prevVisiblePeople_.Clear();
    for (const auto pid : currentVisiblePeople) prevVisiblePeople_.Add(pid);
}

void OffLotTransitManager::ReleaseApproachingVehicle(std::int16_t leadId, ApproachingVehicle& vehicle) {
    approachingVehicles_.Remove(leadId);
    for (const auto mid : vehicle.MemberIds) approachingVehicleByMember_.Remove(mid);
    for (const auto pid : vehicle.HeldPassengerIds) heldPassengers_.Remove(pid);
}

float OffLotTransitManager::ConfigureWalkLoop(SimulationWorld& world, XPerson* person, bool preserveFrame) {
    const std::int16_t styleIndex = (*person)[ObjectData::WalkStyle] == 1 ? 21 : 20;
    auto clip = RouteExecutor::ResolveWalkAnimation(world, person, styleIndex);
    if (!clip) clip = RouteExecutor::ResolveWalkAnimation(world, person, 20);
    if (!clip) return 0.0625f;

    person->AnimatorControlState = 0;
    const auto current = person->AnimationPlayback;
    auto next = std::make_shared<AvatarAnimationPlayback>(clip, false, true, person->AnimatorMilliseconds);
    if (preserveFrame && current && Base::EqualsOrdinalIgnoreCase(current->Clip->Name, clip->Name))
        next->SetFrame(current->Frame);
    person->AnimationPlayback = std::move(next);

    if (clip->DurationMilliseconds > 0.0f && clip->StandardDistance > 0.0f) {
        const float rawStep =
            RouteExecutor::RouteStepDistance(clip->StandardDistance, clip->DurationMilliseconds, 1.0f, 42.0f);
        return std::clamp(rawStep / 16.0f, 0.045f, 0.14f);
    }
    return 0.0625f;
}

float OffLotTransitManager::EntryBorderDistance(float tx, float ty, float fx, float fy, int lotDim) {
    if (fx > 0.5f) return tx - 1.0f;
    if (fx < -0.5f) return (lotDim - 2.0f) - tx;
    if (fy > 0.5f) return ty - 1.0f;
    return (lotDim - 2.0f) - ty;
}

float OffLotTransitManager::ExitBorderDistance(float tx, float ty, float fx, float fy, int lotDim) {
    if (fx > 0.5f) return (lotDim - 2.0f) - tx;
    if (fx < -0.5f) return tx - 1.0f;
    if (fy > 0.5f) return (lotDim - 2.0f) - ty;
    return ty - 1.0f;
}

bool OffLotTransitManager::IsNearAnyPortal(int tx, int ty, const std::vector<TilePosition>& portals,
                                           int maxChebyshev) {
    return std::ranges::any_of(portals, [&](const TilePosition& p) {
        return std::max(std::abs(tx - p.TileX), std::abs(ty - p.TileY)) <= maxChebyshev;
    });
}

bool OffLotTransitManager::IsNearAnyVehicle(float tx, float ty, const std::vector<LiveVehicleState>& vehicles) {
    return std::ranges::any_of(vehicles, [&](const LiveVehicleState& v) {
        return std::fabs(tx - v.LeadTileX) <= 6.0f && std::fabs(ty - v.LeadTileY) <= 6.0f;
    });
}

OffLotTransitManager::Inward OffLotTransitManager::InwardBorderDirection(int tx, int ty, int lotDim) {
    const int dLeft = std::abs(tx - 1);
    const int dRight = std::abs((lotDim - 2) - tx);
    const int dTop = std::abs(ty - 1);
    const int dBottom = std::abs((lotDim - 2) - ty);
    const int best = std::min(std::min(dLeft, dRight), std::min(dTop, dBottom));
    if (best == dTop) return {0.0f, 1.0f, 4};
    if (best == dBottom) return {0.0f, -1.0f, 0};
    if (best == dLeft) return {1.0f, 0.0f, 2};
    return {-1.0f, 0.0f, 6};
}

}  // namespace SimsEngine::Simulation
