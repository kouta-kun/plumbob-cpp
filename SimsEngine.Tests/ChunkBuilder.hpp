#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::Tests {

class ChunkBuilder {
public:
    struct Chunk {
        std::string Type;
        std::uint16_t Id;
        Base::Bytes Body;
    };
    struct Loaded {
        std::shared_ptr<Formats::IffFile> File;
        const Formats::IffChunk& Chunk() const { return File->Chunks().at(0); }
    };

    int Length() const { return static_cast<int>(bytes_.size()); }

    ChunkBuilder& U8(std::uint8_t value) { bytes_.push_back(value); return *this; }
    ChunkBuilder& S16(std::int16_t value) { return Little(static_cast<std::uint16_t>(value), 2); }
    ChunkBuilder& U16(std::uint16_t value) { return Little(value, 2); }
    ChunkBuilder& S32(std::int32_t value) { return Little(static_cast<std::uint32_t>(value), 4); }
    ChunkBuilder& U32(std::uint32_t value) { return Little(value, 4); }
    ChunkBuilder& F32(float value);
    ChunkBuilder& Tag(const std::string& tag) { return Raw(Base::Bytes(tag.begin(), tag.end())); }
    ChunkBuilder& CString(const std::string& text);
    ChunkBuilder& EvenString(const std::string& text, std::uint8_t pad = 0xA3);
    ChunkBuilder& VarString(const std::string& text);
    ChunkBuilder& Raw(const Base::Bytes& bytes) {
        bytes_.insert(bytes_.end(), bytes.begin(), bytes.end());
        return *this;
    }

    Base::Bytes ToArray() const { return bytes_; }

    Loaded InFile(const std::string& type, std::uint16_t id = 4096) const;
    Base::Bytes FileBytes(const std::string& type, std::uint16_t id = 4096) const { return File({{type, id, ToArray()}}); }
    static Base::Bytes File(const std::vector<Chunk>& chunks);

private:
    ChunkBuilder& Little(std::uint32_t value, int count) {
        for (int i = 0; i < count; i++) bytes_.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
        return *this;
    }
    Base::Bytes bytes_;
};

}  // namespace SimsEngine::Tests
