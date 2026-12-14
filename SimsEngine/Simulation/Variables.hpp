#pragma once

#include "SimsEngine/Simulation/Names.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::Simulation {

struct TreeContext {
    SimulationWorld* World = nullptr;
    XObject* Me = nullptr;
    StackFrame* Frame = nullptr;
    TreeStack* Stack = nullptr;
    XObject* StackObject() const;
};

// A value read from the simulation, optionally a reference into a short or float array element.
// The referenced vector must not be resized while the Variable is in use.
class Variable {
public:
    Variable() = default;

    std::int16_t Value() const { return value_; }

    static Variable ReadOnly(std::int16_t value) { return Variable(value, nullptr, nullptr); }
    static Variable Of(std::int16_t& cell, bool reference) {
        return Variable(cell, reference ? &cell : nullptr, nullptr);
    }
    static Variable Of(std::vector<std::int16_t>& values, int index, bool reference) {
        return Of(values.at(static_cast<std::size_t>(index)), reference);
    }
    static Variable OfFloat(float& cell, bool reference) {
        return Variable(Truncate(cell), nullptr, reference ? &cell : nullptr);
    }
    static Variable OfFloat(std::vector<float>& values, int index, bool reference) {
        return OfFloat(values.at(static_cast<std::size_t>(index)), reference);
    }

    bool IsShort() const { return shorts_ != nullptr; }
    bool IsFloat() const { return floats_ != nullptr; }

    std::int16_t Short() const { return *shorts_; }
    void SetShort(std::int16_t value) const { *shorts_ = value; }
    float Float() const { return *floats_; }
    void SetFloat(float value) const { *floats_ = value; }

    static std::int16_t Truncate(double value);

private:
    Variable(std::int16_t value, std::int16_t* shorts, float* floats)
        : shorts_(shorts), floats_(floats), value_(value) {}
    std::int16_t* shorts_ = nullptr;
    float* floats_ = nullptr;
    std::int16_t value_ = 0;
};

struct ConstantReference {
    std::uint16_t Bcon = 0;
    int Index = 0;
};

class Variables {
public:
    static std::int16_t Get(const TreeContext& context, DataOwner owner, std::int16_t data) {
        return Access(context, owner, data, false).Value();
    }
    static Variable Reference(const TreeContext& context, DataOwner owner, std::int16_t data) {
        return Access(context, owner, data, true);
    }
    static void Set(const TreeContext& context, DataOwner owner, std::int16_t data, std::int16_t value);
    static std::optional<ConstantReference> DecodeConstant(std::int16_t data);

private:
    static constexpr int DefinitionTypeField = 9;
    static constexpr std::int16_t OutsideRoom = -5;
    static SimulationException Error(SimulationError error) { return SimulationException(error); }
    static XPerson* Person(XObject* item);
    static Variable Element(std::vector<std::int16_t>& values, int index, bool reference, SimulationError error);
    static Variable Slot(XObject* item, std::int16_t data);
    static std::int16_t Temporary(XObject* me, std::int16_t data,
                                  SimulationError error = SimulationError::TemporaryReferenceOutOfRange);
    static Variable Access(const TreeContext& context, DataOwner owner, std::int16_t data, bool reference);
    static void LockoutCountRead(const TreeContext& context, XObject* item);
    static Variable CheckTreeAd(SimulationWorld& world, std::int16_t data, int field, bool reference);
    static std::int16_t Room(SimulationWorld& world, std::int16_t room, std::int16_t field);
    static std::int16_t Constant(SimulationWorld& world, StackFrame& frame, std::int16_t data);
};

}  // namespace SimsEngine::Simulation
