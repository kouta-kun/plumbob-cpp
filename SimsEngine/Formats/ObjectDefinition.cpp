#include "SimsEngine/Formats/ObjectDefinition.hpp"

#include <cstring>

namespace SimsEngine::Formats {

namespace {
constexpr int DefaultActionFunctionFields[] = {
    43, 5,  47, 52, 60, 21, 62, 50, 78, 44, 74, 48, 45, 53, 55,
    17, 6,  12, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 59, 80,
};
}

Objd Objd::Read(const IffFile& file, const IffChunk& chunk) {
    auto reader = file.Reader(chunk);
    std::vector<std::uint16_t> fields(reader.Length() / 2);
    for (auto& field : fields) field = reader.U16();
    if (fields.size() < 16)
        throw reader.Error(std::to_string(fields.size()) + " fields cannot hold the GUID (fields 14 and 15)");
    return Objd(std::move(fields));
}

std::vector<std::uint16_t> Objf::DefaultActionFunctions(const Objd& definition) {
    std::vector<std::uint16_t> actions;
    for (const int field : DefaultActionFunctionFields)
        actions.push_back(static_cast<int>(definition.Fields().size()) > field ? definition.Fields()[field] : 0);
    return actions;
}

std::vector<Objf::Function> Objf::FunctionEntries(const IffFile& file, const IffChunk& objdChunk,
                                                  const Objd& definition) {
    if (const auto* chunk = file.Find(ResourceType::Objf, objdChunk.Id)) return Read(file, *chunk).Functions;
    std::vector<Function> entries;
    for (const auto action : DefaultActionFunctions(definition)) entries.emplace_back(0, action);
    return entries;
}

std::vector<std::uint16_t> Objf::ActionFunctions(const IffFile& file, const IffChunk& objdChunk,
                                                 const Objd& definition) {
    std::vector<std::uint16_t> actions;
    for (const auto& entry : FunctionEntries(file, objdChunk, definition)) actions.push_back(entry.second);
    return actions;
}

Objf Objf::Read(const IffFile& file, const IffChunk& chunk) {
    auto reader = file.Reader(chunk);
    reader.U32();
    reader.U32();
    if (std::memcmp(reader.Bytes(4).data(), "fJBO", 4) != 0) throw reader.Error("missing the fJBO tag");
    const auto count = reader.U32();
    if (count > static_cast<std::uint32_t>(reader.Remaining()) / 4)
        throw reader.Error(std::to_string(count) + " functions do not fit the chunk");
    std::vector<Function> functions(count);
    for (auto& function : functions) {
        function.first = reader.U16();
        function.second = reader.U16();
    }
    return Objf{std::move(functions)};
}

Glob Glob::Read(const IffFile& file, const IffChunk& chunk) {
    auto reader = file.Reader(chunk);
    const auto memory = chunk.Data();
    const auto data = memory.Span();
    return Glob{!data.empty() && data.back() == 0 ? reader.CString() : reader.PascalString()};
}

}  // namespace SimsEngine::Formats
