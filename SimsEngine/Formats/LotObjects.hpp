#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsEngine/Formats/ObjectState.hpp"
#include "SimsEngine/Formats/ObjectTypeTable.hpp"

namespace SimsEngine::Formats {

struct LotObject {
    std::int16_t ObjectId = 0;
    std::int16_t TypeIndex = 0;
    Base::Bytes State;
    int StateOffset = 0;
    std::optional<ObjectState> Decoded;
    std::optional<ObjectHead> Head;
    int BlockEnd = 0;
    Base::Bytes StateBytes;
};

class LotObjects {
public:
    struct ClassInfo {
        ObjectClass Class = ObjectClass::Object;
        bool Placeholder = false;
        friend bool operator==(const ClassInfo&, const ClassInfo&) = default;
    };
    using Definitions = std::function<std::optional<Objd>(std::uint32_t)>;

    int Version() const { return version_; }
    bool FieldCoded() const { return fieldCoded_; }
    const std::vector<LotObject>& Objects() const { return objects_; }
    std::int16_t Object0xA8() const { return object0xA8_; }
    const std::vector<std::int16_t>& ObjectList0x38() const { return objectList0x38_; }
    const std::optional<std::string>& Name() const { return name_; }
    int UnreadBytes() const { return unreadBytes_; }

    static std::optional<ObjectClass> ClassOf(const Objd& definition);
    static bool IsPlaceholder(std::uint32_t guid) {
        return guid == 0x3C08965F || guid == 0x7FD96B54 || guid == 0x4A70DF92 || guid == 0x7BEA0977;
    }
    static LotObjects Read(const IffFile& file, const IffChunk& chunk, const ObjectTypeTable* types = nullptr,
                           const Definitions& definitions = nullptr, bool decodeUnknownAsObject = false);
    static Base::Bytes Write(const LotObjects& source, bool swap, const std::string& tag,
                             const std::function<ClassInfo(std::int16_t)>& classOfTypeIndex,
                             const std::unordered_map<std::int16_t, ObjectState>* states = nullptr,
                             const std::vector<LotObject>* objects = nullptr,
                             const std::optional<std::string>& name = std::nullopt);
    static Base::Bytes WriteManagerFlags(const std::vector<LotObject>& objects, const IffChunk& chunk,
                                         const std::unordered_map<std::int16_t, std::uint32_t>& flagsByObjectId);

private:
    LotObjects(int version, bool coded, std::vector<LotObject> objects, std::int16_t objectA8,
               std::vector<std::int16_t> list38, std::optional<std::string> name, int unread)
        : version_(version), fieldCoded_(coded), objects_(std::move(objects)), object0xA8_(objectA8),
          objectList0x38_(std::move(list38)), name_(std::move(name)), unreadBytes_(unread) {}
    static std::optional<ObjectState> ProbeObjectState(const PersistReader& stream, int end, int version,
                                                       std::optional<ClassInfo> preferred);

    int version_;
    bool fieldCoded_;
    std::vector<LotObject> objects_;
    std::int16_t object0xA8_;
    std::vector<std::int16_t> objectList0x38_;
    std::optional<std::string> name_;
    int unreadBytes_;
};

}  // namespace SimsEngine::Formats
