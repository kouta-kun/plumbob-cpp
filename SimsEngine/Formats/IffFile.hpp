#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Base/IndexStream.hpp"
#include "Base/Memory.hpp"
#include "Base/StringPool.hpp"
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

// Where chunk bodies are: a buffer, a FAR archive or a file on disk. The chunks of one file share one (and each copy of a
// chunk holds it too), so a chunk carries one pointer for it.
class ChunkOrigin {
public:
    ChunkOrigin() = default;
    ChunkOrigin(std::shared_ptr<const void> owner, const std::string* filePath)
        : block_(owner || filePath ? new Block{std::move(owner), filePath} : nullptr) {}
    ChunkOrigin(const ChunkOrigin& other) noexcept : block_(other.block_) {
        if (block_) block_->references.fetch_add(1, std::memory_order_relaxed);
    }
    ChunkOrigin(ChunkOrigin&& other) noexcept : block_(std::exchange(other.block_, nullptr)) {}
    ChunkOrigin& operator=(ChunkOrigin other) noexcept {
        std::swap(block_, other.block_);
        return *this;
    }
    ~ChunkOrigin() {
        if (block_ && block_->references.fetch_sub(1, std::memory_order_acq_rel) == 1) delete block_;
    }

    const void* Owner() const { return block_ ? block_->owner.get() : nullptr; }  // the Bytes or the FarArchive
    std::shared_ptr<const void> SharedOwner() const { return block_ ? block_->owner : nullptr; }
    const std::string* FilePath() const { return block_ ? block_->filePath : nullptr; }

private:
    struct Block {
        std::shared_ptr<const void> owner;
        const std::string* filePath;
        std::atomic<std::uint32_t> references{1};
    };
    Block* block_ = nullptr;
};

// 48 bytes (32 with 32-bit pointers), and there is one for every chunk of every object file. The label is pooled; what
// another format parsed and the weak cache of lazily read bytes live in a side record (`extra_`) that exists only for
// chunks somebody opened.
class IffChunk {
    friend class IffFile;

public:
    IffChunk(ResourceType type, std::uint16_t id, std::uint16_t flags, std::string label, int offset,
             Base::ReadOnlyMemory data);
    IffChunk(const IffChunk& other);
    IffChunk(IffChunk&&) noexcept = default;
    IffChunk& operator=(const IffChunk& other);
    IffChunk& operator=(IffChunk&&) noexcept = default;
    ~IffChunk() = default;

    ResourceType Type;
    std::uint16_t Id = 0;
    std::uint16_t Flags = 0;
    int Offset = 0;

private:
    enum class Source : std::uint8_t { Memory, Archive, File };
    // Archive: the FarArchive is the origin's owner. File: the origin has the pooled path.
    IffChunk(ResourceType type, std::uint16_t id, std::uint16_t flags, std::string label, int offset, Source source,
             ChunkOrigin origin, int start, int length);
    int start_ = 0;  // Memory: start in the owner; Archive/File: offset of the body
    std::uint32_t length_ : 29 = 0;
    std::uint32_t source_ : 2 = 0;  // a Source
    // Read on demand but then held as long as the chunk (the small chunks of a FAR archive): callers take
    // `chunk.Data().Span()` of a temporary, so those bytes must not go when the temporary does.
    std::uint32_t keep_ : 1 = 0;

public:
    Base::Interned Label;

    Base::ReadOnlyMemory Data() const;
    // Whether part of the body can be read on its own: it is in an archive and not held.
    bool ReadsInPieces() const { return GetSource() == Source::Archive; }
    Base::ReadOnlyMemory Piece(int offset, int length) const;  // only for such a chunk; within BodyLength()
    bool OwnsBytes() const { return GetSource() == Source::Memory; }  // diagnostics: the body is held in memory, not read on demand
    int BodyLength() const { return static_cast<int>(length_); }
    void SetData(Base::ReadOnlyMemory value);  // `with { Data = value }`

    // What another format parsed from this chunk (a ConditionalWeakTable keyed by the chunk in the C#).
    // Guard it with the parser's own lock.
    std::shared_ptr<void>& Parsed() const;

    friend bool operator==(const IffChunk& a, const IffChunk& b);
    std::string ToString() const;

private:
    struct Extra {
        std::shared_ptr<void> parsed;
        std::weak_ptr<const Base::Bytes> weakData;
        std::shared_ptr<const Base::Bytes> pinnedData;  // see keep_
    };
    Source GetSource() const { return static_cast<Source>(source_); }
    Extra& EnsureExtra() const;

    ChunkOrigin origin_;
    mutable std::unique_ptr<Extra> extra_;
};

class IffFile {
public:
    static constexpr int HeaderSize = 64;
    static constexpr int ChunkHeaderSize = 76;

    IffFile(Base::ReadOnlyMemory data, std::string source);

    static IffFile FromFarEntry(std::shared_ptr<const FarArchive> archive, const FarArchive::Entry& entry,
                                const std::string& source);
    static IffFile OpenLazyReadOnly(const std::string& path);
    // For the object index made with the disc (no C# counterpart). WriteSkeleton writes what FromFarEntry keeps of an
    // entry: the chunk headers and the bodies it copies. FromSkeleton makes the same file from that without reading
    // the entry; the other bodies are read from the archive when asked for, as always.
    void WriteSkeleton(Base::IndexWriter& out) const;
    static IffFile FromSkeleton(std::shared_ptr<const FarArchive> archive, const FarArchive::Entry& entry,
                                const std::string& source, Base::IndexReader& in);
    static Base::Bytes ReadFileSliceBytes(const std::string& fullPath, int offset, int length);
    static IffFile Open(const std::string& path);
    // The file whole, but for the large chunks of one type, which are read from it when asked for and not held
    // (no C# counterpart). For pictures that are seldom wanted in a file that is otherwise used all the time.
    static IffFile OpenDeferring(const std::string& path, ResourceType type);

    const std::string& Source() const { return source_; }
    Base::ReadOnlyMemory Bytes() const;
    const std::vector<IffChunk>& Chunks() const { return chunks_; }

    std::vector<const IffChunk*> OfType(ResourceType type) const;
    const IffChunk* Find(ResourceType type, std::uint16_t id) const;
    ResourceReader Reader(const IffChunk& chunk) const;
    // For a part of the chunk's body.
    ResourceReader Reader(const IffChunk& chunk, Base::ReadOnlyMemory part) const;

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
    static bool ReadByScan(ResourceType type);
    static bool InIndex(ResourceType type, int bodyLength);
    static bool ShouldKeepLazy(ResourceType type, int bodyLength);  // false: the body must outlive each read
    IffFile Rebuild(const std::vector<IffChunk>& chunks) const;
    void BuildIndex();

    std::shared_ptr<const FarArchive> lazyArchive_;
    std::optional<FarArchive::Entry> lazyEntry_;
    std::optional<std::string> lazyFilePath_;
    mutable Base::ReadOnlyMemory bytes_;
    std::string source_;
    std::vector<IffChunk> chunks_;
    // Positions in chunks_, sorted by (type, id); of two chunks with one key only the first is listed.
    std::vector<std::uint32_t> chunksByTypeAndId_;
};

}  // namespace SimsEngine::Formats
