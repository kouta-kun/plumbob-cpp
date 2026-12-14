#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::Simulation {

class InteractionBehaviorAction {
public:
    static constexpr int Size = 0x98;
    InteractionBehaviorAction(std::string first, std::string second);
    std::string First;
    std::string Second;
};

class InteractionBehaviorActionList {
public:
    explicit InteractionBehaviorActionList(std::vector<std::shared_ptr<const InteractionBehaviorAction>> entries)
        : Entries(std::move(entries)) {}
    std::vector<std::shared_ptr<const InteractionBehaviorAction>> Entries;
    int FindIndex(const std::string& first, const std::string& second) const;

private:
    static bool AsciiEqualsIgnoreCase(const std::string& left, const std::string& right);
};

struct InteractionBehaviorActionQuery {
    std::string First;
    std::string Second;
    friend bool operator==(const InteractionBehaviorActionQuery&, const InteractionBehaviorActionQuery&) = default;
};

class InteractionBehaviorActionQueryBuilder {
public:
    static InteractionBehaviorActionQuery Build(const std::optional<std::string>& source, bool afterSemicolon = false);
    static InteractionBehaviorActionQuery BuildBodyStringQuery(const std::optional<std::string>& source,
                                                               bool afterSemicolon = false);
    static int FindMatchingIndex(const InteractionBehaviorActionList& list, const std::optional<std::string>& source,
                                 bool afterSemicolon = false);
    static std::string BuildSelectedActionUpdate(const std::string& action);
    static std::string BuildSelectedActionUpdate(const InteractionBehaviorAction& action);

private:
    static constexpr int TemporaryCapacity = 0x100;
    static constexpr int OutputCapacity = 0x40;
    static std::string CStringPrefix(const std::string& value);
    static std::string Truncate(const std::string& value, int maximumLength);
    static std::string AsciiLower(const std::string& value);
};

struct InteractionBehaviorActionGroup {
    int ListIndex = 0;
    int QueryId = 0;
    static bool TryGet(int mode, InteractionBehaviorActionGroup& group);
};

class InteractionBehaviorRuntimeContext {
public:
    static constexpr int Size = 0x6c;  // InteractionBehaviorScope::RuntimeContextSize
    explicit InteractionBehaviorRuntimeContext(std::int8_t mode = 0);
    int Offset04 = 0;
    Base::Bytes ClearedRange14;
    std::int16_t Offset54 = 0;
    int Offset58 = 0;
    std::uint8_t Offset5C = 0;
    std::int8_t Offset5D = 0;
    int StringCount(std::int8_t mode = -1) const {
        return mode == -1 || mode == Offset5D ? static_cast<int>(strings_.size()) : 0;
    }
    std::optional<std::string> StringAt(int index, std::int8_t mode = -1) const;
    void SetString(int index, const std::optional<std::string>& value);
    void ClearStrings() { strings_.clear(); }

private:
    std::vector<std::string> strings_;
};

class InteractionBehaviorScope {
public:
    static constexpr int Size = 0x98;
    static constexpr int RuntimeContextSize = 0x6c;
    static constexpr int ActionArrayCount = 6;

private:
    InteractionBehaviorScope();

public:
    std::shared_ptr<Simulation::TypeRecord> TypeRecord;
    int Mode = 0;
    InteractionBehaviorRuntimeContext* QueryContext = nullptr;
    InteractionBehaviorRuntimeContext RuntimeContext;
    std::shared_ptr<const InteractionBehaviorActionList> ActionList(int index) const;
    void SetActionList(int index, std::shared_ptr<const InteractionBehaviorActionList> list);
    void Close();
    static std::shared_ptr<InteractionBehaviorScope> Initialize();

private:
    std::array<std::shared_ptr<const InteractionBehaviorActionList>, ActionArrayCount> actionLists_;
};

}  // namespace SimsEngine::Simulation
