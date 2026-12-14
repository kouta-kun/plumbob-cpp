#include "SimsEngine/Formats/LotObjects.hpp"

#include "Base/BinaryPrimitives.hpp"

namespace SimsEngine::Formats {

namespace BinaryPrimitives = Base::BinaryPrimitives;

std::optional<ObjectClass> LotObjects::ClassOf(const Objd& definition) {
    const auto type = definition[ObjdField::Type];
    if (definition[ObjdField::MasterId] != 0) return type == 8 ? ObjectClass::Portal : ObjectClass::MultiTileObject;
    if (type == 2) return ObjectClass::Person;
    if (type == 8 || type == 9) return std::nullopt;
    return ObjectClass::Object;
}

LotObjects LotObjects::Read(const IffFile& file, const IffChunk& chunk, const ObjectTypeTable* types,
                            const Definitions& definitions, bool decodeUnknownAsObject) {
    std::unordered_map<std::int16_t, ClassInfo> classes;
    if (types && definitions) {
        for (const auto& entry : types->Entries()) {
            const auto definition = definitions(entry.Guid);
            if (!definition) continue;
            if (const auto objectClass = ClassOf(*definition))
                classes[entry.TypeIndex] = ClassInfo{*objectClass, IsPlaceholder(entry.Guid)};
        }
    }
    PersistReader stream(file, chunk);
    const auto version = stream.Version();
    const auto data = chunk.Data();
    std::vector<LotObject> objects;
    if (version > 0x2e) {
        stream.ReadCodingFlag();
        std::vector<std::pair<std::int16_t, std::int16_t>> listed;
        for (auto id = stream.Int16(); id != 0; id = stream.Int16()) listed.emplace_back(id, stream.Int16());
        stream.BeginBlock();
        for (const auto& [id, type] : listed) {
            const auto start = stream.Position();
            const auto end = stream.BlockEnd();
            std::optional<ObjectState> decoded;
            const auto found = classes.find(type);
            if (found != classes.end()) {
                const auto objectClass = found->second;
                if (!decodeUnknownAsObject) {
                    auto state = stream;
                    decoded = ObjectState::Read(state, version, objectClass.Class, objectClass.Placeholder);
                    if (state.Position() != end) {
                        static constexpr const char* names[] = {"Object", "Person", "MultiTileObject", "Portal"};
                        char hex[16];
                        std::snprintf(hex, sizeof hex, "%X", version);
                        throw state.Error("object " + std::to_string(id) + " (type index " + std::to_string(type) + ", " +
                                          names[static_cast<int>(objectClass.Class)] + ") state ends at " +
                                          std::to_string(state.Position()) + ", its block at " + std::to_string(end) +
                                          " in ObjM version 0x" + hex + " (field-coded: " +
                                          (stream.FieldCoded() ? "True" : "False") + ")");
                    }
                } else {
                    decoded = ProbeObjectState(stream, end, version, objectClass);
                }
            } else if (decodeUnknownAsObject) {
                decoded = ProbeObjectState(stream, end, version, std::nullopt);
            }
            std::optional<ObjectHead> head;
            try {
                auto headStream = stream;
                head = ObjectHead::Read(headStream, version);
                if (headStream.Position() > end) head.reset();
            } catch (const ResourceFormatException&) {
            }
            LotObject item;
            item.ObjectId = id;
            item.TypeIndex = type;
            const auto bytes = stream.BytesTo(end);
            item.State.assign(bytes.begin(), bytes.end());
            item.StateOffset = start;
            item.Decoded = std::move(decoded);
            item.Head = std::move(head);
            item.BlockEnd = end;
            if (start < 0 || end < start || end > static_cast<int>(data.Length()))
                throw Base::ArgumentOutOfRangeException("object block is outside the chunk");
            const auto block = data.Span().subspan(start, end - start);
            item.StateBytes.assign(block.begin(), block.end());
            objects.push_back(std::move(item));
            stream.EndBlock();
            stream.BeginBlock();
        }
    }
    const auto objectA8 = stream.Int16();
    std::vector<std::int16_t> list38;
    std::optional<std::string> name;
    if (version > 0x33) {
        list38 = stream.Int16s(stream.Count(2));
        name = stream.String();
    }
    return LotObjects(version, stream.FieldCoded(), std::move(objects), objectA8, std::move(list38), std::move(name),
                      stream.Remaining());
}

std::optional<ObjectState> LotObjects::ProbeObjectState(const PersistReader& stream, int end, int version,
                                                        std::optional<ClassInfo> preferred) {
    std::optional<ObjectState> prefixCandidate;
    if (preferred) {
        auto probe = stream;
        try {
            auto candidate = ObjectState::Read(probe, version, preferred->Class, preferred->Placeholder);
            if (probe.Position() == end) return candidate;
            if (probe.Position() < end) prefixCandidate = std::move(candidate);
        } catch (const ResourceFormatException&) {
        }
    }

    static constexpr ClassInfo fallbacks[] = {
        {ObjectClass::Object, false},         {ObjectClass::MultiTileObject, false}, {ObjectClass::Portal, false},
        {ObjectClass::Person, false},         {ObjectClass::Object, true},           {ObjectClass::MultiTileObject, true},
        {ObjectClass::Portal, true},
    };
    for (const auto& candidateSpec : fallbacks) {
        if (preferred == candidateSpec) continue;
        auto probe = stream;
        try {
            auto candidate = ObjectState::Read(probe, version, candidateSpec.Class, candidateSpec.Placeholder);
            if (probe.Position() == end) return candidate;
            if (!prefixCandidate && probe.Position() < end && candidateSpec == ClassInfo{ObjectClass::Object, false})
                prefixCandidate = std::move(candidate);
        } catch (const ResourceFormatException&) {
        }
    }

    return prefixCandidate;
}

Base::Bytes LotObjects::Write(const LotObjects& source, bool swap, const std::string& tag,
                              const std::function<ClassInfo(std::int16_t)>& classOfTypeIndex,
                              const std::unordered_map<std::int16_t, ObjectState>* states,
                              const std::vector<LotObject>* objects, const std::optional<std::string>& name) {
    const auto& entries = objects ? *objects : source.objects_;
    auto writer = PersistWriter::Start(swap, source.version_, tag);
    writer.WriteCodingFlag(source.fieldCoded_);
    for (const auto& item : entries) {
        writer.Int16(item.ObjectId);
        writer.Int16(item.TypeIndex);
    }
    writer.Int16(0);
    writer.BeginBlock();
    for (const auto& item : entries) {
        const ObjectState* state = item.Decoded ? &*item.Decoded : nullptr;
        if (states) {
            const auto replaced = states->find(item.ObjectId);
            if (replaced != states->end()) state = &replaced->second;
        }
        if (state) {
            const auto info = classOfTypeIndex(item.TypeIndex);
            ObjectState::Write(writer, *state, source.version_, info.Class, info.Placeholder);
        } else {
            writer.Raw(item.StateBytes);
        }
        writer.EndBlock();
        writer.BeginBlock();
    }
    writer.Int16(source.object0xA8_);
    if (source.version_ > 0x33) {
        writer.Int32(static_cast<int>(source.objectList0x38_.size()));
        for (const auto value : source.objectList0x38_) writer.Int16(value);
        writer.String(name ? *name : source.name_.value_or(""));
    }
    return writer.ToArray();
}

Base::Bytes LotObjects::WriteManagerFlags(const std::vector<LotObject>& objects, const IffChunk& chunk,
                                          const std::unordered_map<std::int16_t, std::uint32_t>& flagsByObjectId) {
    auto body = chunk.Data().ToArray();
    const auto length = static_cast<int>(body.size());
    if (length > 12 && body[12] != 0) throw Base::NotSupportedException("A field-coded ObjM stream cannot be patched in place.");
    const bool swap = length > 0 && body[0] != 0;
    for (const auto& item : objects) {
        if (!item.Decoded || !item.Decoded->ManagerFlags) continue;
        const auto flags = flagsByObjectId.find(item.ObjectId);
        if (flags == flagsByObjectId.end()) continue;
        const int at = item.BlockEnd - 4;
        if (at < 0 || at + 4 > length)
            throw Base::InvalidDataException("ObjM object " + std::to_string(item.ObjectId) + ": manager flags at " +
                                             std::to_string(at) + " do not fit the " + std::to_string(length) + "-byte body.");
        if (swap)
            BinaryPrimitives::WriteUInt32BigEndian(std::span(body).subspan(at, 4), flags->second);
        else
            BinaryPrimitives::WriteUInt32LittleEndian(std::span(body).subspan(at, 4), flags->second);
    }
    return body;
}

}  // namespace SimsEngine::Formats
