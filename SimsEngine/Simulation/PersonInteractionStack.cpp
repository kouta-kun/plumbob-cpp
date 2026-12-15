#include "SimsEngine/Simulation/PersonInteractionStack.hpp"

#include "SimsEngine/Simulation/TreeStack.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

bool PersonInteractionStack::Push(XPerson* person, XObject* target, TreeStack& stack,
                                  const std::shared_ptr<const ITreeTable>& table, std::int16_t treeId,
                                  std::int16_t stackObjectKey, bool flag, std::int16_t codeOwner) {
    if (!stack.PushFor(table, stackObjectKey, treeId, codeOwner)) return false;
    Register(person, target, stack.EffectiveDepth(), flag);
    return true;
}

bool PersonInteractionStack::Push(XPerson* person, XObject* target, TreeStack& stack,
                                  const std::shared_ptr<const ITreeTable>& table, std::int16_t treeId,
                                  std::int16_t stackObjectKey, std::span<const std::int16_t> parameters, bool flag,
                                  std::int16_t codeOwner) {
    if (!stack.PushFor(table, stackObjectKey, treeId, parameters, codeOwner)) return false;
    Register(person, target, stack.EffectiveDepth(), flag);
    return true;
}

void PersonInteractionStack::Register(XPerson* person, XObject* target, int depth, bool flag) {
    person->SavedPersonObjectReferences.push_back({target->StackObjectKey(), target, depth, flag});
    person->InteractingObjects.push_back(target);
    (*target)[ObjectData::UseCount] = static_cast<std::int16_t>((*target)[ObjectData::UseCount] + 1);
    if (flag) person->SetCurrentActionSecondaryReference(target);
}

void PersonInteractionStack::Release(XPerson* person, int currentDepth) {
    auto& references = person->SavedPersonObjectReferences;
    while (!references.empty()) {
        const auto lastIndex = references.size() - 1;
        const auto reference = references[lastIndex];
        if (currentDepth != reference.Value - 1 && currentDepth >= reference.Value) break;

        if (auto* target = reference.Target) {
            (*target)[ObjectData::UseCount] = static_cast<std::int16_t>((*target)[ObjectData::UseCount] - 1);
            auto& interacting = person->InteractingObjects;
            for (int index = static_cast<int>(interacting.size()) - 1; index >= 0; index--) {
                if (interacting[index] != target) continue;
                interacting.erase(interacting.begin() + index);
                break;
            }
        }
        references.erase(references.begin() + lastIndex);

        if (currentDepth == reference.Value - 1) {
            for (std::size_t index = 0; index < references.size(); index++) {
                const auto& surviving = references[index];
                if (!surviving.Flag || !surviving.Target) continue;
                person->SetCurrentActionSecondaryReference(surviving.Target);
            }
        }
    }
}

}  // namespace SimsEngine::Simulation
