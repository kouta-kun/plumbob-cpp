#pragma once

#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <random>
#include <string>

#include "Base/Memory.hpp"

namespace SimsEngine::Tests {

inline Base::Bytes B(std::initializer_list<int> values) {
    Base::Bytes bytes;
    for (const int value : values) bytes.push_back(static_cast<std::uint8_t>(value));
    return bytes;
}

inline Base::Bytes Ascii(const std::string& text) { return Base::Bytes(text.begin(), text.end()); }

// Directory.CreateTempSubdirectory, removed on destruction.
struct TempDirectory {
    std::filesystem::path Path;
    explicit TempDirectory(const std::string& prefix) {
        std::random_device random;
        do {
            Path = std::filesystem::temp_directory_path() / (prefix + std::to_string(random()));
        } while (!std::filesystem::create_directory(Path));
    }
    ~TempDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(Path, ignored);
    }
    std::string File(const std::string& name) const { return (Path / name).string(); }
};

}  // namespace SimsEngine::Tests
