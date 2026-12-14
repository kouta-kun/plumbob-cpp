#include "ChunkBuilder.hpp"

#include <algorithm>
#include <bit>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Text.hpp"

namespace SimsEngine::Tests {

namespace BinaryPrimitives = Base::BinaryPrimitives;
using Formats::IffFile;

ChunkBuilder& ChunkBuilder::F32(float value) { return Little(std::bit_cast<std::uint32_t>(value), 4); }

ChunkBuilder& ChunkBuilder::CString(const std::string& text) {
    return Raw(Base::Encoding::Latin1().GetBytes(text + '\0'));
}

ChunkBuilder& ChunkBuilder::EvenString(const std::string& text, std::uint8_t pad) {
    CString(text);
    if ((bytes_.size() & 1) != 0) bytes_.push_back(pad);
    return *this;
}

ChunkBuilder& ChunkBuilder::VarString(const std::string& text) {
    const auto bytes = Base::Encoding::UTF8().GetBytes(text);
    auto length = bytes.size();
    do {
        const auto part = static_cast<std::uint8_t>(length & 0x7f);
        length >>= 7;
        bytes_.push_back(length > 0 ? static_cast<std::uint8_t>(part | 0x80) : part);
    } while (length > 0);
    return Raw(bytes);
}

ChunkBuilder::Loaded ChunkBuilder::InFile(const std::string& type, std::uint16_t id) const {
    return {std::make_shared<IffFile>(FileBytes(type, id), "test.iff")};
}

Base::Bytes ChunkBuilder::File(const std::vector<Chunk>& chunks) {
    std::size_t total = IffFile::HeaderSize;
    for (const auto& chunk : chunks) total += IffFile::ChunkHeaderSize + chunk.Body.size();
    Base::Bytes file(total);
    const std::string banner("IFF FILE 2.5:TYPE FOLLOWED BY SIZE\0 JAMIE DOORNBOS & MAXIS 1", 61);
    std::copy(banner.begin(), banner.end(), file.begin());
    std::size_t at = IffFile::HeaderSize;
    for (const auto& [type, id, body] : chunks) {
        const auto header = std::span(file).subspan(at);
        BinaryPrimitives::WriteUInt32BigEndian(header, Formats::ResourceType::Parse(type).Code);
        BinaryPrimitives::WriteUInt32BigEndian(header.subspan(4),
                                               static_cast<std::uint32_t>(IffFile::ChunkHeaderSize + body.size()));
        BinaryPrimitives::WriteUInt16BigEndian(header.subspan(8), id);
        std::copy(body.begin(), body.end(), header.begin() + IffFile::ChunkHeaderSize);
        at += IffFile::ChunkHeaderSize + body.size();
    }
    return file;
}

}  // namespace SimsEngine::Tests
