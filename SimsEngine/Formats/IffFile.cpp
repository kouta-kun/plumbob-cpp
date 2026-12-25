#include "SimsEngine/Formats/IffFile.hpp"

#include "Base/StringPool.hpp"

#include <algorithm>
#include <climits>
#include <cstring>
#include <map>
#include <tuple>
#include <utility>

#include "Base/BinaryPrimitives.hpp"
#include "Base/File.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Formats/ResourceMap.hpp"

namespace SimsEngine::Formats {

namespace BinaryPrimitives = Base::BinaryPrimitives;

namespace {
std::mutex lazyDataMutex;
}

std::string ResourceType::ToString() const {
    std::string text;
    for (int shift = 24; shift >= 0; shift -= 8) Base::AppendUtf8(text, (Code >> shift) & 0xff);
    return text;
}

IffChunk::IffChunk(ResourceType type, std::uint16_t id, std::uint16_t flags, std::string label, int offset,
                   Base::ReadOnlyMemory data)
    : Type(type),
      Id(id),
      Flags(flags),
      Label(label),
      Offset(offset),
      source_(Source::Memory),
      start_(static_cast<int>(data.Start())),
      length_(static_cast<int>(data.Length())),
      owner_(data.Owner()) {}

IffChunk::IffChunk(ResourceType type, std::uint16_t id, std::uint16_t flags, std::string label, int offset,
                   std::shared_ptr<const FarArchive> lazyArchive, int lazyOffset, int lazyLength)
    : Type(type),
      Id(id),
      Flags(flags),
      Label(label),
      Offset(offset),
      source_(Source::Archive),
      start_(lazyOffset),
      length_(lazyLength),
      owner_(std::move(lazyArchive)) {}

IffChunk::IffChunk(ResourceType type, std::uint16_t id, std::uint16_t flags, std::string label, int offset,
                   const std::string* lazyFilePath, int lazyOffset, int lazyLength)
    : Type(type),
      Id(id),
      Flags(flags),
      Label(label),
      Offset(offset),
      source_(Source::File),
      start_(lazyOffset),
      length_(lazyLength),
      filePath_(lazyFilePath) {}

IffChunk::IffChunk(const IffChunk& other)
    : Type(other.Type),
      Id(other.Id),
      Flags(other.Flags),
      Label(other.Label),
      Offset(other.Offset),
      source_(other.source_),
      keep_(other.keep_),
      start_(other.start_),
      length_(other.length_),
      owner_(other.owner_),
      filePath_(other.filePath_) {
    const std::lock_guard lock(lazyDataMutex);
    if (other.extra_) extra_ = std::make_unique<Extra>(*other.extra_);
}

IffChunk& IffChunk::operator=(const IffChunk& other) {
    if (this != &other) {
        IffChunk copy(other);
        *this = std::move(copy);
    }
    return *this;
}

IffChunk::Extra& IffChunk::EnsureExtra() const {
    const std::lock_guard lock(lazyDataMutex);
    if (!extra_) extra_ = std::make_unique<Extra>();
    return *extra_;
}

std::shared_ptr<void>& IffChunk::Parsed() const { return EnsureExtra().parsed; }

Base::ReadOnlyMemory IffChunk::Data() const {
    if (source_ == Source::Memory) {
        if (!owner_) return {};
        return Base::ReadOnlyMemory(std::static_pointer_cast<const Base::Bytes>(owner_),
                                    static_cast<std::size_t>(start_), static_cast<std::size_t>(length_));
    }
    {
        const std::lock_guard lock(lazyDataMutex);
        if (extra_) {
            if (extra_->pinnedData) return extra_->pinnedData;
            if (auto cached = extra_->weakData.lock()) return cached;
        }
    }
    auto bytes = std::make_shared<const Base::Bytes>(
        source_ == Source::Archive
            ? static_cast<const FarArchive*>(owner_.get())->ReadSliceBytes(start_, length_)
            : IffFile::ReadFileSliceBytes(*filePath_, start_, length_));
    const std::lock_guard lock(lazyDataMutex);
    if (!extra_) extra_ = std::make_unique<Extra>();
    if (keep_) {
        // Another thread may have read it meanwhile; its copy stays, as a caller may already hold a span of it.
        if (!extra_->pinnedData) extra_->pinnedData = bytes;
        return extra_->pinnedData;
    }
    extra_->weakData = bytes;
    return bytes;
}

void IffChunk::SetData(Base::ReadOnlyMemory value) {
    const std::lock_guard lock(lazyDataMutex);
    source_ = Source::Memory;
    keep_ = false;
    start_ = static_cast<int>(value.Start());
    length_ = static_cast<int>(value.Length());
    owner_ = value.Owner();
    filePath_ = nullptr;
    extra_.reset();
}

bool operator==(const IffChunk& a, const IffChunk& b) {
    if (&a == &b) return true;
    if (!(a.Type == b.Type && a.Id == b.Id && a.Flags == b.Flags && a.Label == b.Label && a.Offset == b.Offset))
        return false;
    // The owner is compared by identity; an empty memory has none.
    if (a.source_ != b.source_) return false;
    if (a.source_ == IffChunk::Source::File)
        return a.filePath_ == b.filePath_ && a.start_ == b.start_ && a.length_ == b.length_;
    return a.owner_ == b.owner_ && a.start_ == b.start_ && a.length_ == b.length_;
}

std::string IffChunk::ToString() const { return Type.ToString() + " #" + std::to_string(Id); }

IffFile::IffFile(Base::ReadOnlyMemory data, std::string source) : bytes_(std::move(data)), source_(std::move(source)) {
    chunks_ = ParseChunks(bytes_.Span(), bytes_, nullptr, std::nullopt, 0, source_);
    BuildIndex();
}

IffFile::IffFile(std::string source, std::vector<IffChunk> chunks) : source_(std::move(source)), chunks_(std::move(chunks)) {
    BuildIndex();
}

namespace {

std::uint64_t ChunkKey(ResourceType type, std::uint16_t id) { return (std::uint64_t{type.Code} << 16) | id; }

}  // namespace

void IffFile::BuildIndex() {
    chunksByTypeAndId_.resize(chunks_.size());
    for (std::size_t i = 0; i < chunks_.size(); i++) chunksByTypeAndId_[i] = static_cast<std::uint32_t>(i);
    const auto key = [this](std::uint32_t i) { return ChunkKey(chunks_[i].Type, chunks_[i].Id); };
    // The first chunk of a key wins: the sort keeps file order and unique keeps the first.
    std::ranges::stable_sort(chunksByTypeAndId_, {}, key);
    const auto repeats = std::ranges::unique(chunksByTypeAndId_, {}, key);
    chunksByTypeAndId_.erase(repeats.begin(), repeats.end());
}

Base::ReadOnlyMemory IffFile::Bytes() const {
    const std::lock_guard lock(lazyDataMutex);
    if (bytes_.IsEmpty()) {
        if (lazyArchive_ && lazyEntry_ && lazyEntry_->Size > 0)
            bytes_ = lazyArchive_->Read(*lazyEntry_);
        else if (lazyFilePath_ && lazyFileLength_ > 0)
            bytes_ = ReadFileSliceBytes(*lazyFilePath_, 0, lazyFileLength_);
    }
    return bytes_;
}

IffFile IffFile::FromFarEntry(std::shared_ptr<const FarArchive> archive, const FarArchive::Entry& entry,
                              const std::string& source) {
    if (entry.Size == 0) throw ResourceFormatException(source, std::nullopt, 0, "not an IFF file");

    Base::Bytes span(static_cast<std::size_t>(entry.Size));
    archive->ReadSpan(entry.Offset, span);
    auto chunks = ParseChunks(span, {}, archive, std::nullopt, entry.Offset, source);
    IffFile file(source, std::move(chunks));
    file.lazyArchive_ = std::move(archive);
    file.lazyEntry_ = entry;
    return file;
}

IffFile IffFile::OpenLazyReadOnly(const std::string& path) {
    const auto fullPath = Base::GetFullPath(path);
    const Base::FileHandle handle(fullPath);
    const auto lengthLong = handle.Length();
    if (lengthLong == 0) throw ResourceFormatException(path, std::nullopt, 0, "not an IFF file");
    if (lengthLong > INT_MAX) throw ResourceFormatException(path, std::nullopt, 0, "IFF file exceeds supported size");

    const auto length = static_cast<int>(lengthLong);
    Base::Bytes span(static_cast<std::size_t>(length));
    handle.ReadExact(0, span, "Unexpected end of IFF file at offset ");
    if (length <= LazyDiskFileThresholdBytes) return IffFile(std::move(span), path);

    auto chunks = ParseChunks(span, {}, nullptr, fullPath, 0, path);
    IffFile file(path, std::move(chunks));
    file.lazyFilePath_ = fullPath;
    file.lazyFileLength_ = length;
    return file;
}

Base::Bytes IffFile::ReadFileSliceBytes(const std::string& fullPath, int offset, int length) {
    if (length <= 0) return {};
    const Base::FileHandle handle(fullPath);
    Base::Bytes buffer(static_cast<std::size_t>(length));
    handle.ReadExact(offset, buffer, "Unexpected end of IFF file at offset ");
    return buffer;
}

std::vector<IffChunk> IffFile::ParseChunks(Base::ByteSpan span, const Base::ReadOnlyMemory& backingMemory,
                                           const std::shared_ptr<const FarArchive>& lazyArchive,
                                           const std::optional<std::string>& lazyFilePath, int archiveEntryOffset,
                                           const std::string& source) {
    const auto spanLength = static_cast<int>(span.size());
    if (spanLength < HeaderSize || std::memcmp(span.data(), "IFF FILE", 8) != 0)
        throw ResourceFormatException(source, std::nullopt, 0, "not an IFF file");
    const std::string* pooledPath = lazyFilePath ? Base::StringPool::Intern(*lazyFilePath) : nullptr;
    // Counting first gives the vector its exact size; growing it by doubling left up to half of it empty.
    std::vector<IffChunk> chunks;
    // The chunks of a lazily read file that are small enough to keep (see ShouldKeepLazy) share one buffer, so a file costs one
    // heap block for all of them instead of one block and one control block per chunk.
    std::size_t smallBytes = 0;
    {
        std::size_t count = 0;
        const bool lazy = lazyArchive || pooledPath;
        for (int at = HeaderSize; spanLength - at >= ChunkHeaderSize;) {
            const auto size = BinaryPrimitives::ReadUInt32BigEndian(span.subspan(at + 4, 4));
            if (size < ChunkHeaderSize || size > static_cast<std::uint32_t>(spanLength - at)) break;
            if (lazy) {
                const ResourceType type{BinaryPrimitives::ReadUInt32BigEndian(span.subspan(at, 4))};
                const int body = static_cast<int>(size) - ChunkHeaderSize;
                // Small bodies copied now: all of a loose file's (saves rewrite files, which would move the chunks), and in an
                // archive those the registry scan is about to read.
                if ((!lazyArchive || ReadByScan(type)) && !ShouldKeepLazy(type, body)) smallBytes += static_cast<std::size_t>(body);
            }
            count++;
            at += static_cast<int>(size);
        }
        chunks.reserve(count);
    }
    std::shared_ptr<Base::Bytes> smallBuffer;
    std::size_t smallUsed = 0;
    if (smallBytes > 0) smallBuffer = std::make_shared<Base::Bytes>(smallBytes);
    int offset = HeaderSize;
    while (spanLength - offset >= ChunkHeaderSize) {
        const auto header = span.subspan(offset, ChunkHeaderSize);
        const ResourceType type{BinaryPrimitives::ReadUInt32BigEndian(header)};
        const auto size = BinaryPrimitives::ReadUInt32BigEndian(header.subspan(4));
        if (size < ChunkHeaderSize || size > static_cast<std::uint32_t>(spanLength - offset))
            throw ResourceFormatException(source, type.ToString(), offset,
                                          "chunk size " + std::to_string(size) + " does not fit the file");
        const auto id = BinaryPrimitives::ReadUInt16BigEndian(header.subspan(8));
        const auto flags = BinaryPrimitives::ReadUInt16BigEndian(header.subspan(10));
        const auto labelBytes = header.subspan(12, 64);
        const auto end = std::find(labelBytes.begin(), labelBytes.end(), std::uint8_t{0});
        auto label = ResourceReader::Latin1(labelBytes.first(static_cast<std::size_t>(end - labelBytes.begin())));
        const int bodyLength = static_cast<int>(size) - ChunkHeaderSize;
        if (!lazyArchive && !pooledPath) {
            chunks.emplace_back(type, id, flags, std::move(label), offset,
                                backingMemory.Slice(offset + ChunkHeaderSize, bodyLength));
        } else if (lazyArchive && bodyLength > 0 && !(ReadByScan(type) && !ShouldKeepLazy(type, bodyLength))) {
            chunks.emplace_back(type, id, flags, std::move(label), offset, lazyArchive,
                                archiveEntryOffset + offset + ChunkHeaderSize, bodyLength);
            chunks.back().keep_ = !ShouldKeepLazy(type, bodyLength);
        } else if (!lazyArchive && ShouldKeepLazy(type, bodyLength)) {
            chunks.emplace_back(type, id, flags, std::move(label), offset, pooledPath,
                                archiveEntryOffset + offset + ChunkHeaderSize, bodyLength);
        } else {
            if (bodyLength == 0) {
                chunks.emplace_back(type, id, flags, std::move(label), offset, Base::ReadOnlyMemory());
            } else {
                const auto body = span.subspan(offset + ChunkHeaderSize, bodyLength);
                std::memcpy(smallBuffer->data() + smallUsed, body.data(), body.size());
                chunks.emplace_back(type, id, flags, std::move(label), offset,
                                    Base::ReadOnlyMemory(smallBuffer, smallUsed, body.size()));
                smallUsed += body.size();
            }
        }
        offset += static_cast<int>(size);
    }
    return chunks;
}

// The registry scan opens these in every object file, so they are copied while the file is at hand rather than read again.
bool IffFile::ReadByScan(ResourceType type) { return type == ResourceType::Objd || type == ResourceType::Glob; }

bool IffFile::ShouldKeepLazy(ResourceType type, int bodyLength) {
    return bodyLength > LazyChunkThresholdBytes || type == ResourceType::Spr2 || type == ResourceType::Spr1 ||
           type == ResourceType::Bmp || type == ResourceType::Dgrp || type == ResourceType::Fwav ||
           type == ResourceType::Rsmp;
}

IffFile IffFile::Open(const std::string& path) { return IffFile(Base::ReadAllBytes(path), path); }

std::vector<const IffChunk*> IffFile::OfType(ResourceType type) const {
    std::vector<const IffChunk*> result;
    for (const auto& chunk : chunks_)
        if (chunk.Type == type) result.push_back(&chunk);
    return result;
}

const IffChunk* IffFile::Find(ResourceType type, std::uint16_t id) const {
    const auto key = [this](std::uint32_t i) { return ChunkKey(chunks_[i].Type, chunks_[i].Id); };
    const auto wanted = ChunkKey(type, id);
    const auto found = std::ranges::lower_bound(chunksByTypeAndId_, wanted, {}, key);
    return found == chunksByTypeAndId_.end() || key(*found) != wanted ? nullptr : &chunks_[*found];
}

ResourceReader IffFile::Reader(const IffChunk& chunk) const {
    return ResourceReader(chunk.Data(), source_, chunk.ToString());
}

IffFile IffFile::WithChunkDataResized(ResourceType type, std::uint16_t id, Base::ReadOnlyMemory replacement) const {
    auto chunks = chunks_;
    const auto found = std::find_if(chunks.begin(), chunks.end(),
                                    [&](const IffChunk& chunk) { return chunk.Type == type && chunk.Id == id; });
    if (found == chunks.end())
        throw Base::KeyNotFoundException(source_ + ": no " + type.ToString() + " chunk #" + std::to_string(id) +
                                         " to replace.");
    found->SetData(std::move(replacement));
    return Rebuild(chunks);
}

IffFile IffFile::WithAddedChunk(ResourceType type, std::uint16_t id, Base::ReadOnlyMemory data, std::uint16_t flags,
                                const std::string& label) const {
    if (Find(type, id))
        throw Base::ArgumentException(source_ + ": " + type.ToString() + " chunk #" + std::to_string(id) +
                                      " already exists.");
    auto chunks = chunks_;
    chunks.emplace_back(type, id, flags, label, 0, std::move(data));
    return Rebuild(chunks);
}

IffFile IffFile::WithAddedOrReplacedChunk(ResourceType type, std::uint16_t id, Base::ReadOnlyMemory data,
                                          std::uint16_t flags, const std::string& label) const {
    return Find(type, id) ? WithChunkDataResized(type, id, std::move(data))
                          : WithAddedChunk(type, id, std::move(data), flags, label);
}

IffFile IffFile::WithoutChunk(ResourceType type, std::uint16_t id) const {
    std::vector<IffChunk> chunks;
    for (const auto& chunk : chunks_)
        if (!(chunk.Type == type && chunk.Id == id)) chunks.push_back(chunk);
    return Rebuild(chunks);
}

namespace {
std::vector<ResourceMap::IndexEntry> IndexEntries(const std::vector<IffChunk>& chunks,
                                                  const std::vector<ResourceMapGroup>* originalIndex,
                                                  const std::vector<int>* offsets) {
    std::map<std::uint32_t, int> typeRank;
    std::map<std::pair<std::uint32_t, std::uint16_t>, int> entryRank;
    if (originalIndex) {
        for (int group = 0; group < static_cast<int>(originalIndex->size()); group++) {
            const auto& [type, groupEntries] = (*originalIndex)[group];
            typeRank.try_emplace(type.Code, group);
            for (int entry = 0; entry < static_cast<int>(groupEntries.size()); entry++)
                entryRank.try_emplace({type.Code, groupEntries[entry].Id}, entry);
        }
    }
    std::vector<ResourceMap::IndexEntry> entries;
    for (std::size_t index = 0; index < chunks.size(); index++) {
        const auto& chunk = chunks[index];
        if (chunk.Type == ResourceType::Rsmp) continue;
        entries.push_back({chunk.Type, chunk.Id, chunk.Flags, chunk.Label, offsets ? (*offsets)[index] : 0});
    }
    const auto rank = [&](const ResourceMap::IndexEntry& entry) {
        const auto type = typeRank.find(entry.Type.Code);
        const auto id = entryRank.find({entry.Type.Code, entry.Id});
        return std::pair(type == typeRank.end() ? INT_MAX : type->second, id == entryRank.end() ? INT_MAX : id->second);
    };
    std::stable_sort(entries.begin(), entries.end(), [&](const auto& a, const auto& b) { return rank(a) < rank(b); });
    return entries;
}
}  // namespace

IffFile IffFile::Rebuild(const std::vector<IffChunk>& chunks) const {
    std::vector<Base::ReadOnlyMemory> bodies;
    bodies.reserve(chunks.size());
    for (const auto& chunk : chunks) bodies.push_back(chunk.Data());
    int rsmpIndex = -1;
    for (std::size_t index = 0; index < chunks.size() && rsmpIndex < 0; index++)
        if (chunks[index].Type == ResourceType::Rsmp) rsmpIndex = static_cast<int>(index);
    std::vector<int> sizes(chunks.size());
    for (std::size_t index = 0; index < chunks.size(); index++)
        sizes[index] = ChunkHeaderSize + static_cast<int>(bodies[index].Length());
    std::optional<std::vector<ResourceMapGroup>> originalIndex;
    if (rsmpIndex >= 0) {
        originalIndex = ResourceMap::Read(chunks[rsmpIndex]);
        const auto provisional = ResourceMap::Write(IndexEntries(chunks, &*originalIndex, nullptr));
        sizes[rsmpIndex] = ChunkHeaderSize + static_cast<int>(provisional.size());
    }
    std::vector<int> offsets(chunks.size());
    int total = HeaderSize;
    for (std::size_t index = 0; index < chunks.size(); index++) {
        offsets[index] = total;
        total += sizes[index];
    }
    Base::Bytes output(static_cast<std::size_t>(total));
    const auto original = Bytes();
    const auto header = original.Slice(0, HeaderSize).Span();
    std::copy(header.begin(), header.end(), output.begin());
    if (rsmpIndex >= 0) {
        BinaryPrimitives::WriteUInt32BigEndian(std::span(output).subspan(60, 4),
                                               static_cast<std::uint32_t>(offsets[rsmpIndex]));
        bodies[rsmpIndex] = ResourceMap::Write(IndexEntries(chunks, &*originalIndex, &offsets));
        sizes[rsmpIndex] = ChunkHeaderSize + static_cast<int>(bodies[rsmpIndex].Length());
    }
    total = HeaderSize;
    for (std::size_t index = 0; index < chunks.size(); index++) {
        const auto& chunk = chunks[index];
        const auto chunkHeader = std::span(output).subspan(total, ChunkHeaderSize);
        std::fill(chunkHeader.begin(), chunkHeader.end(), std::uint8_t{0});
        BinaryPrimitives::WriteUInt32BigEndian(chunkHeader, chunk.Type.Code);
        BinaryPrimitives::WriteUInt32BigEndian(chunkHeader.subspan(4), static_cast<std::uint32_t>(sizes[index]));
        BinaryPrimitives::WriteUInt16BigEndian(chunkHeader.subspan(8), chunk.Id);
        BinaryPrimitives::WriteUInt16BigEndian(chunkHeader.subspan(10), chunk.Flags);
        const auto label = Base::Encoding::Latin1().GetBytes(chunk.Label);
        std::copy_n(label.begin(), std::min<std::size_t>(label.size(), 64), chunkHeader.begin() + 12);
        const auto body = bodies[index].Span();
        std::copy(body.begin(), body.end(), output.begin() + total + ChunkHeaderSize);
        total += sizes[index];
    }
    return IffFile(std::move(output), source_);
}

IffFile IffFile::WithChunkData(ResourceType type, std::uint16_t id, Base::ByteSpan replacement) const {
    const auto* chunk = Find(type, id);
    if (!chunk)
        throw Base::KeyNotFoundException(source_ + ": no " + type.ToString() + " chunk #" + std::to_string(id) +
                                         " to replace.");
    const auto length = chunk->Data().Length();
    if (replacement.size() != length)
        throw Base::ArgumentException("Replacement for " + chunk->ToString() + " is " + std::to_string(replacement.size()) +
                                      " bytes; the original body is " + std::to_string(length) + " bytes.");
    auto bytes = Bytes().ToArray();
    std::copy(replacement.begin(), replacement.end(), bytes.begin() + chunk->Offset + ChunkHeaderSize);
    return IffFile(std::move(bytes), source_);
}

}  // namespace SimsEngine::Formats
