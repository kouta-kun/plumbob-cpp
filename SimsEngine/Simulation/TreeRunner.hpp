#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"
#include "SimsEngine/Simulation/Variables.hpp"
#include <span>

namespace SimsEngine::Simulation {

class TreeRunner {
public:
    static std::shared_ptr<TreeStack> CreateTransientStack(SimulationWorld& world, XObject* owner);
    static bool Run(const TreeContext& context, const std::shared_ptr<const Formats::Bhav>& tree, int start = 0,
                    const std::shared_ptr<const ITreeTable>& table = nullptr, std::int16_t id = 0x1000);
    static bool RunWithParameters(SimulationWorld& world, XObject* me, const std::shared_ptr<const ITreeTable>& table,
                                  std::int16_t id, std::int16_t stackObject,
                                  std::span<const std::int16_t> parameters);
    static std::shared_ptr<TreeStack> StartObjectTree(SimulationWorld& world, XObject* owner,
                                                      const std::shared_ptr<const ITreeTable>& table, std::int16_t id,
                                                      std::int16_t stackObject, std::int16_t codeOwner,
                                                      std::span<const std::int16_t> parameters);
    static void SaveFrames(XObject* owner, const TreeStack& stack);
    static bool RunRestoredObjectStack(SimulationWorld& world, XObject* owner);
    static std::shared_ptr<TreeStack> RestoreSavedStack(
        SimulationWorld& world, XObject* owner,
        const std::function<std::shared_ptr<const ITreeTable>(std::int16_t)>& resolveCodeOwner);

    // `stack.GetType().DeclaringType == typeof(TreeRunner)`
    static bool IsRunnerStack(const TreeStack& stack) { return dynamic_cast<const Runner*>(&stack) != nullptr; }

private:
    static const Base::HashSet<std::uint16_t> PersonPrimitives;

    class RootTable : public ITreeTable {
    public:
        RootTable(std::shared_ptr<const Formats::Bhav> tree, std::int16_t id, std::shared_ptr<const ITreeTable> rest)
            : tree_(std::move(tree)), id_(id), rest_(std::move(rest)) {}
        std::shared_ptr<const Formats::Bhav> Find(std::int16_t treeId) const override;
        std::shared_ptr<const std::vector<std::int16_t>> Constants(std::uint16_t id,
                                                                   bool allowTuningOverride = false) const override;

    private:
        std::shared_ptr<const Formats::Bhav> tree_;
        std::int16_t id_;
        std::shared_ptr<const ITreeTable> rest_;
    };

    static const std::array<std::pair<bool, bool>, 4> RunToReturnStates;

    class Runner : public TreeStack {
    public:
        Runner(SimulationWorld& world, XObject* me) : world_(&world), me_(me) {}
        int EffectiveDepth() const override;

    protected:
        RunToReturnState BeginRunToReturn() override;
        void EndRunToReturn(RunToReturnState state) override;
        void Called(StackFrame& caller, std::int16_t treeId, const std::vector<std::int16_t>* parameters) override;
        bool TryInterceptSubroutine(StackFrame& caller, std::int16_t treeId,
                                    const std::vector<std::int16_t>* parameters, bool& result) override;
        PrimitiveResult RunPrimitive(StackFrame& frame, const Formats::BhavInstruction& instruction) override;
        void Popped(StackFrame& frame) override;

    private:
        SimulationWorld* world_;
        XObject* me_;
    };

    static PrimitiveResult Dispatch(const TreeContext& context, const Formats::BhavInstruction& instruction);
    static PrimitiveResult PersonDispatch(const TreeContext& context, const Formats::BhavInstruction& instruction);
};

}  // namespace SimsEngine::Simulation
