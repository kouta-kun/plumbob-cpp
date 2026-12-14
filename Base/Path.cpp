#include "Base/Path.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <ratio>
#include <system_error>

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Text.hpp"

namespace Base {

namespace {
namespace fs = std::filesystem;

fs::path Native(const std::string& path) { return fs::path(std::u8string(path.begin(), path.end())); }
std::string Utf8(const fs::path& path) {
    const auto text = path.u8string();
    return std::string(text.begin(), text.end());
}

bool IsSeparator(char c) {
#ifdef _WIN32
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}

std::size_t NameStart(const std::string& path) {
    for (auto i = path.size(); i > 0; i--)
        if (IsSeparator(path[i - 1])) return i;
    return 0;
}

enum class Kind { Files, Directories, Both };

std::vector<std::string> List(const std::string& path, Kind kind) {
    std::vector<std::string> entries;
    std::error_code error;
    fs::directory_iterator iterator(Native(path), error);
    if (error) throw IOException("Could not find a part of the path '" + path + "'.");
    for (const auto& item : iterator) {
        std::error_code status;
        const bool directory = item.is_directory(status);
        if (kind == Kind::Both || directory == (kind == Kind::Directories))
            entries.push_back(Path::Combine(path, Utf8(item.path().filename())));
    }
    return entries;
}

std::int64_t Ticks(fs::file_time_type time) {
    using Tick = std::chrono::duration<std::int64_t, std::ratio<1, 10'000'000>>;
    return std::chrono::duration_cast<Tick>(time.time_since_epoch()).count();
}
}  // namespace

namespace Path {

std::string GetFileName(const std::string& path) { return path.substr(NameStart(path)); }

std::string GetExtension(const std::string& path) {
    const auto dot = path.rfind('.');
    if (dot == std::string::npos || dot < NameStart(path) || dot + 1 == path.size()) return "";
    return path.substr(dot);
}

bool HasExtension(const std::string& path) { return !GetExtension(path).empty(); }

std::string GetFileNameWithoutExtension(const std::string& path) {
    const auto name = GetFileName(path);
    const auto dot = name.rfind('.');
    return dot == std::string::npos ? name : name.substr(0, dot);
}

std::optional<std::string> GetDirectoryName(const std::string& path) {
    if (path.empty() || path == "/") return std::nullopt;
    auto end = NameStart(path);
    while (end > 1 && IsSeparator(path[end - 1])) end--;
    return path.substr(0, end);
}

std::string Combine(const std::string& first, const std::string& second) {
    if (first.empty() || (!second.empty() && IsSeparator(second[0]))) return second;
    if (second.empty()) return first;
    return IsSeparator(first.back()) ? first + second : first + "/" + second;
}

std::string GetRelativePath(const std::string& relativeTo, const std::string& path) {
    auto from = Native(GetFullPath(relativeTo));
    auto to = Native(GetFullPath(path));
    if (!from.has_filename()) from = from.parent_path();
    const auto relative = to.lexically_relative(from);
    return relative.empty() ? Utf8(to) : Utf8(relative);
}

}  // namespace Path

namespace Directory {

bool Exists(const std::string& path) {
    std::error_code error;
    return !path.empty() && fs::is_directory(Native(path), error);
}

std::vector<std::string> EnumerateFiles(const std::string& path) { return List(path, Kind::Files); }
std::vector<std::string> EnumerateDirectories(const std::string& path) { return List(path, Kind::Directories); }
std::vector<std::string> EnumerateFileSystemEntries(const std::string& path) { return List(path, Kind::Both); }

std::vector<std::string> EnumerateFilesWithExtension(const std::string& path, const std::string& extension) {
    auto files = List(path, Kind::Files);
    std::erase_if(files, [&](const std::string& file) {
        const auto name = Path::GetFileName(file);
        return name.starts_with('.') || name.size() < extension.size() ||
               !EqualsOrdinalIgnoreCase(std::string_view(name).substr(name.size() - extension.size()), extension);
    });
    return files;
}

std::vector<std::string> Ordered(std::vector<std::string> paths) {
    std::stable_sort(paths.begin(), paths.end(), OrdinalIgnoreCaseLess{});
    return paths;
}

}  // namespace Directory

bool FileExists(const std::string& path) {
    std::error_code error;
    const auto status = fs::status(Native(path), error);
    return !error && fs::exists(status) && !fs::is_directory(status);
}

FileStamp ReadFileStamp(const std::string& path) {
    if (!FileExists(path)) return {0, -1};
    std::error_code error;
    const auto time = fs::last_write_time(Native(path), error);
    const auto length = fs::file_size(Native(path), error);
    if (error) return {0, -1};
    return {Ticks(time), static_cast<std::int64_t>(length)};
}

FileStamp ReadDirectoryStamp(const std::string& path) {
    if (!Directory::Exists(path)) return {0, -1};
    std::error_code error;
    const auto time = fs::last_write_time(Native(path), error);
    if (error) return {0, -1};
    return {Ticks(time), 0};
}

std::int64_t NowFileTicks() { return Ticks(fs::file_time_type::clock::now()); }

std::vector<std::string> ReadAllLines(const std::string& path) {
    const auto bytes = ReadAllBytes(path);
    std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start < text.size()) {
        auto end = text.find_first_of("\r\n", start);
        if (end == std::string_view::npos) end = text.size();
        lines.emplace_back(text.substr(start, end - start));
        if (end + 1 < text.size() && text[end] == '\r' && text[end + 1] == '\n') end++;
        start = end + 1;
    }
    return lines;
}

}  // namespace Base
