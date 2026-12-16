#pragma once

// The bitmap writing the C# repeats in ObjectCatalog and the build catalog pages.
#include <optional>
#include <string>

#include "Base/BinaryPrimitives.hpp"
#include "Base/File.hpp"
#include "Base/Json.hpp"
#include "Base/Path.hpp"
#include "Base/Sha256.hpp"

namespace SimsSimulation::CatalogBitmap {

// A 32-bit BMP of width x height pixels, all zero. `headerHeight` is -height for a top-down picture.
inline Base::Bytes Header(int width, int height, int headerHeight) {
    namespace Binary = Base::BinaryPrimitives;
    Base::Bytes bytes(54 + static_cast<std::size_t>(width) * height * 4);
    const std::span<std::uint8_t> data(bytes);
    bytes[0] = 'B';
    bytes[1] = 'M';
    Binary::WriteInt32LittleEndian(data.subspan(2), static_cast<std::int32_t>(bytes.size()));
    Binary::WriteInt32LittleEndian(data.subspan(10), 54);
    Binary::WriteInt32LittleEndian(data.subspan(14), 40);
    Binary::WriteInt32LittleEndian(data.subspan(18), width);
    Binary::WriteInt32LittleEndian(data.subspan(22), headerHeight);
    Binary::WriteInt16LittleEndian(data.subspan(26), 1);
    Binary::WriteInt16LittleEndian(data.subspan(28), 32);
    Binary::WriteInt32LittleEndian(data.subspan(34), width * height * 4);
    return bytes;
}

// A top-down picture filled with the magenta that the client keys out.
inline Base::Bytes Keyed(int width, int height) {
    auto bytes = Header(width, height, -height);
    for (std::size_t t = 54; t < bytes.size(); t += 4) {
        bytes[t] = 255;
        bytes[t + 2] = 255;
        bytes[t + 3] = 255;
    }
    return bytes;
}

// Writes the picture as ui-<sha256>.bmp in the session directory and returns { file, columns, rows }.
inline Base::Json Store(const Base::Bytes& data, int columns, const std::string& session) {
    auto file = "ui-" + Base::Sha256::ToHex(Base::Sha256::Hash(data)) + ".bmp";
    for (auto& c : file)
        if (c >= 'A' && c <= 'F') c = static_cast<char>(c + ('a' - 'A'));
    Base::CreateDirectory(session);
    const auto path = Base::Path::Combine(session, file);
    if (!Base::FileExists(path)) Base::WriteAllBytes(path, data);
    return Base::Json::Object({{"file", file}, {"columns", columns}, {"rows", 1}});
}

// Store, or null when the bytes are not a bitmap of at most 4 MiB.
inline Base::Json StoreIfBitmap(const std::optional<Base::Bytes>& data, int columns, const std::string& session) {
    if (!data || data->size() < 54 || data->size() > 4 * 1024 * 1024 || (*data)[0] != 'B' || (*data)[1] != 'M') return Base::Json();
    return Store(*data, columns, session);
}

}  // namespace SimsSimulation::CatalogBitmap
