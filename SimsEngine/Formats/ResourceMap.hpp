#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::Formats {

struct ResourceMapEntry {
    std::uint16_t Id = 0;
    std::uint16_t Flags = 0;
    int Offset = 0;
    std::string Label;
};

struct ResourceMapGroup {
    ResourceType Type;
    std::vector<ResourceMapEntry> Entries;
};

namespace ResourceMap {

struct IndexEntry {
    ResourceType Type;
    std::uint16_t Id = 0;
    std::uint16_t Flags = 0;
    std::string Label;
    int Offset = 0;
};

std::vector<ResourceMapGroup> Read(const IffChunk& chunk);
Base::Bytes Write(const std::vector<IndexEntry>& chunks);

}  // namespace ResourceMap
}  // namespace SimsEngine::Formats
