#include "SimsEngine/Content/GlobalLibrary.hpp"

#include <algorithm>
#include <iostream>
#include <unordered_set>

#include "Base/BinaryPrimitives.hpp"
#include "Base/File.hpp"
#include "Base/Path.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/FarArchive.hpp"
#include "SimsEngine/Formats/StringTable.hpp"

namespace SimsEngine::Content {

using namespace Formats;

namespace {
struct FileCache {
    std::mutex Lock;
    std::unordered_map<std::uint16_t, std::shared_ptr<const Bhav>> Bhavs;
    std::unordered_map<std::uint16_t, std::shared_ptr<const Bcon>> Bcons;
    std::unordered_map<std::uint16_t, BehaviorScope::Values> Overrides;
};

FileCache& CacheOf(const IffFile& file) {
    static std::mutex creation;
    const std::lock_guard lock(creation);
    if (!file.BehaviorCache) file.BehaviorCache = std::make_shared<FileCache>();
    return *static_cast<FileCache*>(file.BehaviorCache.get());
}

void LogMalformedChunkOnce(const IffFile& file, const char* kind, std::uint16_t id, const std::exception& error) {
    static std::mutex lock;
    static std::unordered_set<std::string, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual> logged;
    const auto key = file.Source() + "#" + kind + ":" + std::to_string(id);
    {
        const std::lock_guard guard(lock);
        if (!logged.insert(key).second) return;
    }
    std::cerr << "Native content: skipping malformed " << kind << " #" << id << " in " << file.Source() << ": "
              << error.what() << '\n';
}
}  // namespace

TreeScope BehaviorScope::ScopeOf(std::int16_t id) {
    if (id >= 0x100 && id < 0x1000) return TreeScope::Global;
    if (id >= 0x1000 && id < 0x2000) return TreeScope::Private;
    if (id >= 0x2000 && id < 0x2329) return TreeScope::SemiGlobal;
    return TreeScope::Primitive;
}

BehaviorScope::FilePointer BehaviorScope::FileFor(std::int16_t id) const {
    switch (ScopeOf(id)) {
        case TreeScope::Global: return Global;
        case TreeScope::Private: return Private;
        case TreeScope::SemiGlobal: return SemiGlobal;
        default: return nullptr;
    }
}

std::optional<Base::Bytes> BehaviorScope::StringTableBytes(std::int16_t treeId, std::uint16_t tableId, int oneBasedIndex,
                                                           std::uint8_t language) const {
    const auto file = FileFor(treeId);
    if (oneBasedIndex <= 0 || !file) return std::nullopt;
    const auto* chunk = file->Find(ResourceType::Str, tableId);
    if (!chunk) chunk = file->Find(ResourceType::Ctss, tableId);
    if (!chunk) return std::nullopt;

    try {
        const auto table = StringTable::Read(*file, *chunk);
        if (!table.ReadBySimsExe()) return std::nullopt;
        const auto strings = table.ForLanguage(language);
        if (oneBasedIndex > static_cast<int>(strings.size())) return std::nullopt;
        return ResourceReader::EncodingForLanguage(language == 0 ? 1 : language).GetBytes(strings[oneBasedIndex - 1]);
    } catch (const ResourceFormatException& error) {
        LogMalformedChunkOnce(*file, "STR#", tableId, error);
        return std::nullopt;
    }
}

std::shared_ptr<const Bhav> BehaviorScope::Find(std::int16_t id) const {
    const auto file = FileFor(id);
    if (!file) return nullptr;
    const auto uid = static_cast<std::uint16_t>(id);
    auto& cache = CacheOf(*file);
    const std::lock_guard lock(cache.Lock);
    if (const auto cached = cache.Bhavs.find(uid); cached != cache.Bhavs.end()) return cached->second;
    const auto* chunk = file->Find(ResourceType::Bhav, uid);
    if (!chunk) {
        cache.Bhavs.try_emplace(uid, nullptr);
        return nullptr;
    }
    try {
        auto decoded = std::make_shared<const Bhav>(UpgradeVanillaBehavior(*file, uid, Bhav::Read(*file, *chunk)));
        cache.Bhavs.try_emplace(uid, decoded);
        return decoded;
    } catch (const ResourceFormatException& error) {
        LogMalformedChunkOnce(*file, "BHAV", uid, error);
        cache.Bhavs.try_emplace(uid, nullptr);
        return nullptr;
    }
}

BehaviorScope::Values BehaviorScope::Constants(std::uint16_t id, bool allowTuningOverride) const {
    FilePointer file;
    if (id >= 0x1000 && id < 0x2000)
        file = Private;
    else if (id >= 0x2000 && id < 0x2329)
        file = SemiGlobal;
    else if (id >= 0x100 && id < 0x1000)
        file = Global;
    if (!file) return nullptr;
    std::shared_ptr<const Bcon> bcon;
    {
        auto& cache = CacheOf(*file);
        const std::lock_guard lock(cache.Lock);
        if (const auto cached = cache.Bcons.find(id); cached != cache.Bcons.end()) {
            bcon = cached->second;
        } else {
            const auto* chunk = file->Find(ResourceType::Bcon, id);
            if (!chunk) {
                cache.Bcons.try_emplace(id, nullptr);
                return nullptr;
            }
            try {
                bcon = std::make_shared<const Bcon>(Bcon::Read(*file, *chunk));
                cache.Bcons.try_emplace(id, bcon);
            } catch (const ResourceFormatException& error) {
                LogMalformedChunkOnce(*file, "BCON", id, error);
                cache.Bcons.try_emplace(id, nullptr);
                return nullptr;
            }
        }
    }
    if (!bcon) return nullptr;
    if (allowTuningOverride && bcon->TuningOverride && file == Private) {
        auto& overrides = CacheOf(*Private);
        const std::lock_guard lock(overrides.Lock);
        if (const auto found = overrides.Overrides.find(id); found != overrides.Overrides.end()) return found->second;
    }
    return Values(bcon, &bcon->Constants);
}

void BehaviorScope::SetConstantOverride(std::uint16_t id, const std::vector<std::int16_t>* values) const {
    SetConstantOverrideForFile(*Private, id, values);
}

void BehaviorScope::SetConstantOverrideForFile(const IffFile& privateFile, std::uint16_t id,
                                               const std::vector<std::int16_t>* values) {
    auto& cache = CacheOf(privateFile);
    const std::lock_guard lock(cache.Lock);
    if (!values)
        cache.Overrides.erase(id);
    else
        cache.Overrides[id] = std::make_shared<const std::vector<std::int16_t>>(*values);
}

void BehaviorScope::ClearConstantOverrides() const { ClearConstantOverridesForFile(*Private); }

void BehaviorScope::ClearConstantOverridesForFile(const IffFile& privateFile) {
    auto& cache = CacheOf(privateFile);
    const std::lock_guard lock(cache.Lock);
    cache.Overrides.clear();
}

std::int16_t BehaviorScope::FindNamedTree(const std::string& name) const {
    if (name.empty()) return 0;
    const FilePointer files[] = {Private, SemiGlobal, Global};
    for (int pass = 0; pass < 2; pass++)
        for (const auto& file : files) {
            if (!file) continue;
            for (const auto* chunk : file->OfType(ResourceType::Bhav))
                if (Base::EqualsOrdinalIgnoreCase(chunk->Label, name)) return static_cast<std::int16_t>(chunk->Id);
        }
    return 0;
}

bool BehaviorScope::IsVanillaRoachesFile(const IffFile& file) {
    const auto* objd = file.Find(ResourceType::Objd, 16807);
    if (!objd) return false;
    const auto data = objd->Data();
    return data.Length() >= 32 && Base::BinaryPrimitives::ReadUInt32LittleEndian(data.Span().subspan(28, 4)) == 0x4415A98Eu;
}

Bhav BehaviorScope::UpgradeVanillaBehavior(const IffFile& file, std::uint16_t id, Bhav decoded) {
    if ((id != 4097 && id != 4098) || !IsVanillaRoachesFile(file)) return decoded;
    using I = BhavInstruction;
    constexpr auto T = BhavInstruction::ReturnTrue;
    constexpr auto F = BhavInstruction::ReturnFalse;
    constexpr auto E = BhavInstruction::Error;
    const auto& old = decoded.Instructions();
    const auto rebuilt = [&](std::vector<I> instructions) {
        return Bhav(decoded.Signature(), decoded.Type(), decoded.StoredArgumentCount(), decoded.StoredLocalCount(),
                    decoded.TreeVersion(), std::move(instructions), decoded.TrailingBytes());
    };

    if (id == 4098 && old.size() == 1 && old[0].Opcode == 2 && old[0].TrueTarget == T && old[0].FalseTarget == F) {
        return rebuilt({
            I{2, F, 1, {0x02, 0x00, 0x01, 0x00, 0x00, 0x02, 0x01, 0x07}, false},
            I{2, T, 2, {0x00, 0x00, 0x01, 0x00, 0x00, 0x02, 0x09, 0x07}, false},
            I{321, T, F, {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff}, false},
        });
    }

    if (id == 4097 && old.size() == 18 && old[0].Opcode == 27 && old[8].Opcode == 2 && old[9].Opcode == 281 &&
        old[10].Opcode == 44 && old[10].TrueTarget == T) {
        std::vector<I> instructions(38);
        std::copy(old.begin(), old.end(), instructions.begin());
        const auto retarget = [&](int at, std::uint8_t whenTrue, std::uint8_t whenFalse) {
            instructions[at].TrueTarget = whenTrue;
            instructions[at].FalseTarget = whenFalse;
        };
        retarget(0, 18, 19);
        instructions[3] = I{2, 1, E, {0x00, 0x00, 0x5e, 0x01, 0x00, 0x07, 0x19, 0x07}, false};
        retarget(8, 9, 23);
        retarget(9, 25, 4);
        retarget(10, 24, 10);
        instructions[18] = I{288, T, 21, {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff}, false};
        instructions[19] = I{45, 18, 20, {0x04, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00}, false};
        instructions[20] = I{27, 18, F, {0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0x04, 0x00}, false};
        instructions[21] = I{2, T, 22, {0x02, 0x00, 0x01, 0x00, 0x00, 0x02, 0x01, 0x07}, false};
        instructions[22] = I{272, 2, E, {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff}, false};
        instructions[23] = I{2, 10, E, {0x22, 0x00, 0x01, 0x00, 0x00, 0x05, 0x04, 0x07}, false};
        instructions[24] = I{2, 26, E, {0x02, 0x00, 0x01, 0x00, 0x00, 0x05, 0x01, 0x07}, false};
        instructions[25] = I{2, 34, E, {0x22, 0x00, 0x01, 0x00, 0x00, 0x05, 0x04, 0x07}, false};
        instructions[26] = I{273, 27, E, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, false};
        instructions[27] = I{2, 28, T, {0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0e, 0x07}, false};
        instructions[28] = I{2, 29, E, {0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x0a, 0x07}, false};
        instructions[29] = I{31, 30, T, {0x8e, 0xa9, 0x15, 0x44, 0x84, 0x0a, 0x00, 0x00}, false};
        instructions[30] = I{2, 29, 35, {0x02, 0x00, 0x01, 0x00, 0x00, 0x02, 0x01, 0x07}, false};
        instructions[31] = I{2, 32, E, {0x02, 0x00, 0x00, 0x00, 0x00, 0x05, 0x19, 0x0a}, false};
        instructions[32] = I{2, 33, E, {0x00, 0x00, 0x0b, 0x00, 0x00, 0x05, 0x0a, 0x03}, false};
        instructions[33] = I{13, T, T, {0x01, 0x02, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00}, false};
        instructions[34] = I{44, 36, 34, {0x0d, 0x00, 0x01, 0x00, 0x00, 0x20, 0x00, 0x00}, false};
        instructions[35] = I{288, 29, 31, {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff}, false};
        instructions[36] = I{2, 37, E, {0x02, 0x00, 0x01, 0x00, 0x00, 0x05, 0x01, 0x07}, false};
        instructions[37] = I{273, T, E, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, false};
        return rebuilt(std::move(instructions));
    }

    return decoded;
}

GlobalLibrary::GlobalLibrary(std::optional<std::string> folder) : folder_(std::move(folder)) {
    if (!folder_) return;
    for (const auto& path : Base::Directory::Ordered(Base::Directory::EnumerateFiles(*folder_))) {
        if (path.size() >= 4 && Base::EqualsOrdinalIgnoreCase(std::string_view(path).substr(path.size() - 4), ".far")) {
            const auto archive = FarArchive::Open(path);
            for (const auto& entry : archive->Entries()) {
                std::string name(entry.Name);
                std::replace(name.begin(), name.end(), '\\', '/');
                sources_.try_emplace(Base::Path::GetFileName(name), [archive, entry](const std::string& key) {
                    return Formats::IffFile::FromFarEntry(archive, entry, key);
                });
            }
        } else {
            sources_.insert_or_assign(Base::Path::GetFileName(path), [path](const std::string& key) {
                return Formats::IffFile(Base::ReadOnlyMemory(Base::ReadAllBytes(path)), key);
            });
        }
    }
    global_ = Load("Global");
}

std::shared_ptr<GlobalLibrary> GlobalLibrary::Open(const std::string& game) {
    auto folder = ObjectRegistry::Resolve(game, "GameData\\Global");
    if (!folder) folder = ObjectRegistry::Resolve(game, "Global");
    return std::shared_ptr<GlobalLibrary>(new GlobalLibrary(std::move(folder)));
}

GlobalLibrary::FilePointer GlobalLibrary::Load(const std::string& name) {
    if (std::all_of(name.begin(), name.end(), [](char c) { return c == ' ' || (c >= '\t' && c <= '\r'); })) return nullptr;
    const auto key = Base::Path::HasExtension(name) ? name : name + ".iff";
    const std::lock_guard lock(loadLock_);
    if (const auto found = files_.find(key); found != files_.end()) return found->second;
    const auto source = sources_.find(key);
    if (source == sources_.end()) {
        Missing.emplace_back(name, "not found");
        return files_[key] = nullptr;
    }
    FilePointer file;
    try {
        file = std::make_shared<const IffFile>(source->second(key));
    } catch (const ResourceFormatException& error) {
        Missing.emplace_back(name, error.what());
        file = nullptr;
    }
    return files_[key] = file;
}

std::optional<BehaviorScope> GlobalLibrary::ScopeOf(const ObjectEntry& entry) {
    if (!global_) return std::nullopt;
    BehaviorScope scope(global_, entry.File, entry.SemiGlobal ? Load(*entry.SemiGlobal) : nullptr);
    scope.ObjectKey = static_cast<std::int32_t>(entry.Guid());
    scope.AnimationTableId = entry.Definition[ObjdField::AnimTableId];
    return scope;
}

}  // namespace SimsEngine::Content
