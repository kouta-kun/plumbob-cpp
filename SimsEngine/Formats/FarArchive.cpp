#include "SimsEngine/Formats/FarArchive.hpp"

#include <algorithm>
#include <climits>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <utility>

#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/ResourceReader.hpp"

namespace SimsEngine::Formats {

namespace {
struct Cached {
    std::uintmax_t Length;
    std::filesystem::file_time_type LastWrite;
    std::shared_ptr<FarArchive> Archive;
};
std::mutex openCacheMutex;
std::map<std::string, Cached> openCache;

// Ordinal ignore-case order of two entry names with '\\' read as '/'.
int CompareNames(std::string_view a, std::string_view b) {
    while (true) {
        const auto aEnd = a.find_first_of("/\\"), bEnd = b.find_first_of("/\\");
        const bool aLast = aEnd == std::string_view::npos, bLast = bEnd == std::string_view::npos;
        // The separator takes part in the order: a segment that ends here sorts as if '/' followed it.
        const auto one = a.substr(0, aEnd), two = b.substr(0, bEnd);
        if (aLast && bLast) return Base::CompareOrdinalIgnoreCase(one, two);
        const int order = Base::CompareOrdinalIgnoreCase(one, two);
        if (order != 0) return order;
        if (aLast != bLast) return aLast ? -1 : 1;
        a.remove_prefix(aEnd + 1);
        b.remove_prefix(bEnd + 1);
    }
}
}  // namespace

FarArchive::FarArchive(Base::ReadOnlyMemory data, std::string source)
    : data_(std::move(data)), fileLength_(static_cast<std::int64_t>(data_.Length())), source_(std::move(source)) {
    ResourceReader reader(data_, source_);
    const auto manifest = ReadHeader(reader, fileLength_);
    reader.Position = static_cast<int>(manifest);
    ReadManifest(reader, fileLength_);
    BuildIndex();
}

FarArchive::FarArchive(std::unique_ptr<Base::FileHandle> handle, std::int64_t fileLength, std::string source)
    : handle_(std::move(handle)), fileLength_(fileLength), source_(std::move(source)) {
    if (fileLength < 16) {
        ResourceReader smallReader(ReadFromHandle(0, static_cast<int>(std::max<std::int64_t>(0, fileLength))), source_);
        ReadHeader(smallReader, fileLength);
    }

    ResourceReader headerReader(ReadFromHandle(0, 16), source_);
    const auto manifest = ReadHeader(headerReader, fileLength);

    const auto manifestSize = fileLength - manifest;
    if (manifestSize > INT_MAX)
        throw headerReader.Error("manifest size " + std::to_string(manifestSize) + " exceeds supported limits");
    ResourceReader manifestReader(ReadFromHandle(manifest, static_cast<int>(manifestSize)), source_);
    ReadManifest(manifestReader, fileLength);
    BuildIndex();
}

std::uint32_t FarArchive::ReadHeader(ResourceReader& reader, std::int64_t fileLength) {
    if (std::memcmp(reader.Bytes(8).data(), "FAR!byAZ", 8) != 0) throw reader.Error("not a FAR archive");
    const auto version = reader.U32();
    if (version != 1) throw reader.Error("FAR version " + std::to_string(version) + " is not supported");
    const auto manifest = reader.U32();
    if (manifest < 16 || std::int64_t{manifest} > fileLength - 4)
        throw reader.Error("manifest offset " + std::to_string(manifest) + " is outside the file");
    return manifest;
}

void FarArchive::ReadManifest(ResourceReader& reader, std::int64_t fileLength) {
    const auto count = reader.U32();
    if (count > static_cast<std::uint32_t>(reader.Remaining()) / 16)
        throw reader.Error(std::to_string(count) + " entries cannot fit in the manifest");
    entries_.reserve(count);
    // Names go into one block; the views are made once it has stopped growing.
    std::vector<std::uint32_t> ends;
    ends.reserve(count);
    for (std::uint32_t index = 0; index < count; index++) {
        const auto size = reader.U32();
        const auto storedSize = reader.U32();
        const auto offset = reader.U32();
        const auto nameLength = reader.U32();
        if (nameLength > static_cast<std::uint32_t>(reader.Remaining()))
            throw reader.Error("entry " + std::to_string(index) + " name length " + std::to_string(nameLength) +
                               " runs past the manifest");
        auto name = ResourceReader::Latin1(reader.Bytes(static_cast<int>(nameLength)));
        if (size != storedSize)
            throw reader.Error("entry " + name + " has two different sizes (" + std::to_string(size) + ", " +
                               std::to_string(storedSize) + ")");
        const auto length = static_cast<std::uint64_t>(fileLength);
        if (offset > length || size > length - offset)
            throw reader.Error("entry " + name + " (" + std::to_string(offset) + "+" + std::to_string(size) +
                               ") is outside the file");
        names_ += name;
        ends.push_back(static_cast<std::uint32_t>(names_.size()));
        entries_.push_back({{}, static_cast<int>(offset), static_cast<int>(size)});
    }
    names_.shrink_to_fit();
    std::uint32_t start = 0;
    for (std::uint32_t index = 0; index < count; index++) {
        entries_[index].Name = std::string_view(names_).substr(start, ends[index] - start);
        start = ends[index];
    }
}

void FarArchive::BuildIndex() {
    byName_.resize(entries_.size());
    for (std::uint32_t i = 0; i < byName_.size(); i++) byName_[i] = i;
    std::stable_sort(byName_.begin(), byName_.end(), [this](std::uint32_t a, std::uint32_t b) {
        return CompareNames(entries_[a].Name, entries_[b].Name) < 0;
    });
}

Base::Bytes FarArchive::ReadFromHandle(std::int64_t offset, int length) const {
    Base::Bytes buffer(static_cast<std::size_t>(length));
    handle_->ReadExact(offset, buffer, "Unexpected end of FAR archive at offset ");
    return buffer;
}

bool FarArchive::Outside(int offset, int length) const {
    const auto size = static_cast<std::uint64_t>(fileLength_);
    const auto at = static_cast<std::uint32_t>(offset);
    return at > size || static_cast<std::uint32_t>(length) > size - at;
}

std::shared_ptr<FarArchive> FarArchive::Open(const std::string& path) {
    const auto fullPath = Base::GetFullPath(path);
    const std::filesystem::path file(std::u8string(fullPath.begin(), fullPath.end()));
    std::error_code error;
    // Both follow symbolic links.
    const auto length = std::filesystem::file_size(file, error);
    if (error) return std::make_shared<FarArchive>(Base::ReadAllBytes(path), path);
    const auto written = std::filesystem::last_write_time(file, error);
    {
        const std::lock_guard lock(openCacheMutex);
        const auto cached = openCache.find(fullPath);
        if (cached != openCache.end() && cached->second.Length == length && cached->second.LastWrite == written)
            return cached->second.Archive;
    }
    auto opened = std::make_shared<FarArchive>(std::make_unique<Base::FileHandle>(fullPath),
                                               static_cast<std::int64_t>(length), path);
    const std::lock_guard lock(openCacheMutex);
    openCache.insert_or_assign(fullPath, Cached{length, written, opened});
    return opened;
}

Base::ReadOnlyMemory FarArchive::Read(const Entry& entry) const {
    if (handle_) {
        if (entry.Size == 0) return {};
        if (Outside(entry.Offset, entry.Size))
            throw Base::ArgumentOutOfRangeException("entry " + std::string(entry.Name) + " (" + std::to_string(entry.Offset) + "+" +
                                                    std::to_string(entry.Size) + ") is outside " + source_);
        return ReadFromHandle(static_cast<std::uint32_t>(entry.Offset), entry.Size);
    }

    return data_.Slice(entry.Offset, entry.Size);
}

Base::ReadOnlyMemory FarArchive::ReadSlice(int offset, int length) const {
    if (length == 0) return {};
    if (Outside(offset, length))
        throw Base::ArgumentOutOfRangeException("slice (" + std::to_string(offset) + "+" + std::to_string(length) +
                                                ") is outside " + source_);
    if (handle_) return ReadFromHandle(static_cast<std::uint32_t>(offset), length);
    return data_.Slice(offset, length);
}

Base::Bytes FarArchive::ReadSliceBytes(int offset, int length) const {
    if (length == 0) return {};
    if (Outside(offset, length))
        throw Base::ArgumentOutOfRangeException("slice (" + std::to_string(offset) + "+" + std::to_string(length) +
                                                ") is outside " + source_);
    if (handle_) return ReadFromHandle(static_cast<std::uint32_t>(offset), length);
    return data_.Slice(offset, length).ToArray();
}

void FarArchive::ReadSpan(int offset, std::span<std::uint8_t> destination) const {
    if (destination.empty()) return;
    const auto length = static_cast<int>(destination.size());
    if (Outside(offset, length))
        throw Base::ArgumentOutOfRangeException("span (" + std::to_string(offset) + "+" + std::to_string(length) +
                                                ") is outside " + source_);
    if (handle_) {
        handle_->ReadExact(offset, destination, "Unexpected end of FAR archive at offset ");
        return;
    }
    const auto source = data_.Slice(offset, length).Span();
    std::copy(source.begin(), source.end(), destination.begin());
}

IffFile FarArchive::ReadIff(const Entry& entry, const std::optional<std::string>& sourceOverride) const {
    const auto source = sourceOverride ? *sourceOverride : source_ + ":" + std::string(entry.Name);
    if (!handle_) return IffFile(data_.Slice(entry.Offset, entry.Size), source);
    if (Outside(entry.Offset, entry.Size))
        throw Base::ArgumentOutOfRangeException("entry " + std::string(entry.Name) + " (" + std::to_string(entry.Offset) + "+" +
                                                std::to_string(entry.Size) + ") is outside " + source_);
    return IffFile::FromFarEntry(shared_from_this(), entry, source);
}

const FarArchive::Entry* FarArchive::Find(const std::string& name) const {
    const auto found = std::lower_bound(byName_.begin(), byName_.end(), std::string_view(name),
                                        [this](std::uint32_t index, std::string_view wanted) {
                                            return CompareNames(entries_[index].Name, wanted) < 0;
                                        });
    return found != byName_.end() && CompareNames(entries_[*found].Name, name) == 0 ? &entries_[*found] : nullptr;
}

}  // namespace SimsEngine::Formats
