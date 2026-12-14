#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

#include "Base/Memory.hpp"

// The parts of System.IO the engine uses. Paths are UTF-8 strings, as in the C#.
namespace Base {

// A read-only SafeFileHandle with RandomAccess reads; safe to read from several threads.
class FileHandle {
public:
    explicit FileHandle(const std::string& path);
    ~FileHandle();
    FileHandle(const FileHandle&) = delete;
    FileHandle& operator=(const FileHandle&) = delete;

    std::int64_t Length() const;
    // Fills the destination or throws EndOfStreamException with the given message.
    void ReadExact(std::int64_t offset, std::span<std::uint8_t> destination, const char* what) const;

private:
#ifdef _WIN32
    void* handle_;
#else
    int descriptor_;
#endif
};

Bytes ReadAllBytes(const std::string& path);
void WriteAllBytes(const std::string& path, ByteSpan bytes);
std::string GetFullPath(const std::string& path);

}  // namespace Base
