#include "SimsSimulation/ArtPictures.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <memory>
#include <mutex>
#include <vector>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/GsImage.hpp"
#include "Base/Path.hpp"
#include "SimsSimulation/CatalogPictures.hpp"

namespace SimsSimulation::ArtPictures {

namespace {

namespace Binary = Base::BinaryPrimitives;

struct Named {
    std::uint64_t Hash;
    std::uint32_t Offset, Count;
};

struct Pack {
    std::string Game;  // the folder last looked in
    std::unique_ptr<Base::FileHandle> File;
    std::vector<Named> Names;  // a few hundred: held
    std::map<std::uint64_t, Base::Bytes> Tables;  // of the names asked for, so that only pictures are read again
    std::map<std::pair<std::uint64_t, std::uint32_t>, Picture> Kept;
    std::size_t KeptBytes = 0;
};

constexpr std::size_t KeptBudget = 768 * 1024;

std::mutex lock;  // of the pack
Pack pack;

std::uint64_t Read64(std::span<const std::uint8_t> data) {
    return Binary::ReadUInt32LittleEndian(data) |
           static_cast<std::uint64_t>(Binary::ReadUInt32LittleEndian(data.subspan(4))) << 32;
}

// Call with the lock held. False when the folder has no file of pictures.
bool Open(const std::string& game) {
    if (pack.Game == game) return pack.File != nullptr;
    pack = {game, nullptr, {}, {}, {}, 0};
    const auto path = Base::Path::Combine(game, std::string(FileName));
    if (!Base::FileExists(path)) return false;
    try {
        auto file = std::make_unique<Base::FileHandle>(path);
        std::array<std::uint8_t, HeaderSize> header;
        file->ReadExact(0, header, "Truncated art pictures");
        if (std::string_view(reinterpret_cast<const char*>(header.data()), Magic.size()) != Magic) return false;
        const auto count = Binary::ReadUInt32LittleEndian(std::span<const std::uint8_t>(header).subspan(4));
        if (count > 4096) return false;
        Base::Bytes table(count * NameSize);
        file->ReadExact(HeaderSize, table, "Truncated art pictures");
        pack.Names.reserve(count);
        for (std::uint32_t i = 0; i < count; i++) {
            const auto record = std::span<const std::uint8_t>(table).subspan(i * NameSize, NameSize);
            pack.Names.push_back({Read64(record), Binary::ReadUInt32LittleEndian(record.subspan(8)),
                                  Binary::ReadUInt32LittleEndian(record.subspan(12))});
        }
        pack.File = std::move(file);
    } catch (const Base::IOException&) {
    }
    return pack.File != nullptr;
}

void Put32(Base::Bytes& out, std::size_t at, std::uint32_t value) {
    Binary::WriteInt32LittleEndian(std::span<std::uint8_t>(out).subspan(at), static_cast<std::int32_t>(value));
}

}  // namespace

std::string Name(char kind, std::string_view source, int sprite) {
    const auto at = source.find_last_of("/\\:");
    std::string name{kind, '/'};
    for (const char c : source.substr(at == std::string_view::npos ? 0 : at + 1))
        name += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return name + '/' + std::to_string(sprite);
}

std::optional<Picture> Find(const std::string& game, const std::string& name, std::uint32_t variant) {
    const std::lock_guard guard(lock);
    if (!Open(game)) return std::nullopt;
    const auto hash = CatalogPictures::Hash(name);
    if (const auto kept = pack.Kept.find({hash, variant}); kept != pack.Kept.end()) return kept->second;
    const auto named = std::lower_bound(pack.Names.begin(), pack.Names.end(), hash,
                                        [](const Named& entry, std::uint64_t wanted) { return entry.Hash < wanted; });
    if (named == pack.Names.end() || named->Hash != hash || named->Count > 1024) return std::nullopt;
    try {
        if (pack.Tables.size() >= 64) pack.Tables.clear();
        auto& table = pack.Tables[hash];
        if (table.empty()) {
            Base::Bytes read(named->Count * RecordSize);
            pack.File->ReadExact(named->Offset, read, "Truncated art pictures");
            table = std::move(read);
        }
        for (std::uint32_t i = 0; i < named->Count; i++) {
            const auto record = std::span<const std::uint8_t>(table).subspan(i * RecordSize, RecordSize);
            if (Binary::ReadUInt32LittleEndian(record) != variant) continue;
            const auto offset = Binary::ReadUInt32LittleEndian(record.subspan(4));
            const auto size = Binary::ReadUInt32LittleEndian(record.subspan(8));
            const auto dimensions = Binary::ReadUInt32LittleEndian(record.subspan(12));
            if (size > 2u * 1024 * 1024) return std::nullopt;
            Base::Bytes bytes(size);
            pack.File->ReadExact(offset, bytes, "Truncated art pictures");
            if (!Base::GsImage::Read(bytes)) return std::nullopt;
            Picture picture{static_cast<int>(dimensions & 0xFFFF), static_cast<int>(dimensions >> 16),
                            std::make_shared<const Base::Bytes>(std::move(bytes))};
            if (pack.KeptBytes + size > KeptBudget) {
                pack.Kept.clear();
                pack.KeptBytes = 0;
            }
            pack.Kept[{hash, variant}] = picture;
            pack.KeptBytes += size;
            return picture;
        }
    } catch (const Base::IOException&) {
    }
    return std::nullopt;
}

void Release() {
    const std::unique_lock guard(lock, std::try_to_lock);
    if (!guard.owns_lock()) return;
    pack.Kept.clear();
    pack.KeptBytes = 0;
}

void Writer::Add(const std::string& name, std::uint32_t variant, int width, int height, const Base::Bytes& picture) {
    const auto kept = pictures_.try_emplace(picture, 0).first;
    names_[CatalogPictures::Hash(name)][variant] = {width, height, &kept->first};
}

std::size_t Writer::Pictures() const { return pictures_.size(); }

Base::Bytes Writer::Finish() const {
    Base::Bytes out(HeaderSize + names_.size() * NameSize);
    std::copy(Magic.begin(), Magic.end(), out.begin());
    Put32(out, 4, static_cast<std::uint32_t>(names_.size()));
    std::map<const Base::Bytes*, std::uint32_t> offsets;
    std::size_t nameAt = HeaderSize;
    for (const auto& [hash, entries] : names_) {
        // Each name's pictures follow its records: a drive that reads ahead has them.
        std::size_t tableAt = out.size();
        Put32(out, nameAt, static_cast<std::uint32_t>(hash));
        Put32(out, nameAt + 4, static_cast<std::uint32_t>(hash >> 32));
        Put32(out, nameAt + 8, static_cast<std::uint32_t>(tableAt));
        Put32(out, nameAt + 12, static_cast<std::uint32_t>(entries.size()));
        nameAt += NameSize;
        out.resize(tableAt + entries.size() * RecordSize);
        for (const auto& [variant, entry] : entries) {
            auto [at, added] = offsets.try_emplace(entry.Data, static_cast<std::uint32_t>(out.size()));
            if (added) out.insert(out.end(), entry.Data->begin(), entry.Data->end());
            Put32(out, tableAt, variant);
            Put32(out, tableAt + 4, at->second);
            Put32(out, tableAt + 8, static_cast<std::uint32_t>(entry.Data->size()));
            Put32(out, tableAt + 12, static_cast<std::uint32_t>(entry.Width | entry.Height << 16));
            tableAt += RecordSize;
        }
    }
    return out;
}

}  // namespace SimsSimulation::ArtPictures
