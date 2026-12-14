#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "Base/Memory.hpp"
#include "SimsEngine/Formats/FarArchive.hpp"
#include "SimsEngine/Formats/ResourceReader.hpp"

namespace SimsEngine::Formats {

struct ResourceType {
    std::uint32_t Code = 0;

    static constexpr ResourceType Parse(std::string_view text) {
        if (text.size() != 4) throw Base::ArgumentException("A resource type has four characters");
        std::uint32_t code = 0;
        for (const char c : text) code = code << 8 | static_cast<std::uint8_t>(c);
        return ResourceType{code};
    }
    std::string ToString() const;
    friend bool operator==(const ResourceType&, const ResourceType&) = default;

    static const ResourceType Bhav, Bcon, Str, Ctss, Ttas, Objd, Objf, Glob, Ttab, Slot, Tprp, Trcn, Rsmp, Spr1, Spr2,
        Bmp, Palt, Dgrp, Fcns, Fwav, NativeLifecycleCapability;
};

inline constexpr ResourceType ResourceType::Bhav = ResourceType::Parse("BHAV");
inline constexpr ResourceType ResourceType::Bcon = ResourceType::Parse("BCON");
inline constexpr ResourceType ResourceType::Str = ResourceType::Parse("STR#");
inline constexpr ResourceType ResourceType::Ctss = ResourceType::Parse("CTSS");
inline constexpr ResourceType ResourceType::Ttas = ResourceType::Parse("TTAs");
inline constexpr ResourceType ResourceType::Objd = ResourceType::Parse("OBJD");
inline constexpr ResourceType ResourceType::Objf = ResourceType::Parse("OBJf");
inline constexpr ResourceType ResourceType::Glob = ResourceType::Parse("GLOB");
inline constexpr ResourceType ResourceType::Ttab = ResourceType::Parse("TTAB");
inline constexpr ResourceType ResourceType::Slot = ResourceType::Parse("SLOT");
inline constexpr ResourceType ResourceType::Tprp = ResourceType::Parse("TPRP");
inline constexpr ResourceType ResourceType::Trcn = ResourceType::Parse("TRCN");
inline constexpr ResourceType ResourceType::Rsmp = ResourceType::Parse("rsmp");
inline constexpr ResourceType ResourceType::Spr1 = ResourceType::Parse("SPR#");
inline constexpr ResourceType ResourceType::Spr2 = ResourceType::Parse("SPR2");
inline constexpr ResourceType ResourceType::Bmp = ResourceType::Parse("BMP_");
inline constexpr ResourceType ResourceType::Palt = ResourceType::Parse("PALT");
inline constexpr ResourceType ResourceType::Dgrp = ResourceType::Parse("DGRP");
inline constexpr ResourceType ResourceType::Fcns = ResourceType::Parse("FCNS");
inline constexpr ResourceType ResourceType::Fwav = ResourceType::Parse("FWAV");
inline constexpr ResourceType ResourceType::NativeLifecycleCapability = ResourceType::Parse("NLCF");

class IffChunk {
public:
    IffChunk(ResourceType type, std::uint16_t id, std::uint16_t flags, std::string label, int offset,
             Base::ReadOnlyMemory data);
    IffChunk(ResourceType type, std::uint16_t id, std::uint16_t flags, std::string label, int offset,
             std::shared_ptr<const FarArchive> lazyArchive, int lazyOffset, int lazyLength);
    IffChunk(ResourceType type, std::uint16_t id, std::uint16_t flags, std::string label, int offset,
             std::string lazyFilePath, int lazyOffset, int lazyLength);

    ResourceType Type;
    std::uint16_t Id = 0;
    std::uint16_t Flags = 0;
    std::string Label;
    int Offset = 0;

    Base::ReadOnlyMemory Data() const;
    void SetData(Base::ReadOnlyMemory value);  // `with { Data = value }`

    // What another format parsed from this chunk (a ConditionalWeakTable keyed by the chunk in the C#).
    // Guard it with the parser's own lock.
    mutable std::shared_ptr<void> Parsed;

    friend bool operator==(const IffChunk& a, const IffChunk& b);
    std::string ToString() const;

private:
    Base::ReadOnlyMemory data_;
    std::shared_ptr<const FarArchive> lazyArchive_;
    std::optional<std::string> lazyFilePath_;
    int lazyOffset_ = 0;
    int lazyLength_ = 0;
    mutable std::weak_ptr<const Base::Bytes> weakData_;
};

class IffFile {
public:
    static constexpr int HeaderSize = 64;
    static constexpr int ChunkHeaderSize = 76;

    IffFile(Base::ReadOnlyMemory data, std::string source);

    static IffFile FromFarEntry(std::shared_ptr<const FarArchive> archive, const FarArchive::Entry& entry,
                                const std::string& source);
    static IffFile OpenLazyReadOnly(const std::string& path);
    static Base::Bytes ReadFileSliceBytes(const std::string& fullPath, int offset, int length);
    static IffFile Open(const std::string& path);

    const std::string& Source() const { return source_; }
    Base::ReadOnlyMemory Bytes() const;
    const std::vector<IffChunk>& Chunks() const { return chunks_; }

    std::vector<const IffChunk*> OfType(ResourceType type) const;
    const IffChunk* Find(ResourceType type, std::uint16_t id) const;
    ResourceReader Reader(const IffChunk& chunk) const;

    IffFile WithChunkDataResized(ResourceType type, std::uint16_t id, Base::ReadOnlyMemory replacement) const;
    IffFile WithAddedChunk(ResourceType type, std::uint16_t id, Base::ReadOnlyMemory data, std::uint16_t flags = 0,
                           const std::string& label = "") const;
    IffFile WithAddedOrReplacedChunk(ResourceType type, std::uint16_t id, Base::ReadOnlyMemory data,
                                     std::uint16_t flags = 0, const std::string& label = "") const;
    IffFile WithoutChunk(ResourceType type, std::uint16_t id) const;
    IffFile WithChunkData(ResourceType type, std::uint16_t id, Base::ByteSpan replacement) const;

    // BehaviorScope's ConditionalWeakTables: decoded trees, constants and tuning overrides.
    mutable std::shared_ptr<void> BehaviorCache;

private:
    static constexpr int LazyChunkThresholdBytes = 4096;
    static constexpr int LazyDiskFileThresholdBytes = 16384;

    IffFile(std::string source, std::vector<IffChunk> chunks);

    static std::vector<IffChunk> ParseChunks(Base::ByteSpan span, const Base::ReadOnlyMemory& backingMemory,
                                             const std::shared_ptr<const FarArchive>& lazyArchive,
                                             const std::optional<std::string>& lazyFilePath, int archiveEntryOffset,
                                             const std::string& source);
    static bool ShouldKeepLazy(ResourceType type, int bodyLength);
    IffFile Rebuild(const std::vector<IffChunk>& chunks) const;
    void BuildIndex();

    std::shared_ptr<const FarArchive> lazyArchive_;
    std::optional<FarArchive::Entry> lazyEntry_;
    std::optional<std::string> lazyFilePath_;
    int lazyFileLength_ = 0;
    mutable Base::ReadOnlyMemory bytes_;
    std::string source_;
    std::vector<IffChunk> chunks_;
    std::unordered_map<std::uint64_t, std::size_t> chunksByTypeAndId_;
};

}  // namespace SimsEngine::Formats
