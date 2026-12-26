#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Base/Text.hpp"
#include "SimsEngine/Formats/Behavior.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Simulation/TreeTable.hpp"

namespace SimsEngine::Content {

struct ObjectEntry;

enum class TreeScope { Primitive, Global, Private, SemiGlobal };

struct BehaviorScope : public Simulation::ITreeTable {
    using FilePointer = std::shared_ptr<const Formats::IffFile>;
    using Values = std::shared_ptr<const std::vector<std::int16_t>>;

    FilePointer Global;
    FilePointer Private;
    FilePointer SemiGlobal;
    std::optional<int> ObjectKey;
    std::uint16_t AnimationTableId = 0;

    BehaviorScope(FilePointer global, FilePointer privateFile, FilePointer semiGlobal)
        : Global(std::move(global)), Private(std::move(privateFile)), SemiGlobal(std::move(semiGlobal)) {}

    static TreeScope ScopeOf(std::int16_t id);
    FilePointer FileFor(std::int16_t id) const;
    std::optional<Base::Bytes> StringTableBytes(std::int16_t treeId, std::uint16_t tableId, int oneBasedIndex,
                                                std::uint8_t language) const;
    std::shared_ptr<const Formats::Bhav> Find(std::int16_t id) const override;
    Values Constants(std::uint16_t id, bool allowTuningOverride = false) const override;
    void SetConstantOverride(std::uint16_t id, const std::vector<std::int16_t>* values) const;
    static void SetConstantOverrideForFile(const Formats::IffFile& privateFile, std::uint16_t id,
                                           const std::vector<std::int16_t>* values);
    void ClearConstantOverrides() const;
    static void ClearConstantOverridesForFile(const Formats::IffFile& privateFile);
    std::int16_t FindNamedTree(const std::string& name) const;

private:
    static bool IsVanillaRoachesFile(const Formats::IffFile& file);
    static Formats::Bhav UpgradeVanillaBehavior(const Formats::IffFile& file, std::uint16_t id, Formats::Bhav decoded);
};

class GlobalLibrary {
public:
    using FilePointer = std::shared_ptr<const Formats::IffFile>;

    const std::optional<std::string>& Folder() const { return folder_; }
    const FilePointer& Global() const { return global_; }
    // (Name, Error)
    std::vector<std::pair<std::string, std::string>> Missing;

    static std::shared_ptr<GlobalLibrary> Open(const std::string& game);
    FilePointer Load(const std::string& name);
    std::optional<BehaviorScope> ScopeOf(const ObjectEntry& entry);

private:
    explicit GlobalLibrary(std::optional<std::string> folder);

    template <typename Value>
    using ByName = std::unordered_map<std::string, Value, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual>;

    std::mutex loadLock_;
    ByName<FilePointer> files_;
    ByName<std::function<Formats::IffFile(const std::string&)>> sources_;
    std::optional<std::string> folder_;
    FilePointer global_;
};

}  // namespace SimsEngine::Content
