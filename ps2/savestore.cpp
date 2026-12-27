#include "ps2/savestore.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <set>

#include "Base/Exceptions.hpp"
#include "Base/Shortage.hpp"
#include "ps2/vfs.hpp"


namespace ps2::store {

namespace {

using Base::SaveDelta::Bytes;

// The name of a blob's base when it is the disc's file of the blob's own path, which need not be written twice.
constexpr const char* Itself = "=";

struct Change {
    std::string Path;
    bool Deleted = false;
    std::shared_ptr<const Bytes> Blob;
    std::uint32_t Size = 0;
    std::weak_ptr<Memory> Read;  // the unpacked file while someone has it open
};

// By path, ignoring case.
std::map<std::string, Change> Changes;
std::map<std::string, vfs::DiscFile> Originals;  // of the disc's files that were changed or removed
std::map<std::string, std::string> Unpacked;     // files there was no memory to pack: still plain in the table
std::map<std::string, Change> Before;            // at Begin
int Depth = 0;
unsigned Generation = 0, SavedGeneration = 0;

std::string Key(const std::string& path) {
    std::string key = path;
    for (char& c : key)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return key;
}

Base::ByteSpan Span(const Memory& memory) { return {reinterpret_cast<const std::uint8_t*>(memory.data()), memory.size()}; }

// The disc's copy of a file, whether or not the game has changed it since.
bool Original(const std::string& path, vfs::DiscFile& out) {
    if (const auto found = Originals.find(Key(path)); found != Originals.end()) {
        out = found->second;
        return true;
    }
    return vfs::OnDiscFile(path, out);
}

bool ReadOriginal(const std::string& path, Bytes& out) {
    vfs::DiscFile file;
    if (!Original(path, file)) return false;
    out.resize(file.Size);
    return vfs::ReadDisc(file, out.data());
}

// For a file the disc has not (a new Sim): the files of its folder with the same ending, the nearest in size first.
std::vector<std::string> Bases(const std::string& path, std::size_t size) {
    const auto dot = path.find_last_of('.');
    std::vector<std::pair<std::size_t, std::string>> found;
    if (dot != std::string::npos && Key(path.substr(dot)) == ".iff")
        for (const auto& [name, length] : vfs::DiscFilesBeside(path))
            if (name.size() > 4 && Key(name.substr(name.size() - 4)) == ".iff")
                found.emplace_back(length > size ? length - size : size - length, name);
    std::sort(found.begin(), found.end());
    std::vector<std::string> names;
    for (std::size_t i = 0; i < found.size() && i < 3; i++) names.push_back(found[i].second);
    return names;
}

void Pack(const std::string& path) {
    const auto data = vfs::Contents(path);
    if (!data) return;
    const auto key = Key(path);
    const Base::ByteSpan content = Span(*data);
    Bytes base;
    if (ReadOriginal(path, base) && base.size() == content.size() && std::equal(base.begin(), base.end(), content.begin())) {
        // As the disc has it again.
        vfs::DiscFile file;
        Original(path, file);
        vfs::SetDisc(path, file);
        Changes.erase(key);
        return;
    }
    Base::SaveDelta::Packed packed;
    std::string used;
    if (vfs::DiscFile file; Original(path, file)) {
        used = path;
        packed = Base::SaveDelta::Pack(content, base, Itself);
    } else {
        for (const auto& name : Bases(path, content.size())) {
            if (!ReadOriginal(name, base)) continue;
            auto made = Base::SaveDelta::Pack(content, base, name);
            if (used.empty() || made.Blob.size() < packed.Blob.size()) {
                packed = std::move(made);
                used = name;
            }
        }
        if (used.empty()) packed = Base::SaveDelta::Pack(content, {}, "");
    }
    std::printf("save: %s %u bytes, packed to %u (against %s)\n", path.c_str(), static_cast<unsigned>(content.size()),
                static_cast<unsigned>(packed.Blob.size()), used.empty() ? "nothing" : used.c_str());
    Change made{path, false, std::make_shared<const Bytes>(std::move(packed.Blob)), packed.Size, {}};
    Changes[key] = std::move(made);
    vfs::SetPacked(path, packed.Size);
}

// Runs work that needs memory for a while; false if there was none, and the game goes on without.
template <class Work>
bool Try(const std::string& path, Work&& work) {
    try {
        if (Base::Redo(work)) return true;
        std::printf("save: no memory for %s\n", path.c_str());
        if (Base::RecoveredFromShortage) Base::RecoveredFromShortage();
    } catch (const std::exception& error) {
        std::printf("save: %s: %s\n", path.c_str(), error.what());
    }
    return false;
}

void TryPack(const std::string& path) {
    // What is not packed stays whole in memory, and is tried again before the next write to the card.
    if (Try(path, [&] { Pack(path); }))
        Unpacked.erase(Key(path));
    else
        Unpacked[Key(path)] = path;
}

// Puts the table as `change` says, or as the disc has it without one.
void Put(const std::string& key, const std::string& path, const Change* change) {
    if (change) {
        BeforeChange(path);
        if (change->Deleted)
            vfs::Drop(path);
        else
            vfs::SetPacked(path, change->Size);
        Changes[key] = *change;
    } else {
        if (const auto found = Originals.find(key); found != Originals.end())
            vfs::SetDisc(path, found->second);
        else
            vfs::Drop(path);
        Changes.erase(key);
    }
    Unpacked.erase(key);
}

}  // namespace

bool Tracked(const std::string& path) {
    const auto key = Key(path);
    if (!key.starts_with("work/runtime/profiles/")) return false;
    // Not what stands only for the moment of a write, nor the desktop's slot copies of a house.
    for (const char* part : {"/saves/", "/native-saves", "/.save-journal", ".save-tmp-", ".tmp"})
        if (key.find(part) != std::string::npos) return false;
    return true;
}

void BeforeChange(const std::string& path) {
    const auto key = Key(path);
    vfs::DiscFile file;
    if (!Originals.contains(key) && vfs::OnDiscFile(path, file)) Originals.emplace(key, file);
}

void Written(const std::string& path) {
    Generation++;
    TryPack(path);
}

void Removed(const std::string& path) {
    BeforeChange(path);
    const auto key = Key(path);
    Unpacked.erase(key);
    if (Originals.contains(key)) {
        Change& change = Changes[key];
        change = Change{path, true, nullptr, 0, {}};
    } else {
        Changes.erase(key);
    }
    Generation++;
}

std::shared_ptr<Memory> Unpack(const std::string& path) {
    const auto found = Changes.find(Key(path));
    if (found == Changes.end() || found->second.Deleted) return nullptr;
    Change& change = found->second;
    if (auto memory = change.Read.lock()) return memory;
    std::shared_ptr<Memory> memory;
    const bool made = Try(path, [&] {
        const auto of = Base::SaveDelta::ReadBase(*change.Blob);
        Bytes base;
        const std::string& from = of.Path == Itself ? change.Path : of.Path;
        if (!from.empty() && !ReadOriginal(from, base)) throw Base::IOException("The disc's " + from + " cannot be read");
        auto whole = std::make_shared<Memory>();
        Base::SaveDelta::Unpack(*change.Blob, base, *whole);
        memory = std::move(whole);
    });
    if (!made) return nullptr;
    change.Read = memory;
    return memory;
}

void Begin() {
    const std::lock_guard guard(vfs::Lock());
    if (Depth++ == 0) Before = Changes;
}

void Commit() {
    const std::lock_guard guard(vfs::Lock());
    if (--Depth == 0) Before.clear();
}

void Rollback() {
    const std::lock_guard guard(vfs::Lock());
    if (--Depth != 0) return;
    std::set<std::string> keys;
    for (const auto& [key, change] : Changes) keys.insert(key);
    for (const auto& [key, change] : Before) keys.insert(key);
    for (const auto& key : keys) {
        const auto now = Changes.find(key);
        const auto was = Before.find(key);
        if (now != Changes.end() && was != Before.end() && now->second.Blob == was->second.Blob &&
            now->second.Deleted == was->second.Deleted && !Unpacked.contains(key))
            continue;
        const std::string path = was != Before.end() ? was->second.Path : now->second.Path;
        Put(key, path, was != Before.end() ? &was->second : nullptr);
    }
    Before.clear();
    Generation++;
}

bool Dirty() {
    const std::lock_guard guard(vfs::Lock());
    return Generation != SavedGeneration && Depth == 0 && !vfs::Writing();
}

void Saved() {
    const std::lock_guard guard(vfs::Lock());
    SavedGeneration = Generation;
}

std::vector<Base::SaveDelta::Entry> Entries() {
    const std::lock_guard guard(vfs::Lock());
    for (const auto& [key, path] : std::map<std::string, std::string>(Unpacked)) TryPack(path);
    if (!Unpacked.empty()) throw std::bad_alloc();  // a save without them would not hang together
    std::vector<Base::SaveDelta::Entry> entries;
    entries.reserve(Changes.size());
    for (const auto& [key, change] : Changes)
        entries.push_back({change.Path, change.Deleted, change.Blob.get(), change.Size});
    return entries;
}

bool Apply(std::vector<Base::SaveDelta::Parsed>&& entries) {
    const std::lock_guard guard(vfs::Lock());
    for (const auto& entry : entries) {
        if (entry.Deleted) continue;
        const auto of = Base::SaveDelta::ReadBase(entry.Blob);
        if (of.Path.empty()) continue;
        const std::string& from = of.Path == Itself ? entry.Path : of.Path;
        Bytes base;
        if (!ReadOriginal(from, base) || base.size() != of.Size || Base::SaveDelta::Crc(base) != of.Crc) {
            std::printf("save: this disc's %s is not the one the save was made with\n", from.c_str());
            return false;
        }
    }
    for (auto& entry : entries) {
        Change change{entry.Path, entry.Deleted, nullptr, entry.Size, {}};
        if (!entry.Deleted) change.Blob = std::make_shared<const Bytes>(std::move(entry.Blob));
        Put(Key(entry.Path), entry.Path, &change);
    }
    Generation = SavedGeneration = 0;
    return true;
}

}  // namespace ps2::store
