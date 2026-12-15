#include "SimsEngine/Simulation/Names.hpp"

namespace SimsEngine::Simulation {

namespace {

// What .NET prints for the enum value.
std::string Name(SimulationError error) {
    switch (error) {
        case SimulationError::NoError: return "NoError";
        case SimulationError::BadOperator: return "BadOperator";
        case SimulationError::TemporaryReferenceOutOfRange: return "TemporaryReferenceOutOfRange";
        case SimulationError::BadParameterToUpdatePrimitive: return "BadParameterToUpdatePrimitive";
        case SimulationError::RandomNumberRangeEvaluatedToZero: return "RandomNumberRangeEvaluatedToZero";
        case SimulationError::IllegalPrimitiveCode: return "IllegalPrimitiveCode";
        case SimulationError::AttributeNumberOutOfRange: return "AttributeNumberOutOfRange";
        case SimulationError::DataNumberOutOfRange: return "DataNumberOutOfRange";
        case SimulationError::StackNumberOutOfRange: return "StackNumberOutOfRange";
        case SimulationError::IllegalOwnerFieldInDataReference: return "IllegalOwnerFieldInDataReference";
        case SimulationError::ReferenceToTreeParameterWhenNoParameterExists: return "ReferenceToTreeParameterWhenNoParameterExists";
        case SimulationError::ReferenceToTargetObjectWhenNoneExists: return "ReferenceToTargetObjectWhenNoneExists";
        case SimulationError::FlagReferenceIsOutOfRange: return "FlagReferenceIsOutOfRange";
        case SimulationError::UndefinedTransitionFound: return "UndefinedTransitionFound";
        case SimulationError::ReferenceToStackObjectOutOfRange: return "ReferenceToStackObjectOutOfRange";
        case SimulationError::BadAlertTreeNumber: return "BadAlertTreeNumber";
        case SimulationError::BadGosubTreeNumber: return "BadGosubTreeNumber";
        case SimulationError::ZeroDistanceInFindingDirection: return "ZeroDistanceInFindingDirection";
        case SimulationError::ExpressionAttemptingToWriteInAReadOnlyArea: return "ExpressionAttemptingToWriteInAReadOnlyArea";
        case SimulationError::DataValueOutOfRange: return "DataValueOutOfRange";
        case SimulationError::NoStackObjectPresentWhenRequired: return "NoStackObjectPresentWhenRequired";
        case SimulationError::ReferenceToTreeTableEntryThatDoesNotExist: return "ReferenceToTreeTableEntryThatDoesNotExist";
        case SimulationError::CouldNotFindObjectReference: return "CouldNotFindObjectReference";
        case SimulationError::StandardNumberForAWeightAssignmentIsOutOfRange: return "StandardNumberForAWeightAssignmentIsOutOfRange";
        case SimulationError::WeightNumberForAWeightAssignmentIsOutOfRange: return "WeightNumberForAWeightAssignmentIsOutOfRange";
        case SimulationError::MotiveNumberOutOfRange: return "MotiveNumberOutOfRange";
        case SimulationError::SlotNumberOutOfRange: return "SlotNumberOutOfRange";
        case SimulationError::ObjectReferredToMustBeAPerson: return "ObjectReferredToMustBeAPerson";
        case SimulationError::BalloonTypeIsInvalid: return "BalloonTypeIsInvalid";
        case SimulationError::SearchTypeIsInvalid: return "SearchTypeIsInvalid";
        case SimulationError::TreeTableNotFound: return "TreeTableNotFound";
        case SimulationError::BadTargetSlotSpecifiedInRoutingSlot: return "BadTargetSlotSpecifiedInRoutingSlot";
        case SimulationError::PersonDataFieldIsOutOfRange: return "PersonDataFieldIsOutOfRange";
        case SimulationError::ShowHideParameterIsOutOfExpectedRange: return "ShowHideParameterIsOutOfExpectedRange";
        case SimulationError::IndexIntoObjectDefinitionOutOfRange: return "IndexIntoObjectDefinitionOutOfRange";
        case SimulationError::InvalidSnappingModeSpecified: return "InvalidSnappingModeSpecified";
        case SimulationError::InvalidRoutingSlotSpecified: return "InvalidRoutingSlotSpecified";
        case SimulationError::DivideByZero: return "DivideByZero";
        case SimulationError::BadParameterInLookTowardsPrimitive: return "BadParameterInLookTowardsPrimitive";
        case SimulationError::BadRoomIdSpecified: return "BadRoomIdSpecified";
        case SimulationError::BadRoomValueRequested: return "BadRoomValueRequested";
        case SimulationError::InvalidGlobalSimCall: return "InvalidGlobalSimCall";
        case SimulationError::NamedTreeDoesNotExist: return "NamedTreeDoesNotExist";
        case SimulationError::BadParameterToCallNamedTree: return "BadParameterToCallNamedTree";
        case SimulationError::UnrecognizedPriorityValue: return "UnrecognizedPriorityValue";
        case SimulationError::InvalidConstant: return "InvalidConstant";
        case SimulationError::InvalidSuitLocation: return "InvalidSuitLocation";
        case SimulationError::InvalidSuitIndex: return "InvalidSuitIndex";
        case SimulationError::InvalidDynamicSpriteIndex: return "InvalidDynamicSpriteIndex";
        case SimulationError::InvalidObjectId: return "InvalidObjectId";
        case SimulationError::LocalOutOfRange: return "LocalOutOfRange";
        case SimulationError::ObjectForRoutingDoesNotExistOrIsOutOfBounds: return "ObjectForRoutingDoesNotExistOrIsOutOfBounds";
        case SimulationError::InvalidActionInTutorialPrimitive: return "InvalidActionInTutorialPrimitive";
        case SimulationError::MoreThanOnePassingValueSpecified: return "MoreThanOnePassingValueSpecified";
        case SimulationError::NeighborNotFound: return "NeighborNotFound";
        case SimulationError::BadExpenseTypeSpecified: return "BadExpenseTypeSpecified";
        case SimulationError::CareerIdNotFound: return "CareerIdNotFound";
        case SimulationError::JobDataNotFound: return "JobDataNotFound";
        case SimulationError::InvalidSkinColor: return "InvalidSkinColor";
        case SimulationError::NeighborhoodDataIndexOutOfRange: return "NeighborhoodDataIndexOutOfRange";
        case SimulationError::StartObjectRequired: return "StartObjectRequired";
        case SimulationError::TreeBreakEncountered: return "TreeBreakEncountered";
        case SimulationError::GlobalNumberOutOfRange: return "GlobalNumberOutOfRange";
        case SimulationError::TypeAttributeNumberOutOfRange: return "TypeAttributeNumberOutOfRange";
    }
    return std::to_string(static_cast<std::int16_t>(error));
}

}  // namespace

SimulationException::SimulationException(SimulationError error, const std::optional<std::string>& detail)
    : Base::Exception("Simulation error " + std::to_string(static_cast<std::int16_t>(error)) + ": " + Name(error) +
                      (detail ? " (" + *detail + ")" : std::string())),
      error_(error) {}

}  // namespace SimsEngine::Simulation
