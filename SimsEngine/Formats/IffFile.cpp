#include "SimsEngine/Formats/IffFile.hpp"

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
    : Type(type), Id(id), Flags(flags), Label(std::move(label)), Offset(offset), data_(std::move(data)) {}

IffChunk::IffChunk(ResourceType type, std::uint16_t id, std::uint16_t flags, std::string label, int offset,
                   std::shared_ptr<const FarArchive> lazyArchive, int lazyOffset, int lazyLength)
    : Type(type),
      Id(id),
      Flags(flags),
      Label(std::move(label)),
      Offset(offset),
      lazyArchive_(std::move(lazyArchive)),
      lazyOffset_(lazyOffset),
      lazyLength_(lazyLength) {}

IffChunk::IffChunk(ResourceType type, std::uint16_t id, std::uint16_t flags, std::string label, int offset,
                   std::string lazyFilePath, int lazyOffset, int lazyLength)
    : Type(type),
      Id(id),
      Flags(flags),
      Label(std::move(label)),
      Offset(offset),
      lazyFilePath_(std::move(lazyFilePath)),
      lazyOffset_(lazyOffset),
      lazyLength_(lazyLength) {}

Base::ReadOnlyMemory IffChunk::Data() const {
    if (!lazyArchive_ && !lazyFilePath_) return data_;
    {
        const std::lock_guard lock(lazyDataMutex);
        if (auto cached = weakData_.lock()) return cached;
    }
    auto bytes = std::make_shared<const Base::Bytes>(
        lazyArchive_ ? lazyArchive_->ReadSliceBytes(lazyOffset_, lazyLength_)
                     : IffFile::ReadFileSliceBytes(*lazyFilePath_, lazyOffset_, lazyLength_));
    const std::lock_guard lock(lazyDataMutex);
    weakData_ = bytes;
    return bytes;
}

void IffChunk::SetData(Base::ReadOnlyMemory value) {
    data_ = std::move(value);
    lazyArchive_.reset();
    lazyFilePath_.reset();
    lazyOffset_ = 0;
    lazyLength_ = 0;
    weakData_.reset();
    Parsed.reset();
}

bool operator==(const IffChunk& a, const IffChunk& b) {
    if (&a == &b) return true;
    if (!(a.Type == b.Type && a.Id == b.Id && a.Flags == b.Flags && a.Label == b.Label && a.Offset == b.Offset))
        return false;
    if (a.lazyArchive_ || b.lazyArchive_)
        return a.lazyArchive_ == b.lazyArchive_ && a.lazyOffset_ == b.lazyOffset_ && a.lazyLength_ == b.lazyLength_;
    if (a.lazyFilePath_ || b.lazyFilePath_)
        return a.lazyFilePath_ == b.lazyFilePath_ && a.lazyOffset_ == b.lazyOffset_ && a.lazyLength_ == b.lazyLength_;
    return a.data_ == b.data_;
}

std::string IffChunk::ToString() const { return Type.ToString() + " #" + std::to_string(Id); }

IffFile::IffFile(Base::ReadOnlyMemory data, std::string source) : bytes_(std::move(data)), source_(std::move(source)) {
    chunks_ = ParseChunks(bytes_.Span(), bytes_, nullptr, std::nullopt, 0, source_);
    BuildIndex();
}

IffFile::IffFile(std::string source, std::vector<IffChunk> chunks) : source_(std::move(source)), chunks_(std::move(chunks)) {
    BuildIndex();
}

void IffFile::BuildIndex() {
    chunksByTypeAndId_.reserve(chunks_.size());
    for (std::size_t i = 0; i < chunks_.size(); i++)
        chunksByTypeAndId_.try_emplace((std::uint64_t{chunks_[i].Type.Code} << 16) | chunks_[i].Id, i);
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
    std::vector<IffChunk> chunks;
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
        if (!lazyArchive && !lazyFilePath) {
            chunks.emplace_back(type, id, flags, std::move(label), offset,
                                backingMemory.Slice(offset + ChunkHeaderSize, bodyLength));
        } else if (ShouldKeepLazy(type, bodyLength)) {
            const int at = archiveEntryOffset + offset + ChunkHeaderSize;
            if (lazyArchive)
                chunks.emplace_back(type, id, flags, std::move(label), offset, lazyArchive, at, bodyLength);
            else
                chunks.emplace_back(type, id, flags, std::move(label), offset, *lazyFilePath, at, bodyLength);
        } else {
            const auto body = span.subspan(offset + ChunkHeaderSize, bodyLength);
            chunks.emplace_back(type, id, flags, std::move(label), offset,
                                bodyLength == 0 ? Base::ReadOnlyMemory()
                                                : Base::ReadOnlyMemory(Base::Bytes(body.begin(), body.end())));
        }
        offset += static_cast<int>(size);
    }
    return chunks;
}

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
    const auto found = chunksByTypeAndId_.find((std::uint64_t{type.Code} << 16) | id);
    return found == chunksByTypeAndId_.end() ? nullptr : &chunks_[found->second];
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
