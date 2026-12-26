// What a state says about editing. It runs while a house is being played, so it is apart from the rest of buy and build
// mode, whose code may be unloaded then (ps2/overlay.hpp).
#include "SimsSDL/LiveController.hpp"

#include <algorithm>

namespace SimsSDL {

namespace {

int Whole(const Base::Json& object, std::string_view name, int fallback = 0) {
    const auto* value = object.Find(name);
    return value && value->kind() == Base::Json::Kind::Number ? value->TryInt32().value_or(fallback) : fallback;
}

bool Flag(const Base::Json& object, std::string_view name) {
    const auto* value = object.Find(name);
    return value && value->kind() == Base::Json::Kind::True;
}

std::string Text(const Base::Json& object, std::string_view name) {
    const auto* value = object.Find(name);
    return value && value->IsString() ? value->GetString() : std::string();
}

}  // namespace

// What a state says about what can be edited.
void LiveController::ApplyEditingState(const Base::Json& state) {
    if (simless_) {
        awayLocked_ = emergencyLocked_ = false;
    } else {
        if (const auto* away = state.Find("away")) awayLocked_ = away->kind() == Base::Json::Kind::True;
        if (const auto* emergency = state.Find("emergencyBuyBuildLocked"))
            emergencyLocked_ = emergency->kind() == Base::Json::Kind::True;
        if ((awayLocked_ || emergencyLocked_) && (ui_.BuyMode || ui_.BuildMode)) LeaveEditingMode();
    }

    auto level1 = BuildableArea::Create(state);
    auto level2 = BuildableArea::Create(state, "buildableLevel2");
    if (level1 || level2) {
        if (level1) buildable_ = std::move(level1);
        if (level2) buildableLevel2_ = std::move(level2);
        renderer_.SetBuildableAreas(buildable_, buildableLevel2_);
    }

    const auto* objects = state.Find("objects");
    if (!objects || !objects->IsArray()) return;
    editableObjects_.clear();
    objectNames_.clear();
    placedMeta_.clear();
    for (const auto& entry : objects->Items()) {
        const int id = Whole(entry, "id");
        if (id == 0 || Flag(entry, "avatar")) continue;
        const auto* guid = entry.Find("guid");
        const auto* category = entry.Find("catalogCategory");
        const auto* master = entry.Find("multiTileMasterID");
        EditableLotObject object;
        object.Id = id;
        object.Guid = guid ? static_cast<std::uint32_t>(guid->TryInt64().value_or(0)) : 0;
        object.Level = Whole(entry, "level", 1);
        object.Direction = Whole(entry, "direction");
        object.Movable = Flag(entry, "movable");
        object.Sellable = Flag(entry, "sellable");
        if (category && category->kind() == Base::Json::Kind::Number) object.CatalogCategory = category->TryInt32();
        if (master && master->kind() == Base::Json::Kind::Number) object.MultiTileMasterID = master->TryInt32();
        editableObjects_.push_back(object);
        objectNames_.emplace_back(id, Text(entry, "name"));
        const int buildModeType =
            Whole(entry, "buildModeType",
                  object.CatalogCategory ? std::max(0, *object.CatalogCategory - 7) : 0);
        placedMeta_[id] = {buildModeType, Whole(entry, "resaleValue"), Text(entry, "catalogName")};
    }
    selection_.Reconcile(editableObjects_);
    if (selection_.Target() || ui_.DisposePanel) SyncDisposePanel();
}

}  // namespace SimsSDL
