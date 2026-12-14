#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// System.IO.Path, Directory and FileInfo as the engine uses them. Paths are UTF-8 strings.
namespace Base::Path {

std::string GetFileName(const std::string& path);
std::string GetExtension(const std::string& path);
bool HasExtension(const std::string& path);
std::string GetFileNameWithoutExtension(const std::string& path);
std::optional<std::string> GetDirectoryName(const std::string& path);
std::string Combine(const std::string& first, const std::string& second);
std::string GetRelativePath(const std::string& relativeTo, const std::string& path);

}  // namespace Base::Path

namespace Base::Directory {

bool Exists(const std::string& path);
// In the order the file system lists them, as .NET does. Hidden means a leading dot, which only the overloads that
// take EnumerationOptions skip.
std::vector<std::string> EnumerateFiles(const std::string& path);
std::vector<std::string> EnumerateDirectories(const std::string& path);
std::vector<std::string> EnumerateFileSystemEntries(const std::string& path);
// EnumerateFiles(path, "*" + extension, MatchCasing.CaseInsensitive)
std::vector<std::string> EnumerateFilesWithExtension(const std::string& path, const std::string& extension);
// .Order(StringComparer.OrdinalIgnoreCase)
std::vector<std::string> Ordered(std::vector<std::string> paths);

}  // namespace Base::Directory

namespace Base {

bool FileExists(const std::string& path);
struct FileStamp {
    std::int64_t Ticks = 0;  // 100 ns units, as DateTime.Ticks, from an arbitrary origin
    std::int64_t Length = -1;
    friend bool operator==(const FileStamp&, const FileStamp&) = default;
};
FileStamp ReadFileStamp(const std::string& path);
FileStamp ReadDirectoryStamp(const std::string& path);
std::int64_t NowFileTicks();
// File.ReadAllLines for a UTF-8 file.
std::vector<std::string> ReadAllLines(const std::string& path);

}  // namespace Base
