#include "SimsEngine/Formats/IffFile.hpp"

#include "Base/StringPool.hpp"

#include <algorithm>
#include <array>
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

// The body of the chunk whose header was at `offset` when the file was opened. A loose file can be rewritten after that
// (a saved character), which moves its chunks, so the header is checked and the chunk looked for again if it is not there.
Base::Bytes ReadFileChunkBody(const std::string& path, int offset, ResourceType type, std::uint16_t id, int length) {
    constexpr int header = IffFile::ChunkHeaderSize;
    const Base::FileHandle handle(path);
    const auto fileLength = static_cast<std::int64_t>(handle.Length());
    std::array<std::uint8_t, header> found{};
    // The body's size if the header at `at` is this chunk's.
    const auto sizeAt = [&](std::int64_t at, std::uint32_t& size) {
        handle.ReadExact(at, found, "Unexpected end of IFF file at offset ");
        const auto span = Base::ByteSpan(found);
        size = BinaryPrimitives::ReadUInt32BigEndian(span.subspan(4, 4));
        return BinaryPrimitives::ReadUInt32BigEndian(span) == type.Code &&
               BinaryPrimitives::ReadUInt16BigEndian(span.subspan(8, 2)) == id && size >= header && size <= fileLength - at;
    };
    std::uint32_t size = 0;
    std::int64_t at = offset;
    if (at + header + length > fileLength || !sizeAt(at, size) || size != static_cast<std::uint32_t>(header + length)) {
        for (at = IffFile::HeaderSize;; at += size) {
            if (fileLength - at < header) throw ResourceFormatException(path, type.ToString(), offset, "chunk is gone");
            if (sizeAt(at, size)) break;
            if (size < header) throw ResourceFormatException(path, type.ToString(), static_cast<int>(at), "bad chunk size");
        }
    }
    Base::Bytes body(size - header);
    if (!body.empty()) handle.ReadExact(at + header, body, "Unexpected end of IFF file at offset ");
    return body;
}
}  // namespace

std::string ResourceType::ToString() const {
    std::string text;
    for (int shift = 24; shift >= 0; shift -= 8) Base::AppendUtf8(text, (Code >> shift) & 0xff);
    return text;
}

IffChunk::IffChunk(ResourceType type, std::uint16_t id, std::uint16_t flags, std::string label, int offset,
                   Source source, ChunkOrigin origin, int start, int length)
    : Type(type), Id(id), Flags(flags), Offset(offset), start_(start), Label(label), origin_(std::move(origin)) {
    length_ = static_cast<std::uint32_t>(length);
    source_ = static_cast<std::uint32_t>(source);
}

IffChunk::IffChunk(ResourceType type, std::uint16_t id, std::uint16_t flags, std::string label, int offset,
                   Base::ReadOnlyMemory data)
    : IffChunk(type, id, flags, std::move(label), offset, Source::Memory, ChunkOrigin(data.Owner(), nullptr),
               static_cast<int>(data.Start()), static_cast<int>(data.Length())) {}

IffChunk::IffChunk(const IffChunk& other)
    : Type(other.Type),
      Id(other.Id),
      Flags(other.Flags),
      Offset(other.Offset),
      start_(other.start_),
      length_(other.length_),
      source_(other.source_),
      keep_(other.keep_),
      Label(other.Label),
      origin_(other.origin_) {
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
    if (GetSource() == Source::Memory) {
        if (!origin_.Owner()) return {};
        return Base::ReadOnlyMemory(std::static_pointer_cast<const Base::Bytes>(origin_.SharedOwner()),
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
        GetSource() == Source::Archive
            ? static_cast<const FarArchive*>(origin_.Owner())->ReadSliceBytes(start_, BodyLength())
            : ReadFileChunkBody(*origin_.FilePath(), Offset, Type, Id, BodyLength()));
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

Base::ReadOnlyMemory IffChunk::Piece(int offset, int length) const {
    if (offset < 0 || length < 0 || offset > BodyLength() - length) throw Base::ArgumentOutOfRangeException("chunk piece");
    return std::make_shared<const Base::Bytes>(
        static_cast<const FarArchive*>(origin_.Owner())->ReadSliceBytes(start_ + offset, length));
}

void IffChunk::SetData(Base::ReadOnlyMemory value) {
    const std::lock_guard lock(lazyDataMutex);
    source_ = static_cast<std::uint32_t>(Source::Memory);
    keep_ = 0;
    start_ = static_cast<int>(value.Start());
    length_ = static_cast<std::uint32_t>(value.Length());
    origin_ = ChunkOrigin(value.Owner(), nullptr);
    extra_.reset();
}

bool operator==(const IffChunk& a, const IffChunk& b) {
    if (&a == &b) return true;
    if (!(a.Type == b.Type && a.Id == b.Id && a.Flags == b.Flags && a.Label == b.Label && a.Offset == b.Offset))
        return false;
    // The owner is compared by identity; an empty memory has none.
    if (a.source_ != b.source_) return false;
    return a.origin_.Owner() == b.origin_.Owner() && a.origin_.FilePath() == b.origin_.FilePath() && a.start_ == b.start_ &&
           a.length_ == b.length_;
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
        else if (lazyFilePath_)
            bytes_ = Base::ReadAllBytes(*lazyFilePath_);  // as it is now: it may have been rewritten since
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

void IffFile::WriteSkeleton(Base::IndexWriter& out) const {
    std::uint32_t copied = 0;
    for (const auto& chunk : chunks_)
        if (InIndex(chunk.Type, chunk.BodyLength()))
            copied += static_cast<std::uint32_t>(chunk.BodyLength());
    out.U32(static_cast<std::uint32_t>(chunks_.size()));
    out.U32(copied);
    for (const auto& chunk : chunks_) {
        out.U32(chunk.Type.Code);
        out.U16(chunk.Id);
        out.U16(chunk.Flags);
        out.U32(static_cast<std::uint32_t>(chunk.Offset));
        out.U32(static_cast<std::uint32_t>(chunk.BodyLength()));
        out.Text(chunk.Label);
        if (InIndex(chunk.Type, chunk.BodyLength())) out.Raw(chunk.Data().Span());
    }
}

IffFile IffFile::FromSkeleton(std::shared_ptr<const FarArchive> archive, const FarArchive::Entry& entry,
                              const std::string& source, Base::IndexReader& in) {
    const auto count = in.Count(20);
    const auto copied = in.Count();
    std::vector<IffChunk> chunks;
    chunks.reserve(count);
    const auto buffer = copied > 0 ? std::make_shared<Base::Bytes>(copied) : nullptr;
    const ChunkOrigin packed(buffer, nullptr), far(archive, nullptr);
    std::size_t used = 0;
    for (std::uint32_t index = 0; index < count; index++) {
        const ResourceType type{in.U32()};
        const auto id = in.U16();
        const auto flags = in.U16();
        const auto offset = in.U32();
        const auto bodyLength = in.U32();
        if (std::uint64_t{offset} + ChunkHeaderSize + bodyLength > static_cast<std::uint32_t>(entry.Size))
            throw Base::InvalidDataException("index chunk outside its entry");
        const int length = static_cast<int>(bodyLength);
        auto label = in.Text();
        const auto add = [&](IffChunk::Source where, const ChunkOrigin& origin, int start) {
            chunks.push_back(IffChunk(type, id, flags, std::move(label), static_cast<int>(offset), where, origin, start, length));
        };
        if (length == 0) {
            add(IffChunk::Source::Memory, ChunkOrigin(), 0);
        } else if (InIndex(type, length)) {
            if (used + bodyLength > copied) throw Base::InvalidDataException("index chunk bodies");
            in.Raw({buffer->data() + used, bodyLength});
            add(IffChunk::Source::Memory, packed, static_cast<int>(used));
            used += bodyLength;
        } else {
            add(IffChunk::Source::Archive, far, entry.Offset + static_cast<int>(offset) + ChunkHeaderSize);
            chunks.back().keep_ = !ShouldKeepLazy(type, length);
        }
    }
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
    using Source = IffChunk::Source;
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
    const ChunkOrigin whole(backingMemory.Owner(), nullptr), packed(smallBuffer, nullptr), archive(lazyArchive, nullptr),
        file(nullptr, pooledPath);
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
        const auto add = [&](Source source, const ChunkOrigin& origin, int start, int length) {
            chunks.push_back(IffChunk(type, id, flags, std::move(label), offset, source, origin, start, length));
        };
        if (!lazyArchive && !pooledPath) {
            const auto body = backingMemory.Slice(offset + ChunkHeaderSize, bodyLength);
            add(Source::Memory, whole, static_cast<int>(body.Start()), bodyLength);
        } else if (lazyArchive && bodyLength > 0 && !(ReadByScan(type) && !ShouldKeepLazy(type, bodyLength))) {
            add(Source::Archive, archive, archiveEntryOffset + offset + ChunkHeaderSize, bodyLength);
            chunks.back().keep_ = !ShouldKeepLazy(type, bodyLength);
        } else if (!lazyArchive && ShouldKeepLazy(type, bodyLength)) {
            add(Source::File, file, archiveEntryOffset + offset + ChunkHeaderSize, bodyLength);
        } else if (bodyLength == 0) {
            add(Source::Memory, ChunkOrigin(), 0, 0);
        } else {
            const auto body = span.subspan(offset + ChunkHeaderSize, bodyLength);
            std::memcpy(smallBuffer->data() + smallUsed, body.data(), body.size());
            add(Source::Memory, packed, static_cast<int>(smallUsed), bodyLength);
            smallUsed += body.size();
        }
        offset += static_cast<int>(size);
    }
    return chunks;
}

// The registry scan opens these in every object file, so they are copied while the file is at hand rather than read again.
bool IffFile::ReadByScan(ResourceType type) { return type == ResourceType::Objd || type == ResourceType::Glob; }

// What an index carries along with the chunk list: what a scan reads, and the catalog names and descriptions, so that
// listing a catalog page does not go to every object's file.
bool IffFile::InIndex(ResourceType type, int bodyLength) {
    return (ReadByScan(type) || type == ResourceType::Ctss) && !ShouldKeepLazy(type, bodyLength);
}

bool IffFile::ShouldKeepLazy(ResourceType type, int bodyLength) {
    return bodyLength > LazyChunkThresholdBytes || type == ResourceType::Spr2 || type == ResourceType::Spr1 ||
           type == ResourceType::Bmp || type == ResourceType::Dgrp || type == ResourceType::Fwav ||
           type == ResourceType::Rsmp;
}

IffFile IffFile::Open(const std::string& path) { return IffFile(Base::ReadAllBytes(path), path); }

IffFile IffFile::OpenDeferring(const std::string& path, ResourceType type) {
    const auto fullPath = Base::GetFullPath(path);
    IffFile whole(Base::ReadAllBytes(fullPath), path);
    const auto deferred = [type](const IffChunk& chunk) {
        return chunk.Type == type && chunk.BodyLength() > LazyChunkThresholdBytes;
    };
    std::size_t kept = 0, away = 0;
    for (const auto& chunk : whole.chunks_) (deferred(chunk) ? away : kept) += static_cast<std::size_t>(chunk.BodyLength());
    if (away == 0) return whole;
    const auto buffer = std::make_shared<Base::Bytes>(kept);
    const ChunkOrigin packed(buffer, nullptr), file(nullptr, Base::StringPool::Intern(fullPath));
    std::vector<IffChunk> chunks;
    chunks.reserve(whole.chunks_.size());
    std::size_t used = 0;
    for (const auto& chunk : whole.chunks_) {
        const bool later = deferred(chunk);
        const int length = chunk.BodyLength();
        if (!later && length > 0) std::memcpy(buffer->data() + used, chunk.Data().Span().data(), static_cast<std::size_t>(length));
        // Data() of a file's chunk finds the body after the header at Offset.
        chunks.push_back(IffChunk(chunk.Type, chunk.Id, chunk.Flags, std::string(chunk.Label.str()), chunk.Offset,
                                  later ? IffChunk::Source::File : IffChunk::Source::Memory, later ? file : packed,
                                  later ? chunk.Offset + ChunkHeaderSize : static_cast<int>(used), length));
        if (!later) used += static_cast<std::size_t>(length);
    }
    IffFile result(path, std::move(chunks));
    result.lazyFilePath_ = fullPath;
    return result;
}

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

ResourceReader IffFile::Reader(const IffChunk& chunk, Base::ReadOnlyMemory part) const {
    return ResourceReader(std::move(part), source_, chunk.ToString());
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
