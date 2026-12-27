#ifdef _EE
#include <array>
#include <mutex>
#endif
#include "Base/File.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "Base/Exceptions.hpp"

namespace Base {

namespace {
std::filesystem::path ToPath(const std::string& path) {
    return std::filesystem::path(std::u8string(path.begin(), path.end()));
}
std::string FromPath(const std::filesystem::path& path) {
    const auto text = path.u8string();
    return std::string(text.begin(), text.end());
}
[[noreturn]] void ThrowOpenFailure(const std::string& path) {
    std::error_code error;
    if (!std::filesystem::exists(ToPath(path), error)) throw FileNotFoundException("Could not find file '" + path + "'.");
    throw IOException("Could not open '" + path + "'.");
}
}  // namespace

#ifdef _WIN32

FileHandle::FileHandle(const std::string& path)
    : handle_(CreateFileW(ToPath(path).c_str(), GENERIC_READ,
                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                          FILE_ATTRIBUTE_NORMAL, nullptr)) {
    if (handle_ == INVALID_HANDLE_VALUE) ThrowOpenFailure(path);
}

FileHandle::~FileHandle() { CloseHandle(handle_); }

std::int64_t FileHandle::Length() const {
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(handle_, &size)) throw IOException("Could not get a file's length.");
    return size.QuadPart;
}

void FileHandle::ReadExact(std::int64_t offset, std::span<std::uint8_t> destination, const char* what) const {
    std::size_t total = 0;
    while (total < destination.size()) {
        const auto at = static_cast<std::uint64_t>(offset) + total;
        OVERLAPPED position{};
        position.Offset = static_cast<DWORD>(at);
        position.OffsetHigh = static_cast<DWORD>(at >> 32);
        DWORD read = 0;
        const auto wanted = static_cast<DWORD>(std::min<std::size_t>(destination.size() - total, 1u << 30));
        if (!ReadFile(handle_, destination.data() + total, wanted, &read, &position) || read == 0)
            throw EndOfStreamException(what + std::to_string(at) + ".");
        total += read;
    }
}

#elif defined(_EE)

// The EE has 64 descriptors and the engine keeps a handle for every FAR archive, so the handles share a few.
namespace {

struct PooledFile {
    const FileHandle* Owner = nullptr;
    int Descriptor = -1;
    std::uint32_t Used = 0;
};

std::mutex poolLock;
std::array<PooledFile, 32> pool;
std::uint32_t poolClock = 0;

// The owner's descriptor, opened in place of the least recently used one if it has none. Call with the lock held.
int Borrow(const FileHandle* owner, const std::string& path) {
    PooledFile* slot = &pool[0];
    for (auto& file : pool) {
        if (file.Owner == owner) {
            file.Used = ++poolClock;
            return file.Descriptor;
        }
        if (file.Used < slot->Used) slot = &file;
    }
    if (slot->Owner) ::close(slot->Descriptor);
    *slot = {};
    const int descriptor = ::open(path.c_str(), O_RDONLY);
    if (descriptor >= 0) *slot = {owner, descriptor, ++poolClock};
    return descriptor;
}

}  // namespace

FileHandle::FileHandle(const std::string& path) : path_(path) {
    const std::lock_guard lock(poolLock);
    const int descriptor = Borrow(this, path_);
    if (descriptor < 0) ThrowOpenFailure(path);
    struct stat status {};
    if (::fstat(descriptor, &status) != 0) throw IOException("Could not get a file's length.");
    length_ = status.st_size;
}

FileHandle::~FileHandle() {
    const std::lock_guard lock(poolLock);
    for (auto& file : pool) {
        if (file.Owner != this) continue;
        ::close(file.Descriptor);
        file = {};
    }
}

std::int64_t FileHandle::Length() const { return length_; }

void FileHandle::ReadExact(std::int64_t offset, std::span<std::uint8_t> destination, const char* what) const {
    const std::lock_guard lock(poolLock);
    const int descriptor = Borrow(this, path_);
    std::size_t total = 0;
    while (total < destination.size()) {
        const auto read = descriptor < 0 ? -1
                                         : ::pread(descriptor, destination.data() + total, destination.size() - total,
                                                   static_cast<off_t>(offset + static_cast<std::int64_t>(total)));
        if (read < 0 && errno == EINTR) continue;
        if (read <= 0) throw EndOfStreamException(what + std::to_string(offset + static_cast<std::int64_t>(total)) + ".");
        total += static_cast<std::size_t>(read);
    }
}

#else

FileHandle::FileHandle(const std::string& path) : descriptor_(::open(path.c_str(), O_RDONLY)) {
    if (descriptor_ < 0) ThrowOpenFailure(path);
}

FileHandle::~FileHandle() { ::close(descriptor_); }

std::int64_t FileHandle::Length() const {
    struct stat status {};
    if (::fstat(descriptor_, &status) != 0) throw IOException("Could not get a file's length.");
    return status.st_size;
}

void FileHandle::ReadExact(std::int64_t offset, std::span<std::uint8_t> destination, const char* what) const {
    std::size_t total = 0;
    while (total < destination.size()) {
        const auto read = ::pread(descriptor_, destination.data() + total, destination.size() - total,
                                  static_cast<off_t>(offset + static_cast<std::int64_t>(total)));
        if (read < 0 && errno == EINTR) continue;
        if (read <= 0) throw EndOfStreamException(what + std::to_string(offset + static_cast<std::int64_t>(total)) + ".");
        total += static_cast<std::size_t>(read);
    }
}

#endif

Bytes ReadAllBytes(const std::string& path) {
    const FileHandle handle(path);
    Bytes bytes(static_cast<std::size_t>(handle.Length()));
    handle.ReadExact(0, bytes, "Unexpected end of file at offset ");
    return bytes;
}

void WriteAllBytes(const std::string& path, ByteSpan bytes) {
    std::ofstream output(ToPath(path), std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    output.close();
    if (!output) throw IOException("Could not write '" + path + "'.");
}

std::string GetFullPath(const std::string& path) {
#ifdef _EE
    // "host:x", "cdrom0:x": a device path is already full, though std::filesystem reads it as relative.
    if (path.find(':') != std::string::npos) return FromPath(ToPath(path).lexically_normal());
#endif
    return FromPath(std::filesystem::absolute(ToPath(path)).lexically_normal());
}

}  // namespace Base

#include <filesystem>
#include <random>

#include "Base/Exceptions.hpp"

namespace Base {

void MoveFile(const std::string& from, const std::string& to, bool overwrite) {
    std::error_code error;
    if (!overwrite && std::filesystem::exists(to)) throw IOException("The file already exists: " + to);
#ifdef _EE
    // The disc's file system (ps2/vfs.cpp) and the IOP's file calls have no rename: the file is copied.
    WriteAllBytes(to, ReadAllBytes(from));
    std::filesystem::remove(from, error);
#else
    std::filesystem::rename(from, to, error);
#endif
    if (error) throw IOException("Could not move " + from + ": " + error.message());
}

void DeleteFile(const std::string& path) {
    std::error_code error;
    std::filesystem::remove(path, error);
    if (error) throw IOException("Could not delete " + path + ": " + error.message());
}

void CreateDirectory(const std::string& path) {
    std::error_code error;
    std::filesystem::create_directories(path, error);
    if (error) throw IOException("Could not create " + path + ": " + error.message());
}

void DeleteDirectory(const std::string& path, bool recursive) {
    std::error_code error;
    if (!std::filesystem::is_directory(path, error)) throw IOException("Directory not found: " + path);
    if (recursive) std::filesystem::remove_all(path, error);
    else std::filesystem::remove(path, error);
    if (error) throw IOException("Could not delete " + path + ": " + error.message());
}

std::string NewGuidN() {
    static thread_local std::mt19937_64 generator{std::random_device{}()};
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    for (int i = 0; i < 2; i++) {
        const std::uint64_t part = generator();
        for (int shift = 60; shift >= 0; shift -= 4) out += digits[(part >> shift) & 0xf];
    }
    return out;
}

}  // namespace Base
