#include "SimsSimulation/PluginHost.hpp"

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Path.hpp"

namespace SimsSimulation {
namespace {

const Base::Json* Property(const Base::Json& object, std::string_view name) {
    const auto* found = object.Find(name);
    return found != nullptr && !found->IsNull() ? found : nullptr;
}

std::string Text(const Base::Json& object, std::string_view name) {
    const auto* found = Property(object, name);
    return found != nullptr ? found->GetString() : std::string();
}

PluginHost::PackDescriptor ParsePackLabel(const std::string& label) {
    const auto at = label.rfind('@');
    if (at == std::string::npos) return {label, "", {}, {}};
    return {label.substr(0, at), label.substr(at + 1), {}, {}};
}

}  // namespace

PluginHost::PluginHost(const std::string& mount, const DirectPackOverlay* packOverlay) {
    std::string metadata;
    if (packOverlay != nullptr) {
        metadata = packOverlay->PackStackJson;
    } else {
        const auto path = Base::Path::Combine(mount, ".pack-stack.json");
        if (!Base::FileExists(path)) return;
        const auto bytes = Base::ReadAllBytes(path);
        metadata.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    }
    const auto root = Base::Json::Parse(metadata);
    if (const auto* panels = Property(root, "panels")) panels_ = *panels;
    if (const auto* details = Property(root, "packDetails")) {
        for (const auto& item : details->Items()) {
            PackDescriptor pack{Text(item, "id"), Text(item, "version"), {}, {}};
            if (const auto* from = Property(item, "migratesFrom"))
                for (const auto& version : from->Items()) pack.MigratesFrom.push_back(version.GetString());
            if (const auto* objects = Property(item, "objects"))
                for (const auto& migration : objects->Items())
                    pack.Objects.push_back({Property(migration, "from") ? Property(migration, "from")->TryUInt32().value_or(0) : 0,
                                            Property(migration, "to") ? Property(migration, "to")->TryUInt32().value_or(0) : 0});
            packs_.push_back(std::move(pack));
        }
    } else if (const auto* legacy = Property(root, "packs")) {
        for (const auto& value : legacy->Items()) packs_.push_back(ParsePackLabel(value.GetString()));
    }
    if (const auto* plugins = Property(root, "plugins")) {
        for (const auto& item : plugins->Items())
            statuses_.Add(Base::Json::Object({{"packId", Text(item, "packId")},
                                              {"version", Text(item, "version")},
                                              {"state", "disabled"},
                                              {"reason", "Plugins are not supported by the C++ engine yet"}}));
    }
}

void PluginHost::ValidateSaved(const Base::Json* records) const {
    if (records == nullptr || records->IsNull() || records->Members().empty()) return;
    throw Base::InvalidDataException("This save contains state for the missing plugin " + records->Members().front().first);
}

Base::Json PluginHost::ClientStateSnapshot() const {
    return Base::Json::Object({{"states", Base::Json::Array()}, {"blackboard", Base::Json::Object()}});
}

}  // namespace SimsSimulation
