#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"
#include "SimsEngine/Simulation/Variables.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Simulation/Names.hpp"

namespace SimsEngine::Simulation {

class DialogWords {
public:
    // Pet adoption choice starts at -1 so a random breed is selected unless chosen via dialog.
    DialogWords() { words_[0x100 >> 1] = -1; }
    std::int16_t& operator[](int offset) { return words_.at(static_cast<std::size_t>(offset >> 1)); }
    std::int16_t operator[](int offset) const { return words_.at(static_cast<std::size_t>(offset >> 1)); }

private:
    std::array<std::int16_t, 0x90> words_{};
};

class DialogPrimitive {
private:
    static constexpr int DefinitionTypeField = 9;
    static constexpr std::int16_t ReleaseMark = -2;
    static constexpr std::int16_t Reserved = -1;
    static constexpr int IconModeAuto = 0;
    static constexpr int IconModeNone = 1;
    static constexpr int IconModeNeighbor = 2;
    static constexpr int IconModeIndexed = 3;
    static constexpr int IconModeDynamicString = 4;

public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    enum class AutoIconToken {
        None = 0,
        Object = 1,
        Neighbor = 2,
    };

    static Base::InvalidOperationException MissingHost(SimulationWorld& world, const std::string& operation);
    static PrimitiveResult NativeMessageDialog(const TreeContext& context, Base::ByteSpan operand,
                                               std::optional<int> state);
    static void CompleteRecord(SimulationWorld& world, const std::shared_ptr<SimulationDialogRecord>& record);
    static std::shared_ptr<SimulationDialogRecord> CreateNativeMessageDialog(const TreeContext& context,
                                                                             Base::ByteSpan operand, bool blocking,
                                                                             bool awaitsResponse);
    static XObject* ResolveMasterObject(SimulationWorld& world, XObject* obj);
    static XPerson* FindPersonForNeighbor(SimulationWorld& world, std::int16_t neighborId, const NeighborState& entry);
    static std::shared_ptr<NeighborState> ResolveNeighborByIdOrSlot(SimulationWorld& world, std::int16_t idOrSlot);
    static XObject* ResolveDialogIcon(SimulationWorld& world, XObject* me, StackFrame& frame, XObject* stackIcon,
                                      int iconMode, AutoIconToken autoToken, std::optional<std::string>& neighborSpec);
    static const Base::Bytes& EmptyIffHeader();  // `static readonly` field
    static Base::Bytes MakeEmptyIffHeader();
    static std::shared_ptr<Formats::IffFile> CreateSpecIff(const std::string& specSource);
    static void ApplyDialogImageMetadata(SimulationDialogRecord& created, SimulationWorld& world, XObject* me,
                                         StackFrame& frame, XObject* stackIcon, int iconMode, std::uint8_t iconOperand,
                                         const std::optional<std::string>& neighborSpec);
    static bool TryParseUshortSpec(const std::string& text, std::uint16_t& value);
    static bool TryParseUintSpec(const std::string& text, std::uint32_t& value);
    static std::optional<std::string> NonEmptyOrNull(const std::optional<std::string>& value);
    static std::string DefaultDialogButton(SimulationWorld& world, XObject* me, StackFrame& frame, int zeroBasedIndex,
                                           const std::string& fallback);
    static std::optional<std::string> ReadDialogString(StackFrame& frame, SimulationWorld& world, XObject* icon,
                                                       XObject* me, std::uint8_t oneBasedIndex,
                                                       AutoIconToken& autoToken);
    static void TrackAutoIconTokens(const std::string& text, SimulationWorld& world, XObject* me, StackFrame& frame,
                                    AutoIconToken& autoToken);
    static PrimitiveResult ShowDialog(ISimulationHost* host, SimulationWorld& world, XObject* me, std::uint8_t style);
    static void QueueLotScreenDialog(const TreeContext& context, std::uint8_t kind, XObject* customIcon = nullptr);
    static bool IsLotScreenDialogPending(SimulationWorld& world, std::uint8_t kind);
    static PrimitiveResult TakeOrReserve(const TreeContext& context, DialogWords& words, int offset, std::uint8_t kind);
    static PrimitiveResult Holder(const TreeContext& context, DialogWords& words, int holderOffset, int savedOffset,
                                  std::uint8_t kind);
    static PrimitiveResult StackObjectHolder(const TreeContext& context, DialogWords& words);
    static PrimitiveResult NeighborIdExchange(const TreeContext& context, DialogWords& words);
};

}  // namespace SimsEngine::Simulation
