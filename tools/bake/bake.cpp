// Packs the read-only content the console loads on demand: one bundle per object file and per (semi-)global file, as an
// IFF without debug chunks, developer comments or other languages, so the engine's own readers open it. Lots,
// families and the neighbourhood are not packed: they stay editable files.
//   sims_bake <game> [out.pak]        without out.pak only the sizes are reported
//   sims_bake <game> --tree <folder>  a copy of the game folder with the IFF files baked, which the engine runs from
//
// Pack: "SIMB", u32 version, u32 bundle count, u32 index size; per bundle: u16 name length, name, u32 offset,
// u32 size, u32 size without pixels, u16 semi-global length, semi-global, u16 GUID count, u32 GUIDs; then the bundles, each on a 2 KB sector.
// All numbers are little-endian; offsets are from the start of the file.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "Base/File.hpp"
#include "Base/Path.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/FarArchive.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/StringTable.hpp"

using SimsEngine::Formats::FarArchive;
using SimsEngine::Formats::IffChunk;
using SimsEngine::Formats::IffFile;
using SimsEngine::Formats::StringTable;
using Bytes = std::vector<std::uint8_t>;

namespace {

constexpr std::size_t Sector = 2048;

bool IsStringTable(const IffChunk& chunk) {
    const auto type = chunk.Type.ToString();
    return type == "STR#" || type == "CTSS" || type == "TTAs";
}

// Free space, the chunk map (its offsets would be stale) and labels the running game never reads.
bool IsDropped(const IffChunk& chunk) {
    const auto type = chunk.Type.ToString();
    return type == "XXXX" || type == "rsmp" || type == "TPRP" || type == "TRCN";
}

// Formats -3 (tagged by language) and -2 keep their layout, with English only and empty comments. Anything else,
// anything cut short and a table with no English is kept as it is.
Bytes StripStrings(const Bytes& data) {
    if (data.size() < 4) return data;
    const int format = static_cast<std::int16_t>(data[0] | data[1] << 8);
    if (format != -3 && format != -2) return data;
    const int count = data[2] | data[3] << 8;
    Bytes out{data[0], data[1], 0, 0};
    std::size_t at = 4;
    int kept = 0;
    const auto next = [&](std::size_t& end) {
        end = at;
        while (end < data.size() && data[end] != 0) end++;
        return end < data.size();
    };
    for (int index = 0; index < count; index++) {
        std::uint8_t language = 1;
        if (format == -3) {
            if (at >= data.size()) return data;
            language = data[at++];
        }
        std::size_t valueEnd, commentEnd;
        if (!next(valueEnd)) return data;
        const std::size_t value = at;
        at = valueEnd + 1;
        if (!next(commentEnd)) return data;
        at = commentEnd + 1;
        if (language > 1) continue;
        if (format == -3) out.push_back(language);
        out.insert(out.end(), data.begin() + static_cast<std::ptrdiff_t>(value), data.begin() + static_cast<std::ptrdiff_t>(valueEnd + 1));
        out.push_back(0);
        kept++;
    }
    if (kept == 0 && count > 0) return data;
    out[2] = static_cast<std::uint8_t>(kept);
    out[3] = static_cast<std::uint8_t>(kept >> 8);
    return out;
}

void Put(Bytes& out, std::uint32_t value, int bytes, bool bigEndian = false) {
    for (int i = 0; i < bytes; i++) out.push_back(static_cast<std::uint8_t>(value >> 8 * (bigEndian ? bytes - 1 - i : i)));
}

// Pixel data: nearly all of the bytes, and read chunk by chunk when something is drawn.
bool IsArt(const IffChunk& chunk) {
    const auto type = chunk.Type.ToString();
    return type == "SPR2" || type == "SPR#" || type == "BMP_";
}

struct Totals {
    std::map<std::string, std::pair<std::size_t, std::size_t>> ByType;  // before, after
};

Bytes Bake(const IffFile& file, Totals& totals, std::size_t& core) {
    const auto header = file.Bytes().Slice(0, IffFile::HeaderSize).Span();
    Bytes out(header.begin(), header.end());
    std::fill(out.begin() + 60, out.end(), 0);  // where the chunk map was
    // Everything but the pixels comes first, so one read of the bundle's head loads it. Chunks of one type keep
    // their order.
    std::vector<const IffChunk*> chunks;
    for (const auto& chunk : file.Chunks()) chunks.push_back(&chunk);
    const auto art = std::stable_partition(chunks.begin(), chunks.end(), [](const IffChunk* c) { return !IsArt(*c); });
    for (auto it = chunks.begin(); it != chunks.end(); ++it) {
        if (it == art) core = out.size();
        const auto& chunk = **it;
        const auto memory = chunk.Data();
        const auto span = memory.Span();
        auto& [before, after] = totals.ByType[chunk.Type.ToString()];
        before += IffFile::ChunkHeaderSize + span.size();
        if (IsDropped(chunk)) continue;
        Bytes body(span.begin(), span.end());
        if (IsStringTable(chunk)) body = StripStrings(body);
        after += IffFile::ChunkHeaderSize + body.size();
        const auto type = chunk.Type.ToString();
        out.insert(out.end(), type.begin(), type.end());
        Put(out, static_cast<std::uint32_t>(IffFile::ChunkHeaderSize + body.size()), 4, true);
        Put(out, chunk.Id, 2, true);
        Put(out, chunk.Flags, 2, true);
        auto label = Base::Encoding::Latin1().GetBytes(chunk.Label);
        label.resize(64);
        out.insert(out.end(), label.begin(), label.end());
        out.insert(out.end(), body.begin(), body.end());
    }
    if (art == chunks.end()) core = out.size();
    return out;
}

// The baked file must answer as the original does; returns how many chunks or strings do not.
int Check(const IffFile& original, const Bytes& baked, const std::string& name) {
    const IffFile file(Base::Bytes(baked.begin(), baked.end()), name);
    int wrong = 0;
    for (const auto& chunk : original.Chunks()) {
        if (IsDropped(chunk)) continue;
        const auto* other = file.Find(chunk.Type, chunk.Id);
        if (!other) {
            wrong++;
            continue;
        }
        if (&chunk != original.Find(chunk.Type, chunk.Id)) continue;  // a duplicate id: only the first is ever found
        if (IsStringTable(chunk)) {
            try {
                const auto a = StringTable::Read(original, chunk);
                const auto b = StringTable::Read(file, *other);
                const auto count = a.ForLanguage(1).size();
                if (b.ForLanguage(1).size() != count) wrong++;
                for (int i = 0; i < static_cast<int>(count); i++)
                    if (a.GetString(i, 1) != b.GetString(i, 1)) wrong++;
            } catch (const std::exception&) {
                // The original does not parse either; its bytes are compared below.
                const auto x = chunk.Data(), y = other->Data();
                if (!std::ranges::equal(x.Span(), y.Span())) wrong++;
            }
        } else {
            const auto x = chunk.Data(), y = other->Data();
            if (!std::ranges::equal(x.Span(), y.Span())) wrong++;
        }
    }
    return wrong;
}

struct Item {
    std::string Archive, Name;  // Archive empty: a loose file at Name
    std::string SemiGlobal;
    std::set<std::uint32_t> Guids;
    Bytes Data;
    std::size_t Core = 0;  // bytes before the first pixel chunk
};

std::string Lower(std::string text) {
    for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

namespace fs = std::filesystem;

// The IFF baked, or its own bytes when it does not parse or the baked form would answer differently.
Bytes BakeOrKeep(Base::Bytes original, const std::string& name, Totals& totals, int& kept) {
    const Bytes copy(original.begin(), original.end());
    try {
        const IffFile file(Base::ReadOnlyMemory(std::move(original)), name);
        std::size_t core = 0;
        auto baked = Bake(file, totals, core);
        if (Check(file, baked, name) == 0) return baked;
    } catch (const std::exception&) {
    }
    kept++;
    return copy;
}

void WriteFile(const fs::path& path, const Bytes& bytes) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!out.flush()) throw Base::IOException("could not write " + path.string());
}

// A copy of the game folder that the engine reads as it does the original: IFF files, loose and in FAR archives, are
// baked and everything else is a link. The user data and the templates are linked whole, as the game edits them.
void BakeTree(const fs::path& game, const fs::path& out) {
    if (fs::exists(out) && !fs::is_empty(out)) throw Base::IOException(out.string() + " is not empty");
    fs::create_directories(out);
    Totals totals;
    int kept = 0, archives = 0, loose = 0;
    for (auto it = fs::recursive_directory_iterator(game); it != fs::recursive_directory_iterator(); ++it) {
        const auto& from = it->path();
        const auto relative = fs::relative(from, game);
        const auto to = out / relative;
        const auto name = Lower(from.filename().string());
        if (it->is_directory()) {
            if (it.depth() == 0 && (name.starts_with("userdata") || name.starts_with("template"))) {
                fs::create_directory_symlink(fs::absolute(from), to);
                it.disable_recursion_pending();
            } else {
                fs::create_directory(to);
            }
            continue;
        }
        if (name.ends_with(".iff")) {
            WriteFile(to, BakeOrKeep(Base::ReadAllBytes(from.string()), from.string(), totals, kept));
            loose++;
            continue;
        }
        if (name.ends_with(".far")) {
            std::shared_ptr<FarArchive> archive;
            try {
                archive = FarArchive::Open(from.string());
            } catch (const std::exception&) {
            }
            const auto isIff = [](const auto& entry) { return Lower(std::string(entry.Name)).ends_with(".iff"); };
            if (archive && std::ranges::any_of(archive->Entries(), isIff)) {
                // "FAR!byAZ", version 1, manifest offset; the entries' bytes; the manifest in the original order.
                Bytes data{'F', 'A', 'R', '!', 'b', 'y', 'A', 'Z'}, manifest;
                Put(data, 1, 4);
                Put(data, 0, 4);
                Put(manifest, static_cast<std::uint32_t>(archive->Entries().size()), 4);
                for (const auto& entry : archive->Entries()) {
                    const auto memory = archive->Read(entry);
                    const auto span = memory.Span();
                    Base::Bytes bytes(span.begin(), span.end());
                    const Bytes body = isIff(entry)
                                           ? BakeOrKeep(std::move(bytes), std::string(entry.Name), totals, kept)
                                           : Bytes(bytes.begin(), bytes.end());
                    const auto label = Base::Encoding::Latin1().GetBytes(std::string(entry.Name));
                    Put(manifest, static_cast<std::uint32_t>(body.size()), 4);
                    Put(manifest, static_cast<std::uint32_t>(body.size()), 4);
                    Put(manifest, static_cast<std::uint32_t>(data.size()), 4);
                    Put(manifest, static_cast<std::uint32_t>(label.size()), 4);
                    manifest.insert(manifest.end(), label.begin(), label.end());
                    data.insert(data.end(), body.begin(), body.end());
                }
                const auto at = static_cast<std::uint32_t>(data.size());
                for (int i = 0; i < 4; i++) data[12 + i] = static_cast<std::uint8_t>(at >> 8 * i);
                data.insert(data.end(), manifest.begin(), manifest.end());
                WriteFile(to, data);
                archives++;
                continue;
            }
        }
        fs::create_symlink(fs::absolute(from), to);
    }
    std::printf("tree: %d archives and %d loose IFF files baked; %d IFF files kept as they were\n", archives, loose, kept);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: sims_bake <game> [out.pak]\n");
        return 2;
    }
    try {
        const std::string game = argv[1];
        if (argc > 3 && std::string(argv[2]) == "--tree") {
            BakeTree(game, argv[3]);
            return 0;
        }
        const auto registry = SimsEngine::Content::ObjectRegistry::Scan(game);
        std::map<std::string, Item> items;  // by source
        std::set<std::string> semiGlobals;
        std::set<std::string> archives;
        for (const auto& entry : registry->Entries()) {
            auto& item = items[entry->Source];
            const auto split = entry->Source.find("::");
            if (split == std::string::npos) {
                item.Name = entry->Source;
            } else {
                item.Archive = entry->Source.substr(0, split);
                item.Name = entry->Source.substr(split + 2);
                archives.insert(item.Archive);
            }
            item.Guids.insert(entry->Guid());
            if (entry->SemiGlobal && !entry->SemiGlobal->empty()) {
                item.SemiGlobal = *entry->SemiGlobal;
                semiGlobals.insert(Lower(*entry->SemiGlobal) + ".iff");
            }
        }
        // Global scripts, and the semi-globals the objects name, from the global archive and the object archives.
        if (const auto folder = SimsEngine::Content::ObjectRegistry::Resolve(game, "GameData\\Global"))
            for (const auto& path : Base::Directory::EnumerateFiles(*folder))
                if (Lower(path).ends_with(".far")) {
                    for (const auto& entry : FarArchive::Open(path)->Entries())
                        if (Lower(std::string(entry.Name)).ends_with(".iff"))
                            items.try_emplace(path + "::" + std::string(entry.Name), Item{path, std::string(entry.Name), {}, {}, {}});
                    semiGlobals.erase("global.iff");
                }
        std::set<std::string> found;
        for (const auto& [source, item] : items) found.insert(Lower(item.Name));
        for (const auto& path : archives)
            for (const auto& entry : FarArchive::Open(path)->Entries())
                if (const auto name = Lower(std::string(entry.Name)); semiGlobals.contains(name) && found.insert(name).second)
                    items.try_emplace(path + "::" + std::string(entry.Name), Item{path, std::string(entry.Name), {}, {}, {}});
        std::size_t missing = 0;
        for (const auto& name : semiGlobals) missing += found.contains(name) ? 0 : 1;

        Totals totals;
        int wrong = 0, failed = 0;
        for (auto& [source, item] : items) {
            try {
                std::optional<IffFile> file;
                if (item.Archive.empty()) {
                    file.emplace(IffFile::Open(item.Name));
                } else {
                    const auto archive = FarArchive::Open(item.Archive);
                    const auto* entry = archive->Find(item.Name);
                    if (!entry) throw Base::IOException("not in its archive");
                    file.emplace(Base::ReadOnlyMemory(archive->Read(*entry)), source);
                }
                item.Data = Bake(*file, totals, item.Core);
                wrong += Check(*file, item.Data, source);
            } catch (const std::exception& error) {
                std::printf("failed: %s: %s\n", source.c_str(), error.what());
                failed++;
            }
        }

        std::size_t before = 0, after = 0;
        std::vector<std::pair<std::size_t, std::string>> order;
        for (const auto& [type, sizes] : totals.ByType) {
            before += sizes.first;
            after += sizes.second;
            order.emplace_back(sizes.first, type);
        }
        std::ranges::sort(order, std::greater{});
        std::printf("%zu bundles, %.1f MB of chunks, %.1f MB baked; %d differences, %d failed, %zu semi-globals not found\n",
                    items.size(), before / 1048576.0, after / 1048576.0, wrong, failed, missing);
        for (const auto& name : semiGlobals)
            if (!found.contains(name)) std::printf("not found: %s\n", name.c_str());
        for (std::size_t i = 0; i < order.size() && i < 10; i++) {
            const auto& sizes = totals.ByType[order[i].second];
            std::printf("  %-4s %7.2f -> %7.2f MB\n", order[i].second.c_str(), sizes.first / 1048576.0, sizes.second / 1048576.0);
        }
        std::vector<std::size_t> objects;
        for (const auto& [source, item] : items)
            if (!item.Guids.empty()) objects.push_back(item.Data.size());
        std::ranges::sort(objects);
        if (!objects.empty())
            std::printf("object bundles: median %zu KB, 90th %zu KB, largest %zu KB\n", objects[objects.size() / 2] / 1024,
                        objects[objects.size() * 9 / 10] / 1024, objects.back() / 1024);

        std::vector<std::size_t> cores;
        std::size_t coreTotal = 0;
        for (const auto& [source, item] : items) {
            coreTotal += item.Core;
            if (!item.Guids.empty()) cores.push_back(item.Core);
        }
        std::ranges::sort(cores);
        if (!cores.empty())
            std::printf("without pixels: %.1f MB in all; object bundles median %zu KB, 90th %zu KB, largest %zu KB\n",
                        coreTotal / 1048576.0, cores[cores.size() / 2] / 1024, cores[cores.size() * 9 / 10] / 1024,
                        cores.back() / 1024);
        if (argc > 2) {
            std::size_t indexSize = 0;
            for (const auto& [source, item] : items)
                indexSize += 2 + source.size() + 12 + 2 + item.SemiGlobal.size() + 2 + 4 * item.Guids.size();
            std::size_t offset = (16 + indexSize + Sector - 1) / Sector * Sector;
            Bytes head{'S', 'I', 'M', 'B'};
            Put(head, 1, 4);
            Put(head, static_cast<std::uint32_t>(items.size()), 4);
            Put(head, static_cast<std::uint32_t>(indexSize), 4);
            for (const auto& [source, item] : items) {
                // Names are relative to the game folder.
                const auto name = source.starts_with(game) ? source.substr(game.size() + 1) : source;
                Put(head, static_cast<std::uint32_t>(name.size()), 2);
                head.insert(head.end(), name.begin(), name.end());
                Put(head, static_cast<std::uint32_t>(offset), 4);
                Put(head, static_cast<std::uint32_t>(item.Data.size()), 4);
                Put(head, static_cast<std::uint32_t>(item.Core), 4);
                Put(head, static_cast<std::uint32_t>(item.SemiGlobal.size()), 2);
                head.insert(head.end(), item.SemiGlobal.begin(), item.SemiGlobal.end());
                Put(head, static_cast<std::uint32_t>(item.Guids.size()), 2);
                for (const auto guid : item.Guids) Put(head, guid, 4);
                offset += (item.Data.size() + Sector - 1) / Sector * Sector;
            }
            std::ofstream out(argv[2], std::ios::binary);
            const auto write = [&](const Bytes& bytes) {
                out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
                const Bytes padding((Sector - bytes.size() % Sector) % Sector);
                out.write(reinterpret_cast<const char*>(padding.data()), static_cast<std::streamsize>(padding.size()));
            };
            write(head);
            for (const auto& [source, item] : items) write(item.Data);
            if (!out.flush()) throw Base::IOException("could not write the pack");
            std::printf("pack: %.1f MB, index %zu KB\n", static_cast<double>(out.tellp()) / 1048576.0, indexSize / 1024);
        }
        return wrong || failed ? 1 : 0;
    } catch (const std::exception& error) {
        std::printf("error: %s\n", error.what());
        return 1;
    }
}
