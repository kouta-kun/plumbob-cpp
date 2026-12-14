#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::Simulation {

struct GenericSimsCallRequestResult;  // WorldEntities.hpp

enum class GenericSimsCallRequestKind : int {
    First = 0,
    Second = 1,
};

enum class GenericSimsCallRequestStatus : int {
    Succeeded = 2,
    Failed = 3,
};

struct GenericSimsCallPendingRequest {
    std::int64_t Id = 0;
    std::int16_t PersonKey = 0;
    std::int16_t Temporary0 = 0;
    std::int16_t Temporary1 = 0;
    GenericSimsCallRequestKind Kind{};
    int Status = 0;
    std::int16_t Age = 0;
};

class GenericSimsCallRequestQueue {
public:
    int Count() const { return static_cast<int>(requests_.size()); }
    std::vector<GenericSimsCallPendingRequest> Snapshot() const;
    std::int64_t Start(XObject* me, std::int16_t temporary0, GenericSimsCallRequestKind kind);
    bool TryComplete(std::int64_t requestId, std::int16_t temporary0, std::int16_t temporary1,
                     GenericSimsCallRequestStatus status);
    std::optional<GenericSimsCallRequestResult> Poll(XObject* me);
    bool HasPending(XObject* me) const;
    void AdvanceTick();

private:
    struct Request {
        std::int64_t Id = 0;
        std::int16_t PersonKey = 0;
        std::int16_t Temporary0 = 0;
        std::int16_t Temporary1 = 0;
        GenericSimsCallRequestKind Kind{};
        int Status = 0;
        std::int16_t Age = 0;
    };

    static constexpr std::int16_t ExpirationTicks = 100;
    std::vector<Request> requests_;
    std::int64_t nextId_ = 0;
};

}  // namespace SimsEngine::Simulation
