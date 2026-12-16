#include "SimsSDL/Core/Packs.hpp"

#include "Base/File.hpp"
#include "Base/Path.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/World/MaterialFiles.hpp"
#include "SimsSDL/Core/GeometryAndJsonPrimitives.hpp"

namespace SimsSDL {

std::string PackContentPaths::ResourceKey(const std::string& path) {
    std::string normalized = path;
    for (char& c : normalized)
        if (c == '\\') c = '/';
    for (std::size_t start = 0;;) {
        const std::size_t end = normalized.find('/', start);
        const std::string part = normalized.substr(start, end - start);
        if (part.empty() || part == "." || part == ".." || part.find(':') != std::string::npos ||
            part.find('\0') != std::string::npos)
            throw ContentError("Unsafe resource path: " + path);
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return SimsEngine::World::MaterialFiles::ToLowerInvariant(normalized);
}

GameContent::GameContent(const std::string& root)
    : root_(Base::GetFullPath(root)), language_(InstalledGameLanguage::Detect(root_)),
      ui_(SimsEngine::Formats::FarArchive::Open(
          Base::Path::Combine(Base::Path::Combine(root_, "UIGraphics"), "UIGraphics.far"))) {}

std::optional<std::string> GameContent::DiskPath(const std::string& resourcePath) const {
    std::string current = root_;
    for (std::size_t start = 0; start < resourcePath.size();) {
        std::size_t end = resourcePath.find('/', start);
        if (end == std::string::npos) end = resourcePath.size();
        const std::string part = resourcePath.substr(start, end - start);
        start = end + 1;
        if (part.empty()) continue;
        if (!Base::Directory::Exists(current)) return std::nullopt;

        std::optional<std::string> matched;
        for (const auto& candidate : Base::Directory::EnumerateFileSystemEntries(current)) {
            if (Base::EqualsOrdinalIgnoreCase(Base::Path::GetFileName(candidate), part)) {
                matched = candidate;
                break;
            }
        }
        if (!matched) return std::nullopt;
        current = *matched;
    }
    return current;
}

Base::Bytes GameContent::Read(const std::string& path) const {
    const std::string key = PackContentPaths::ResourceKey(path);
    if (const auto loosePath = DiskPath(key)) return Base::ReadAllBytes(*loosePath);
    if (key.starts_with("uigraphics/")) {
        if (const auto* entry = ui_->Find(key.substr(11))) return ui_->Read(*entry).ToArray();
    }
    throw ContentError("Missing game resource: " + path);
}

}  // namespace SimsSDL
