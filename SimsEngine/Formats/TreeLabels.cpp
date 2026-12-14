#include "SimsEngine/Formats/TreeLabels.hpp"

#include <cstring>

namespace SimsEngine::Formats {

TreeParameterNames TreeParameterNames::Read(const IffFile& file, const IffChunk& chunk) {
    auto reader = file.Reader(chunk);
    reader.U32();
    const auto version = reader.S32();
    const auto tag = reader.Bytes(4);
    if (version < 5 && std::memcmp(tag.data(), "PRPT", 4) != 0) throw reader.Error("missing the PRPT tag");
    const auto parameterCount = reader.S32();
    const auto localCount = reader.S32();
    if (parameterCount < 0 || localCount < 0 || parameterCount + localCount > reader.Remaining())
        throw reader.Error(std::to_string(parameterCount) + " parameter and " + std::to_string(localCount) +
                           " local names do not fit the chunk");
    const bool online = version >= 5;
    const auto name = [&] { return online ? reader.VariableLengthString() : reader.EvenPaddedString(); };
    TreeParameterNames result;
    result.version_ = version;
    for (int index = 0; index < parameterCount; index++) result.parameterNames_.push_back(name());
    for (int index = 0; index < localCount; index++) result.localNames_.push_back(name());
    result.flag_ = version >= 1 && (online ? reader.U8() : reader.U32()) != 0;
    if (version >= 2) {
        const auto flags = reader.Bytes(parameterCount);
        result.parameterFlags_.assign(flags.begin(), flags.end());
    } else {
        result.parameterFlags_.assign(parameterCount, 1);
    }
    result.value1fc_ = version >= 3 ? reader.U32() : 0;
    result.value08_ = version >= 4 ? reader.U32() : 0;
    return result;
}

ConstantLabels ConstantLabels::Read(const IffFile& file, const IffChunk& chunk) {
    auto reader = file.Reader(chunk);
    reader.U32();
    const auto version = reader.S32();
    if (std::memcmp(reader.Bytes(4).data(), "NCRT", 4) != 0) throw reader.Error("missing the NCRT tag");
    const auto count = reader.S32();
    if (count < 0 || count > reader.Remaining() / 10) throw reader.Error(std::to_string(count) + " labels do not fit the chunk");
    const bool online = version >= 2;
    std::vector<ConstantLabel> entries(count);
    for (auto& entry : entries) {
        entry.Flags = reader.U32();
        entry.Value = reader.U32();
        entry.Label = online ? reader.VariableLengthString() : reader.EvenPaddedString();
        entry.Comment = online ? reader.VariableLengthString() : reader.EvenPaddedString();
        entry.RangeEnabled = false;
        entry.Low = 0;
        entry.High = 100;
        if (version >= 1) {
            entry.RangeEnabled = reader.U8() != 0;
            entry.Low = reader.S16();
            entry.High = reader.S16();
        }
    }
    return ConstantLabels(version, std::move(entries));
}

}  // namespace SimsEngine::Formats
