// LiveController.BuildRefusals.cs: the text that tells why the server did not build what was asked for.
#include "SimsEngine/World/WallTool.hpp"
#include "SimsSDL/LiveController.hpp"

namespace SimsSDL {

namespace {

constexpr double BuildRefusalReach = 14.0;
constexpr const char* OutsideLotRefusal = "Nothing can be built here.";

std::string Field(const Base::Json& object, std::string_view name) {
    const auto* value = object.Find(name);
    return value && value->IsString() ? value->GetString() : std::string();
}

std::optional<int> Whole(const Base::Json& object, std::string_view name) {
    const auto* value = object.Find(name);
    return value && value->IsNumber() ? value->TryInt32() : std::nullopt;
}

std::string FoundationRefusalText(const std::string& reason) {
    if (reason == "outside-lot" || reason == "unbuildable") return OutsideLotRefusal;
    if (reason == "uneven") return "Foundations need level ground.";
    if (reason == "occupied") return "Something is in the way.";
    if (reason == "pool") return "Foundations can't be built over a pool.";
    if (reason == "water") return "Foundations can't be built over water.";
    if (reason == "straddles-edge") return "Something here would end up half on the foundation.";
    if (reason == "insufficient-funds") return "You can't afford this.";
    if (reason == "not-a-house") return "Click inside a room to raise the whole house.";
    if (reason == "no-foundation-edge") return "Steps go against the side of a foundation.";
    if (reason == "needs-door") return "Steps here would lead to a wall. Put a door in it first.";
    if (reason == "blocked-by-wall") return "A wall is in the way.";
    return {};
}

std::string BasementRefusalText(const std::string& reason) {
    if (reason == "outside-lot" || reason == "unbuildable") return OutsideLotRefusal;
    if (reason == "uneven") return "Basements need level ground.";
    if (reason == "pool") return "A basement can't go under a pool.";
    if (reason == "water") return "A basement can't go under water.";
    if (reason == "blocked") return "Something is in the way.";
    if (reason == "occupied") return "Empty the basement before filling it in.";
    if (reason == "too-tall") return "This house is too tall for a basement.";
    if (reason == "insufficient-funds") return "You can't afford this.";
    return {};
}

}  // namespace

// Empty when there is nothing to tell. `result` is an answer to "architecture", which says applied even when it
// refused, so only what it changed and why it refused count.
std::string LiveController::BuildRefusalText(const Base::Json* result) {
    if (!result || !result->IsObject()) return {};
    const auto command = Field(*result, "command");
    if (command.empty()) return {};
    if (command.rfind("BASEMENT_", 0) == 0) return BasementRefusalText(Field(*result, "refused"));
    if (command.rfind("FOUNDATION_", 0) == 0) return FoundationRefusalText(Field(*result, "refused"));
    return command.rfind("WALL_", 0) == 0 && Whole(*result, "error") == SimsEngine::World::WallTool::CrossesFoundationEdge &&
                   Whole(*result, "changed").value_or(0) == 0
               ? "Walls can't cross the edge of a foundation."
               : std::string();
}

void LiveController::ShowBuildRefusal(const std::optional<std::string>& text) {
    const CGPoint point = pointer_ ? CGPoint{pointer_->X / Scale(), pointer_->Y / Scale()} : CGPoint{};
    buildRefusalPoint_ = text ? std::optional(point) : std::nullopt;
    try {
        ui_.CatalogPopup().ShowPlacementError(text, point);
    } catch (const std::exception&) {
    }
}

// The message goes when the pointer has moved a little away from where it was shown.
void LiveController::DismissBuildRefusal() {
    if (buildRefusalPoint_ && pointer_ &&
        std::abs(pointer_->X / Scale() - buildRefusalPoint_->X) + std::abs(pointer_->Y / Scale() - buildRefusalPoint_->Y) >
            BuildRefusalReach)
        ShowBuildRefusal(std::nullopt);
}

}  // namespace SimsSDL
