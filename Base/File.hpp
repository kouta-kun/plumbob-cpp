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
#elif defined(_EE)
    std::string path_;
    std::int64_t length_;
#else
    int descriptor_;
#endif
};

Bytes ReadAllBytes(const std::string& path);
void WriteAllBytes(const std::string& path, ByteSpan bytes);
std::string GetFullPath(const std::string& path);

// File.Move(from, to, overwrite), File.Delete (a missing file is not an error), Directory.CreateDirectory,
// Directory.Delete(path, recursive) (throws if missing).
void MoveFile(const std::string& from, const std::string& to, bool overwrite);
void DeleteFile(const std::string& path);
void CreateDirectory(const std::string& path);
void DeleteDirectory(const std::string& path, bool recursive);
// Guid.NewGuid().ToString("N"): 32 lowercase hex digits.
std::string NewGuidN();

}  // namespace Base
