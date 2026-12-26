#include "SimsEngine/Formats/SoundBank.hpp"

#include <algorithm>
#include <charconv>
#include <deque>
#include <filesystem>
#include <unordered_set>

#include "Base/BinaryPrimitives.hpp"
#include "Base/File.hpp"
#include "Base/Number.hpp"
#include "Base/TextTables.hpp"
#include "SimsEngine/Formats/UtkAudio.hpp"
#include "SimsEngine/Formats/XaAudio.hpp"

namespace SimsEngine::Formats {

namespace BinaryPrimitives = Base::BinaryPrimitives;
namespace fs = std::filesystem;
using Base::CompareOrdinalIgnoreCase;
using Base::EqualsOrdinalIgnoreCase;

namespace {

constexpr const char* StrippedArchivePrefixes[] = {
    "sounddata/",
    "expansionshared/sound/",
    "expansionpack4/sound/",
    "expansionpack5/sound/",
    "expansionpack6/sound/",
    "expansionpack7/sound/",
    "expansionpack2/sound/",
    "expansionpack3/sound/",
    "expansionpack/",
    "deluxe/sound/",
    "deluxe/"};

// ---- string members with StringComparison.OrdinalIgnoreCase ----

bool StartsWithIgnoreCase(std::string_view text, std::string_view prefix) {
    std::size_t a = 0, b = 0;
    // Voice resolution scans every patch with this, so ASCII is compared in place.
    const auto upper = [](unsigned char c) { return c >= 'a' && c <= 'z' ? c - 32 : c; };
    while (a < text.size() && b < prefix.size()) {
        const auto x = static_cast<unsigned char>(text[a]);
        const auto y = static_cast<unsigned char>(prefix[b]);
        if (x >= 0x80 || y >= 0x80) break;
        if (upper(x) != upper(y)) return false;
        a++;
        b++;
    }
    while (b < prefix.size()) {
        if (a >= text.size()) return false;
        if (Base::ToUpperInvariant(Base::NextCodePoint(text, a)) !=
            Base::ToUpperInvariant(Base::NextCodePoint(prefix, b)))
            return false;
    }
    return true;
}

bool EndsWithIgnoreCase(std::string_view text, std::string_view suffix) {
    for (std::size_t at = 0; at <= text.size(); at++) {
        if (at < text.size() && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80) continue;
        if (EqualsOrdinalIgnoreCase(text.substr(at), suffix)) return true;
    }
    return false;
}

bool ContainsIgnoreCase(std::string_view text, std::string_view part) {
    for (std::size_t at = 0; at < text.size(); at++) {
        if ((static_cast<unsigned char>(text[at]) & 0xC0) == 0x80) continue;
        if (StartsWithIgnoreCase(text.substr(at), part)) return true;
    }
    return part.empty();
}

// ---- char members ----

// char.ToLowerInvariant
char32_t ToLowerInvariant(char32_t code) {
    if (code < 0x80) return code >= 'A' && code <= 'Z' ? code + 32 : code;
    if (Base::ToUpperInvariant(code) != code) return code;
    for (const auto& entry : Base::Tables::Upper)
        if (entry.to == code && entry.from > code) return entry.from;
    for (const auto& entry : Base::Tables::Upper)
        if (entry.to == code) return entry.from;
    return code;
}

std::string ToLowerInvariant(std::string_view text) {
    std::string out;
    for (std::size_t at = 0; at < text.size();) Base::AppendUtf8(out, ToLowerInvariant(Base::NextCodePoint(text, at)));
    return out;
}

// char.IsLetterOrDigit on one UTF-16 unit. Exact below U+0100; above, only the main letter blocks are known.
bool IsLetterOrDigit(char32_t code) {
    if (code < 0x80)
        return (code >= '0' && code <= '9') || (code >= 'A' && code <= 'Z') || (code >= 'a' && code <= 'z');
    if (code < 0x100)
        return code == 0xAA || code == 0xB5 || code == 0xBA || (code >= 0xC0 && code != 0xD7 && code != 0xF7);
    return (code >= 0x100 && code <= 0x2C1) || (code >= 0x388 && code <= 0x3FF && code != 0x3F6) ||
           (code >= 0x400 && code <= 0x481) || (code >= 0x48A && code <= 0x52F) || (code >= 0x5D0 && code <= 0x5EA) ||
           (code >= 0x621 && code <= 0x64A) || (code >= 0xE01 && code <= 0xE30) || (code >= 0x3041 && code <= 0x3096) ||
           (code >= 0x30A1 && code <= 0x30FA) || (code >= 0x3400 && code <= 0x4DBF) ||
           (code >= 0x4E00 && code <= 0x9FFF) || (code >= 0xAC00 && code <= 0xD7A3) ||
           (code >= 0xFF10 && code <= 0xFF19) || (code >= 0xFF21 && code <= 0xFF3A) ||
           (code >= 0xFF41 && code <= 0xFF5A) || (code >= 0xFF66 && code <= 0xFF9D);
}

bool IsNullOrWhiteSpace(std::string_view text) { return Base::Trim(text).empty(); }

std::string Replace(std::string text, char from, char to) {
    std::replace(text.begin(), text.end(), from, to);
    return text;
}

std::string TrimStart(const std::string& text, char c) {
    const auto at = text.find_first_not_of(c);
    return at == std::string::npos ? std::string() : text.substr(at);
}

std::string TrimBoth(std::string_view text, char c) {
    while (!text.empty() && text.front() == c) text.remove_prefix(1);
    while (!text.empty() && text.back() == c) text.remove_suffix(1);
    return std::string(text);
}

std::string Trimmed(std::string_view text) { return std::string(Base::Trim(text)); }

// Split(separator, 2), for a text known to contain the separator.
std::pair<std::string, std::string> SplitInTwo(const std::string& text, char separator) {
    const auto at = text.find(separator);
    return {text.substr(0, at), text.substr(at + 1)};
}

std::optional<int> TryParseInt(std::string_view text) { return Base::TryParseInt32(text); }

// ---- System.IO ----

bool IsSeparator(char c) {
#ifdef _WIN32
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}

fs::path ToPath(const std::string& path) { return fs::path(std::u8string(path.begin(), path.end())); }
std::string FromPath(const fs::path& path) {
    const auto text = path.u8string();
    return std::string(text.begin(), text.end());
}

// Path.Combine
std::string Combine(const std::string& a, const std::string& b) {
    if (b.empty()) return a;
    if (a.empty() || IsSeparator(b.front())) return b;
    return IsSeparator(a.back()) ? a + b : a + '/' + b;
}

template <typename... TRest>
std::string Combine(const std::string& a, const std::string& b, const std::string& c, const TRest&... rest) {
    return Combine(Combine(a, b), c, rest...);
}

std::size_t FileNameStart(const std::string& path) {
    std::size_t at = path.size();
    while (at > 0 && !IsSeparator(path[at - 1])) at--;
    return at;
}

std::string GetFileName(const std::string& path) { return path.substr(FileNameStart(path)); }

std::string GetExtension(const std::string& path) {
    const auto name = GetFileName(path);
    const auto dot = name.rfind('.');
    return dot == std::string::npos || dot + 1 == name.size() ? std::string() : name.substr(dot);
}

std::string GetFileNameWithoutExtension(const std::string& path) {
    const auto name = GetFileName(path);
    return name.substr(0, name.rfind('.'));
}

std::string ChangeExtension(const std::string& path, const std::string& extension) {
    const auto start = FileNameStart(path);
    const auto dot = path.rfind('.');
    return (dot == std::string::npos || dot < start ? path : path.substr(0, dot)) + extension;
}

std::string GetDirectoryName(const std::string& path) {
    std::size_t end = FileNameStart(path);
    while (end > 1 && IsSeparator(path[end - 1])) end--;
    return path.substr(0, end);
}

bool DirectoryExists(const std::string& path) {
    std::error_code error;
    return fs::is_directory(ToPath(path), error);
}

bool FileExists(const std::string& path) {
    std::error_code error;
    const auto status = fs::status(ToPath(path), error);
    return !error && fs::exists(status) && !fs::is_directory(status);
}

std::string GetRelativePath(const std::string& relativeTo, const std::string& path) {
    auto root = fs::absolute(ToPath(relativeTo)).lexically_normal();
    if (!root.has_filename()) root = root.parent_path();
    return FromPath(fs::absolute(ToPath(path)).lexically_normal().lexically_relative(root));
}

void CopyFile(const std::string& source, const std::string& destination) {
    fs::copy_file(ToPath(source), ToPath(destination), fs::copy_options::overwrite_existing);
}

// The order of .NET's recursive FileSystemEnumerable: a directory's entries as the system lists them, then its
// subdirectories, first in first out. Unreadable directories are passed over.
std::vector<std::string> EnumerateRecursive(const std::string& root, bool skipHidden,
                                            const std::function<bool(const std::string&)>& include) {
    std::vector<std::string> result;
    std::deque<std::string> pending{root};
    while (!pending.empty()) {
        const auto directory = std::move(pending.front());
        pending.pop_front();
        std::error_code error;
        fs::directory_iterator entry(ToPath(directory), error);
        for (; !error && entry != fs::directory_iterator(); entry.increment(error)) {
            const auto name = FromPath(entry->path().filename());
            if (skipHidden && !name.empty() && name.front() == '.') continue;
            const auto full = Combine(directory, name);
            std::error_code ignored;
            if (entry->is_directory(ignored))
                pending.push_back(full);
            else if (include(name))
                result.push_back(full);
        }
    }
    return result;
}

// Directory.EnumerateFiles(dir, "*.ext", case-insensitive and recursive)
std::vector<std::string> EnumerateFiles(const std::string& dir, const std::string& extension) {
    return EnumerateRecursive(dir, true,
                              [&](const std::string& name) { return EndsWithIgnoreCase(name, extension); });
}

// Directory.EnumerateDirectories(dir) / EnumerateFiles(dir)
std::vector<std::string> EnumerateChildren(const std::string& dir, bool directories) {
    std::vector<std::string> result;
    for (const auto& entry : fs::directory_iterator(ToPath(dir))) {
        std::error_code ignored;
        if (entry.is_directory(ignored) == directories)
            result.push_back(Combine(dir, FromPath(entry.path().filename())));
    }
    return result;
}

// File.ReadAllLines(path, Encoding.Latin1); a UTF-8 byte order mark overrides the encoding, as in .NET.
std::vector<std::string> ReadAllLines(const std::string& path) {
    const auto bytes = Base::ReadAllBytes(path);
    Base::ByteSpan span(bytes);
    const bool utf8 = span.size() >= 3 && span[0] == 0xEF && span[1] == 0xBB && span[2] == 0xBF;
    const auto text = utf8 ? Base::Encoding::UTF8().GetString(span.subspan(3))
                           : Base::Encoding::Latin1().GetString(span);
    std::vector<std::string> lines;
    std::size_t start = 0;
    for (std::size_t at = 0; at < text.size(); at++) {
        if (text[at] != '\r' && text[at] != '\n') continue;
        lines.push_back(text.substr(start, at - start));
        if (text[at] == '\r' && at + 1 < text.size() && text[at + 1] == '\n') at++;
        start = at + 1;
    }
    if (start < text.size()) lines.push_back(text.substr(start));
    return lines;
}

// ---- List<T>.Sort: .NET's introsort, so that equal items end up where the C# puts them ----

template <typename T, typename Compare>
struct ListSorter {
    std::vector<T>& keys;
    Compare compare;

    void SwapIfGreater(int i, int j) {
        if (compare(keys[i], keys[j]) > 0) std::swap(keys[i], keys[j]);
    }
    void InsertionSort(int lo, int length) {
        for (int i = 0; i < length - 1; i++) {
            T t = keys[lo + i + 1];
            int j = i;
            while (j >= 0 && compare(t, keys[lo + j]) < 0) {
                keys[lo + j + 1] = keys[lo + j];
                j--;
            }
            keys[lo + j + 1] = std::move(t);
        }
    }
    void DownHeap(int lo, int i, int n) {
        T d = keys[lo + i - 1];
        while (i <= n >> 1) {
            int child = 2 * i;
            if (child < n && compare(keys[lo + child - 1], keys[lo + child]) < 0) child++;
            if (!(compare(d, keys[lo + child - 1]) < 0)) break;
            keys[lo + i - 1] = keys[lo + child - 1];
            i = child;
        }
        keys[lo + i - 1] = std::move(d);
    }
    void HeapSort(int lo, int n) {
        for (int i = n >> 1; i >= 1; i--) DownHeap(lo, i, n);
        for (int i = n; i > 1; i--) {
            std::swap(keys[lo], keys[lo + i - 1]);
            DownHeap(lo, 1, i - 1);
        }
    }
    int PickPivotAndPartition(int lo, int length) {
        const int hi = length - 1;
        const int middle = hi >> 1;
        SwapIfGreater(lo, lo + middle);
        SwapIfGreater(lo, lo + hi);
        SwapIfGreater(lo + middle, lo + hi);
        const T pivot = keys[lo + middle];
        std::swap(keys[lo + middle], keys[lo + hi - 1]);
        int left = 0, right = hi - 1;
        while (left < right) {
            while (compare(keys[lo + ++left], pivot) < 0) {}
            while (compare(pivot, keys[lo + --right]) < 0) {}
            if (left >= right) break;
            std::swap(keys[lo + left], keys[lo + right]);
        }
        if (left != hi - 1) std::swap(keys[lo + left], keys[lo + hi - 1]);
        return left;
    }
    void IntroSort(int lo, int length, int depthLimit) {
        int partitionSize = length;
        while (partitionSize > 1) {
            if (partitionSize <= 16) {
                if (partitionSize == 2) {
                    SwapIfGreater(lo, lo + 1);
                } else if (partitionSize == 3) {
                    SwapIfGreater(lo, lo + 1);
                    SwapIfGreater(lo, lo + 2);
                    SwapIfGreater(lo + 1, lo + 2);
                } else {
                    InsertionSort(lo, partitionSize);
                }
                return;
            }
            if (depthLimit == 0) {
                HeapSort(lo, partitionSize);
                return;
            }
            depthLimit--;
            const int p = PickPivotAndPartition(lo, partitionSize);
            IntroSort(lo + p + 1, partitionSize - (p + 1), depthLimit);
            partitionSize = p;
        }
    }
};

template <typename T, typename Compare>
void ListSort(std::vector<T>& keys, Compare compare) {
    const int length = static_cast<int>(keys.size());
    int log2 = 0;
    for (int n = length; n > 1; n >>= 1) log2++;
    ListSorter<T, Compare>{keys, compare}.IntroSort(0, length, 2 * (log2 + 1));
}

void OrderByIgnoreCase(std::vector<std::string>& items) {
    std::stable_sort(items.begin(), items.end(), Base::OrdinalIgnoreCaseLess{});
}

// .Where(predicate).OrderBy(p => p.Symbol, OrdinalIgnoreCase)
template <typename Predicate>
std::vector<const SoundBank::PatchInfo*> OrderedBySymbol(const std::vector<const SoundBank::PatchInfo*>& patches,
                                                         Predicate predicate) {
    std::vector<const SoundBank::PatchInfo*> result;
    for (const auto* p : patches)
        if (predicate(*p)) result.push_back(p);
    std::stable_sort(result.begin(), result.end(), [](const auto* a, const auto* b) {
        return CompareOrdinalIgnoreCase(a->Symbol, b->Symbol) < 0;
    });
    return result;
}

template <typename Map>
auto FindOrNull(Map& map, const typename Map::key_type& key) -> decltype(&map.begin()->second) {
    const auto found = map.find(key);
    return found == map.end() ? nullptr : &found->second;
}

}  // namespace

SoundBank::SoundBank(const std::optional<std::string>& gameDirectory, const std::string& sessionAudioDirectory) {
    sessionAudioDirectory_ = sessionAudioDirectory;
    gameDirectory_ = gameDirectory;
    {
        std::error_code ignored;
        fs::create_directories(ToPath(sessionAudioDirectory), ignored);
    }

    if (!gameDirectory || IsNullOrWhiteSpace(*gameDirectory) || !DirectoryExists(*gameDirectory)) {
        isMock_ = true;
        return;
    }

    // The indexes are big (about 25 MB for the base game) and only a game that plays sound needs them, so they are
    // built by the first call that reads them.
    isMock_ = false;
}

std::unique_lock<std::recursive_mutex> SoundBank::LockIndexed() {
    std::unique_lock lock(sync_);
    if (!indexed_) {
        indexed_ = true;  // set first: the indexing functions may call back in
        if (!isMock_ && gameDirectory_) {
            auto hotFiles = IndexFarArchivesAndDiskFiles(*gameDirectory_);
            IndexHotFiles(hotFiles);
            IndexMusic(*gameDirectory_);
            farEntries_.Finish();
            eventMappings_.Finish();
            fullEventMappings_.Finish();
            patches_.Finish();
            patchesBySymbol_.Finish();
            allPatches_.shrink_to_fit();
            for (const auto& module : ownedModules_) {
                module->Patches().Finish();
                module->PatchesBySymbol().Finish();
            }
        }
    }
    return lock;
}

bool SoundBank::IsDemographicVoxEvent(const std::string& name) {
    if (IsNullOrWhiteSpace(name)) return false;
    if (StartsWithIgnoreCase(name, "vox") || EndsWithIgnoreCase(name, "vox") || ContainsIgnoreCase(name, "talk") ||
        ContainsIgnoreCase(name, "speech")) {
        return true;
    }

    const auto lock = LockIndexed();
    const auto* track = ResolveMappedTrack(name);
    if (track != nullptr &&
        (track->Group == "VOX" || (track->Reg5.has_value() && (track->Reg6.has_value() || track->Reg7.has_value()))))
        return true;
    return false;
}

std::vector<std::string> SoundBank::IndexFarArchivesAndDiskFiles(const std::string& gameDirectory) {
    const std::string searchRoots[] = {
        Combine(gameDirectory, "SoundData"),
        Combine(gameDirectory, "ExpansionPack"),
        Combine(gameDirectory, "ExpansionPack2", "Sound"),
        Combine(gameDirectory, "ExpansionPack3", "Sound"),
        Combine(gameDirectory, "ExpansionShared", "Sound"),
        Combine(gameDirectory, "ExpansionPack4", "Sound"),
        Combine(gameDirectory, "ExpansionPack5", "Sound"),
        Combine(gameDirectory, "ExpansionPack6", "Sound"),
        Combine(gameDirectory, "ExpansionPack7", "Sound"),
        Combine(gameDirectory, "Deluxe"),
        Combine(gameDirectory, "Downloads")};

    Base::HashSet<std::string, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual> farPaths;
    for (const auto& root : searchRoots) {
        if (DirectoryExists(root)) {
            for (const auto& file : EnumerateFiles(root, ".far")) {
                farPaths.Add(file);
            }
        }
    }

    for (const auto& farPath : farPaths) {
        try {
            const auto archive = FarArchive::Open(farPath);
            archives_.push_back(archive);
            const auto index = static_cast<std::uint16_t>(archives_.size() - 1);
            for (const auto& entry : archive->Entries()) {
                // Every name below is a suffix of this one.
                const auto norm = strings_.Add(TrimStart(Replace(std::string(entry.Name), '\\', '/'), '/'));
                const FarRef added{index, false, &entry};
                farEntries_.Add(norm, FarRef{index, true, &entry});

                auto slash = norm.size();
                while (slash > 0 && !IsSeparator(norm[slash - 1])) slash--;
                farEntries_.Add(norm.substr(slash), added);

                for (const char* prefix : StrippedArchivePrefixes) {
                    if (StartsWithIgnoreCase(norm, prefix)) {
                        const auto stripped = norm.substr(std::string_view(prefix).size());
                        farEntries_.Add(stripped, added);
                    }
                }

                if (StartsWithIgnoreCase(norm, "downloads/")) {
                    const auto afterDownloads = norm.substr(std::string_view("downloads/").size());
                    farEntries_.Add(afterDownloads, added);
                    const auto slashIdx = afterDownloads.find('/');
                    if (slashIdx != std::string::npos && slashIdx + 1 < afterDownloads.size()) {
                        const auto afterSubfolder = afterDownloads.substr(slashIdx + 1);
                        farEntries_.Add(afterSubfolder, added);
                    }
                }
            }
        } catch (...) {
        }
    }

    std::vector<std::string> hotFiles;
    try {
        std::vector<std::string> xaFiles;
        std::vector<std::string> wavFiles;
        std::vector<std::string> utkFiles;
        std::vector<std::string> mp3Files;
        for (const auto& file : EnumerateIndexedSoundFiles(gameDirectory)) {
            const auto ext = GetExtension(file);
            if (EqualsOrdinalIgnoreCase(ext, ".xa")) xaFiles.push_back(file);
            else if (EqualsOrdinalIgnoreCase(ext, ".wav")) wavFiles.push_back(file);
            else if (EqualsOrdinalIgnoreCase(ext, ".utk")) utkFiles.push_back(file);
            else if (EqualsOrdinalIgnoreCase(ext, ".mp3")) mp3Files.push_back(file);
            else if (EqualsOrdinalIgnoreCase(ext, ".hot")) hotFiles.push_back(file);
        }

        for (const auto* group : {&xaFiles, &wavFiles, &utkFiles, &mp3Files}) {
            for (const auto& file : *group) {
                const auto relative = TrimStart(Replace(GetRelativePath(gameDirectory, file), '\\', '/'), '/');
                diskFiles_.insert_or_assign(relative, file);
                const auto nameOnly = GetFileName(file);
                diskFiles_.try_emplace(nameOnly, file);
            }
        }
    } catch (...) {
    }
    return hotFiles;
}

std::vector<std::string> SoundBank::EnumerateIndexedSoundFiles(const std::string& gameDirectory) {
    return EnumerateRecursive(Base::GetFullPath(gameDirectory), true, [](const std::string& name) {
        return IsIndexedSoundExtension(GetExtension(name));
    });
}

bool SoundBank::IsIndexedSoundExtension(const std::string& ext) {
    return EqualsOrdinalIgnoreCase(ext, ".xa") || EqualsOrdinalIgnoreCase(ext, ".wav") ||
           EqualsOrdinalIgnoreCase(ext, ".utk") || EqualsOrdinalIgnoreCase(ext, ".mp3") ||
           EqualsOrdinalIgnoreCase(ext, ".hot");
}

void SoundBank::IndexHotFiles(std::vector<std::string>& hotFiles) {
    ListSort(hotFiles, [](const std::string& a, const std::string& b) {
        const int scoreA = ContainsIgnoreCase(a, "Expansion") ? 1 : 0;
        const int scoreB = ContainsIgnoreCase(b, "Expansion") ? 1 : 0;
        return scoreA - scoreB;
    });

    IgnoreCaseMap<SubroutineTarget> globalTkdSubroutines;
    for (const auto& hotFile : hotFiles) {
        ParseHotFile(hotFile, globalTkdSubroutines);
    }

    for (const auto& mod : hitBankModules_) {
        std::vector<std::pair<int, HotTrackDef>> snapshot;
        for (const auto& [tid, trk] : mod->Tracks()) snapshot.emplace_back(tid, trk);
        for (const auto& [tid, trk] : snapshot) {
            if (trk.EntryOffset.has_value() || trk.Tkd.empty()) continue;
            const auto rawSub = TrimStart(std::string(trk.Tkd), '@');
            const auto subName = StartsWithIgnoreCase(rawSub, "tkd_") ? rawSub.substr(4) : rawSub;
            if (const auto* resolved = FindOrNull(globalTkdSubroutines, subName)) {
                HotTrackDef updated = trk;
                updated.EntryOffset = resolved->Offset;
                updated.CodeBank = resolved->Bank;
                mod->Tracks().Set(tid, updated);
            }
        }
    }
}

std::optional<std::string> SoundBank::FindSiblingFileIgnoreCase(const std::string& baseFilePath,
                                                                const std::string& targetExtension) {
    const auto direct = ChangeExtension(baseFilePath, targetExtension);
    if (FileExists(direct)) return direct;
    const auto dir = GetDirectoryName(baseFilePath);
    if (dir.empty() || !DirectoryExists(dir)) return std::nullopt;
    const auto expectedName = GetFileName(direct);
    try {
        for (const auto& candidate : EnumerateChildren(dir, false)) {
            if (EqualsOrdinalIgnoreCase(GetFileName(candidate), expectedName)) return candidate;
        }
    } catch (...) {
    }
    return std::nullopt;
}

void SoundBank::ParseHotFile(const std::string& hotFilePath,
                             IgnoreCaseMap<SubroutineTarget>& globalTkdSubroutines) {
    try {
        // Enumerated below, so in .NET's order.
        Base::Dictionary<std::string, int, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual>
            hsmSubroutineOffsets;
        Base::Dictionary<std::string, int, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual> hsmTkdIds;
        if (const auto hsmPath = FindSiblingFileIgnoreCase(hotFilePath, ".hsm")) {
            std::optional<std::string> pendingTkdSubroutine;
            for (const auto& hsmLine : ReadAllLines(*hsmPath)) {
                std::vector<std::string> parts;
                const auto trimmedLine = Trimmed(hsmLine);
                for (const auto part : Base::Split(trimmedLine, ' '))
                    if (!part.empty()) parts.emplace_back(part);
                int val = 0;
                if (parts.size() >= 2 && TryParseIntOrHex(parts[1], val)) {
                    if (StartsWithIgnoreCase(parts[0], "tkd_")) {
                        const auto subSymbol = parts[0].substr(4);
                        hsmTkdIds.Set(subSymbol, val);
                        pendingTkdSubroutine = subSymbol;
                    } else if (pendingTkdSubroutine && EqualsOrdinalIgnoreCase(parts[0], *pendingTkdSubroutine)) {
                        hsmSubroutineOffsets.Set(parts[0], val);
                        pendingTkdSubroutine.reset();
                    } else {
                        pendingTkdSubroutine.reset();
                    }
                } else if (parts.size() > 0) {
                    pendingTkdSubroutine.reset();
                }
            }
        }

        std::optional<Base::Bytes> hitBytes;
        if (const auto hitDiskPath = FindSiblingFileIgnoreCase(hotFilePath, ".hit")) {
            hitBytes = Base::ReadAllBytes(*hitDiskPath);
        } else if (const auto hitEntry = FindAsset(GetFileNameWithoutExtension(hotFilePath) + ".hit")) {
            hitBytes = hitEntry->Archive->Read(hitEntry->Entry).ToArray();
        }

        hotBanks_.push_back(std::make_unique<HotBank>());
        HotBank* bank = hotBanks_.back().get();
        // Kept even if parsing fails below: the mappings made so far point at it.
        ownedModules_.push_back(std::make_unique<HitBankModule>(GetFileNameWithoutExtension(hotFilePath),
                                                                hitBytes.value_or(Base::Bytes{})));
        HitBankModule* module = ownedModules_.back().get();
        bank->Module = module;
        IgnoreCaseMap<int> equates{
            {"kSndobPlay", 1},
            {"kSndobStop", 2},
            {"kSndobKill", 3},
            {"kSndobUpdate", 4},
            {"kSndobCancelNote", 19},
            {"kKillAll", 20},
            {"kPause", 21},
            {"kUnpause", 22},
            {"kKillInstance", 23},
            {"kTurnOnTv", 30},
            {"kTurnOffTv", 31},
            {"kSetMusicMode", 36},
            {"kPlayPiano", 43},
            {"kSequenceTrackHitList", 100},
            {"kDuckPriAlways", 0},
            {"kDuckPriLow", 10},
            {"kDuckPriNormal", 20},
            {"kDuckPriHigh", 30},
            {"kDuckPriHigher", 40},
            {"kDuckPriEvenHigher", 50},
            {"kDuckPriNever", 100},
            {"kSplInfinite", 0},
            {"kSplLoud", 10},
            {"kSplNormal", 20},
            {"kSplQuiet", 100},
            {"kSplStereo", 10001},
            {"kSplVox", 20}};
        auto& trackDataOffsets = module->TrackDataOffsets();
        struct PendingTrack {
            int TrackId;
            std::string Symbol;
            std::string Group;
            int InitialVol;
            int DuckPriority;
            int Spl;
            std::string PatchRaw;
            std::string Tkd;
            bool IsLooped;
            bool IsPositionalObjectTrack;
        };
        std::vector<PendingTrack> pendingTracks;
        const auto lines = ReadAllLines(hotFilePath);
        std::optional<std::string> section;

        const auto parseEquateOrInt = [&](const std::string& token, int fallback) {
            const auto t = Trimmed(token);
            if (const auto* eqVal = FindOrNull(equates, t)) return *eqVal;
            int num = 0;
            if (TryParseIntOrHex(t, num)) return num;
            return fallback;
        };
        const auto splitOnComma = [](const std::string& text) {
            std::vector<std::string> parts;
            for (const auto part : Base::Split(text, ',')) parts.emplace_back(part);
            return parts;
        };
        const auto mapEvent = [&](const std::string& evName, HitEventAction action, std::optional<int> trackId,
                                  std::optional<int> musicMode) {
            const auto name = strings_.Add(evName);
            fullEventMappings_.Add(name, HitEventMapping{name, action, trackId, musicMode, module});
        };

        for (const auto& rawLine : lines) {
            const auto line = Trimmed(rawLine);
            if (line.empty() || line.starts_with('#') || line.starts_with(';')) continue;

            if (line.starts_with('[') && line.ends_with(']')) {
                section = ToLowerInvariant(Base::Trim(std::string_view(line).substr(1, line.size() - 2)));
                continue;
            }

            const bool hasEquals = line.find('=') != std::string::npos;
            if (section == "eventmappingequate" && hasEquals) {
                const auto [key, value] = SplitInTwo(line, '=');
                int eqVal = 0;
                if (TryParseIntOrHex(Trimmed(value), eqVal)) {
                    equates.insert_or_assign(Trimmed(key), eqVal);
                }
            } else if (section == "trackdata" && hasEquals) {
                const auto [key, value] = SplitInTwo(line, '=');
                int tkdId = 0, byteOff = 0;
                if (TryParseIntOrHex(Trimmed(key), tkdId) && TryParseIntOrHex(Trimmed(value), byteOff)) {
                    trackDataOffsets.Set(tkdId, byteOff);
                }
            } else if (section == "eventmapping" && hasEquals) {
                const auto [key, value] = SplitInTwo(line, '=');
                const auto evName = Trimmed(key);
                const auto valParts = splitOnComma(value);
                const auto action = Trimmed(valParts[0]);
                const int actionCode = parseEquateOrInt(action, 0);
                const auto second = valParts.size() > 1 ? TryParseInt(Trimmed(valParts[1])) : std::nullopt;

                if ((EqualsOrdinalIgnoreCase(action, "kSetMusicMode") || actionCode == 36) && second) {
                    eventMappings_.Add(strings_.Add(evName), EventMapping{std::nullopt, second, bank});
                    mapEvent(evName, HitEventAction::SetMusicMode, std::nullopt, second);
                } else if (EqualsOrdinalIgnoreCase(action, "kPlayPiano") || actionCode == 43) {
                    const int pianoTrk = second && *second > 0 ? *second : 1906;
                    eventMappings_.Add(strings_.Add(evName), EventMapping{pianoTrk, std::nullopt, bank});
                    mapEvent(evName, HitEventAction::PlayPiano, pianoTrk, std::nullopt);
                } else if (EqualsOrdinalIgnoreCase(action, "kSndobCancelNote") ||
                           (valParts.size() == 1 && actionCode == 19)) {
                    mapEvent(evName, HitEventAction::SndobCancelNote, std::nullopt, std::nullopt);
                } else if (EqualsOrdinalIgnoreCase(action, "kKillInstance") ||
                           (valParts.size() == 1 && actionCode == 23)) {
                    mapEvent(evName, HitEventAction::KillInstance, std::nullopt, std::nullopt);
                } else if (EqualsOrdinalIgnoreCase(action, "kKillAll") || (valParts.size() == 1 && actionCode == 20)) {
                    mapEvent(evName, HitEventAction::KillAll, std::nullopt, std::nullopt);
                } else if (EqualsOrdinalIgnoreCase(action, "kTurnOffTv") ||
                           (valParts.size() == 1 && actionCode == 31)) {
                    mapEvent(evName, HitEventAction::TurnOffTv, std::nullopt, std::nullopt);
                } else if (second) {
                    eventMappings_.Add(strings_.Add(evName), EventMapping{second, std::nullopt, bank});
                    const auto evAction = actionCode == 2     ? HitEventAction::SndobStop
                                          : actionCode == 3   ? HitEventAction::SndobKill
                                          : actionCode == 30  ? HitEventAction::TurnOnTv
                                          : actionCode == 100 ? HitEventAction::SequenceTrackHitList
                                                              : HitEventAction::SndobPlay;
                    mapEvent(evName, evAction, second, std::nullopt);
                } else if (const auto directTrkId = TryParseInt(action)) {
                    eventMappings_.Add(strings_.Add(evName), EventMapping{directTrkId, std::nullopt, bank});
                    mapEvent(evName, HitEventAction::SndobPlay, directTrkId, std::nullopt);
                }
            } else if (section == "track" && hasEquals) {
                const auto [key, value] = SplitInTwo(line, '=');
                if (const auto trkId = TryParseInt(Trimmed(key))) {
                    const auto vals = splitOnComma(value);
                    if (vals.size() >= 8) {
                        const auto sym = Trimmed(vals[1]);
                        const int initialVol = parseEquateOrInt(vals[2], HitReg::DefaultVolume);
                        const auto argsRaw = Trimmed(vals[3]);
                        const int duckPriority = parseEquateOrInt(vals[4], 10);
                        const auto grpRaw = Trimmed(vals[5]);
                        const std::string group = ContainsIgnoreCase(grpRaw, "Vox") || grpRaw == "3" ? "VOX"
                                                  : ContainsIgnoreCase(grpRaw, "Music") || grpRaw == "2" ? "MUSIC"
                                                                                                         : "FX";
                        const int spl = parseEquateOrInt(vals[6], 20);
                        const auto tkd = Trimmed(vals[7]);
                        // HOT [Track] col 8 is initial patch ID/@PatchSymbol, not a loop flag.
                        const bool isLooped = ContainsIgnoreCase(tkd, "GenericLooped");
                        const auto patchRaw = vals.size() > 8 ? Trimmed(vals[8]) : std::string();

                        const bool isStationOrPianoTrack =
                            StartsWithIgnoreCase(sym, "TrkRadio") || StartsWithIgnoreCase(sym, "TrkBossa") ||
                            StartsWithIgnoreCase(sym, "TrkClass") || StartsWithIgnoreCase(sym, "station_") ||
                            EqualsOrdinalIgnoreCase(sym, "Piano");
                        const bool isPositionalObjectTrack =
                            !EqualsOrdinalIgnoreCase(argsRaw, "kArgsNormal") &&
                            !EqualsOrdinalIgnoreCase(argsRaw, "kArgsNone") &&
                            !EqualsOrdinalIgnoreCase(argsRaw, "kArgs") && argsRaw != "0" &&
                            !(group == "MUSIC" && !isStationOrPianoTrack);

                        pendingTracks.push_back({*trkId, sym, group, initialVol, duckPriority, spl, patchRaw, tkd,
                                                 isLooped, isPositionalObjectTrack});
                    }
                }
            } else if (section == "patch" && hasEquals) {
                const auto [key, value] = SplitInTwo(line, '=');
                if (const auto patchId = TryParseInt(Trimmed(key))) {
                    const auto vals = splitOnComma(value);
                    if (vals.size() >= 3) {
                        const auto sym = Trimmed(vals[1]);
                        std::size_t pathIndex = 2;
                        for (std::size_t idx = 2; idx < vals.size(); idx++) {
                            if (Trimmed(vals[idx]).starts_with('"')) {
                                pathIndex = idx;
                                break;
                            }
                        }
                        const auto path = TrimBoth(Base::Trim(vals[pathIndex]), '"');
                        const auto boolCol = [&](std::size_t offset) {
                            if (vals.size() <= pathIndex + offset) return false;
                            const auto v = TryParseInt(Trimmed(vals[pathIndex + offset]));
                            return v && *v != 0;
                        };

                        const bool isLoop = boolCol(1);
                        const bool isStreamed = boolCol(2);
                        const bool preload = boolCol(3);
                        const bool is3d = boolCol(4);
                        const bool isHeadRelative = boolCol(5);

                        patchArena_.push_back(HotPatchDef{*patchId, strings_.Add(sym), strings_.Add(path), isLoop, isStreamed,
                                                          preload, is3d, isHeadRelative});
                        const HotPatchDef* patch = &patchArena_.back();
                        patches_.Link(*patchId, patch);
                        patchesBySymbol_.Add(patch->Symbol, patch);
                        allPatches_.push_back(patch);
                        module->Patches().Link(*patchId, patch);
                        module->PatchesBySymbol().Add(patch->Symbol, patch);
                    }
                }
            } else if (section == "globalhitlist" && hasEquals) {
                const auto [key, value] = SplitInTwo(line, '=');
                if (const auto hitId = TryParseInt(Trimmed(key))) {
                    std::vector<int> list;
                    for (const auto& item : splitOnComma(value)) {
                        const auto trimmed = Trimmed(item);
                        if (trimmed.find('-') != std::string::npos) {
                            const auto range = Base::Split(trimmed, '-');
                            if (range.size() == 2) {
                                const auto start = TryParseInt(range[0]);
                                const auto end = TryParseInt(range[1]);
                                if (start && end) {
                                    for (int id = *start; id <= *end; id++) list.push_back(id);
                                }
                            }
                        } else if (const auto id = TryParseInt(trimmed)) {
                            list.push_back(*id);
                        }
                    }
                    if (list.size() > 0) {
                        hitLists_.insert_or_assign(*hitId, list);
                        module->GlobalHitLists().Set(*hitId, list);
                    }
                }
            }
        }

        std::vector<int> subroutineBoundaries;
        if (hitBytes) {
            const int hitLength = static_cast<int>(hitBytes->size());
            const bool isCanonical = EqualsOrdinalIgnoreCase(module->Name(), "SimsSound") ||
                                     EqualsOrdinalIgnoreCase(module->Name(), "SimsGeneratedHitSource");
            const auto publish = [&](const std::string& subSym, int offset) {
                if (isCanonical)
                    globalTkdSubroutines.insert_or_assign(subSym, SubroutineTarget{module, offset});
                else
                    globalTkdSubroutines.try_emplace(subSym, SubroutineTarget{module, offset});
            };
            for (const auto& [subSym, tkdId] : hsmTkdIds) {
                const auto* tdOff = trackDataOffsets.Find(tkdId);
                if (tdOff != nullptr && *tdOff >= 0 && *tdOff < hitLength) publish(subSym, *tdOff);
            }
            for (const auto& [subSym, hsmOff] : hsmSubroutineOffsets) {
                if (hsmOff >= 0 && hsmOff < hitLength) publish(subSym, hsmOff);
            }
        }
        if (hitBytes && pendingTracks.size() > 0) {
            const int hitLength = static_cast<int>(hitBytes->size());
            const auto keep = [&](int off) {
                if (off >= 0 && off < hitLength) subroutineBoundaries.push_back(off);
            };
            for (const auto& [name, off] : hsmSubroutineOffsets) keep(off);
            for (const auto& [id, off] : trackDataOffsets) keep(off);
            std::sort(subroutineBoundaries.begin(), subroutineBoundaries.end());
            subroutineBoundaries.erase(std::unique(subroutineBoundaries.begin(), subroutineBoundaries.end()),
                                       subroutineBoundaries.end());
        }

        for (const auto& pending : pendingTracks) {
            int patchId = 0;
            if (!pending.PatchRaw.empty()) {
                if (!TryParseIntOrHex(pending.PatchRaw, patchId)) {
                    const auto pSym = TrimStart(pending.PatchRaw, '@');
                    if (const auto* bp = module->PatchesBySymbol().Find(pSym))
                        patchId = (*bp)->PatchId;
                    else if (const auto* gp = patchesBySymbol_.Find(pSym))
                        patchId = (*gp)->PatchId;
                }
            }

            std::optional<int> reg5, reg6, reg7, loopPatchId, killedTrackId;
            bool isLooped = pending.IsLooped;
            std::optional<int> resolvedOffset;
            if (hitBytes && !pending.Tkd.empty()) {
                const auto rawSub = TrimStart(pending.Tkd, '@');
                const auto subName = StartsWithIgnoreCase(rawSub, "tkd_") ? rawSub.substr(4) : rawSub;
                const int* found = nullptr;
                int numericTkdId = 0;
                if (TryParseIntOrHex(rawSub, numericTkdId)) found = trackDataOffsets.Find(numericTkdId);
                if (found == nullptr) {
                    if (const auto* tkdId = hsmTkdIds.Find(subName)) found = trackDataOffsets.Find(*tkdId);
                }
                if (found == nullptr) found = hsmSubroutineOffsets.Find(subName);
                if (found != nullptr) resolvedOffset = *found;

                if (resolvedOffset && *resolvedOffset >= 0 &&
                    *resolvedOffset < static_cast<int>(hitBytes->size())) {
                    const auto subInfo =
                        AnalyzeHitSubroutine(*hitBytes, *resolvedOffset, subroutineBoundaries, trackDataOffsets);
                    if (patchId == 0 || patchId == 1) {
                        reg5 = subInfo.Reg5;
                        reg6 = subInfo.Reg6;
                        reg7 = subInfo.Reg7;
                    }
                    loopPatchId = subInfo.LoopPatchId;
                    killedTrackId = subInfo.KilledTrackId;
                    if (pending.Group == "FX" && subInfo.HasLoopOpcode && !subInfo.HasTimerWait) {
                        isLooped = true;
                    }
                }
            }

            const auto symbol = strings_.Add(pending.Symbol);
            const auto group = strings_.Add(pending.Group);  // three values only, but not worth a case
            const auto tkd = strings_.Add(pending.Tkd);
            const TrackInfo trackInfo{pending.TrackId, symbol, group,
                                      patchId,         tkd,    isLooped,
                                      reg5,            reg6,   reg7,
                                      pending.IsPositionalObjectTrack, loopPatchId, killedTrackId,
                                      bank};
            const auto stored = bank->Tracks.insert_or_assign(pending.TrackId, trackInfo).first;
            tracks_.Set(pending.TrackId, &stored->second);

            const HotTrackDef hotTrack{
                pending.TrackId,
                symbol,
                group,
                pending.InitialVol,
                pending.DuckPriority,
                pending.Spl,
                patchId,
                tkd,
                resolvedOffset,
                isLooped,
                pending.IsPositionalObjectTrack,
                module};
            module->Tracks().Set(pending.TrackId, hotTrack);
            hotTracks_.Set(pending.TrackId, module);
        }
        hitBankModules_.push_back(module);
    } catch (...) {
    }
}

void SoundBank::IndexMusic(const std::string& gameDirectory) {
    const auto addModeMusic = [&](int mode, std::initializer_list<std::string> relativeDirs) {
        for (const auto& relativeDir : relativeDirs) {
            const auto dir = Combine(gameDirectory, relativeDir);
            if (DirectoryExists(dir)) {
                auto files = EnumerateFiles(dir, ".mp3");
                OrderByIgnoreCase(files);
                if (files.empty()) {
                    files = EnumerateFiles(dir, ".wav");
                    OrderByIgnoreCase(files);
                }
                if (!files.empty()) {
                    musicModes_.insert_or_assign(mode, files);
                    return;
                }
            }
        }
    };

    const auto addStationAudioMulti = [&](const std::string& stationKey, const std::vector<std::string>& relativeDirs,
                                          const std::vector<int>& autoPatchHitListIds) {
        std::vector<std::string> collected;
        std::vector<int> subListIds;
        for (const auto& relativeDir : relativeDirs) {
            const auto dir = Combine(gameDirectory, relativeDir);
            if (!DirectoryExists(dir)) continue;

            // RadioStationAutoPatch (00574d8b.c, 00575062.c): group by immediate subdirectories when
            // present (e.g. TVStations/TV_Action/a..g), or treat the root directory as one sub-list.
            auto subDirs = EnumerateChildren(dir, true);
            OrderByIgnoreCase(subDirs);
            const auto scanDirs = subDirs.size() > 0 ? subDirs : std::vector<std::string>{dir};
            for (const auto& scanDir : scanDirs) {
                std::vector<std::string> subFiles;
                for (const char* ext : {".mp3", ".xa", ".wav", ".utk"}) {
                    const auto found = EnumerateFiles(scanDir, ext);
                    subFiles.insert(subFiles.end(), found.begin(), found.end());
                }
                if (subFiles.empty()) continue;

                ListSort(subFiles, [](const std::string& a, const std::string& b) {
                    return CompareOrdinalIgnoreCase(a, b);
                });
                collected.insert(collected.end(), subFiles.begin(), subFiles.end());

                if (autoPatchHitListIds.size() > 0) {
                    std::vector<int> subPatchIds;
                    subPatchIds.reserve(subFiles.size());
                    for (const auto& filePath : subFiles) {
                        const int pid = nextAutoPatchId_++;
                        const auto relPath = Replace(GetRelativePath(gameDirectory, filePath), '\\', '/');
                        const auto sym = "RadioStationAutoPatch_" + GetFileNameWithoutExtension(filePath) + "_" +
                                         std::to_string(pid);
                        patchArena_.push_back(HotPatchDef{pid, strings_.Add(sym), strings_.Add(relPath), false});
                        patches_.Link(pid, &patchArena_.back());
                        patchesBySymbol_.Add(patchArena_.back().Symbol, &patchArena_.back());
                        subPatchIds.push_back(pid);
                    }
                    const int subListId = nextAutoPatchId_++;
                    autoHitLists_.Set(subListId, {subPatchIds, 1'000'000});
                    hitLists_.insert_or_assign(subListId, subPatchIds);
                    subListIds.push_back(subListId);
                }
            }
        }
        if (collected.size() > 0) {
            OrderByIgnoreCase(collected);
            stationDirectories_.insert_or_assign(stationKey, collected);
            if (subListIds.size() > 0) {
                for (const int hitId : autoPatchHitListIds) {
                    autoHitLists_.Set(hitId, {subListIds, 1'000'000});
                    hitLists_.insert_or_assign(hitId, subListIds);
                }
            }
        }
    };

    const auto addStationAudio = [&](const std::string& stationKey, const std::string& relativeDir,
                                     const std::vector<int>& autoPatchHitListIds) {
        addStationAudioMulti(stationKey, {relativeDir}, autoPatchHitListIds);
    };

    addModeMusic(1, {Combine("Music", "Modes", "Buy")});
    addModeMusic(2, {Combine("Music", "Modes", "Build")});
    addModeMusic(3, {Combine("Music", "Modes", "Nhood")});
    addModeMusic(4, {Combine("Music", "Modes", "NhoodUS")});
    addModeMusic(5, {Combine("Music", "Modes", "Load"), Combine("Music", "Modes", "Superstar")});
    addModeMusic(6, {Combine("Music", "Modes", "Credits"), Combine("Music", "Modes", "MM_credits"),
                     Combine("Music", "Modes", "MM_Credits")});
    addModeMusic(10, {Combine("Music", "Modes", "dt_nhood")});
    addModeMusic(11, {Combine("Music", "Modes", "Vacation")});
    addModeMusic(12, {Combine("Music", "Stations", "UnlSpeak")});
    addModeMusic(13, {Combine("Music", "Modes", "Superstar")});
    addModeMusic(14, {Combine("Music", "Modes", "SuperstarTransition"), Combine("Music", "Stations", "Superstar"),
                      Combine("Music", "Modes", "Superstar")});
    addModeMusic(15, {Combine("Music", "Modes", "MakinMagic")});
    addModeMusic(16, {Combine("Music", "Modes", "MM_Credits"), Combine("Music", "Modes", "MM_credits")});
    addModeMusic(17, {Combine("Music", "Modes", "MM_Build")});
    addModeMusic(18, {Combine("Music", "Modes", "MM_Buy")});
    addModeMusic(19, {Combine("Music", "Modes", "MM_Credits"), Combine("Music", "Modes", "MM_credits")});

    addStationAudio("radio_country", Combine("Music", "Stations", "Country"), {232});
    addStationAudio("radio_rock", Combine("Music", "Stations", "Rock"), {233});
    addStationAudio("radio_latin", Combine("Music", "Stations", "Latin"), {234});
    addStationAudio("radio_classical", Combine("Music", "Stations", "Classica"), {235});
    addStationAudio("radio_countrydance", Combine("Music", "Stations", "CountryD"), {1586});
    addStationAudio("radio_rap", Combine("Music", "Stations", "Rap"), {1587});
    addStationAudio("radio_rave", Combine("Music", "Stations", "Rave"), {1588});
    addStationAudio("radio_disco", Combine("Music", "Stations", "Disco"), {1589});
    addStationAudio("radio_beach", Combine("Music", "Stations", "Beach"), {1590});
    addStationAudio("station_ezcheap", Combine("Music", "Stations", "EZ"), {65536});
    addStationAudio("station_ezexp", Combine("Music", "Stations", "EZExp"), {65537});
    addStationAudio("station_unlcheap", Combine("Music", "Stations", "UnlCheap"), {20900});
    addStationAudio("station_unlspeak", Combine("Music", "Stations", "UnlSpeak"), {20901, 20902});
    addStationAudio("stereo_superstar", Combine("Music", "Stations", "Superstar"), {100100});

    addStationAudio("tv_action", Combine("SoundData", "TVStations", "TV_Action"), {529});
    addStationAudio("tv_cartoon", Combine("SoundData", "TVStations", "TV_Comedy_cartoon"), {530});
    addStationAudio("tv_romance", Combine("SoundData", "TVStations", "TV_Romance"), {528});
    addStationAudio("tv_mystery", Combine("SoundData", "TVStations", "TV_Mystery"), {531});
    addStationAudio("tv_horror", Combine("SoundData", "TVStations", "TV_Mystery"), {});
    addStationAudio("tv_superstar_animal", Combine("ExpansionPack6", "Sound", "TVStations", "Animal"), {103000});
    addStationAudio("tv_superstar_entertainment",
                    Combine("ExpansionPack6", "Sound", "TVStations", "Entertainment"), {103001});
    addStationAudio("tv_superstar_news", Combine("ExpansionPack6", "Sound", "TVStations", "News"), {103002});
    addStationAudio("tv_superstar_sports", Combine("ExpansionPack6", "Sound", "TVStations", "Sports"), {103003});
}

bool SoundBank::TryParseIntOrHex(std::string_view value, int& result) {
    result = 0;
    if (StartsWithIgnoreCase(value, "0x")) {
        // NumberStyles.HexNumber: surrounding white space, no sign; the 32 bits are the int.
        auto text = value.substr(2);
        while (!text.empty() && text.back() == '\0') text.remove_suffix(1);
        const auto isSpace = [](char c) { return c == ' ' || (c >= 9 && c <= 13); };
        while (!text.empty() && isSpace(text.front())) text.remove_prefix(1);
        while (!text.empty() && isSpace(text.back())) text.remove_suffix(1);
        std::uint32_t bits = 0;
        const auto* end = text.data() + text.size();
        const auto parsed = std::from_chars(text.data(), end, bits, 16);
        if (text.empty() || parsed.ec != std::errc() || parsed.ptr != end) return false;
        result = static_cast<int>(bits);
        return true;
    }
    const auto parsed = TryParseInt(value);
    result = parsed.value_or(0);
    return parsed.has_value();
}

int SoundBank::NextSubroutineBoundary(const std::vector<int>& sortedBoundaries, int offset, int hitLength) {
    const auto next = std::upper_bound(sortedBoundaries.begin(), sortedBoundaries.end(), offset);
    return next != sortedBoundaries.end() ? std::min(hitLength, *next) : hitLength;
}

template <typename TOffsets>
SoundBank::HitSubroutineInfo SoundBank::AnalyzeHitSubroutine(Base::ByteSpan hit, int offset,
                                                             const std::vector<int>& subroutineBoundaries,
                                                             const TOffsets& trackDataOffsets) {
    constexpr std::uint8_t opLoadImmediate = 0x05;
    constexpr std::uint8_t opCall = 0x07;
    constexpr std::uint8_t opReturn = 0x08;
    constexpr std::uint8_t opWait = 0x09;
    constexpr std::uint8_t opEnd = 0x0c;
    constexpr std::uint8_t opJump = 0x0d;
    constexpr std::uint8_t opError = 0x1b;
    constexpr std::uint8_t opLoop = 0x20;
    constexpr std::uint8_t opKillTrack = 0x33;
    constexpr std::uint8_t opIfEq = 0x3e;
    constexpr std::uint8_t opIfLe = 0x43;

    std::optional<int> reg5, reg6, reg7, regPatch, killedTrackId;
    std::optional<int> lastReg5Load;
    bool hasLoopOpcode = false, hasTimerWait = false;

    const int hitLength = static_cast<int>(hit.size());
    std::deque<int> pendingOffsets;
    std::unordered_set<int> visitedOffsets;
    pendingOffsets.push_back(offset);
    visitedOffsets.insert(offset);

    while (!pendingOffsets.empty()) {
        const int startOffset = pendingOffsets.front();
        pendingOffsets.pop_front();
        const int limit = NextSubroutineBoundary(subroutineBoundaries, startOffset, hitLength);
        int pc = startOffset;
        while (pc < limit) {
            const std::uint8_t op = hit[pc];
            if (op == opReturn || op == opEnd || op == opError) break;
            if (op == opLoop) {
                hasLoopOpcode = true;
                break;
            }
            if (op == opWait) {
                hasTimerWait = true;
            } else if (op == opLoadImmediate && pc + 6 <= limit) {
                const std::uint8_t reg = hit[pc + 1];
                const int val = BinaryPrimitives::ReadInt32LittleEndian(hit.subspan(pc + 2, 4));
                if (reg == 5) lastReg5Load = val;
                if (val > 0 && val < 200000 &&
                    !(reg == 5 && val == 200 && pc + 8 < limit && hit[pc + 8] == 0x18)) {
                    if (reg == 5) {
                        if (!reg5) reg5 = val;
                    } else if (reg == 6) {
                        if (!reg6) reg6 = val;
                    } else if (reg == 7) {
                        if (!reg7) reg7 = val;
                    } else if (reg == HitReg::Patch) {
                        regPatch = val;
                    }
                }
            } else if (op == opKillTrack && pc + 2 <= limit && hit[pc + 1] == 5 && lastReg5Load &&
                       *lastReg5Load > 0) {
                killedTrackId = lastReg5Load;
            } else if ((op == opCall || op == opJump || (op >= opIfEq && op <= opIfLe)) && pc + 5 <= limit) {
                const int targetTkdId = BinaryPrimitives::ReadInt32LittleEndian(hit.subspan(pc + 1, 4));
                if (visitedOffsets.size() < 8) {
                    const auto* targetOffset = trackDataOffsets.Find(targetTkdId);
                    if (targetOffset != nullptr && *targetOffset >= 0 && *targetOffset < hitLength &&
                        visitedOffsets.insert(*targetOffset).second) {
                        pendingOffsets.push_back(*targetOffset);
                    }
                }
                if (op == opCall) break;
            }

            const int instrLen = HitInstructionLength(op);
            if (instrLen <= 0) break;
            pc += instrLen;
        }
    }
    return HitSubroutineInfo{reg5 ? reg5 : regPatch, reg6,          reg7,         regPatch,
                             killedTrackId,          hasLoopOpcode, hasTimerWait};
}

const SoundBank::TrackInfo* SoundBank::ResolveMappedTrack(const std::string& name) const {
    const TrackInfo* track = nullptr;
    const auto* mapping = eventMappings_.Find(name);
    if (mapping != nullptr && mapping->TrackId) {
        const int trkId = *mapping->TrackId;
        if (mapping->Bank != nullptr) track = FindOrNull(std::as_const(mapping->Bank->Tracks), trkId);
        if (track == nullptr)
            if (const auto* global = tracks_.Find(trkId)) track = *global;
    }
    if (track == nullptr) {
        for (const auto& [id, t] : tracks_) {
            if (EqualsOrdinalIgnoreCase(t->Symbol, name)) {
                track = t;
                break;
            }
        }
    }
    return track;
}

const SoundBank::PatchInfo* SoundBank::GetPatchForTrack(const TrackInfo* track, int patchId) const {
    if (track != nullptr && track->Bank != nullptr) {
        if (const auto* bankPatch = track->Bank->Module->Patches().Find(patchId)) return bankPatch;
    }
    return patches_.Find(patchId);
}

bool SoundBank::TryGetHitListForTrack(const TrackInfo* track, int hitListId,
                                      const std::vector<int>*& listIds) const {
    listIds = nullptr;
    if (track != nullptr && track->Bank != nullptr)
        listIds = std::as_const(*track->Bank->Module).GlobalHitLists().Find(hitListId);
    if (listIds == nullptr) listIds = FindOrNull(hitLists_, hitListId);
    return listIds != nullptr;
}

const SoundBank::TrackInfo* SoundBank::GetSubTrackForTrack(const TrackInfo* track, int subTrackId) const {
    if (track != nullptr && track->Bank != nullptr) {
        if (const auto* bankTrack = FindOrNull(std::as_const(track->Bank->Tracks), subTrackId)) return bankTrack;
    }
    const auto* global = tracks_.Find(subTrackId);
    return global == nullptr ? nullptr : *global;
}

const SoundBank::PatchInfo* SoundBank::GetPatchBySymbolForTrack(const TrackInfo* track,
                                                                std::string_view symbol) const {
    if (track != nullptr && track->Bank != nullptr) {
        if (const auto* bankPatch = track->Bank->Module->PatchesBySymbol().Find(symbol)) return *bankPatch;
    }
    const auto* global = patchesBySymbol_.Find(symbol);
    return global == nullptr ? nullptr : *global;
}

const HotTrackDef* SoundBank::GlobalTrack(int trackId) const {
    const auto* module = hotTracks_.Find(trackId);
    return module == nullptr ? nullptr : std::as_const(**module).Tracks().Find(trackId);
}

int SoundBank::HitInstructionLength(std::uint8_t op) {
    const auto in = [op](int lo, int hi) { return op >= lo && op <= hi; };
    switch (op) {
        case 0x08: case 0x0b: case 0x0c: case 0x0f: case 0x1b: case 0x1d: case 0x1e: case 0x20: case 0x21:
        case 0x25: case 0x46:
            return 1;
        case 0x02: case 0x03: case 0x09: case 0x0e: case 0x17: case 0x19: case 0x1c: case 0x23: case 0x24:
        case 0x26: case 0x27: case 0x44: case 0x45: case 0x47: case 0x53:
            return 2;
        case 0x01: case 0x04: case 0x06: case 0x1f: case 0x22:
            return 3;
        case 0x18: case 0x48:
            return 4;
        case 0x07: case 0x0d:
            return 5;
        case 0x05: case 0x2d: case 0x2e:
            return 6;
        default:
            break;
    }
    if (in(0x3a, 0x3d)) return 1;
    if (in(0x2f, 0x33)) return 2;
    if (in(0x10, 0x16) || in(0x28, 0x2c) || in(0x49, 0x52)) return 3;
    if (in(0x3e, 0x43)) return 5;
    return 0;
}

std::optional<std::string> SoundBank::GetKilledTrackSymbol(const std::string& name) {
    if (isMock_ || IsNullOrWhiteSpace(name)) return std::nullopt;
    const auto lock = LockIndexed();
    const auto* track = ResolveMappedTrack(name);
    if (track != nullptr && track->KilledTrackId) {
        const auto* target = GetSubTrackForTrack(track, *track->KilledTrackId);
        if (target != nullptr && !IsNullOrWhiteSpace(target->Symbol)) {
            return std::string(target->Symbol);
        }
    }
    return std::nullopt;
}

int SoundBank::ChooseNonRepeatingIndex(const std::string& key, int count) {
    if (count <= 1) return 0;
    const auto nextBelow = [this](int bound) { return random_.Next(bound); };
    int next = nextBelow(count);
    const auto* prev = FindOrNull(lastChosenIndex_, key);
    if (prev != nullptr && next == *prev) next = (next + 1 + nextBelow(count - 1)) % count;
    lastChosenIndex_.insert_or_assign(key, next);
    return next;
}

std::optional<SoundResolution> SoundBank::Resolve(const std::string& name, std::optional<int> pianoSkillLevel) {
    if (IsNullOrWhiteSpace(name)) return std::nullopt;

    const auto lock = LockIndexed();
    if (!pianoSkillLevel && !multiVariationEvents_.Contains(name)) {
        if (const auto* cached = FindOrNull(resolutionCache_, name)) return *cached;
    }

    std::optional<SoundResolution> res;
    if (!isMock_) {
        res = ResolveMusic(name, pianoSkillLevel);
        if (!res) res = ResolveAmbience(name);
        if (!res) res = ResolveHotEvent(name);
        if (!res) res = ResolveDirect(name);
    }

    if (!res && isMock_) {
        res = CreateMockResolution(name);
    }

    if (res && !pianoSkillLevel && res->Group != "MUSIC" && !multiVariationEvents_.Contains(name))
        resolutionCache_.insert_or_assign(name, *res);
    return res;
}

std::optional<SoundResolution> SoundBank::ResolveVoice(const std::string& name, char16_t voiceCode,
                                                       std::optional<int> preferredVariation) {
    if (IsNullOrWhiteSpace(name)) return std::nullopt;
    const auto lock = LockIndexed();
    auto code = static_cast<char16_t>(ToLowerInvariant(char32_t{voiceCode}));
    if (code != u'k' && code != u'f' && code != u'm') code = u'm';
    const std::string codeText(1, static_cast<char>(code));
    if (preferredVariation) {
        const auto cacheKey = name + ":" + codeText + ":" + std::to_string(*preferredVariation);
        if (const auto* cached = FindOrNull(resolutionCache_, cacheKey)) return *cached;
        if (isMock_) {
            const auto mockRes = CreateMockResolution(name + "_" + codeText + std::to_string(*preferredVariation));
            resolutionCache_.insert_or_assign(cacheKey, mockRes);
            return mockRes;
        }
    } else if (isMock_) {
        return CreateMockResolution(name + "_" + codeText + "1");
    }

    auto candidates = OrderedBySymbol(allPatches_,
                                      [&](const PatchInfo& p) { return MatchesDemographic(std::string(p.Symbol), name, code); });

    if (candidates.empty() && code == u'k') {
        candidates = OrderedBySymbol(allPatches_,
                                     [&](const PatchInfo& p) { return MatchesDemographic(std::string(p.Symbol), name, u'f'); });
        if (candidates.empty()) {
            candidates = OrderedBySymbol(
                allPatches_, [&](const PatchInfo& p) { return MatchesDemographic(std::string(p.Symbol), name, u'm'); });
        }
    }

    if (candidates.empty()) {
        const auto demoNames =
            code == u'k'
                ? std::vector<std::string>{name + "k", name + "_k", name + "f", name + "_f", name + "m", name + "_m"}
                : std::vector<std::string>{name + codeText, name + "_" + codeText};
        for (const auto& demoName : demoNames) {
            const auto* demoTrack = ResolveMappedTrack(demoName);
            if (demoTrack != nullptr) {
                const int lookupId = demoTrack->PatchId > 1 ? demoTrack->PatchId : demoTrack->Reg5.value_or(0);
                if (lookupId > 0) {
                    const std::vector<int>* listIds = nullptr;
                    if (TryGetHitListForTrack(demoTrack, lookupId, listIds)) {
                        for (const int pid : *listIds)
                            if (const auto* p = GetPatchForTrack(demoTrack, pid)) candidates.push_back(p);
                    } else if (const auto* sp = GetPatchForTrack(demoTrack, lookupId)) {
                        candidates.push_back(sp);
                    }
                }
                if (candidates.size() > 0) break;
            }
        }
    }

    const TrackInfo* track = nullptr;
    if (candidates.empty()) {
        track = ResolveMappedTrack(name);

        if (track != nullptr) {
            std::optional<int> hitListId = code == u'f'   ? (track->Reg6 ? track->Reg6 : track->Reg5)
                                           : code == u'k' ? (track->Reg7   ? track->Reg7
                                                             : track->Reg6 ? track->Reg6
                                                                           : track->Reg5)
                                                          : track->Reg5;
            if (!hitListId && track->PatchId > 1) hitListId = track->PatchId;
            if (hitListId) {
                const std::vector<int>* patchIds = nullptr;
                if (TryGetHitListForTrack(track, *hitListId, patchIds)) {
                    for (const int pid : *patchIds) {
                        if (const auto* p = GetPatchForTrack(track, pid)) {
                            candidates.push_back(p);
                        } else if (const auto* subTrack = GetSubTrackForTrack(track, pid);
                                   subTrack != nullptr && subTrack->PatchId > 1) {
                            if (const auto* tp = GetPatchForTrack(subTrack, subTrack->PatchId)) candidates.push_back(tp);
                        }
                    }
                } else if (const auto* singlePatch = GetPatchForTrack(track, *hitListId)) {
                    candidates.push_back(singlePatch);
                }
            }
            if (candidates.empty()) {
                if (const auto* trackSymPatch = GetPatchBySymbolForTrack(track, track->Symbol))
                    candidates.push_back(trackSymPatch);
            }
        }
    }

    if (candidates.empty()) {
        candidates =
            OrderedBySymbol(allPatches_, [&](const PatchInfo& p) { return StartsWithIgnoreCase(p.Symbol, name); });
    }

    if (candidates.empty()) return std::nullopt;

    const int count = static_cast<int>(candidates.size());
    int chosenIndex = 0;
    if (preferredVariation) {
        if (*preferredVariation > count)
            chosenIndex = ChooseNonRepeatingIndex("vox:" + name + ":" + codeText, count);
        else
            chosenIndex = std::clamp(*preferredVariation - 1, 0, count - 1);
    } else {
        chosenIndex = ChooseNonRepeatingIndex("vox:" + name + ":" + codeText, count);
    }

    const auto* chosenPatch = candidates[chosenIndex];
    const bool isLooped = (track != nullptr && track->IsLooped) || chosenPatch->IsLoop;
    const auto res = DecodePatch(*chosenPatch, "VOX", isLooped);
    if (res && preferredVariation && *preferredVariation <= count)
        resolutionCache_.insert_or_assign(name + ":" + codeText + ":" + std::to_string(*preferredVariation), *res);
    return res;
}

bool SoundBank::MatchesDemographic(const std::string& symbol, const std::string& baseName, char16_t code) {
    if (!StartsWithIgnoreCase(symbol, baseName)) return false;
    // Substring(baseName.Length): the match may differ in UTF-8 length, so skip by characters.
    std::size_t at = 0;
    for (std::size_t skipped = 0; skipped < baseName.size();) {
        Base::NextCodePoint(baseName, skipped);
        Base::NextCodePoint(symbol, at);
    }
    while (at < symbol.size() && symbol[at] == '_') at++;
    if (at == symbol.size()) return false;
    return ToLowerInvariant(Base::NextCodePoint(symbol, at)) == char32_t{code};
}

std::unique_ptr<HitVm> SoundBank::CreateVm(std::function<int(int, int)> getSourceDataField,
                                           std::shared_ptr<Random> rng) {
    const auto lock = LockIndexed();
    return std::make_unique<HitVm>(hitBankModules_, &autoHitLists_, &patches_, std::move(getSourceDataField), std::move(rng));
}

const HitEventMapping* SoundBank::GetEventMapping(const std::string& name) {
    if (isMock_ || IsNullOrWhiteSpace(name)) return nullptr;
    const auto lock = LockIndexed();
    return fullEventMappings_.Find(name);
}

std::optional<int> SoundBank::GetMusicMode(const std::string& name) {
    if (IsNullOrWhiteSpace(name)) return std::nullopt;
    const auto is = [&](const char* other) { return EqualsOrdinalIgnoreCase(name, other); };
    if (is("bkground_buy1") || is("buy")) return 1;
    if (is("bkground_build") || is("bkground_camera") || is("build")) return 2;
    if (is("bkground_nhood1") || is("bkground_nhood") || is("nhood")) return 3;
    if (is("bkground_load") || is("load")) return 5;
    if (is("bkground_credits") || is("credits")) return 6;
    if (is("station_dtnhood") || is("station_dtbuy")) return 10;
    if (is("station_vacation")) return 11;
    if (is("station_unleashed")) return 12;
    if (is("nhoodus")) return 4;
    if (is("station_superstar")) return 13;
    if (is("music_superstar_transition")) return 14;
    if (is("music_magictown")) return 15;
    if (is("music_magictown_credits")) return 16;
    if (is("music_magictown_build")) return 17;
    if (is("music_magictown_buy")) return 18;
    if (is("bkground_live") || is("live")) return 0;
    if (is("bkground_option") || is("bkground_options")) return 7;
    if (is("bkground_family")) return 8;
    if (is("bkground_fade")) return 9;
    const auto lock = LockIndexed();
    const auto* mapping = eventMappings_.Find(name);
    if (mapping != nullptr && mapping->MusicMode) return *mapping->MusicMode;
    return std::nullopt;
}

const HotTrackDef* SoundBank::GetTrackForEvent(const std::string& name) {
    if (isMock_ || IsNullOrWhiteSpace(name)) return nullptr;
    const auto lock = LockIndexed();
    if (const auto* mapping = fullEventMappings_.Find(name)) {
        if (mapping->Action == HitEventAction::KillInstance || mapping->Action == HitEventAction::KillAll ||
            mapping->Action == HitEventAction::SndobCancelNote || mapping->Action == HitEventAction::SetMusicMode ||
            mapping->Action == HitEventAction::TurnOffTv)
            return nullptr;
        if (mapping->TrackId) {
            const int tid = *mapping->TrackId;
            if (mapping->Bank != nullptr) {
                if (const auto* bankTrack = std::as_const(*mapping->Bank).Tracks().Find(tid)) return bankTrack;
            }
            if (const auto* globalTrack = GlobalTrack(tid)) return globalTrack;
        }
    }
    for (const auto& [id, module] : hotTracks_) {
        const auto* t = std::as_const(*module).Tracks().Find(id);
        if (t != nullptr && EqualsOrdinalIgnoreCase(t->Symbol, name)) return t;
    }
    return nullptr;
}

std::optional<SoundResolution> SoundBank::ResolvePatchById(int patchId, const std::string& group, bool isLoop,
                                                           bool isPositionalObjectTrack, float pitchScale,
                                                           float volumeScale, std::optional<int> trackId,
                                                           const HitBankModule* bank) {
    if (isMock_) return std::nullopt;
    const auto lock = LockIndexed();
    const HotPatchDef* patch = nullptr;
    if (bank != nullptr) {
        patch = bank->Patches().Find(patchId);
    }
    if (patch == nullptr && trackId) {
        if (const auto* mappedTrack = GlobalTrack(*trackId)) {
            if (mappedTrack->Bank != nullptr) patch = std::as_const(*mappedTrack->Bank).Patches().Find(patchId);
        }
    }
    if (patch == nullptr) patch = patches_.Find(patchId);
    if (patch == nullptr) return std::nullopt;

    const auto normAsset = TrimStart(Replace(std::string(patch->AssetPath), '\\', '/'), '/');
    std::optional<std::string> diskPath;
    if (const auto* dp = FindOrNull(diskFiles_, normAsset); dp != nullptr && FileExists(*dp)) {
        diskPath = *dp;
    } else if (gameDirectory_ && !gameDirectory_->empty()) {
        const auto candidate = Combine(*gameDirectory_, normAsset);
        if (FileExists(candidate)) diskPath = candidate;
    }

    if (EqualsOrdinalIgnoreCase(GetExtension(normAsset), ".mp3")) {
        std::optional<FarAsset> foundMp3;
        if (!diskPath) {
            foundMp3 = FindAsset(normAsset);
            if (!foundMp3) return std::nullopt;
        }
        const auto destName = Sanitize(std::string(patch->Symbol)) + "_" + std::to_string(patchId) + ".mp3";
        const auto destFile = Combine(sessionAudioDirectory_, destName);
        if (!FileExists(destFile)) {
            try {
                if (diskPath)
                    CopyFile(*diskPath, destFile);
                else
                    Base::WriteAllBytes(destFile, foundMp3->Archive->Read(foundMp3->Entry));
            } catch (...) {
                return std::nullopt;
            }
        }
        return SoundResolution{"audio/" + destName,
                               group,
                               CalculateMp3Duration(diskPath ? *diskPath : destFile),
                               isLoop,
                               isPositionalObjectTrack,
                               false,
                               pitchScale,
                               volumeScale,
                               trackId};
    }

    std::optional<Base::Bytes> data;
    const auto found = FindAsset(patch->AssetPath);
    if (found)
        data = found->Archive->Read(found->Entry).ToArray();
    else if (diskPath)
        data = Base::ReadAllBytes(*diskPath);

    if (!data || data->empty()) return std::nullopt;
    auto raw = DecodeRawAudio(std::string(patch->Symbol) + "_" + std::to_string(patchId), *data, group, isLoop,
                              isPositionalObjectTrack);
    const int sourceRate = SourceSampleRate(*data);
    if (raw) {
        raw->PitchScale = pitchScale;
        raw->VolumeScale = volumeScale;
        raw->TrackId = trackId;
        raw->SourceRateScale = sourceRate > 0 ? static_cast<float>(HitPlaybackSampleRate) / sourceRate : 1.0f;
    }
    return raw;
}

std::optional<SoundResolution> SoundBank::ResolveMusic(const std::string& name, std::optional<int> pianoSkillLevel) {
    const auto mode = GetMusicMode(name);
    if (!mode) {
        return ResolveStationOrPiano(name, pianoSkillLevel);
    }

    if (*mode == 0 || *mode == 7 || *mode == 8 || *mode == 9) return std::nullopt;
    const auto* files = FindOrNull(musicModes_, *mode);
    if (files == nullptr || files->empty()) return std::nullopt;
    const int count = static_cast<int>(files->size());

    for (int attempt = 0; attempt < count; attempt++) {
        int trackIndex = 0;
        if (const auto* currentIdx = FindOrNull(modeTrackIndices_, *mode)) {
            trackIndex = *currentIdx % count;
            modeTrackIndices_.insert_or_assign(*mode, (trackIndex + 1) % count);
        } else {
            modeTrackIndices_.insert_or_assign(*mode, 1 % count);
        }

        const auto sourceFile = (*files)[trackIndex];
        {
            std::error_code error;
            const auto length = fs::file_size(ToPath(sourceFile), error);
            if (error || length == 0) continue;
        }

        const auto ext = ToLowerInvariant(GetExtension(sourceFile));
        const auto trackBase = GetFileNameWithoutExtension(sourceFile);
        const bool isWav = ext == ".wav";

        const auto destFileName = Sanitize(name) + "_" + std::to_string(trackIndex) + "_" + Sanitize(trackBase) +
                                  (isWav ? ".wav" : ".mp3");
        const auto destPath = Combine(sessionAudioDirectory_, destFileName);
        if (!FileExists(destPath)) {
            try {
                CopyFile(sourceFile, destPath);
            } catch (...) {
                continue;
            }
        }

        if (isWav) {
            const float duration = ReadWavDuration(destPath);
            const bool isLoopWav = ContainsIgnoreCase(trackBase, "loop");
            return SoundResolution{"audio/" + destFileName, "MUSIC", duration, isLoopWav, false, !isLoopWav};
        }
        const float duration = CalculateMp3Duration(sourceFile);
        return SoundResolution{"audio/" + destFileName, "MUSIC", duration, false, false, true};
    }
    return std::nullopt;
}

std::optional<SoundResolution> SoundBank::ResolveStationOrPiano(const std::string& name,
                                                                std::optional<int> pianoSkillLevel) {
    std::optional<int> trackId;
    if (const auto* mapping = eventMappings_.Find(name); mapping != nullptr && mapping->TrackId)
        trackId = *mapping->TrackId;

    std::optional<std::string> stationKey;
    std::string group = "MUSIC";

    const auto is = [&](const char* other) { return EqualsOrdinalIgnoreCase(name, other); };
    const auto starts = [&](const char* prefix) { return StartsWithIgnoreCase(name, prefix); };

    if (is("radio_class") || starts("stereo_classical") || trackId == 111 || trackId == 269)
        stationKey = "radio_classical";
    else if (is("radio_cntry") || starts("stereo_country") || trackId == 110 || trackId == 260)
        stationKey = "radio_country";
    else if (is("radio_latin") || starts("stereo_jazz") || trackId == 108 || trackId == 270)
        stationKey = "radio_latin";
    else if (is("radio_rock") || starts("stereo_rock") || trackId == 109 || trackId == 280)
        stationKey = "radio_rock";
    else if (is("station_ezcheap") || trackId == 65536)
        stationKey = "station_ezcheap";
    else if (is("station_ezexp") || trackId == 65537)
        stationKey = "station_ezexp";
    else if (starts("djbooth_countrydance") || is("station_countrydance") || trackId == 6681)
        stationKey = "radio_countrydance";
    else if (starts("djbooth_rap") || is("station_rap") || trackId == 6682)
        stationKey = "radio_rap";
    else if (starts("djbooth_rave") || is("station_rave") || trackId == 6683)
        stationKey = "radio_rave";
    else if (starts("djbooth_disco") || is("station_disco") || trackId == 6684)
        stationKey = "radio_disco";
    else if (starts("djbooth_beach") || is("station_beach") || trackId == 6685)
        stationKey = "radio_beach";
    else if (is("stereo_zydeco") || is("speakers_unl_cheap") || trackId == 22900)
        stationKey = "station_unlcheap";
    else if (is("stereo_unlspeakers") || is("speakers_unl_exp") || is("stereo_unleashedui") || trackId == 22901 ||
             trackId == 22902)
        stationKey = "station_unlspeak";
    else if (is("stereo_superstarspeaker") || trackId == 100100)
        stationKey = "stereo_superstar";
    else if (is("tv_action_norm") || starts("tv_action_") || trackId == 100 || trackId == 28) {
        stationKey = "tv_action";
        group = "FX";
    } else if (is("tv_horror_norm") || starts("tv_horror_") || trackId == 102) {
        stationKey = "tv_horror";
        group = "FX";
    } else if (is("tv_cartoon_norm") || starts("tv_cartoon_") || trackId == 104 || trackId == 29) {
        stationKey = "tv_cartoon";
        group = "FX";
    } else if (is("tv_romance_norm") || starts("tv_romance_") || trackId == 106 || trackId == 26) {
        stationKey = "tv_romance";
        group = "FX";
    } else if (is("tv_mystery_norm") || starts("tv_mystery_") || trackId == 107 || trackId == 27) {
        stationKey = "tv_mystery";
        group = "FX";
    } else if (is("tv_superstar_animal") || starts("tv_superstar_animal") || trackId == 103000) {
        stationKey = "tv_superstar_animal";
        group = "FX";
    } else if (is("tv_superstar_entertainment") || starts("tv_superstar_entertainment") || trackId == 103001) {
        stationKey = "tv_superstar_entertainment";
        group = "FX";
    } else if (is("tv_superstar_news") || starts("tv_superstar_news") || trackId == 103002) {
        stationKey = "tv_superstar_news";
        group = "FX";
    } else if (is("tv_superstar_sports") || starts("tv_superstar_sports") || trackId == 103003) {
        stationKey = "tv_superstar_sports";
        group = "FX";
    }

    const auto* files = stationKey ? FindOrNull(stationDirectories_, *stationKey) : nullptr;
    if (files != nullptr && !files->empty()) {
        multiVariationEvents_.Add(name);
        const int count = static_cast<int>(files->size());
        for (int attempt = 0; attempt < count; attempt++) {
            int trackIndex = 0;
            if (const auto* currentIdx = FindOrNull(stationTrackIndices_, *stationKey)) {
                trackIndex = *currentIdx % count;
                stationTrackIndices_.insert_or_assign(*stationKey, (trackIndex + 1) % count);
            } else {
                stationTrackIndices_.insert_or_assign(*stationKey, 1 % count);
            }

            const auto sourceFile = (*files)[trackIndex];
            {
                std::error_code error;
                const auto length = fs::file_size(ToPath(sourceFile), error);
                if (error || length == 0) continue;
            }

            const auto ext = GetExtension(sourceFile);
            if (EqualsOrdinalIgnoreCase(ext, ".mp3")) {
                const auto trackBase = GetFileNameWithoutExtension(sourceFile);
                const auto destFileName =
                    Sanitize(*stationKey) + "_" + std::to_string(trackIndex) + "_" + Sanitize(trackBase) + ".mp3";
                const auto destPath = Combine(sessionAudioDirectory_, destFileName);
                if (!FileExists(destPath)) {
                    try {
                        CopyFile(sourceFile, destPath);
                    } catch (...) {
                        continue;
                    }
                }
                const float duration = CalculateMp3Duration(sourceFile);
                return SoundResolution{"audio/" + destFileName, group, duration, false, true, true};
            }
            try {
                const auto bytes = Base::ReadAllBytes(sourceFile);
                const auto trackBase = GetFileNameWithoutExtension(sourceFile);
                auto raw = DecodeRawAudio(*stationKey + "_" + std::to_string(trackIndex) + "_" + trackBase, bytes,
                                          group, false);
                if (raw) {
                    raw->IsPlaylist = true;
                    return raw;
                }
            } catch (...) {
            }
        }
    }

    if (is("play_piano") || is("piano_play") || trackId == 1906) {
        multiVariationEvents_.Add(name);
        std::vector<const PatchInfo*> pianoPatches;
        const auto addPatches = [&](int hitId) {
            if (const auto* pIds = FindOrNull(hitLists_, hitId)) {
                for (const int pid : *pIds) {
                    if (const auto* p = patches_.Find(pid)) pianoPatches.push_back(p);
                }
            }
        };
        if (pianoSkillLevel) {
            addPatches(1210 + std::clamp(*pianoSkillLevel, 0, 10));
        }
        if (pianoPatches.empty()) {
            for (int hitId = 1210; hitId <= 1220; hitId++) addPatches(hitId);
        }
        if (pianoPatches.empty()) {
            for (const auto* p : allPatches_)
                if (StartsWithIgnoreCase(p->Symbol, "PianoL")) pianoPatches.push_back(p);
            std::stable_sort(pianoPatches.begin(), pianoPatches.end(),
                             [](const auto* a, const auto* b) { return a->PatchId < b->PatchId; });
        }
        if (!pianoPatches.empty()) {
            const auto key = pianoSkillLevel
                                 ? "piano:play:" + std::to_string(std::clamp(*pianoSkillLevel, 0, 10))
                                 : std::string("piano:play");
            const auto* chosen =
                pianoPatches[ChooseNonRepeatingIndex(key, static_cast<int>(pianoPatches.size()))];
            return DecodePatch(*chosen, "MUSIC", true);
        }
    }

    return std::nullopt;
}

float SoundBank::CalculateMp3Duration(const std::string& filePath) {
    try {
        constexpr int bitrates[] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
        const Base::FileHandle stream(filePath);
        const std::int64_t length = stream.Length();
        std::int64_t position = 0;
        const auto read = [&](std::span<std::uint8_t> buffer) {
            const auto count = static_cast<std::size_t>(
                std::clamp<std::int64_t>(length - position, 0, static_cast<std::int64_t>(buffer.size())));
            stream.ReadExact(position, buffer.first(count), "Unexpected end of file at offset ");
            position += static_cast<std::int64_t>(count);
            return static_cast<int>(count);
        };

        std::uint8_t id3Header[10] = {};
        if (read(id3Header) == 10 && id3Header[0] == 'I' && id3Header[1] == 'D' && id3Header[2] == '3') {
            const int tagSize = ((id3Header[6] & 0x7F) << 21) | ((id3Header[7] & 0x7F) << 14) |
                                ((id3Header[8] & 0x7F) << 7) | (id3Header[9] & 0x7F);
            position = std::min<std::int64_t>(length, std::int64_t{10} + tagSize);
        } else {
            position = 0;
        }

        std::uint8_t header[2048] = {};
        const int count = read(header);
        for (int i = 0; i < count - 4; i++) {
            if (header[i] == 0xFF && (header[i + 1] & 0xFE) == 0xFA) {
                const int brIdx = (header[i + 2] >> 4) & 0x0F;
                const int br = bitrates[brIdx] * 1000;
                if (br > 0) {
                    const std::int64_t len = length - position + count;
                    return std::clamp(static_cast<float>(std::max<std::int64_t>(1, len) * 8.0 / br), 10.0f, 600.0f);
                }
            }
        }
    } catch (...) {
    }
    return 180.0f;
}

std::shared_ptr<const FscSequence> SoundBank::ResolveAmbienceSequence(const std::string& name) {
    if (isMock_ || IsNullOrWhiteSpace(name) || !StartsWithIgnoreCase(name, "setambience_")) return nullptr;

    const auto lower = ToLowerInvariant(name);
    const std::string fscPath = lower == "setambience_beach" ? "Beach/beach.fsc"
                                : lower == "setambience_park" || lower == "setambience_downtown"
                                    ? "Park/hotdatepark_amb.fsc"
                                : lower == "setambience_magictown" ? "MTOutdoors/magic_amb.fsc"
                                                                   : "Outdoors/sim_amb.fsc";

    const auto lock = LockIndexed();
    if (const auto* cached = FindOrNull(fscCache_, fscPath)) return *cached;
    const auto entry = FindAsset(fscPath);
    if (entry) {
        try {
            const auto bytes = entry->Archive->Read(entry->Entry).ToArray();
            const std::shared_ptr<const FscSequence> seq =
                std::make_shared<FscSequence>(FscSequence::Read(bytes, fscPath));
            if (seq->Notes().size() > 0 && seq->Tempo() > 0) {
                fscCache_.insert_or_assign(fscPath, seq);
                return seq;
            }
        } catch (...) {
        }
    }
    return nullptr;
}

std::optional<SoundResolution> SoundBank::ResolveAmbienceNote(const std::string& filename, bool isLoop) {
    if (IsNullOrWhiteSpace(filename) || EqualsOrdinalIgnoreCase(filename, "NONE")) return std::nullopt;
    const auto lock = LockIndexed();
    const auto noteRes = ResolveDirect(filename);
    if (!noteRes) return std::nullopt;
    return SoundResolution{noteRes->RelativePath, "AMBIENCE", noteRes->Duration, isLoop, false};
}

std::optional<SoundResolution> SoundBank::ResolveAmbience(const std::string& name) {
    if (!StartsWithIgnoreCase(name, "setambience_")) return std::nullopt;

    const auto seq = ResolveAmbienceSequence(name);
    if (seq != nullptr) {
        for (const bool preferLoop : {true, false}) {
            for (const auto& note : seq->Notes()) {
                if (preferLoop && (!note.Loop2 || note.Prob == 0)) continue;
                if (!IsNullOrWhiteSpace(note.Filename) && !EqualsOrdinalIgnoreCase(note.Filename, "NONE")) {
                    const auto noteRes = ResolveDirect(note.Filename);
                    if (noteRes) {
                        return SoundResolution{noteRes->RelativePath, "AMBIENCE", noteRes->Duration, note.Loop2,
                                               false};
                    }
                }
            }
        }
    }

    return SoundResolution{"audio/" + Sanitize(name) + ".wav", "AMBIENCE", 30.0f, true, false};
}

std::optional<SoundResolution> SoundBank::ResolveHotEvent(const std::string& name) {
    const auto* track = ResolveMappedTrack(name);

    const PatchInfo* patch = nullptr;
    if (track != nullptr) {
        if (track->LoopPatchId && *track->LoopPatchId > 0) {
            patch = GetPatchForTrack(track, *track->LoopPatchId);
        }
        if (patch == nullptr && track->PatchId > 1) {
            patch = GetPatchForTrack(track, track->PatchId);
        }

        const int lookupId = track->LoopPatchId ? *track->LoopPatchId
                             : track->PatchId > 1 ? track->PatchId
                             : track->Reg5        ? *track->Reg5
                             : track->Reg6        ? *track->Reg6
                                                  : track->Reg7.value_or(track->PatchId);
        if (patch == nullptr && lookupId > 0 && !StartsWithIgnoreCase(name, "vox_")) {
            const std::vector<int>* listIds = nullptr;
            if (TryGetHitListForTrack(track, lookupId, listIds) && !listIds->empty()) {
                std::vector<const PatchInfo*> listPatches;
                for (const int pid : *listIds) {
                    if (const auto* p = GetPatchForTrack(track, pid)) {
                        listPatches.push_back(p);
                    } else if (const auto* subTrack = GetSubTrackForTrack(track, pid);
                               subTrack != nullptr && subTrack->PatchId > 1) {
                        if (const auto* tp = GetPatchForTrack(subTrack, subTrack->PatchId)) listPatches.push_back(tp);
                    }
                }
                const int count = static_cast<int>(listPatches.size());
                if (count > 1) multiVariationEvents_.Add(name);
                if (count > 0) patch = listPatches[ChooseNonRepeatingIndex("fx:" + name, count)];
            }
            if (patch == nullptr) patch = GetPatchForTrack(track, lookupId);
        }
        if (patch == nullptr) patch = GetPatchBySymbolForTrack(track, track->Symbol);
    }

    if (patch == nullptr) patch = GetPatchBySymbolForTrack(nullptr, name);

    if (patch == nullptr) {
        const auto firstPatch = [this](const auto& predicate) -> const PatchInfo* {
            for (const auto* p : allPatches_)
                if (predicate(*p)) return p;
            return nullptr;
        };
        if (StartsWithIgnoreCase(name, "vox") || EndsWithIgnoreCase(name, "vox")) {
            patch = firstPatch([&](const PatchInfo& p) { return StartsWithIgnoreCase(p.Symbol, name); });
        }

        if (patch == nullptr && (ContainsIgnoreCase(name, "mourn") ||
                                 (track != nullptr && ContainsIgnoreCase(track->Symbol, "mourn")))) {
            patch = GetPatchBySymbolForTrack(nullptr, "vox_cry_hardf1");
            if (patch == nullptr) patch = GetPatchBySymbolForTrack(nullptr, "vox_cry_hardm1");
            if (patch == nullptr)
                patch = firstPatch([](const PatchInfo& p) { return ContainsIgnoreCase(p.Symbol, "cry_hard"); });
        }
    }

    if (patch != nullptr) {
        const bool isVoxGroup = StartsWithIgnoreCase(name, "vox") || EndsWithIgnoreCase(name, "vox");
        const std::string group = std::string(track != nullptr ? track->Group : std::string_view(isVoxGroup ? "VOX" : "FX"));
        const bool isPositional =
            track != nullptr ? track->IsPositionalObjectTrack : !EqualsOrdinalIgnoreCase(group, "MUSIC");
        const auto res =
            DecodePatch(*patch, group, (track != nullptr && track->IsLooped) || patch->IsLoop, isPositional);
        if (res) return res;
    }

    return std::nullopt;
}

std::optional<SoundResolution> SoundBank::ResolveDirect(const std::string& name) {
    auto found = FindAsset(name);
    if (!found) {
        found = FindAsset(name + ".xa");
        if (!found) found = FindAsset(name + ".wav");
        if (!found) found = FindAsset(name + ".utk");
    }

    if (found) {
        const auto data = found->Archive->Read(found->Entry);
        const std::string group = StartsWithIgnoreCase(name, "vox") || EndsWithIgnoreCase(name, "vox") ? "VOX" : "FX";
        const bool loop = IsDirectAssetNameLooped(name);
        return DecodeRawAudio(name, data.Span(), group, loop);
    }

    return std::nullopt;
}

bool SoundBank::IsDirectAssetNameLooped(const std::string& name) {
    const auto stem = GetFileNameWithoutExtension(name);
    return EndsWithIgnoreCase(stem, "loop") || EndsWithIgnoreCase(stem, "_lp");
}

std::optional<SoundBank::FarAsset> SoundBank::FindAsset(std::string_view relativePath) const {
    const auto norm = TrimStart(Replace(std::string(relativePath), '\\', '/'), '/');
    const auto asset = [this](const FarRef& ref) { return FarAsset{archives_[ref.Archive], *ref.Entry}; };
    if (const auto* entry = farEntries_.Find(norm)) return asset(*entry);

    const auto nameOnly = GetFileName(norm);
    if (const auto* entry = farEntries_.Find(nameOnly)) return asset(*entry);

    for (const char* prefix : StrippedArchivePrefixes) {
        if (StartsWithIgnoreCase(norm, prefix)) {
            const auto stripped = norm.substr(std::string_view(prefix).size());
            if (const auto* entry = farEntries_.Find(stripped)) return asset(*entry);
        }
    }

    if (StartsWithIgnoreCase(norm, "downloads/")) {
        const auto afterDownloads = norm.substr(std::string_view("downloads/").size());
        if (const auto* entry = farEntries_.Find(afterDownloads)) return asset(*entry);
        const auto slashIdx = afterDownloads.find('/');
        if (slashIdx != std::string::npos && slashIdx + 1 < afterDownloads.size()) {
            const auto afterSubfolder = afterDownloads.substr(slashIdx + 1);
            if (const auto* entry = farEntries_.Find(afterSubfolder)) return asset(*entry);
        }
    }

    return std::nullopt;
}

std::optional<SoundResolution> SoundBank::DecodePatch(const PatchInfo& patch, const std::string& group, bool isLoop,
                                                      bool isPositionalObjectTrack) {
    std::optional<Base::Bytes> data;
    const auto found = FindAsset(patch.AssetPath);
    if (found) {
        data = found->Archive->Read(found->Entry).ToArray();
    } else if (const auto* diskPath = FindOrNull(diskFiles_, Replace(std::string(patch.AssetPath), '\\', '/'));
               diskPath != nullptr && FileExists(*diskPath)) {
        data = Base::ReadAllBytes(*diskPath);
    }

    if (!data || data->empty()) return std::nullopt;

    return DecodeRawAudio(std::string(patch.Symbol), *data, group, isLoop, isPositionalObjectTrack);
}

std::optional<SoundResolution> SoundBank::DecodeRawAudio(const std::string& name, Base::ByteSpan data,
                                                         const std::string& group, bool isLoop,
                                                         bool isPositionalObjectTrack) {
    const auto destFileName = Sanitize(name) + ".wav";
    const auto destPath = Combine(sessionAudioDirectory_, destFileName);

    if (FileExists(destPath)) {
        const float cachedDuration = ReadWavDuration(destPath);
        return SoundResolution{"audio/" + destFileName, group, cachedDuration, isLoop, isPositionalObjectTrack};
    }

    if (XaAudio::IsXa(data)) {
        try {
            const auto [wav, sampleRate, channels, totalSamples, duration] = XaAudio::Decode(data);
            Base::WriteAllBytes(destPath, wav);
            return SoundResolution{"audio/" + destFileName, group, duration, isLoop, isPositionalObjectTrack};
        } catch (...) {
            return std::nullopt;
        }
    }

    if (UtkAudio::IsUtk(data)) {
        try {
            const auto [wav, sampleRate, channels, totalSamples, duration] = UtkAudio::Decode(data);
            Base::WriteAllBytes(destPath, wav);
            return SoundResolution{"audio/" + destFileName, group, duration, isLoop, isPositionalObjectTrack};
        } catch (...) {
            return std::nullopt;
        }
    }

    if (data.size() >= 44 && data[0] == 'R' && data[1] == 'I' && data[2] == 'F' && data[3] == 'F') {
        Base::WriteAllBytes(destPath, data);
        const float duration = ReadWavDuration(destPath);
        return SoundResolution{"audio/" + destFileName, group, duration, isLoop, isPositionalObjectTrack};
    }

    return std::nullopt;
}

int SoundBank::SourceSampleRate(Base::ByteSpan data) {
    const auto at = [&](std::size_t offset) {
        if (data.size() < offset + 4) throw Base::ArgumentOutOfRangeException("slice is outside the data");
        return BinaryPrimitives::ReadInt32LittleEndian(data.subspan(offset, 4));
    };
    if (XaAudio::IsXa(data)) return at(12);
    if (UtkAudio::IsUtk(data) && data.size() >= 20) return at(16);
    if (data.size() >= 44 && data[0] == 'R' && data[1] == 'I' && data[2] == 'F' && data[3] == 'F') return at(24);
    return 0;
}

float SoundBank::ReadWavDuration(const std::string& wavPath) {
    try {
        const auto bytes = Base::ReadAllBytes(wavPath);
        if (bytes.size() >= 44) {
            const Base::ByteSpan span(bytes);
            const auto sampleRate = BinaryPrimitives::ReadInt32LittleEndian(span.subspan(24, 4));
            const auto channels = BinaryPrimitives::ReadInt16LittleEndian(span.subspan(22, 2));
            const auto bitsPerSample = BinaryPrimitives::ReadInt16LittleEndian(span.subspan(34, 2));
            const auto dataLen = BinaryPrimitives::ReadInt32LittleEndian(span.subspan(40, 4));
            const int bytesPerFrame = channels * (bitsPerSample / 8);
            if (sampleRate > 0 && bytesPerFrame > 0) {
                const int frames = dataLen / bytesPerFrame;
                return static_cast<float>(frames) / sampleRate;
            }
        }
    } catch (...) {
    }
    return 1.0f;
}

SoundResolution SoundBank::CreateMockResolution(const std::string& name) {
    const auto destFileName = Sanitize(name) + ".wav";
    const auto destPath = Combine(sessionAudioDirectory_, destFileName);
    const bool isMusic = ContainsIgnoreCase(name, "bkground") || ContainsIgnoreCase(name, "music") ||
                         ContainsIgnoreCase(name, "station") || StartsWithIgnoreCase(name, "radio_") ||
                         StartsWithIgnoreCase(name, "stereo_") || EqualsOrdinalIgnoreCase(name, "play_piano") ||
                         EqualsOrdinalIgnoreCase(name, "piano_play");
    const bool isAmbience = StartsWithIgnoreCase(name, "setambience");
    const bool isVox = StartsWithIgnoreCase(name, "vox") || EndsWithIgnoreCase(name, "vox") ||
                       ContainsIgnoreCase(name, "talk") || ContainsIgnoreCase(name, "speech");
    const bool isSting = StartsWithIgnoreCase(name, "sting");
    const std::string group = isVox ? "VOX" : ((isMusic || isSting) ? "MUSIC" : (isAmbience ? "AMBIENCE" : "FX"));
    const bool loop = (isMusic && !isSting) || isAmbience || ContainsIgnoreCase(name, "loop");
    const bool isPositional = !isAmbience && !isSting && !ContainsIgnoreCase(name, "bkground");
    const float duration = loop ? 30.0f : 1.0f;

    if (!FileExists(destPath)) {
        try {
            const int sampleRate = 22050;
            const int frameCount = static_cast<int>(sampleRate * duration);
            const Base::Bytes pcm(static_cast<std::size_t>(frameCount) * 2);
            const auto wav = XaAudio::CreateRiffWav(sampleRate, 1, 16, pcm);
            Base::WriteAllBytes(destPath, wav);
        } catch (...) {
        }
    }

    return SoundResolution{"audio/" + destFileName, group, duration, loop, isPositional};
}

std::string SoundBank::Sanitize(const std::string& name) {
    std::string sanitized;
    for (std::size_t at = 0; at < name.size();) {
        const auto code = Base::NextCodePoint(name, at);
        if (code > 0xFFFF)
            sanitized += "__";  // two UTF-16 units, neither a letter
        else
            Base::AppendUtf8(sanitized, IsLetterOrDigit(code) ? ToLowerInvariant(code) : U'_');
    }
    return sanitized.empty() ? "sound" : sanitized;
}

void SoundBank::Dispose() {
    archives_.clear();
    farEntries_.Clear();
    diskFiles_.clear();
    resolutionCache_.clear();
}

}  // namespace SimsEngine::Formats
