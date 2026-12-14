#pragma once

#include "Base/Exceptions.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeTable.hpp"

namespace SimsEngine::Simulation {

enum class TreeRunError : int {
    TreeNotEntered = 1000,
    ReturnFromLastFrame = 1001,
    BadTarget = 1100,
    StepLimit = 1101,
    TreeOrInstructionMissing = 1102,
    NestedRunSuspended = 1103,
};

class TreeRunException : public Base::Exception {
public:
    explicit TreeRunException(TreeRunError error, const std::optional<std::string>& detail = std::nullopt);
    TreeRunError Error() const { return error_; }

private:
    TreeRunError error_;
};

enum class PrimitiveResult : int {
    Yield = -1,
    False = 0,
    True = 1,
    Stop = 2,
    Again = 3,
};

enum class StepResult : int {
    Continue = 0,
    Stop = 1,
    Yield = 2,
};

class TreeStack {
public:
    using Table = std::shared_ptr<const ITreeTable>;
    using RunToReturnState = std::optional<std::pair<bool, bool>>;

    virtual ~TreeStack() = default;
    TreeStack(const TreeStack&) = delete;
    TreeStack& operator=(const TreeStack&) = delete;

    std::vector<std::shared_ptr<StackFrame>> Frames;
    std::array<int, 2> TempXL{};
    int Steps = 0;
    int StepLimit = 10000;
    int LastTarget() const { return lastTarget_; }
    bool LastResult() const { return lastResult_; }
    // Points at ownDefaultParameters_ until a caller redirects it (normally to XObject::Temporaries).
    std::vector<std::int16_t>* DefaultParameters;

    StackFrame* Top() const { return Frames.empty() ? nullptr : Frames.back().get(); }
    StackFrame* PrimitiveFrame() const;

    virtual int EffectiveDepth() const { return static_cast<int>(Frames.size()); }

protected:
    TreeStack() : DefaultParameters(&ownDefaultParameters_) {}

    virtual PrimitiveResult RunPrimitive(StackFrame& frame, const Formats::BhavInstruction& instruction) = 0;
    virtual void Called(StackFrame& caller, std::int16_t treeId, const std::vector<std::int16_t>* parameters);
    virtual bool TryInterceptSubroutine(StackFrame& caller, std::int16_t treeId,
                                        const std::vector<std::int16_t>* parameters, bool& result);
    virtual void Popped(StackFrame& frame);
    virtual RunToReturnState BeginRunToReturn() { return std::nullopt; }
    virtual void EndRunToReturn(RunToReturnState state);
    virtual StepResult Breakpoint(StackFrame& frame, const Formats::BhavInstruction* instruction);

public:
    bool Push(const Table& table, std::span<const std::int16_t> parameters, bool useDefault, std::int16_t treeId,
              std::int16_t codeOwner = 0);
    bool PushFor(const Table& table, std::int16_t stackObject, std::int16_t treeId, std::int16_t codeOwner = 0);
    bool PushFor(const Table& table, std::int16_t stackObject, std::int16_t treeId,
                 std::span<const std::int16_t> parameters, std::int16_t codeOwner = 0);
    void RestoreFrame(std::shared_ptr<StackFrame> frame) { Frames.push_back(std::move(frame)); }
    static const std::vector<std::int16_t>* GosubParameters(const Formats::Bhav& tree, int index);

private:
    static std::optional<std::vector<std::int16_t>> BuildGosubParameters(const Formats::Bhav& tree, int index);

public:
    StepResult Step() { return StepCore(true); }

private:
    StepResult StepCore(bool checkBreakpoints);

public:
    bool Run();
    bool RunToReturn(const Table& table, std::span<const std::int16_t> parameters, bool useDefault, std::int16_t treeId,
                     std::int16_t stackObject);

private:
    void Pop();
    void RemoveTop();
    void Return(bool result);
    void Branch(StackFrame& frame, std::uint8_t target, bool result);

    int lastTarget_ = 0;
    bool lastResult_ = false;
    std::vector<std::int16_t> ownDefaultParameters_ = std::vector<std::int16_t>(4);
};

}  // namespace SimsEngine::Simulation
