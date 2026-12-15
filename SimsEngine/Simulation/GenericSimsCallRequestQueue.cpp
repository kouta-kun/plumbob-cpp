#include "SimsEngine/Simulation/GenericSimsCallRequestQueue.hpp"

#include <algorithm>
#include <limits>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

std::vector<GenericSimsCallPendingRequest> GenericSimsCallRequestQueue::Snapshot() const {
    std::vector<GenericSimsCallPendingRequest> result;
    result.reserve(requests_.size());
    for (const auto& request : requests_)
        result.push_back({request.Id, request.PersonKey, request.Temporary0, request.Temporary1, request.Kind,
                          request.Status, request.Age});
    return result;
}

std::int64_t GenericSimsCallRequestQueue::Start(XObject* me, std::int16_t temporary0,
                                                GenericSimsCallRequestKind kind) {
    if (nextId_ == std::numeric_limits<std::int64_t>::max())
        throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    const auto id = ++nextId_;
    requests_.push_back({id, me->StackObjectKey(), temporary0, 0, kind, 0, 0});
    return id;
}

bool GenericSimsCallRequestQueue::TryComplete(std::int64_t requestId, std::int16_t temporary0,
                                              std::int16_t temporary1, GenericSimsCallRequestStatus status) {
    if (status != GenericSimsCallRequestStatus::Succeeded && status != GenericSimsCallRequestStatus::Failed)
        throw Base::ArgumentOutOfRangeException(
            "A request can complete only as succeeded (2) or failed (3). (Parameter 'status')");

    const auto request = std::ranges::find(requests_, requestId, &Request::Id);
    if (request == requests_.end() || request->Status != 0) return false;

    request->Temporary0 = temporary0;
    request->Temporary1 = temporary1;
    request->Status = static_cast<int>(status);
    return true;
}

std::optional<GenericSimsCallRequestResult> GenericSimsCallRequestQueue::Poll(XObject* me) {
    const auto request = std::ranges::find(requests_, me->StackObjectKey(), &Request::PersonKey);
    if (request == requests_.end() || (request->Status != 2 && request->Status != 3)) return std::nullopt;

    const GenericSimsCallRequestResult result{request->Temporary0, request->Temporary1, request->Status};
    requests_.erase(request);
    return result;
}

bool GenericSimsCallRequestQueue::HasPending(XObject* me) const {
    return std::ranges::find(requests_, me->StackObjectKey(), &Request::PersonKey) != requests_.end();
}

void GenericSimsCallRequestQueue::AdvanceTick() {
    for (int i = static_cast<int>(requests_.size()) - 1; i >= 0; i--) {
        auto& request = requests_[i];
        request.Age = static_cast<std::int16_t>(request.Age + 1);
        if (request.Age >= ExpirationTicks) requests_.erase(requests_.begin() + i);
    }
}

}  // namespace SimsEngine::Simulation
