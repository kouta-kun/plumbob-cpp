#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::Formats {

class TreeParameterNames {
public:
    static TreeParameterNames Read(const IffFile& file, const IffChunk& chunk);

    int Version() const { return version_; }
    const std::vector<std::string>& ParameterNames() const { return parameterNames_; }
    const std::vector<std::string>& LocalNames() const { return localNames_; }
    bool Flag() const { return flag_; }
    const std::vector<std::uint8_t>& ParameterFlags() const { return parameterFlags_; }
    std::uint32_t Value1fc() const { return value1fc_; }
    std::uint32_t Value08() const { return value08_; }
    bool ReadBySimsExe() const { return version_ < 5; }

private:
    TreeParameterNames() = default;

    int version_ = 0;
    std::vector<std::string> parameterNames_;
    std::vector<std::string> localNames_;
    bool flag_ = false;
    std::vector<std::uint8_t> parameterFlags_;
    std::uint32_t value1fc_ = 0;
    std::uint32_t value08_ = 0;
};

struct ConstantLabel {
    std::uint32_t Flags = 0;
    std::uint32_t Value = 0;
    std::string Label;
    std::string Comment;
    bool RangeEnabled = false;
    std::int16_t Low = 0;
    std::int16_t High = 0;
    friend bool operator==(const ConstantLabel&, const ConstantLabel&) = default;
};

class ConstantLabels {
public:
    static ConstantLabels Read(const IffFile& file, const IffChunk& chunk);

    int Version() const { return version_; }
    const std::vector<ConstantLabel>& Entries() const { return entries_; }
    bool ReadBySimsExe() const { return version_ < 2; }

private:
    ConstantLabels(int version, std::vector<ConstantLabel> entries) : version_(version), entries_(std::move(entries)) {}

    int version_;
    std::vector<ConstantLabel> entries_;
};

}  // namespace SimsEngine::Formats
