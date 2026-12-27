#include "SimsSimulation/CatalogPictures.hpp"

#include <array>
#include <cstdio>
#include <memory>
#include <mutex>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/GsImage.hpp"
#include "Base/Path.hpp"

namespace SimsSimulation::CatalogPictures {

namespace {

namespace Binary = Base::BinaryPrimitives;

// A reference's file name looks like the ones CatalogBitmap::Store gives, "ui-<64 hex digits>.bmp", which the client
// expects; no hash starts with this many zeros. The last 16 digits are the picture's offset.
constexpr std::string_view Prefix = "ui-000000000000000000000000000000000000000000000000";
constexpr std::size_t NameSize = 3 + 64 + 4;

struct Pack {
    std::string Game;  // the folder last looked in
    std::unique_ptr<Base::FileHandle> File;
    std::uint32_t Count = 0;
};

std::mutex lock;  // of the pack
Pack pack;
Recorder recorder;

// Call with the lock held. False when the folder has no file of pictures.
bool Open(const std::string& game) {
    if (pack.Game == game) return pack.File != nullptr;
    pack = {game, nullptr, 0};
    const auto path = Base::Path::Combine(game, std::string(FileName));
    if (!Base::FileExists(path)) return false;
    try {
        auto file = std::make_unique<Base::FileHandle>(path);
        std::array<std::uint8_t, HeaderSize> header;
        file->ReadExact(0, header, "Truncated catalog pictures");
        if (std::string_view(reinterpret_cast<const char*>(header.data()), Magic.size()) != Magic) return false;
        pack.Count = Binary::ReadUInt32LittleEndian(std::span<const std::uint8_t>(header).subspan(4));
        pack.File = std::move(file);
    } catch (const Base::IOException&) {
    }
    return pack.File != nullptr;
}

}  // namespace

std::optional<Base::Json> Find(const std::string& game, const std::string& key) {
    const std::lock_guard guard(lock);
    if (!Open(game)) return std::nullopt;
    try {
        // Searched where it is, not held in memory.
        const auto wanted = Hash(key);
        std::uint32_t low = 0, high = pack.Count;
        while (low < high) {
            const auto middle = low + (high - low) / 2;
            std::array<std::uint8_t, RecordSize> record;
            pack.File->ReadExact(static_cast<std::int64_t>(HeaderSize + middle * RecordSize), record,
                                 "Truncated catalog pictures");
            const std::span<const std::uint8_t> data(record);
            const auto hash = Binary::ReadUInt32LittleEndian(data) |
                              static_cast<std::uint64_t>(Binary::ReadUInt32LittleEndian(data.subspan(4))) << 32;
            if (hash < wanted) {
                low = middle + 1;
                continue;
            }
            if (hash > wanted) {
                high = middle;
                continue;
            }
            const auto offset = Binary::ReadUInt32LittleEndian(data.subspan(8));
            if (!offset) return Base::Json();
            std::array<std::uint8_t, PictureHeaderSize> picture;
            pack.File->ReadExact(offset, picture, "Truncated catalog pictures");
            char digits[17];
            std::snprintf(digits, sizeof digits, "%08x%08x", 0u, static_cast<unsigned>(offset));
            return Base::Json::Object({{"file", std::string(Prefix) + digits + ".bmp"},
                                       {"columns", static_cast<int>(picture[0])},
                                       {"rows", 1}});
        }
    } catch (const Base::IOException&) {
    }
    return std::nullopt;
}

std::optional<Picture> Read(const std::string& file) {
    if (file.size() != NameSize || !file.starts_with(Prefix)) return std::nullopt;
    const std::lock_guard guard(lock);
    if (!pack.File) return std::nullopt;
    std::uint32_t offset = 0;
    for (std::size_t i = Prefix.size(); i < Prefix.size() + 16; i++) {
        const char c = file[i];
        offset = offset * 16 + static_cast<std::uint32_t>(c <= '9' ? c - '0' : c - 'a' + 10);
    }
    std::array<std::uint8_t, PictureHeaderSize> header;
    pack.File->ReadExact(offset, header, "Truncated catalog pictures");
    const auto size = Binary::ReadUInt32LittleEndian(std::span<const std::uint8_t>(header).subspan(4));
    if (size > 2u * 1024 * 1024) throw Base::InvalidDataException("Invalid catalog picture");
    Picture picture;
    picture.Gs.resize(size);
    pack.File->ReadExact(offset + PictureHeaderSize, picture.Gs, "Truncated catalog pictures");
    if (!Base::GsImage::Read(picture.Gs)) throw Base::InvalidDataException("Invalid catalog picture");
    return picture;
}

void Record(Recorder made) { recorder = std::move(made); }
void Recorded(const std::string& key, const Base::Json& reference) { recorder(key, reference); }
bool Recording() { return static_cast<bool>(recorder); }

}  // namespace SimsSimulation::CatalogPictures
