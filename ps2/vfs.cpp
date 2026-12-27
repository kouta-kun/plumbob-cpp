// The IOP file calls (fileio.h), wrapped (-Wl,--wrap in build.sh) for two reasons. They share buffers and are not safe
// to make from two threads, so each takes one lock. And paths starting "pak:" are served from the disc's archives:
// ps2/make_iso.py writes them and the index, FILES.IDX. Writes under "pak:" go to memory and are lost at power off.
// fileio.h refuses to be included in a program that has newlib, so the calls are declared by the names libcglue uses.
#include "ps2/gs.hpp"
#include "ps2/oom.hpp"
#include "ps2/savestore.hpp"
#include <reent.h>
#include <dirent.h>
#include <malloc.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "ps2/vfs.hpp"

extern "C" {
int __real_fioOpen(const char*, int);
int __real_fioClose(int);
int __real_fioRead(int, void*, int);
int __real_fioWrite(int, const void*, int);
int __real_fioLseek(int, int, int);
int __real_fioIoctl(int, int, void*);
int __real_fioMkdir(const char*);
int __real_fioRmdir(const char*);
int __real_fioRemove(const char*);
int __real_fioDopen(const char*);
int __real_fioDclose(int);
int __real_fioDread(int, void*);
int __real_fioGetstat(const char*, void*);
}

namespace {

// io_stat_t and io_dirent_t of io_common.h.
struct Stat {
    unsigned mode, attr, size;
    unsigned char times[24];
    unsigned hisize;
};
struct Entry {
    Stat stat;
    char name[256];
    void* privdata;
};
constexpr unsigned IsFile = 0x0010, IsDirectory = 0x0020, AllAccess = 0x0007;
constexpr int ReadOnly = 1, WriteOnly = 2, Append = 0x0100, Create = 0x0200, Truncate = 0x0400;
constexpr int NoEntry = -2, BadFile = -9, Exists = -17, Invalid = -22;
constexpr int FirstHandle = 0x10000;  // above the IOP's own

using Memory = std::vector<char>;

// One file or directory. The table is one array sorted by path, ignoring case: a std::map of shared nodes took several
// times the room. A path is in two parts, both as written, so that a directory's name is kept once for all its files.
struct Node {
    const char* Directory;  // the path of the directory it is in, "" at the top
    const char* Name;
    unsigned Offset, Size;
    // The contents when Pak is -1; open handles share it. Null for a file the save store holds packed (ps2/savestore.hpp).
    std::shared_ptr<Memory> Data;
    int Pak;
    bool IsDirectoryNode;
    bool Owned;  // made while running: the two strings are one malloc block, at Directory
};

struct Listed {
    std::string Name;
    Stat Status;
};

struct Open {
    bool File = false;
    int Pak = -1;
    unsigned Offset = 0, Size = 0;
    std::shared_ptr<Memory> Data;
    unsigned At = 0;
    std::vector<Listed> List;  // of an open directory
    std::string Writes;        // the path, of a file the save keeps that is open for writing
};

std::recursive_mutex& Lock() {
    static std::recursive_mutex lock;
    return lock;
}

std::vector<Node> Nodes;  // by path below "pak:", without slashes at the ends
std::map<int, Open> Handles;
int NextHandle = FirstHandle;
std::vector<int> Paks;

// The engine reads many small pieces, and every seek of a disc is slow: whole blocks are kept.
// As many as the overlay's memory holds: while a house is played the cache then takes none of the heap.
constexpr unsigned BlockSize = 64 * 1024, BlockCount = 13;
struct Block {
    int Pak = -1;
    unsigned Start = 0, Length = 0, Used = 0;
    char* Data = nullptr;
};
Block Blocks[BlockCount];
unsigned Clock = 0;
// Blocks in memory that is not the heap's (the overlay's) are the first ones.
unsigned Lent = 0;
// How many of the others may be allocated: fewer once memory has run short.
constexpr unsigned ShortBlockCount = 4;
unsigned HeapBlockLimit = BlockCount;

int ReadDisc(int pak, unsigned offset, char* to, unsigned size) {
    if (__real_fioLseek(Paks[pak], static_cast<int>(offset), 0) < 0) return -1;
    unsigned done = 0;
    while (done < size) {
        const int got = __real_fioRead(Paks[pak], to + done, static_cast<int>(size - done));
        if (got <= 0) break;
        done += static_cast<unsigned>(got);
    }
    return static_cast<int>(done);
}

bool ReadPak(int pak, unsigned offset, char* to, unsigned size) {
    if (size >= BlockSize) return ReadDisc(pak, offset, to, size) == static_cast<int>(size);
    while (size > 0) {
        const unsigned start = offset / BlockSize * BlockSize;
        Block* found = nullptr;
        Block* oldest = nullptr;
        unsigned allocated = 0;
        for (unsigned i = Lent; i < BlockCount; i++) allocated += Blocks[i].Data != nullptr;
        for (auto& block : Blocks) {
            if (block.Pak == pak && block.Start == start) found = &block;
            if (!block.Data && allocated >= HeapBlockLimit) continue;  // may not be allocated now
            if (!oldest || block.Used < oldest->Used) oldest = &block;
        }
        if (!found) {
            found = oldest;
            if (found && !found->Data) {
                const ps2::oom::Fallible fallible;
                found->Data = static_cast<char*>(memalign(64, BlockSize));
            }
            // No memory for a block: the piece goes straight to the caller.
            if (!found || !found->Data) return ReadDisc(pak, offset, to, size) == static_cast<int>(size);
            const int got = ReadDisc(pak, start, found->Data, BlockSize);
            found->Pak = got > 0 ? pak : -1;
            found->Start = start;
            found->Length = got > 0 ? static_cast<unsigned>(got) : 0;
        }
        found->Used = ++Clock;
        const unsigned at = offset - start;
        if (at >= found->Length) return false;
        const unsigned part = std::min(size, found->Length - at);
        std::memcpy(to, found->Data + at, part);
        to += part;
        offset += part;
        size -= part;
    }
    return true;
}

bool OnDisc(const char* path) { return std::strncmp(path, "pak:", 4) == 0; }

// "pak:/a//B/../c" to "a/c", keeping the case.
std::string Clean(const char* path) {
    std::vector<std::string> parts;
    std::string part;
    for (const char* c = path + 4;; c++) {
        if (*c && *c != '/' && *c != '\\') {
            part += *c;
            continue;
        }
        if (part == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!part.empty() && part != ".") {
            parts.push_back(part);
        }
        part.clear();
        if (!*c) break;
    }
    std::string joined;
    for (const auto& p : parts) joined += (joined.empty() ? "" : "/") + p;
    return joined;
}

unsigned char Fold(char c) { return static_cast<unsigned char>(c >= 'A' && c <= 'Z' ? c + 32 : c); }

// A node's path, or a given one, a folded character at a time.
struct Path {
    explicit Path(const Node& node) : at(*node.Directory ? node.Directory : node.Name), name(*node.Directory ? node.Name : nullptr) {}
    explicit Path(const char* path) : at(path), name(nullptr) {}
    unsigned char Next() {
        if (*at) return Fold(*at++);
        if (!name) return 0;
        at = name;
        name = nullptr;
        return '/';
    }
    const char* at;
    const char* name;
};

int Compare(Path a, Path b) {
    for (;;) {
        const unsigned char x = a.Next(), y = b.Next();
        if (x != y) return x < y ? -1 : 1;
        if (!x) return 0;
    }
}

bool Before(const Node& a, const Node& b) { return Compare(Path(a), Path(b)) < 0; }

void Release(const Node& node) {
    if (node.Owned) std::free(const_cast<char*>(node.Directory));
}

std::vector<Node>::iterator Position(const std::string& path) {
    return std::lower_bound(Nodes.begin(), Nodes.end(), path.c_str(),
                            [](const Node& node, const char* wanted) { return Compare(Path(node), Path(wanted)) < 0; });
}

// The pointer holds until a node is added or erased.
Node* Find(const std::string& path) {
    const auto found = Position(path);
    return found != Nodes.end() && Compare(Path(*found), Path(path.c_str())) == 0 ? &*found : nullptr;
}

std::string Parent(const std::string& path) {
    const auto at = path.find_last_of('/');
    return at == std::string::npos ? std::string() : path.substr(0, at);
}

std::string FullPath(const Node& node) {
    return *node.Directory ? std::string(node.Directory) + "/" + node.Name : std::string(node.Name);
}

// A file or directory made while running, in a directory that exists.
Node* Add(const std::string& path, bool directory) {
    const Node* parent = Find(Parent(path));
    if (!parent) return nullptr;
    const std::string in = FullPath(*parent), name = path.substr(path.find_last_of('/') + 1);
    char* strings = static_cast<char*>(std::malloc(in.size() + name.size() + 2));
    if (!strings) return nullptr;
    std::memcpy(strings, in.c_str(), in.size() + 1);
    std::memcpy(strings + in.size() + 1, name.c_str(), name.size() + 1);
    // Not the vector's doubling: the table is large and grows by a few saves.
    if (Nodes.size() == Nodes.capacity()) Nodes.reserve(Nodes.size() + 64);
    return &*Nodes.insert(Position(path), Node{strings, strings + in.size() + 1, 0, 0,
                                               directory ? nullptr : std::make_shared<Memory>(), -1, directory, true});
}

void Describe(const Node& node, Stat& out) {
    std::memset(&out, 0, sizeof out);
    out.mode = (node.IsDirectoryNode ? IsDirectory : IsFile) | AllAccess;
    out.size = node.Pak < 0 && node.Data ? node.Data->size() : node.Size;
}

// The disc's index, a line a file or empty directory, to the table: archive (-1 for a directory), offset, size, path.
// The strings go into one block that is never freed; everything else made here is.
void Build(char* text, std::size_t size) {
    struct Line {
        int pak;
        unsigned offset, size;
        std::string_view path;
    };
    std::vector<Line> lines;
    lines.reserve(std::count(text, text + size, '\n') + 1);
    for (std::size_t at = 0; at < size;) {
        const char* newline = static_cast<const char*>(std::memchr(text + at, '\n', size - at));
        const std::size_t end = newline ? static_cast<std::size_t>(newline - text) : size;
        char* cursor = text + at;
        const int pak = static_cast<int>(std::strtol(cursor, &cursor, 10));
        const unsigned offset = std::strtoul(cursor, &cursor, 10);
        const unsigned length = std::strtoul(cursor, &cursor, 10);
        lines.push_back({pak, offset, length, std::string_view(cursor + 1, text + end - cursor - 1)});
        at = end + 1;
    }
    const auto less = [](std::string_view a, std::string_view b) {
        return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(),
                                            [](char x, char y) { return Fold(x) < Fold(y); });
    };
    // Every directory, each once, spelled as it first is.
    std::set<std::string_view, decltype(less)> directories(less);
    directories.insert(std::string_view());
    for (const Line& line : lines) {
        for (std::size_t slash = line.path.find('/'); slash != std::string_view::npos; slash = line.path.find('/', slash + 1))
            directories.insert(line.path.substr(0, slash));
        if (line.pak < 0) directories.insert(line.path);
    }
    const auto parent = [](std::string_view path) {
        const auto at = path.find_last_of('/');
        return at == std::string_view::npos ? std::string_view() : path.substr(0, at);
    };
    const auto leaf = [](std::string_view path) { return path.substr(path.find_last_of('/') + 1); };

    std::size_t files = 0, bytes = 0;
    for (const auto directory : directories) bytes += directory.size() + leaf(directory).size() + 2;
    for (const Line& line : lines)
        if (line.pak >= 0) {
            files++;
            bytes += leaf(line.path).size() + 1;
        }
    char* next = static_cast<char*>(std::malloc(bytes));
    const auto keep = [&next](std::string_view part) {
        char* made = next;
        std::memcpy(made, part.data(), part.size());
        made[part.size()] = 0;
        next += part.size() + 1;
        return static_cast<const char*>(made);
    };
    // The kept copy of each directory's path, in the set's order.
    std::vector<std::pair<std::string_view, const char*>> paths;
    paths.reserve(directories.size());
    for (const auto directory : directories) paths.emplace_back(directory, keep(directory));
    const auto kept = [&](std::string_view path) {
        return std::lower_bound(paths.begin(), paths.end(), path,
                                [&less](const auto& entry, std::string_view wanted) { return less(entry.first, wanted); })
            ->second;
    };
    Nodes.reserve(directories.size() + files + 64);
    for (const auto directory : directories)
        Nodes.push_back({kept(parent(directory)), keep(leaf(directory)), 0, 0, nullptr, -1, true, false});
    for (const Line& line : lines)
        if (line.pak >= 0)
            Nodes.push_back({kept(parent(line.path)), keep(leaf(line.path)), line.offset, line.size, nullptr, line.pak,
                             false, false});
    // Of paths differing only in case, one stays (the disc's come from a file system, which has no such pairs).
    std::sort(Nodes.begin(), Nodes.end(), Before);
    Nodes.erase(std::unique(Nodes.begin(), Nodes.end(),
                            [](const Node& a, const Node& b) { return Compare(Path(a), Path(b)) == 0; }),
                Nodes.end());
}

int OpenFile(const char* path, int mode) {
    const std::string name = Clean(path);
    Node* node = Find(name);
    if (!node) {
        const Node* parent = Find(Parent(name));
        if (!(mode & Create) || !parent || !parent->IsDirectoryNode) return NoEntry;
        node = Add(name, false);
        if (!node) return NoEntry;
    }
    if (node->IsDirectoryNode) return Invalid;
    const bool kept = (mode & WriteOnly) && ps2::store::Tracked(name);
    if (kept) ps2::store::BeforeChange(name);
    if (mode & WriteOnly) {
        if (node->Pak < 0 && !node->Data) {  // packed
            auto data = std::make_shared<Memory>();
            if (!(mode & Truncate)) {
                const auto whole = ps2::store::Unpack(name);
                if (!whole) return BadFile;
                *data = *whole;
                node = Find(name);
            }
            node->Data = std::move(data);
        } else if (node->Pak >= 0) {
            auto data = std::make_shared<Memory>();
            if (!(mode & Truncate)) {
                data->resize(node->Size);
                if (!ReadPak(node->Pak, node->Offset, data->data(), node->Size)) return BadFile;
            }
            node->Data = std::move(data);
            node->Pak = -1;
        } else if (mode & Truncate) {
            node->Data->clear();
        }
    }
    Open open;
    open.File = true;
    open.Pak = node->Pak;
    open.Offset = node->Offset;
    open.Size = node->Size;
    open.Data = node->Data;
    if (open.Pak < 0 && !open.Data) {
        open.Data = ps2::store::Unpack(name);
        if (!open.Data) return BadFile;
    }
    if (mode & Append && open.Pak < 0) open.At = open.Data->size();
    if (kept) open.Writes = name;
    Handles[NextHandle] = std::move(open);
    return NextHandle++;
}

Open* Handle(int fd) {
    const auto found = Handles.find(fd);
    return found == Handles.end() ? nullptr : &found->second;
}

}  // namespace

namespace ps2 {

bool MountDisc() {
    const std::lock_guard guard(Lock());
    const int index = __real_fioOpen("cdrom0:\\FILES.IDX;1", ReadOnly);
    if (index < 0) return false;
    const int size = __real_fioLseek(index, 0, 2);
    __real_fioLseek(index, 0, 0);
    std::string text(size > 0 ? size : 0, '\0');
    const bool read = size > 0 && __real_fioRead(index, text.data(), size) == size;
    __real_fioClose(index);
    if (!read) return false;
    Build(text.data(), text.size());
    for (const Node& node : Nodes) {
        while (static_cast<int>(Paks.size()) <= node.Pak) {
            char name[32];
            std::snprintf(name, sizeof name, "cdrom0:\\P%d.PAK;1", static_cast<int>(Paks.size()));
            Paks.push_back(__real_fioOpen(name, ReadOnly));
            if (Paks.back() < 0) return false;
        }
    }
    // The animation index is read a piece at a time, again and again, all through a game: it stays in memory.
    if (Node* node = Find("game/animations.idx"); node && node->Pak >= 0) {
        auto data = std::make_shared<Memory>(node->Size);
        if (ReadPak(node->Pak, node->Offset, data->data(), node->Size)) {
            node->Data = std::move(data);
            node->Pak = -1;
        }
    }
    std::printf("disc: %d entries, %d archives\n", static_cast<int>(Nodes.size()), static_cast<int>(Paks.size()));
    return true;
}

int FileSize(const char* path) {
    const std::lock_guard guard(Lock());
    const int file = __real_fioOpen(path, ReadOnly);
    if (file < 0) return -1;
    const int size = __real_fioLseek(file, 0, SEEK_END);
    __real_fioClose(file);
    return size;
}

bool ReadWhole(const char* path, void* to, unsigned size) {
    const std::lock_guard guard(Lock());
    const int file = __real_fioOpen(path, ReadOnly);
    if (file < 0) return false;
    unsigned done = 0;
    while (done < size) {
        const int got = __real_fioRead(file, static_cast<char*>(to) + done, static_cast<int>(size - done));
        if (got <= 0) break;
        done += static_cast<unsigned>(got);
    }
    __real_fioClose(file);
    return done == size;
}

void LendToCache(char* memory, unsigned size) {
    const std::lock_guard guard(Lock());
    const unsigned count = std::min(size / BlockSize, BlockCount);
    for (unsigned i = Lent; i < count; i++) {
        std::free(Blocks[i].Data);
        Blocks[i] = Block{};
    }
    for (unsigned i = 0; i < count; i++) Blocks[i] = Block{-1, 0, 0, 0, memory + i * BlockSize};
    Lent = count;
}

void TakeBackFromCache(char*, unsigned) {
    const std::lock_guard guard(Lock());
    for (unsigned i = 0; i < Lent; i++) Blocks[i] = Block{};
    Lent = 0;
}

void DropCacheBlocks() {
    const std::unique_lock guard(Lock(), std::try_to_lock);
    if (!guard) return;
    for (unsigned i = Lent; i < BlockCount; i++) {
        std::free(Blocks[i].Data);
        Blocks[i] = Block{};
    }
    HeapBlockLimit = ShortBlockCount;
}

void RestoreCache() { HeapBlockLimit = BlockCount; }

}  // namespace ps2

namespace ps2::vfs {

std::recursive_mutex& Lock() { return ::Lock(); }

bool OnDiscFile(const std::string& path, DiscFile& out) {
    const Node* node = Find(path);
    if (!node || node->IsDirectoryNode || node->Pak < 0) return false;
    out = {node->Pak, node->Offset, node->Size};
    return true;
}

bool ReadDisc(const DiscFile& file, void* to) {
    return file.Size == 0 || ReadPak(file.Pak, file.Offset, static_cast<char*>(to), file.Size);
}

std::vector<std::pair<std::string, unsigned>> DiscFilesBeside(const std::string& path) {
    const std::string directory = Parent(path), prefix = directory.empty() ? directory : directory + "/";
    std::vector<std::pair<std::string, unsigned>> files;
    for (auto it = Position(prefix); it != Nodes.end(); ++it) {
        if (Compare(Path(it->Directory), Path(directory.c_str())) != 0) break;
        if (it->Pak >= 0) files.emplace_back(FullPath(*it), it->Size);
    }
    return files;
}

std::shared_ptr<std::vector<char>> Contents(const std::string& path) {
    const Node* node = Find(path);
    return node && node->Pak < 0 ? node->Data : nullptr;
}

// The node of a file, made with its directories if it is not there.
static Node* Ensure(const std::string& path) {
    if (Node* node = Find(path)) return node;
    for (std::size_t slash = path.find('/'); slash != std::string::npos; slash = path.find('/', slash + 1))
        if (const std::string directory = path.substr(0, slash); !Find(directory) && !Add(directory, true)) return nullptr;
    return Add(path, false);
}

void SetPacked(const std::string& path, unsigned size) {
    if (Node* node = Ensure(path)) {
        node->Data.reset();
        node->Pak = -1;
        node->Size = size;
    }
}

void SetDisc(const std::string& path, const DiscFile& file) {
    if (Node* node = Ensure(path)) {
        node->Data.reset();
        node->Pak = file.Pak;
        node->Offset = file.Offset;
        node->Size = file.Size;
    }
}

void Drop(const std::string& path) {
    const auto found = Position(path);
    if (found == Nodes.end() || Compare(Path(*found), Path(path.c_str())) != 0 || found->IsDirectoryNode) return;
    Release(*found);
    Nodes.erase(found);
}

bool Writing() {
    return std::any_of(Handles.begin(), Handles.end(), [](const auto& open) { return !open.second.Writes.empty(); });
}

}  // namespace ps2::vfs

extern "C" {

int __wrap_fioOpen(const char* name, int mode) {
    ps2::BusyPulse();
    const std::lock_guard guard(Lock());
    return OnDisc(name) ? OpenFile(name, mode) : __real_fioOpen(name, mode);
}

int __wrap_fioClose(int fd) {
    const std::lock_guard guard(Lock());
    if (fd < FirstHandle) return __real_fioClose(fd);
    const auto found = Handles.find(fd);
    if (found == Handles.end()) return BadFile;
    const std::string written = std::move(found->second.Writes);
    Handles.erase(found);
    if (!written.empty() && std::none_of(Handles.begin(), Handles.end(),
                                         [&](const auto& other) { return other.second.Writes == written; }))
        ps2::store::Written(written);
    return 0;
}

int __wrap_fioRead(int fd, void* buffer, int size) {
    ps2::BusyPulse();
    const std::lock_guard guard(Lock());
    if (fd < FirstHandle) return __real_fioRead(fd, buffer, size);
    Open* open = Handle(fd);
    if (!open || !open->File || size < 0) return BadFile;
    const unsigned length = open->Pak < 0 ? open->Data->size() : open->Size;
    const unsigned part = open->At >= length ? 0 : std::min<unsigned>(size, length - open->At);
    if (part == 0) return 0;
    if (open->Pak < 0) std::memcpy(buffer, open->Data->data() + open->At, part);
    else if (!ReadPak(open->Pak, open->Offset + open->At, static_cast<char*>(buffer), part)) return BadFile;
    open->At += part;
    return static_cast<int>(part);
}

int __wrap_fioWrite(int fd, const void* buffer, int size) {
    // The log and host files need none of ours, and a thread printing must not wait out another's reads.
    if (fd < FirstHandle) return __real_fioWrite(fd, buffer, size);
    const std::lock_guard guard(Lock());
    Open* open = Handle(fd);
    if (!open || !open->File || open->Pak >= 0 || size < 0) return BadFile;
    auto& memory = *open->Data;
    if (memory.size() < open->At + static_cast<unsigned>(size)) memory.resize(open->At + size);
    std::memcpy(memory.data() + open->At, buffer, size);
    open->At += size;
    return size;
}

int __wrap_fioLseek(int fd, int offset, int whence) {
    const std::lock_guard guard(Lock());
    if (fd < FirstHandle) return __real_fioLseek(fd, offset, whence);
    Open* open = Handle(fd);
    if (!open || !open->File) return BadFile;
    const long long length = open->Pak < 0 ? open->Data->size() : open->Size;
    const long long to = offset + (whence == 1 ? open->At : whence == 2 ? length : 0);
    if (to < 0) return Invalid;
    open->At = static_cast<unsigned>(to);
    return static_cast<int>(to);
}

int __wrap_fioIoctl(int fd, int request, void* data) {
    const std::lock_guard guard(Lock());
    return fd < FirstHandle ? __real_fioIoctl(fd, request, data) : Invalid;
}

int __wrap_fioMkdir(const char* name) {
    const std::lock_guard guard(Lock());
    if (!OnDisc(name)) return __real_fioMkdir(name);
    const std::string path = Clean(name);
    if (Find(path)) return Exists;
    const Node* parent = Find(Parent(path));
    if (!parent || !parent->IsDirectoryNode) return NoEntry;
    return Add(path, true) ? 0 : NoEntry;
}

// Whether the node is somewhere below the directory `prefix` names (with its slash).
static bool Below(const Node& node, const std::string& prefix) {
    Path path(node);
    for (const char* c = prefix.c_str(); *c; c++)
        if (path.Next() != Fold(*c)) return false;
    return true;
}

// A directory takes what is in it along. It has to: the toolchain's std::filesystem::remove_all asks for the files by
// their bare names, which misses them, and then removes the directory.
static int Erase(const char* name) {
    const std::string path = Clean(name);
    Node* node = Find(path);
    if (!node) return NoEntry;
    const auto at = node - Nodes.data();
    if (node->IsDirectoryNode && !path.empty()) {
        const std::string prefix = path + "/";
        const auto first = Position(prefix);
        auto last = first;
        while (last != Nodes.end() && Below(*last, prefix)) {
            if (!last->IsDirectoryNode && ps2::store::Tracked(FullPath(*last))) ps2::store::Removed(FullPath(*last));
            Release(*last++);
        }
        Nodes.erase(first, last);  // all after the directory itself, so `at` still names it
    }
    if (!Nodes[at].IsDirectoryNode && ps2::store::Tracked(path)) ps2::store::Removed(path);
    Release(Nodes[at]);
    Nodes.erase(Nodes.begin() + at);
    return 0;
}

int __wrap_fioRmdir(const char* name) {
    const std::lock_guard guard(Lock());
    return OnDisc(name) ? Erase(name) : __real_fioRmdir(name);
}

int __wrap_fioRemove(const char* name) {
    const std::lock_guard guard(Lock());
    return OnDisc(name) ? Erase(name) : __real_fioRemove(name);
}

int __wrap_fioDopen(const char* name) {
    const std::lock_guard guard(Lock());
    if (!OnDisc(name)) return __real_fioDopen(name);
    const std::string path = Clean(name);
    const Node* node = Find(path);
    if (!node || !node->IsDirectoryNode) return NoEntry;
    Open open;
    const std::string prefix = path.empty() ? path : path + "/";
    // Everything below the directory lies together in the table.
    for (auto it = Position(prefix); it != Nodes.end(); ++it) {
        Path below(*it);
        bool inside = true;
        for (const char* c = prefix.c_str(); inside && *c; c++) inside = below.Next() == Fold(*c);
        if (!inside) break;
        if (!*it->Name || Compare(Path(it->Directory), Path(path.c_str())) != 0) continue;
        Listed listed{it->Name, {}};
        Describe(*it, listed.Status);
        open.List.push_back(std::move(listed));
    }
    Handles[NextHandle] = std::move(open);
    return NextHandle++;
}

int __wrap_fioDclose(int fd) {
    const std::lock_guard guard(Lock());
    if (fd < FirstHandle) return __real_fioDclose(fd);
    return Handles.erase(fd) ? 0 : BadFile;
}

int __wrap_fioDread(int fd, void* out) {
    const std::lock_guard guard(Lock());
    if (fd < FirstHandle) return __real_fioDread(fd, out);
    Open* open = Handle(fd);
    if (!open) return BadFile;
    if (open->At >= open->List.size()) return 0;
    const Listed& listed = open->List[open->At++];
    Entry& entry = *static_cast<Entry*>(out);
    entry.stat = listed.Status;
    std::snprintf(entry.name, sizeof entry.name, "%s", listed.Name.c_str());
    return 1;
}

int __wrap_fioGetstat(const char* name, void* out) {
    const std::lock_guard guard(Lock());
    if (!OnDisc(name)) return __real_fioGetstat(name, out);
    const Node* node = Find(Clean(name));
    if (!node) return NoEntry;
    Describe(*node, *static_cast<Stat*>(out));
    return 0;
}

// errno is one for all threads here, and libstdc++'s directory iterator takes any it finds after the last readdir for a
// failed listing: another thread's failed call during a listing then stopped the game. A listing just ends.
dirent* __real_readdir(DIR*);
dirent* __wrap_readdir(DIR* directory) {
    dirent* const entry = __real_readdir(directory);
    if (!entry) _impure_ptr->_errno = 0;  // not `errno`, which the PS2SDK's headers here make another variable
    return entry;
}

}  // extern "C"
