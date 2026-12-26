#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Base/File.hpp"
#include "Base/Memory.hpp"
#include "Base/Text.hpp"

namespace SimsEngine::Formats {

class IffFile;
class ResourceReader;

class FarArchive : public std::enable_shared_from_this<FarArchive> {
public:
    struct Entry {
        std::string_view Name;  // in the archive's name block: valid while the archive is
        int Offset = 0;
        int Size = 0;
        friend bool operator==(const Entry&, const Entry&) = default;
    };

    FarArchive(Base::ReadOnlyMemory data, std::string source);
    // An archive read from disk on demand. Use Open.
    FarArchive(std::unique_ptr<Base::FileHandle> handle, std::int64_t fileLength, std::string source);

    FarArchive(const FarArchive&) = delete;  // and so not moved: the entry names point into names_

    static std::shared_ptr<FarArchive> Open(const std::string& path);

    const std::string& Source() const { return source_; }
    const std::vector<Entry>& Entries() const { return entries_; }
    std::int64_t Length() const { return fileLength_; }

    Base::ReadOnlyMemory Read(const Entry& entry) const;
    Base::ReadOnlyMemory ReadSlice(int offset, int length) const;
    Base::Bytes ReadSliceBytes(int offset, int length) const;
    void ReadSpan(int offset, std::span<std::uint8_t> destination) const;
    // An archive from Open must still be held by a shared_ptr: the chunks read from it keep it alive.
    IffFile ReadIff(const Entry& entry, const std::optional<std::string>& sourceOverride = std::nullopt) const;
    const Entry* Find(const std::string& name) const;

    // CharacterSearchPath's ConditionalWeakTable: entries grouped by folder.
    mutable std::shared_ptr<void> DirectoryIndexCache;

private:
    static std::uint32_t ReadHeader(ResourceReader& reader, std::int64_t fileLength);
    void ReadManifest(ResourceReader& reader, std::int64_t fileLength);
    Base::Bytes ReadFromHandle(std::int64_t offset, int length) const;
    bool Outside(int offset, int length) const;
    void BuildIndex();

    Base::ReadOnlyMemory data_;
    std::unique_ptr<Base::FileHandle> handle_;
    std::int64_t fileLength_ = 0;
    std::string source_;
    std::vector<Entry> entries_;
    std::string names_;  // every entry name, end to end
    // Entry indices ordered by name with '\\' read as '/', ignoring case; equal names keep the manifest's order.
    std::vector<std::uint32_t> byName_;
};

}  // namespace SimsEngine::Formats
