#include "SimsEngine/Formats/Behavior.hpp"

#include <algorithm>
#include <cstdio>

#include "Base/BinaryPrimitives.hpp"

namespace SimsEngine::Formats {

namespace BinaryPrimitives = Base::BinaryPrimitives;

Bhav::Bhav(std::uint16_t signature, std::uint8_t type, std::uint8_t arguments, std::uint8_t locals,
           std::uint32_t version, std::vector<BhavInstruction> instructions, int trailing)
    : signature_(signature),
      type_(type),
      storedArgumentCount_(arguments),
      storedLocalCount_(locals),
      treeVersion_(version),
      instructions_(std::move(instructions)),
      trailingBytes_(trailing) {}

std::uint8_t Bhav::ArgumentCount() const {
    if (signature_ < 0x8001) return 4;
    if (signature_ == 0x8001) return std::min<std::uint8_t>(storedArgumentCount_, 4);
    return storedArgumentCount_;
}

std::uint8_t Bhav::LocalCount() const {
    if (signature_ < 0x8001) return 0;
    if (signature_ == 0x8001) return std::min<std::uint8_t>(storedLocalCount_, 4);
    return storedLocalCount_;
}

Bhav Bhav::Read(const IffFile& file, const IffChunk& chunk) {
    auto reader = file.Reader(chunk);
    const auto signature = reader.U16();
    std::uint8_t type, arguments, locals;
    std::uint32_t version;
    int count;
    if (signature == 0x8003) {
        type = reader.U8();
        arguments = reader.U8();
        locals = reader.U8();
        version = reader.U32();
        auto stored = reader.U32();
        if (stored > 0x7FFF || std::int64_t{stored} * 12 > reader.Remaining()) {
            // TSO/Simitone 0x8003 BHAV variants store count big-endian or as a 16-byte header with LE count at offset 12.
            const auto bigEndianCount = BinaryPrimitives::ReverseEndianness(stored);
            const auto data = chunk.Data();
            if (bigEndianCount <= 0x7FFF && std::int64_t{bigEndianCount} * 12 <= reader.Remaining()) {
                stored = bigEndianCount;
            } else if (data.Length() >= 16) {
                const auto countAt12 = BinaryPrimitives::ReadUInt32LittleEndian(data.Span().subspan(12, 4));
                if (countAt12 <= 0x7FFF &&
                    16 + std::int64_t{countAt12} * 12 <= static_cast<std::int64_t>(data.Length())) {
                    reader.Bytes(3);
                    stored = countAt12;
                }
            }
        }
        if (stored > 0x7FFF)
            throw reader.Error("instruction count " + std::to_string(stored) + " is above the 32767 the game indexes");
        count = static_cast<int>(stored);
    } else if (signature >= 0x8000 && signature <= 0x8002) {
        count = reader.S16();
        if (count < 0) throw reader.Error("negative instruction count " + std::to_string(count));
        type = reader.U8();
        arguments = reader.U8();
        locals = reader.U8();
        reader.U8();
        version = reader.U32();
    } else {
        char text[8];
        std::snprintf(text, sizeof text, "%04x", signature);
        throw reader.Error(std::string("unknown BHAV signature 0x") + text);
    }
    if (std::int64_t{count} * 12 > reader.Remaining())
        throw reader.Error(std::to_string(count) + " instructions need " + std::to_string(count * 12) + " bytes, " +
                           std::to_string(reader.Remaining()) + " left");
    std::vector<BhavInstruction> instructions(count);
    for (auto& instruction : instructions) {
        const auto opcode = reader.U16();
        instruction.TrueTarget = reader.U8();
        instruction.FalseTarget = reader.U8();
        const auto operand = reader.Bytes(8);
        std::copy(operand.begin(), operand.end(), instruction.Operand.begin());
        instruction.Opcode = static_cast<std::uint16_t>(opcode & 0x7fff);
        instruction.Breakpoint = (opcode & 0x8000) != 0;
    }
    const int trailing = reader.Remaining();
    return Bhav(signature, type, arguments, locals, version, std::move(instructions), trailing);
}

Bcon Bcon::Read(const IffFile& file, const IffChunk& chunk) {
    auto reader = file.Reader(chunk);
    const auto count = reader.U8();
    const auto flags = reader.U8();
    std::vector<std::int16_t> values(count);
    for (auto& value : values) value = reader.S16();
    return Bcon{(flags & 0x80) != 0, std::move(values)};
}

}  // namespace SimsEngine::Formats
