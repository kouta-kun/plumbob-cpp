#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "SimsEngine/Formats/InteractionTable.hpp"

namespace SimsEngine::Content {

class ObjectRegistry;

struct MotiveOverride {
    std::optional<std::int16_t> DeltaAdjustment;
    std::optional<std::int16_t> AdKind;
    std::optional<std::int16_t> ActiveFlag;
};

struct InteractionOverride {
    std::optional<std::uint32_t> AttenuationCode;
    std::optional<float> AttenuationValue;
    std::map<int, MotiveOverride> Motives;
};

struct GuidTuningOverrideGroup {
    std::uint32_t Guid = 0;
    std::map<int, InteractionOverride> Interactions;

    explicit GuidTuningOverrideGroup(std::uint32_t guid) : Guid(guid) {}
    Formats::InteractionTable Apply(const Formats::InteractionTable& table) const;
};

class TuningOverrideImporter {
public:
    using Rows = std::vector<std::vector<std::string>>;

    static int Version();
    static void ClearGuidOverrides();
    static void SetGuidOverride(std::uint32_t guid, std::shared_ptr<const GuidTuningOverrideGroup> group);
    static std::shared_ptr<const GuidTuningOverrideGroup> GetGuidOverrides(std::uint32_t guid);
    static Formats::InteractionTable ApplyGuidOverrides(std::uint32_t guid, const Formats::InteractionTable& table);
    static int GetGameAttFromDBAtt(const std::string& attenuation);
    static int GetGameAdFromDBImpact(int impact);
    static int MapMotiveCode(int code);
    static std::vector<std::string> Apply(const std::string& gameRoot, const ObjectRegistry& registry);
    static std::vector<std::string> ApplyText(const std::string& text, const ObjectRegistry& registry,
                                              const std::optional<std::string>& gameData = std::nullopt);

private:
    static int ParseGuidGroup(const Rows& rows, int headerRowIndex, const ObjectRegistry& registry,
                              std::vector<std::string>& issues);
    static Rows ParseRows(const std::string& text);
    static int SkipGroup(const Rows& rows, int rowIndex);
    static const std::string& Cell(const std::vector<std::string>& row, int column);
    static bool TryParseDecimalPrefix(const std::string& value, int& number);
    static std::shared_ptr<const Formats::IffFile> FindObjectFile(const ObjectRegistry& registry,
                                                                  const std::string& gameData, const std::string& key);
    static std::string NormalizePath(std::string path);
};

}  // namespace SimsEngine::Content
