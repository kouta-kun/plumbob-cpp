#include "SimsEngine/Simulation/TreeStack.hpp"

#include <string>

#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

namespace {

const char* ErrorName(TreeRunError error) {
    switch (error) {
        case TreeRunError::TreeNotEntered: return "TreeNotEntered";
        case TreeRunError::ReturnFromLastFrame: return "ReturnFromLastFrame";
        case TreeRunError::BadTarget: return "BadTarget";
        case TreeRunError::StepLimit: return "StepLimit";
        case TreeRunError::TreeOrInstructionMissing: return "TreeOrInstructionMissing";
        case TreeRunError::NestedRunSuspended: return "NestedRunSuspended";
    }
    return "";
}

std::string Message(TreeRunError error, const std::optional<std::string>& detail) {
    auto message = "Tree run error " + std::to_string(static_cast<int>(error)) + ": " + ErrorName(error);
    if (detail) message += " (" + *detail + ")";
    return message;
}

}  // namespace

TreeRunException::TreeRunException(TreeRunError error, const std::optional<std::string>& detail)
    : Base::Exception(Message(error, detail)), error_(error) {}

// Matches Sims.exe TreeSim::PrimitiveFrame (TreeId == -1 marks nested-run sentinel frames).
StackFrame* TreeStack::PrimitiveFrame() const {
    std::size_t start = 0;
    while (start < Frames.size() && Frames[start]->TreeId == -1) start++;
    if (start >= Frames.size()) return nullptr;
    for (auto i = start; i < Frames.size(); i++)
        if (Frames[i]->TreeId == -1) return Frames[i - 1].get();
    return Frames.back().get();
}

void TreeStack::Called(StackFrame&, std::int16_t, const std::vector<std::int16_t>*) {}

bool TreeStack::TryInterceptSubroutine(StackFrame&, std::int16_t, const std::vector<std::int16_t>*, bool& result) {
    result = false;
    return false;
}

void TreeStack::Popped(StackFrame&) {}

void TreeStack::EndRunToReturn(RunToReturnState) {}

// Matches retail Sims.exe TreeSim::Vfn03 (clears frame breakpoint flag and continues).
StepResult TreeStack::Breakpoint(StackFrame& frame, const Formats::BhavInstruction*) {
    frame.TreeBreakpoint = false;
    return StepCore(false);
}

bool TreeStack::Push(const Table& table, std::span<const std::int16_t> parameters, bool useDefault,
                     std::int16_t treeId, std::int16_t codeOwner) {
    auto* top = Top();
    const bool inheritedTable = table == nullptr;
    const Table used = table ? table : top ? top->Table : nullptr;
    if (!used) return false;
    auto tree = used->Find(treeId);
    if (!tree) return false;
    const std::span<const std::int16_t> source = useDefault ? std::span<const std::int16_t>(*DefaultParameters)
                                                           : parameters;
    const int count = static_cast<int>(tree->Instructions().size());
    int start = 0;
    if (tree->StartsAtCallerInstruction()) {
        start = !source.empty() ? source[0] : 0;
        if (start >= count) start = count - 1;
    }
    if (start < 0 || start >= count) return false;
    std::vector<std::int16_t> arguments(static_cast<std::size_t>(tree->ArgumentCount()));
    for (std::size_t index = 0; index < arguments.size() && index < source.size(); index++)
        arguments[index] = source[index];
    auto frame = std::make_shared<StackFrame>(top ? top->StackObject : 0, std::move(arguments),
                                              std::vector<std::int16_t>(tree->LocalCount()));
    frame->TreeId = treeId;
    frame->Table = used;
    frame->CodeOwner = inheritedTable && top ? top->CodeOwner : codeOwner;
    frame->Instruction = start;
    frame->Tree = std::move(tree);
    Frames.push_back(std::move(frame));
    return true;
}

bool TreeStack::PushFor(const Table& table, std::int16_t stackObject, std::int16_t treeId, std::int16_t codeOwner) {
    if (!Push(table, {}, true, treeId, codeOwner)) return false;
    Top()->StackObject = stackObject;
    return true;
}

bool TreeStack::PushFor(const Table& table, std::int16_t stackObject, std::int16_t treeId,
                        std::span<const std::int16_t> parameters, std::int16_t codeOwner) {
    if (!Push(table, parameters, false, treeId, codeOwner)) return false;
    Top()->StackObject = stackObject;
    return true;
}

const std::vector<std::int16_t>* TreeStack::GosubParameters(const Formats::Bhav& tree, int index) {
    return tree.GosubParameters(index, BuildGosubParameters);
}

std::optional<std::vector<std::int16_t>> TreeStack::BuildGosubParameters(const Formats::Bhav& tree, int index) {
    const auto& instructions = tree.Instructions();
    const auto& operand = instructions.at(static_cast<std::size_t>(index)).Operand;
    bool none = true;
    for (const auto value : operand) none = none && value == 0xFF;
    if (none) return std::nullopt;
    std::vector<std::uint8_t> bytes(operand.begin(), operand.end());
    for (auto next = static_cast<std::size_t>(index) + 1; next < instructions.size(); next++) {
        const auto& instruction = instructions[next];
        const auto opcode = static_cast<std::uint16_t>(instruction.Opcode | (instruction.Breakpoint ? 0x8000 : 0));
        bytes.push_back(static_cast<std::uint8_t>(opcode));
        bytes.push_back(static_cast<std::uint8_t>(opcode >> 8));
        bytes.push_back(instruction.TrueTarget);
        bytes.push_back(instruction.FalseTarget);
        bytes.insert(bytes.end(), instruction.Operand.begin(), instruction.Operand.end());
    }
    std::vector<std::int16_t> values(bytes.size() / 2);
    for (std::size_t at = 0; at < values.size(); at++)
        values[at] = static_cast<std::int16_t>(bytes[at * 2] | bytes[at * 2 + 1] << 8);
    return values;
}

StepResult TreeStack::StepCore(bool checkBreakpoints) {
    if (Frames.empty()) throw TreeRunException(TreeRunError::ReturnFromLastFrame);
    // A primitive can pop its own frame; keep it alive until the step ends.
    const auto frame = Frames.back();
    if (!frame->Table) {
        Pop();
        return StepResult::Continue;
    }
    if (checkBreakpoints && frame->TreeBreakpoint) return Breakpoint(*frame, nullptr);
    const int index = frame->Instruction;
    if (index < 0 || index > 0xFA) {
        if (index != Formats::BhavInstruction::ReturnTrue && index != Formats::BhavInstruction::ReturnFalse)
            throw TreeRunException(TreeRunError::BadTarget);
        Return(index == Formats::BhavInstruction::ReturnTrue);
        return StepResult::Continue;
    }
    const auto tree = frame->Tree;
    if (!tree || index >= static_cast<int>(tree->Instructions().size()))
        throw TreeRunException(TreeRunError::TreeOrInstructionMissing);
    const auto& instruction = tree->Instructions()[static_cast<std::size_t>(index)];
    if (checkBreakpoints && instruction.Breakpoint) return Breakpoint(*frame, &instruction);
    if (++Steps >= StepLimit) {
        throw TreeRunException(TreeRunError::StepLimit, "tree " + std::to_string(frame->TreeId) + ", instruction " +
                                                            std::to_string(index) + ", stack " +
                                                            std::to_string(frame->StackObject));
    }
    if (instruction.Opcode < 0x100) {
        switch (RunPrimitive(*frame, instruction)) {
            case PrimitiveResult::False: Branch(*frame, instruction.FalseTarget, false); break;
            case PrimitiveResult::True: Branch(*frame, instruction.TrueTarget, true); break;
            case PrimitiveResult::Stop: return StepResult::Stop;
            case PrimitiveResult::Again: return StepResult::Continue;
            default: return StepResult::Yield;
        }
        return StepResult::Continue;
    }
    const auto* parameters = GosubParameters(*tree, index);
    const auto id = static_cast<std::int16_t>(instruction.Opcode);
    Called(*frame, id, parameters);
    bool intercepted = false;
    if (TryInterceptSubroutine(*frame, id, parameters, intercepted)) {
        Branch(*frame, intercepted ? instruction.TrueTarget : instruction.FalseTarget, intercepted);
        return StepResult::Continue;
    }
    const auto values = parameters ? std::span<const std::int16_t>(*parameters) : std::span<const std::int16_t>();
    if (!Push(nullptr, values, parameters == nullptr, id)) {
        throw TreeRunException(!frame->Table->Find(id) ? TreeRunError::TreeOrInstructionMissing
                                                       : TreeRunError::TreeNotEntered);
    }
    return StepResult::Continue;
}

bool TreeStack::Run() {
    Steps = 0;
    while (true) {
        if (const auto* top = Top(); top && top->TreeId == -1 && !top->Tree) {
            RemoveTop();
            return true;
        }
        const auto result = Step();
        if (result == StepResult::Stop) return true;
        if (result == StepResult::Yield) return false;
    }
}

bool TreeStack::RunToReturn(const Table& table, std::span<const std::int16_t> parameters, bool useDefault,
                            std::int16_t treeId, std::int16_t stackObject) {
    auto marker = std::make_shared<StackFrame>(0, std::vector<std::int16_t>{}, std::vector<std::int16_t>{});
    marker->TreeId = -1;
    marker->SetWaiting(true);
    Frames.push_back(std::move(marker));
    if (!Push(table, parameters, useDefault, treeId)) {
        RemoveTop();
        return false;
    }
    Top()->StackObject = stackObject;
    const int saved = Steps;
    Steps = 0;
    const auto runState = BeginRunToReturn();
    // The C# finally block.
    struct Restore {
        TreeStack* Stack;
        RunToReturnState State;
        int Saved;
        ~Restore() {
            Stack->EndRunToReturn(State);
            Stack->Steps = Saved;
        }
    } restore{this, runState, saved};
    while (true) {
        if (!Top()) throw Base::InvalidOperationException("The tree stack is empty.");
        if (Top()->TreeId == -1) {
            RemoveTop();
            return LastTarget() == Formats::BhavInstruction::ReturnTrue;
        }
        const auto result = Step();
        if (result == StepResult::Stop || result == StepResult::Yield)
            throw TreeRunException(TreeRunError::NestedRunSuspended);
    }
}

void TreeStack::Pop() {
    if (Frames.size() < 2) throw TreeRunException(TreeRunError::ReturnFromLastFrame);
    RemoveTop();
}

void TreeStack::RemoveTop() {
    if (Frames.empty()) throw Base::ArgumentOutOfRangeException("index");
    const auto frame = std::move(Frames.back());
    Frames.pop_back();
    Popped(*frame);
}

void TreeStack::Return(bool result) {
    const auto returning = Frames.back();
    Pop();
    // Popped can change the stack, so hold the caller.
    if (Frames.empty()) throw Base::ArgumentOutOfRangeException("index");
    const auto caller = Frames.back();
    lastResult_ = result;
    if (caller->Waiting()) return;
    const auto& tree = caller->Tree;
    if (!tree || caller->Instruction < 0 || caller->Instruction >= static_cast<int>(tree->Instructions().size()))
        throw TreeRunException(TreeRunError::TreeOrInstructionMissing);
    const auto& instruction = tree->Instructions()[static_cast<std::size_t>(caller->Instruction)];
    const auto target = result ? instruction.TrueTarget : instruction.FalseTarget;
    if (target == Formats::BhavInstruction::Error) {
        throw TreeRunException(
            TreeRunError::BadTarget,
            "returning from tree " + std::to_string(returning->TreeId) + " at return target " +
                std::to_string(returning->Instruction) + " with result " + (result ? "true" : "false") +
                " into caller tree " + std::to_string(caller->TreeId) + " instruction " +
                std::to_string(caller->Instruction) + " selected the error target");
    }
    caller->Instruction = target;
    lastTarget_ = target;
}

void TreeStack::Branch(StackFrame& frame, std::uint8_t target, bool result) {
    if (target == Formats::BhavInstruction::Error) {
        throw TreeRunException(TreeRunError::BadTarget,
                               "tree " + std::to_string(frame.TreeId) + " instruction " +
                                   std::to_string(frame.Instruction) + " selected the error target for result " +
                                   (result ? "true" : "false"));
    }
    frame.Instruction = target;
    lastTarget_ = target;
    lastResult_ = result;
    frame.SetWaiting(false);
}

}  // namespace SimsEngine::Simulation
