#include "SimsSDL/Client/DirectState.hpp"

#include <algorithm>

#include "SimsEngine/Formats/Neighbors.hpp"
#include "SimsEngine/Simulation/PersonAgeCategory.hpp"
#include "SimsEngine/World/LotRoofPlan.hpp"
#include "SimsSimulation/SimulationServer.hpp"

namespace SimsSDL {

using Base::Json;
using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using Server = SimsSimulation::SimulationServer;
using Subpanel = OriginalGameplayOverlay::Subpanel;

namespace {

bool Blank(const std::string& text) { return text.find_first_not_of(" \t\r\n") == std::string::npos; }

struct Names {
    std::string Name, TooltipName;
    std::optional<std::string> Internal;
};

}  // namespace

DirectState::DirectState(Server& server) : server_(server) {
    if (server_.registry && server_.images) server_.images->SetRegistry(server_.registry);
}

Json DirectState::Values::ToJson() const {
    return Json::Object({{"house", House},
                         {"homeHouse", HomeHouse},
                         {"lotTransitInfo", LotTransitInfo},
                         {"selectedSim", SelectedSim},
                         {"speed", Speed},
                         {"away", Away},
                         {"emergencyBuyBuildLocked", EmergencyLocked},
                         {"simlessBuildMode", Simless},
                         {"wallMode", WallMode}});
}

DirectState::Values DirectState::ReadValues() const {
    Values values;
    auto* world = server_.world;
    values.House = server_.house;
    values.HomeHouse = server_.EffectiveHomeHouse();
    values.LotTransitInfo = world != nullptr ? (*world)[SimulationGlobal::LotTransitInfo] : 0;
    values.SelectedSim = server_.IsValidSelectedSim(world, server_.selectedSim) ? server_.selectedSim
                                                                               : server_.DefaultSelectedSimId();
    values.Speed = server_.speed;
    values.Away = server_.IsVisitingAwayLot();
    values.EmergencyLocked = server_.IsEmergencyBuyBuildLocked();
    values.Simless = world != nullptr && (*world)[SimulationGlobal::SimlessBuildMode] != 0;
    values.WallMode = server_.wallMode;
    // As the client takes it from State(): the first dialog shown is a blocking one if any is.
    if (world != nullptr)
        for (const auto& record : world->DialogRecords)
            if (record->Visible && record->Blocking) values.BlockingDialog = true;
    return values;
}

std::string DirectState::DialogTokens() const { return server_.VisibleDialogTokens(); }

Json DirectState::Dialogs() { return Json::Object({{"dialogs", server_.Dialogs()}}); }

namespace {

// The names State() gives a person.
Names NamesOf(SimulationWorld& world, XPerson& person, bool (*internalLabel)(const std::string&)) {
    const auto* found = world.Neighbors.Find(person[PersonData::NeighborId]);
    const auto* neighbor = found != nullptr ? found->get() : nullptr;
    const auto neighborName = neighbor != nullptr ? neighbor->Name.value_or("") : std::string();
    const auto namedByNeighbor = neighbor != nullptr && !internalLabel(neighborName);
    const auto ownName = person.Name && !Blank(*person.Name) && !internalLabel(*person.Name);
    const auto catalog = person.TypeRecord ? person.TypeRecord->CatalogName : std::nullopt;
    const auto typeName = person.TypeRecord ? person.TypeRecord->Name.value_or("") : std::string();
    Names names;
    names.Name = ownName ? *person.Name
                 : namedByNeighbor ? neighborName
                 : catalog && !Blank(*catalog) ? *catalog
                 : !Blank(neighborName) ? neighborName
                                        : typeName;
    names.TooltipName = ownName ? *person.Name : namedByNeighbor ? neighborName : catalog ? *catalog : typeName;
    if (!Blank(neighborName)) names.Internal = neighborName;
    return names;
}

}  // namespace

std::vector<DirectState::LotSim> DirectState::Sims() const {
    std::vector<LotSim> sims;
    auto* world = server_.world;
    if (world == nullptr) return sims;
    for (auto* person : server_.PanelPeople()) {
        auto names = NamesOf(*world, *person, &Server::IsInternalUserLabel);
        sims.push_back({person->Id, person->Position.X / 16.0f, person->Position.Y / 16.0f, person->Position.Height,
                        names.TooltipName.empty() ? std::move(names.Name) : std::move(names.TooltipName),
                        (person->Definition.at(91) & 4) != 0, server_.IsHouseholdPerson(*person)});
    }
    return sims;
}

GameplayPanelState DirectState::Panel(Subpanel shown) {
    using State = GameplayPanelState;
    State state;
    auto* world = server_.world;
    const auto values = ReadValues();
    state.SelectedSim = values.SelectedSim;
    state.CanUndo = !server_.undoStack.empty();
    state.CanRedo = !server_.redoStack.empty();
    // The tab is there when House has a value; its scores are worked out only while it is open.
    state.House.emplace();
    if (world == nullptr) return state;
    state.Hours = world->Clock.Hour;
    state.Minutes = world->Clock.Minute;
    if (world->FamilyBudget != nullptr) state.Budget = world->FamilyBudget->ReadFamilyBudget();
    state.FamilyFriends = server_.FamilyFriends();
    if (shown == Subpanel::House) State::ReadPart(server_.HousePanel(std::nullopt), *state.House);

    for (auto* found : server_.PanelPeople()) {
        auto& person = *found;
        const auto pd = [&](PersonData field) { return static_cast<int>(person[field]); };
        State::Sim sim;
        sim.Id = person.Id;
        auto names = NamesOf(*world, person, &Server::IsInternalUserLabel);
        sim.Name = std::move(names.Name);
        sim.TooltipName = std::move(names.TooltipName);
        sim.InternalName = std::move(names.Internal);
        sim.Household = server_.IsHouseholdPerson(person);
        sim.NeighborID = pd(PersonData::NeighborId);
        sim.PersonType = pd(PersonData::PersonType);
        sim.Gender = pd(PersonData::Gender);
        sim.Zodiac = pd(PersonData::Zodiac);
        sim.Mood = static_cast<std::int16_t>(person[Motive::Mood]);
        if (server_.images)
            if (const auto portrait = server_.images->Portrait(*world, &person); !portrait.IsNull())
                State::ReadPart(portrait, sim.Portrait.emplace());
        const bool selected = sim.Id == state.SelectedSim;
        // The need arrows follow the whole household; everything else is shown for the selected Sim only.
        if (selected || sim.Household) {
            const auto motive = [&](const char* name, Motive which) {
                sim.Motives[name] = static_cast<std::int16_t>(person[which]);
            };
            motive("Hunger", Motive::Hunger);
            motive("Comfort", Motive::Comfort);
            motive("Hygiene", Motive::Hygiene);
            motive("Bladder", Motive::Bladder);
            motive("Energy", Motive::Energy);
            motive("Fun", Motive::Fun);
            motive("Social", Motive::Social);
            motive("Room", Motive::Room);
        }
        if (!selected) {
            state.Sims.push_back(std::move(sim));
            continue;
        }

        State::ReadPart(Server::PersonalityOf(person.PersonData), sim.Personality.emplace());
        sim.Interests.emplace();
        for (const auto field : {46, 47, 48, 49, 50, 51, 52, 53, 46, 47, 48, 49, 13, 14, 16, 20, 26, 54, 55})
            sim.Interests->push_back(person.PersonData.at(static_cast<std::size_t>(field)));
        State::ReadPart(Server::Skills(person), sim.Skills.emplace());
        State::ReadPart(Server::PetSkills(person), sim.PetSkills.emplace());
        State::ReadPart(server_.Actions(person), sim.Actions);

        const bool fame = server_.IsFamePanelEligible(person);
        if (shown == Subpanel::Career || shown == Subpanel::ReportCard) {
            if (const auto career = server_.CareerPanel(person, state.FamilyFriends); !career.IsNull())
                State::ReadPart(career, sim.Career.emplace());
        } else if (!fame && *sim.PersonType >= 0 && *sim.PersonType <= 1 && *sim.Gender < 2) {
            auto& career = sim.Career.emplace();
            career.Type = pd(PersonData::JobType);
            career.Level = pd(PersonData::JobPromotionLevel);
            career.Performance = pd(PersonData::JobPerformance);
            career.Age = pd(PersonData::PersonAge);
            career.AtWorkSchool = pd(PersonData::JobData);
            career.School = PersonAgeCategory::IsChild(&person);
        }
        if (fame) {
            if (shown == Subpanel::Fame) {
                State::ReadPart(server_.FamePanel(person), sim.Fame.emplace());
            } else {
                auto& stub = sim.Fame.emplace();
                stub.Skills.assign(6, 0);
                stub.SkillRequirements.assign(6, 0);
            }
        }
        // Empty until their tab is open, which only needs them to be there.
        sim.Relationships.emplace();
        if (shown == Subpanel::Relationships) State::ReadPart(server_.Relationships(person), *sim.Relationships);
        sim.Inventory.emplace();
        if (shown == Subpanel::Inventory) State::ReadPart(server_.Inventory(person), *sim.Inventory);
        state.Sims.push_back(std::move(sim));
    }
    return state;
}

Json DirectState::Roof() const {
    if (!server_.lot) return Json();
    const auto roof = server_.RoofInfo(server_.lot);
    const auto plan = SimsEngine::World::LotRoofPlan::Read(*server_.lot);
    return Json::Object({{"roofsVisible", server_.roofsVisible},
                         {"roofStyle", roof.Style},
                         {"roofStyleIndex", roof.StyleIndex},
                         {"roofPitch", roof.Pitch},
                         {"roofAuto", static_cast<int>(plan.Shown())},
                         {"roofTrim", static_cast<int>(plan.Trim())},
                         {"roofTrimColor", static_cast<int>(plan.TrimColor())},
                         {"roofSelected", server_.SelectedRoofState()}});
}

std::uint64_t DirectState::ObjectsSignature() const { return server_.ComputeObjectsSignature(); }

std::vector<DirectState::LotObject> DirectState::Objects() const {
    std::vector<LotObject> objects;
    auto* world = server_.world;
    if (world == nullptr) return objects;
    for (auto* item : world->WalkOrder) {
        if (dynamic_cast<XPerson*>(item) != nullptr) continue;
        LotObject object;
        object.Id = item->Id;
        if (item->TypeRecord) {
            object.Name = item->TypeRecord->Name.value_or("");
            object.Guid = static_cast<std::uint32_t>(item->TypeRecord->Key);
        }
        object.MultiTileMasterId = item->MultiTileMasterId;
        object.Level = item->Position.Height;
        object.Direction = 1 << ((*item)[ObjectData::Direction] & 7);
        object.Movable = world->CanPickUpObject(item);
        object.Sellable = world->CanSellObject(item);
        object.BuildModeType = server_.ObjectBuildModeType(*item);
        object.ResaleValue = Server::World::HandResaleValue(world->ObjectSaleValue(item), object.BuildModeType);
        object.CatalogName = server_.ObjectCatalogName(*world, *item);
        objects.push_back(std::move(object));
    }
    return objects;
}

DirectState::Grid DirectState::Buildable() const {
    Grid grid;
    grid.Width = server_.LotWidth();
    grid.Height = server_.LotHeight();
    const auto& level1 = server_.BuildableTiles();
    grid.Level1.assign(level1.begin(), level1.end());
    const auto& level2 = server_.BuildableLevel2Tiles();
    grid.Level2.assign(level2.begin(), level2.end());
    return grid;
}

}  // namespace SimsSDL
